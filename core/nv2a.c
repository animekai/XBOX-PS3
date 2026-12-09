#include "nv2a.h"
#include "vm_ps3.h"
#include "ps3_log.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdbool.h>

/* Global NV2A state */
nv2a_state_t g_nv2a = {0};

static void nv2a_decode_pushbuffer(void)
{
    ps3Log("[NV2A] Decoding pushbuffer: PUT=0x%05X GET=0x%05X", g_nv2a.pfifo_put, g_nv2a.pfifo_get);
    ps3LogFlush();
    
    if (g_nv2a.pfifo_get == g_nv2a.pfifo_put) {
        return;
    }
    
    uint32_t pb_base = (g_nv2a.pfifo_instance & 0xFFFFF) << 12;
    uint32_t get = g_nv2a.pfifo_get & NV2A_PB_MASK;
    uint32_t put = g_nv2a.pfifo_put & NV2A_PB_MASK;
    
    ps3Log("[NV2A] Pushbuffer: base=0x%08X GET=0x%05X PUT=0x%05X", pb_base, get, put);
    ps3LogFlush();
    
    while (get != put) {
        uint32_t *cmd = (uint32_t *)vm_translate(pb_base + get);
        if (!cmd) {
            ps3Log("[NV2A] Invalid pushbuffer address at GET=0x%05X", get);
            break;
        }
        
        uint32_t method = *cmd;
        uint32_t subchannel = (method >> 13) & 0x7;
        uint32_t m_offset = method & 0x1FFF;
        uint32_t count = (method >> 18) & 0x7FF;
        bool noninc = (count == 0x7FF);
        
        if (noninc) count = 1;
        
        ps3Log("[NV2A] PB[%05X] method=0x%04X subch=%u count=%u noninc=%d", get, m_offset, subchannel, count, noninc);
        ps3LogFlush();
        
        get = (get + 4) & NV2A_PB_MASK;
        
        for (uint32_t i = 0; i < count; i++) {
            uint32_t *data = (uint32_t *)vm_translate(pb_base + get);
            if (!data) break;
            uint32_t val = *data;
            
            uint32_t full_method = (subchannel << 13) | m_offset;
            
            switch (full_method) {
            case 0x0000: /* NV01_SUBCHANNEL - SET_OBJECT */
                ps3Log("[NV2A] SET_OBJECT subch=%u class=0x%08X", subchannel, val);
                break;
                
            case 0x0180: /* NV11_SET_SURFACE_FORMAT */
                ps3Log("[NV2A] SET_SURFACE_FORMAT color=%u depth=%u", val & 0xF, (val >> 8) & 0xF);
                break;
                
            case 0x0140: /* NV10_CLEAR_SURFACE */
                ps3Log("[NV2A] CLEAR_SURFACE buffers=0x%02X", val & 0x7);
                break;
                
            case 0x0468: /* NV20_FLIP_INCREMENT_WRITE */
                ps3Log("[NV2A] FLIP_INCREMENT_WRITE (present)");
                break;
                
            case 0x1D00: /* NV20_KELVIN base */
            case 0x1D00 + 0x0200: /* KELVIN_SET_SURFACE_COLOR */
            case 0x1D00 + 0x0204: /* KELVIN_SET_SURFACE_ZETA */
            case 0x1D00 + 0x0250: /* KELVIN_CLEAR_SURFACE */
            case 0x1D00 + 0x0300: /* KELVIN_BEGIN_END */
            case 0x1D00 + 0x0304: /* KELVIN_DRAW_ARRAYS */
            case 0x1D00 + 0x0200: /* KELVIN_SET_SURFACE_COLOR */
            case 0x1D00 + 0x0204: /* KELVIN_SET_SURFACE_ZETA */
            case 0x1D00 + 0x0250: /* KELVIN_CLEAR_SURFACE */
            case 0x1D00 + 0x0300: /* KELVIN_BEGIN_END */
            case 0x1D00 + 0x0304: /* KELVIN_DRAW_ARRAYS */
                ps3Log("[NV2A] KELVIN method 0x%04X = 0x%08X", full_method & 0xFFFF, val);
                break;
                
            default:
                ps3Log("[NV2A] Unknown method 0x%04X = 0x%08X", full_method & 0xFFFF, val);
                break;
            }
            
            if (!noninc) m_offset += 4;
            get = (get + 4) & NV2A_PB_MASK;
        }
    }
    
    g_nv2a.pfifo_get = g_nv2a.pfifo_put;
    ps3Log("[NV2A] Pushbuffer done, GET=PUT=0x%05X", g_nv2a.pfifo_get);
    ps3LogFlush();
}

void nv2a_init(void)
{
    if (g_nv2a.initialized) return;
    
    ps3Log("[NV2A] Initializing NV2A emulation");
    ps3LogFlush();
    
    /* Allocate VRAM (4MB) and RAMIN (1MB) */
    g_nv2a.vram = calloc(1, NV2A_VRAM_SIZE);
    g_nv2a.ramin = calloc(1, NV2A_RAMIN_SIZE);
    g_nv2a.pushbuffer = calloc(1, 0x100000);
    
    if (!g_nv2a.vram || !g_nv2a.ramin || !g_nv2a.pushbuffer) {
        ps3Log("[NV2A] Failed to allocate memory");
        return;
    }
    
    /* Framebuffer at 0xFD000000 (end of 64MB - 1.2MB) */
    g_nv2a.framebuffer_addr = 0x03ED4000;
    g_nv2a.framebuffer_size = 640 * 480 * 4;
    g_nv2a.fb_ptr = vm_translate(g_nv2a.framebuffer_addr);
    
    /* PFIFO state */
    g_nv2a.pfifo_put = 0;
    g_nv2a.pfifo_get = 0;
    g_nv2a.pfifo_instance = 0;
    g_nv2a.pushbuffer_base = g_nv2a.pushbuffer;
    
    /* Clear registers */
    memset(g_nv2a.regs, 0, sizeof(g_nv2a.regs));
    
    g_nv2a.initialized = true;
    ps3Log("[NV2A] Initialized successfully");
    ps3LogFlush();
}

void nv2a_shutdown(void)
{
    if (!g_nv2a.initialized) return;
    
    free(g_nv2a.vram);
    free(g_nv2a.ramin);
    free(g_nv2a.pushbuffer);
    g_nv2a.initialized = false;
}

static int nv2a_mmio_write32_hook(uint32_t guest_va, uint32_t val)
{
    if (guest_va < NV2A_BASE || guest_va >= NV2A_BASE + NV2A_SIZE) {
        return 0;
    }
    
    uint32_t off = guest_va - NV2A_BASE;
    
    ps3Log("[NV2A] MMIO write: 0x%08X = 0x%08X", guest_va, val);
    ps3LogFlush();
    
    switch (guest_va) {
    case NV_PFIFO_CACHE1_DMA_PUT:
    case NV_USER_DMA_PUT:
    case NV_USER_DMA_PUT1:
    case NV_USER_DMA_PUT2:
    case NV_USER_DMA_PUT3:
        ps3Log("[NV2A] PFIFO DMA_PUT = 0x%08X (kick pushbuffer)", val);
        ps3LogFlush();
        nv2a_decode_pushbuffer();
        return 1;
        
    case NV_PGRAPH_COLORCLEARVALUE:
        ps3Log("[NV2A] COLORCLEARVALUE = 0x%08X", val);
        return 1;
        
    case NV_PGRAPH_ZSTENCILCLEARVALUE:
        ps3Log("[NV2A] ZSTENCILCLEARVALUE = 0x%08X", val);
        return 1;
        
    case NV_PCRTC_START:
        ps3Log("[NV2A] PCRTC_START = 0x%08X (FLIP!)", val);
        return 1;
        
    case NV_PFIFO_CACHE1_DMA_INSTANCE:
    case NV_PFIFO_CACHE1_DMA_GET:
    case NV_PFIFO_CACHE1_DMA_PUSH:
    case NV_PFIFO_CACHE1_STATUS:
    case NV_PFIFO_RAMHT:
    case NV_PFIFO_RUNOUT_STATUS:
    case NV_PGRAPH_INTR:
    case NV_PGRAPH_INTR_EN:
    case NV_PGRAPH_STATUS:
    case NV_PGRAPH_TRAPPED_ADDR:
    case NV_PGRAPH_TRAPPED_DATA_LOW:
    case NV_PGRAPH_SURFACE:
    case NV_PGRAPH_INCREMENT:
    case NV_PGRAPH_FIFO:
    case NV_PGRAPH_COLORCLEARVALUE:
    case NV_PGRAPH_ZSTENCILCLEARVALUE:
    case NV_PGRAPH_PATT_COLOR0:
    case NV_PFB_CSTATUS:
    case NV_PFB_WBC:
    case NV_PCRTC_INTR_0:
    case NV_PCRTC_INTR_EN_0:
    case NV_PCRTC_START:
    case NV_PCRTC_RASTER:
    case NV_PVIDEO_BUFFER:
    case NV_PVIDEO_STOP:
    case NV_USER_DMA_PUT:
    case NV_USER_DMA_GET:
    case NV_USER_REF:
    case NV_USER_DMA_PUT1:
    case NV_USER_DMA_PUT2:
    case NV_USER_DMA_PUT3:
    case NV_PTIMER_TIME_0:
    case NV_PTIMER_TIME_1:
    case NV_PTIMER_ALARM_0:
    case NV_PTIMER_INTR_0:
    case NV_PTIMER_INTR_EN_0:
    case NV_PFB_CSTATUS:
    case NV_PFB_WBC:
        return 1;
    }
    
    return 1;
}

int nv2a_mmio_write32(uint32_t guest_va, uint32_t val)
{
    if (guest_va < NV2A_BASE || guest_va >= NV2A_BASE + NV2A_SIZE) {
        return 0;
    }
    
    ps3Log("[NV2A] MMIO write: 0x%08X = 0x%08X", guest_va, val);
    ps3LogFlush();
    
    return nv2a_mmio_write32_hook(guest_va, val);
}

uint32_t nv2a_mmio_read32(uint32_t guest_va)
{
    if (guest_va < NV2A_BASE || guest_va >= NV2A_BASE + NV2A_SIZE) {
        return 0;
    }
    
    uint32_t off = guest_va - NV2A_BASE;
    return g_nv2a.regs[off / 4];
}

void nv2a_decode_pushbuffer(void)
{
    if (g_nv2a.pfifo_get == g_nv2a.pfifo_put) return;
    
    uint32_t pb_base = (g_nv2a.pfifo_instance & 0xFFFFF) << 12;
    uint32_t get = g_nv2a.pfifo_get & NV2A_PB_MASK;
    uint32_t put = g_nv2a.pfifo_put & NV2A_PB_MASK;
    
    while (g_nv2a.pfifo_get != g_nv2a.pfifo_put) {
        uint32_t *cmd = (uint32_t *)vm_translate(pb_base + get);
        if (!cmd) break;
        
        uint32_t method = *cmd;
        uint32_t subchannel = (method >> 13) & 0x7;
        uint32_t m_offset = method & 0x1FFF;
        uint32_t count = (method >> 18) & 0x7FF;
        bool noninc = (count == 0x7FF);
        
        if (noninc) count = 1;
        
        get = (get + 4) & NV2A_PB_MASK;
        
        for (uint32_t i = 0; i < count; i++) {
            uint32_t *data = (uint32_t *)vm_translate(pb_base + get);
            if (!data) break;
            uint32_t val = *data;
            
            uint32_t full_method = (subchannel << 13) | m_offset;
            
            if (full_method == 0x0000) {
                /* SET_OBJECT */
            } else if (full_method == 0x0140) {
                /* CLEAR_SURFACE */
            } else if (full_method == 0x0468) {
                /* FLIP_INCREMENT_WRITE */
            } else if (full_method >= 0x1D00 && full_method < 0x1D00 + 0x1000) {
                /* KELVIN methods */
            }
            
            if (!noninc) m_offset += 4;
            get = (get + 4) & NV2A_PB_MASK;
        }
    }
    
    /* Update GET to PUT */
    g_nv2a.pfifo_get = g_nv2a.pfifo_put;
}

void nv2a_update_irq(void)
{
    /* TODO: Implement IRQ handling */
}

