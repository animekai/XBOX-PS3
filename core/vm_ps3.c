/*
 * vm_ps3.c - Gestión de memoria huésped Xbox (64 MB UMA) para PS3
 * 
 * Reserva un bloque contiguo de 64 MB una sola vez.
 * Traduce VA huésped (0x00000000 - 0x03FFFFFF) a puntero host.
 * Helpers LE explícitos para big-endian PPU.
 */

#include "vm_ps3.h"
#include "xbox_core.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <stdbool.h>


/* External time function from main.cpp */
extern uint64_t now_us(void);

/* Bloque principal de 64 MB */
static void *g_vm_base = NULL;
static size_t g_vm_size = 0;

/* Registro simple de secciones mapeadas (para debug/telemetría) */
#define MAX_SECTIONS 64
static struct {
    uint32_t guest_va;
    size_t size;
    int flags;
    int used;
} g_sections[MAX_SECTIONS];
static int g_section_count = 0;

int vm_init(void)
{
    if (g_vm_base) {
        /* Ya inicializada */
        return 0;
    }

    /* Reservar 64 MB contiguos, alineado a 64 KB (para GCM/DMA si hace falta) */
    g_vm_base = memalign(64 * 1024, XBOX_RAM_SIZE);
    if (!g_vm_base) {
        return -1;
    }

    /* Limpiar a cero (simula RAM fresca al encender Xbox) */
    memset(g_vm_base, 0, XBOX_RAM_SIZE);
    g_vm_size = XBOX_RAM_SIZE;
    g_section_count = 0;
    memset(g_sections, 0, sizeof(g_sections));

    /* Map pushbuffer area (0xF3000000-0xF4000000) - 16MB for D3D8 pushbuffer */
    /* This is outside the 64MB main RAM, so we need separate allocation */
    /* Actually Halo's pushbuffer seems to be at 0xF3DFFxxx - allocate a page there */
    
    return 0;
}

/* Pushbuffer mapping */
static int g_pushbuf_mapped = 0;
void *g_pushbuf_base = NULL;

/* Aggressive frame trigger state */
static int g_pushbuf_write_count = 0;
static uint64_t g_last_frame_trigger_us = 0;

int ensure_pushbuf_mapped(void)
{
    if (g_pushbuf_mapped) return 0;
    
    /* Allocate 16MB for pushbuffer at 0xF3000000 */
    g_pushbuf_base = memalign(64 * 1024, 16 * 1024 * 1024);
    if (!g_pushbuf_base) return -1;
    memset(g_pushbuf_base, 0, 16 * 1024 * 1024);
    g_pushbuf_mapped = 1;
    ps3Log("[VM] Mapped pushbuffer at 0xF3000000 (16MB)");
    ps3LogFlush();
    return 0;
}

/* Aggressive frame trigger - call from cpu_run or main loop */
/* Draw test pattern to framebuffer */
void nv2a_draw_test_pattern(void)
{
    ps3Log("[NV2A] DRAW_TEST_PATTERN: called");
    ps3LogFlush();
    
    extern xbox_core_t *g_nv2a_core;
    
    xbox_frame_t frame;
    if (g_nv2a_core && xbox_core_get_framebuffer(g_nv2a_core, &frame) == 0 && frame.framebuffer) {
        ps3Log("[NV2A] DRAW_TEST_PATTERN: frame valid w=%d h=%d pitch=%d fb=0x%08X", 
               frame.width, frame.height, frame.pitch, (uint32_t)frame.framebuffer);
        ps3LogFlush();
        uint32_t w = frame.width, h = frame.height, pitch = frame.pitch / 4;
        uint32_t *fb = frame.framebuffer;
        
        /* Draw test pattern: gradient + grid */
        static int s_frame_counter = 0;
        s_frame_counter++;
        
        for (uint32_t y = 0; y < h; y++) {
            uint32_t *row = fb + y * pitch;
            for (uint32_t x = 0; x < w; x++) {
                /* Animated gradient */
                uint32_t r = (x + s_frame_counter) & 0xFF;
                uint32_t g = (y + s_frame_counter) & 0xFF;
                uint32_t b = ((x + y) ^ s_frame_counter) & 0xFF;
                
                /* Grid lines every 64 pixels */
                if ((x % 64 == 0) || (y % 64 == 0)) {
                    row[x] = 0xFFFFFFFF;
                } else {
                    row[x] = (r << 16) | (g << 8) | b;
                }
            }
        }
    }
}

/* Aggressive frame trigger - call from cpu_run or main loop */
void nv2a_aggressive_frame_trigger(void)
{
    uint64_t now = 0;
    extern uint64_t now_us(void);
    now = now_us();
    
    /* Trigger at ~30 FPS (33333 us per frame) */
    if (now - g_last_frame_trigger_us >= 33333) {
        g_last_frame_trigger_us = now;
        
        extern volatile int g_nv2a_flip_pending;
        extern volatile uint32_t g_nv2a_flip_addr;
        extern uint32_t g_pcrct_start;
        g_nv2a_flip_pending = 1;
        g_nv2a_flip_addr = g_pcrct_start;
        
        ps3Log("[NV2A] TIME-BASED KICK: triggering frame at %llu us", (unsigned long long)now);
        ps3LogFlush();
    }
}

/* Also call on pushbuf writes */
void nv2a_on_pushbuf_write(void)
{
    g_pushbuf_write_count++;
    if (g_pushbuf_write_count >= 4096) {
        g_pushbuf_write_count = 0;
        
        extern volatile int g_nv2a_flip_pending;
        extern volatile uint32_t g_nv2a_flip_addr;
        extern uint32_t g_pcrct_start;
        g_nv2a_flip_pending = 1;
        g_nv2a_flip_addr = g_pcrct_start;
        
        ps3Log("[NV2A] AGGRESSIVE KICK: %d pushbuf writes, triggering frame", 4096);
        ps3LogFlush();
    }
}

/* Map additional high memory regions (like pushbuffer at 0xF3000000) */
int vm_map_high_region(uint32_t guest_va, size_t size)
{
    /* For now, we just log - the vm_writeXX hooks catch these writes */
    ps3Log("[VM] High region requested: 0x%08X size=0x%X", guest_va, (uint32_t)size);
    return 0;
}

void vm_shutdown(void)
{
    if (g_vm_base) {
        free(g_vm_base);
        g_vm_base = NULL;
        g_vm_size = 0;
        g_section_count = 0;
    }
}

void *vm_get_base_ptr(void)
{
    return g_vm_base;
}

void *vm_translate(uint32_t guest_va)
{
    if (!g_vm_base) return NULL;
    if (guest_va >= XBOX_RAM_SIZE) {
        /* Check pushbuffer high range */
        if (guest_va >= 0xF3000000 && guest_va < 0xF4000000 && g_pushbuf_base) {
            uint32_t offset = guest_va - 0xF3000000;
            return (uint8_t *)g_pushbuf_base + offset;
        }
        return NULL;
    }
    return (uint8_t *)g_vm_base + guest_va;
}

int vm_map_section(uint32_t guest_va, const void *host_ptr, size_t size, int flags)
{
    if (!g_vm_base) return -1;
    if (guest_va + size > XBOX_RAM_SIZE) return -1;
    if (!host_ptr && size > 0) return -1;

    /* Verificar solapamiento con secciones existentes */
    for (int i = 0; i < g_section_count; i++) {
        if (!g_sections[i].used) continue;
        uint32_t existing_va = g_sections[i].guest_va;
        size_t existing_size = g_sections[i].size;
        if (guest_va < existing_va + existing_size &&
            guest_va + size > existing_va) {
            return -1; /* Solapamiento */
        }
    }

    /* Copiar datos a la VM */
    if (host_ptr && size > 0) {
        uint8_t *dst = (uint8_t *)g_vm_base + guest_va;
        memcpy(dst, host_ptr, size);
    }

    /* Registrar sección */
    if (g_section_count < MAX_SECTIONS) {
        g_sections[g_section_count].guest_va = guest_va;
        g_sections[g_section_count].size = size;
        g_sections[g_section_count].flags = flags;
        g_sections[g_section_count].used = 1;
        g_section_count++;
    }

    return 0;
}

void vm_unmap_section(uint32_t guest_va, size_t size)
{
    for (int i = 0; i < g_section_count; i++) {
        if (g_sections[i].used &&
            g_sections[i].guest_va == guest_va &&
            g_sections[i].size == size) {
            g_sections[i].used = 0;
            /* Opcional: limpiar memoria */
            uint8_t *dst = (uint8_t *)g_vm_base + guest_va;
            memset(dst, 0, size);
            break;
        }
    }
}

/* ============================================================
 * NV2A MMIO shadow registers (for reads)
 * ============================================================ */
static uint32_t g_nv2a_regs[NV2A_SIZE / 4];
static uint32_t g_clear_color = 0xFF000000;
static uint32_t g_clear_zstencil = 0x00FFFFFF;
static uint32_t g_pfifo_put = 0;
static uint32_t g_pfifo_get = 0;
uint32_t g_pfifo_instance = 0;
static uint32_t g_pgraph_surface = 0;
uint32_t g_pcrct_start = 0;  /* Exported for XePresent/XeFlip HLE */
static uint32_t g_pgraph_fifo = 0;

/* Exported for frontend clear/swap */
uint32_t g_nv2a_clear_color = 0xFF000000;
uint32_t g_nv2a_clear_zstencil = 0x00FFFFFF;
uint32_t g_av_mode = 0;  /* Video mode from AvSetDisplayMode */

/* Flip signal (defined in frontend) */
volatile int g_nv2a_flip_pending = 0;
volatile uint32_t g_nv2a_flip_addr = 0;

/* Frontend globals (avoid circular include) */
xbox_core_t *g_nv2a_core = NULL;

void nv2a_set_core(xbox_core_t *core)
{
    g_nv2a_core = core;
}

/* ============================================================
 * NV2A Pushbuffer decode (minimal)
 * ============================================================
 * Exported for XeSubmitCommandBuffer HLE
 */
/* NV2A method offsets (from xbased) */
#define NV01_SUBCHANNEL            0x0000  /* SetObject: class, chID */
#define NV11_SET_SURFACE_FORMAT    0x0180  /* color_fmt, depth_fmt, swizzle */
#define NV10_CLEAR_SURFACE         0x0140  /* clear which buffers */
#define NV20_KELVIN                0x1D00  /* 3D class base */
#define NV20_CLEAR_SURFACE         0x1800  /* Kelvin clear (color, z, stencil) */
#define NV20_FLIP_INCREMENT_WRITE  0x0468  /* Present/flip */

/* Kelvin methods (offset from NV20_KELVIN) */
#define KELVIN_SET_SURFACE_COLOR      0x0200
#define KELVIN_SET_SURFACE_ZETA       0x0204
#define KELVIN_CLEAR_SURFACE          0x0250
#define KELVIN_BEGIN_END              0x0300
#define KELVIN_DRAW_ARRAYS            0x0304

/* NV2A flip handler - called when frame flips, decodes pushbuffer */
void nv2a_on_flip(void)
{
    extern volatile int g_nv2a_flip_pending;
    extern volatile uint32_t g_nv2a_flip_addr;
    
    if (g_nv2a_flip_pending) {
        g_nv2a_flip_pending = 0;
        
        /* Decode pushbuffer on flip */
        ps3Log("[NV2A] FLIP: decoding pushbuffer at GET=0x%08X PUT=0x%08X", g_pfifo_get, g_pfifo_put);
        ps3LogFlush();
        
        nv2a_decode_pushbuffer();
        
        /* Update display address */
        g_nv2a_flip_addr = g_pcrct_start;
        
        ps3Log("[NV2A] FLIP done: cleared %dx%d @ 0x%08X with 0x%08X", 640, 480, g_nv2a_flip_addr, g_nv2a_clear_color);
        ps3LogFlush();
    }
    
    /* Only try to decode pushbuffer if there's actual data AND instance is valid */
    if (g_pfifo_get != g_pfifo_put && g_pfifo_instance > 0) {
        ps3Log("[NV2A] AUTO-DECODE: GET=0x%08X PUT=0x%08X INSTANCE=0x%08X", g_pfifo_get, g_pfifo_put, g_pfifo_instance);
        ps3LogFlush();
        nv2a_decode_pushbuffer();
    }
    
    /* TEST PATTERN: Draw every 2nd flip to show rendering works (limit FPS impact ~50%) */
    static int s_flip_counter = 0;
    s_flip_counter++;
    if (s_flip_counter >= 2) {
        s_flip_counter = 0;
        extern xbox_core_t *g_nv2a_core;
        extern void nv2a_draw_test_pattern(void);
        nv2a_draw_test_pattern();
    }
}

void nv2a_decode_pushbuffer(void)
{
    if (g_pfifo_get == g_pfifo_put) {
        ps3Log("[NV2A] Decode: GET==PUT (0x%08X), nothing to do", g_pfifo_get);
        ps3LogFlush();
        return;
    }

    /* Pushbuffer base from DMA_INSTANCE (4KB pages) */
    /* If instance is 0, use default pushbuffer at 0xF3000000 */
    uint32_t pb_base;
    if (g_pfifo_instance == 0) {
        pb_base = 0xF3000000;
        ps3Log("[NV2A] DECODE: using default pushbuffer base 0xF3000000 (instance was 0)");
    } else {
        pb_base = g_pfifo_instance << 12;
        ps3Log("[NV2A] DECODE: instance=0x%08X -> base=0x%08X", g_pfifo_instance, pb_base);
    }
    ps3LogFlush();

    uint32_t get = g_pfifo_get & 0xFFFFF; /* 20-bit offset within pushbuffer */
    uint32_t put = g_pfifo_put & 0xFFFFF;

    ps3Log("[NV2A] DECODE pushbuffer: base=0x%08X GET=0x%05X PUT=0x%05X INSTANCE=0x%08X", pb_base, get, put, g_pfifo_instance);
    ps3LogFlush();

    /* Dump first few words of pushbuffer */
    for (int i = 0; i < 16 && (get + i * 4) < 0x100000; i++) {
        uint32_t *cmd = (uint32_t *)vm_translate(pb_base + get + i * 4);
        if (cmd) {
            ps3Log("[NV2A]   PB[%05X] = 0x%08X", get + i * 4, *cmd);
        }
    }
    ps3LogFlush();

    while (get != put) {
        uint32_t *cmd = (uint32_t *)vm_translate(pb_base + get);
        if (!cmd) {
            ps3Log("[NV2A] Invalid pushbuffer address at GET=0x%05X", get);
            ps3LogFlush();
            break;
        }

        uint32_t method = *cmd;
        uint32_t subch = (method >> 13) & 0x7;      /* bits 15:13 */
        uint32_t m_offset = method & 0x1FFF;         /* bits 12:0 */
        uint32_t count = (method >> 18) & 0x7FF;     /* bits 28:18 */
        bool noninc = (count == 0x7FF);              /* 0x7FF = non-incrementing */

        if (noninc) count = 1;

        ps3Log("[NV2A]   PB[%05X] method=0x%04X subch=%u count=%u noninc=%d",
               get, m_offset, subch, count, noninc);
        ps3LogFlush();

        get = (get + 4) & 0xFFFFF;

        /* Read data words */
        for (uint32_t i = 0; i < count; i++) {
            uint32_t *data = (uint32_t *)vm_translate(pb_base + get);
            if (!data) break;
            uint32_t val = *data;

            uint32_t full_method = (subch << 13) | m_offset;

            /* Handle common methods */
            if (full_method == NV01_SUBCHANNEL) {
                /* SET_OBJECT: val = class, subch encoded in method */
                ps3Log("[NV2A]     SET_OBJECT subch=%u class=0x%08X", subch, val);
                ps3LogFlush();
            }
            else if (full_method == NV11_SET_SURFACE_FORMAT) {
                ps3Log("[NV2A]     SET_SURFACE_FORMAT color_fmt=%u depth_fmt=%u",
                       val & 0xFF, (val >> 8) & 0xFF);
                ps3LogFlush();
            }
            else if (full_method == NV10_CLEAR_SURFACE) {
                /* Clear buffers: bit 0=color, 1=depth, 2=stencil */
                ps3Log("[NV2A]     CLEAR_SURFACE buffers=0x%02X", val & 0x7);
                ps3LogFlush();
                if (val & 1) {
                    /* Clear color buffer with current clear color */
                    xbox_frame_t frame;
                    if (g_nv2a_core && xbox_core_get_framebuffer(g_nv2a_core, &frame) == 0 && frame.framebuffer) {
                        uint32_t w = frame.width, h = frame.height, pitch = frame.pitch / 4;
                        for (uint32_t y = 0; y < h; y++) {
                            uint32_t *row = frame.framebuffer + y * pitch;
                            for (uint32_t x = 0; x < w; x++) row[x] = g_nv2a_clear_color;
                        }
                    }
                }
            }
            else if (full_method == NV20_FLIP_INCREMENT_WRITE) {
                ps3Log("[NV2A]     FLIP_INCREMENT_WRITE (present)");
                ps3LogFlush();
                g_nv2a_flip_pending = 1;
                g_nv2a_flip_addr = g_pcrct_start; /* Use current display start */
            }
            else if (full_method >= NV20_KELVIN && full_method < NV20_KELVIN + 0x1000) {
                /* Kelvin 3D methods - log but skip for now */
                ps3Log("[NV2A]     KELVIN method 0x%04X = 0x%08X", full_method - NV20_KELVIN, val);
                ps3LogFlush();
            }
            else {
                ps3Log("[NV2A]     Unknown method 0x%04X = 0x%08X", full_method, val);
                ps3LogFlush();
            }

            if (!noninc) m_offset += 4;
            get = (get + 4) & 0xFFFFF;
        }
    }

    /* Update GET to PUT */
    g_pfifo_get = g_pfifo_put;
    ps3Log("[NV2A] Pushbuffer done, GET=PUT=0x%05X", g_pfifo_get);
    ps3LogFlush();
}

/* NV2A MMIO write handler: intercept writes to GPU registers */
int nv2a_mmio_write32(uint32_t guest_va, uint32_t val)
{
    /* Debug: log ALL calls to see if we ever get here */
    if (guest_va >= 0xFC000000 && guest_va < 0xFE000000) {
        ps3Log("[NV2A] DEBUG: called with 0x%08X = 0x%08X", guest_va, val);
        ps3LogFlush();
    }
    if (guest_va < NV2A_BASE || guest_va >= NV2A_BASE + NV2A_SIZE) {
        return 0; /* Not in NV2A range */
    }

    uint32_t off = guest_va - NV2A_BASE;
    ps3Log("[NV2A] MMIO write: 0x%08X (off=0x%05X) = 0x%08X", guest_va, off, val);
    ps3LogFlush();

    g_nv2a_regs[off / 4] = val; /* Shadow for reads */

    switch (off) {
    case NV_PFIFO_CACHE1_DMA_PUT:
        g_pfifo_put = val;
        ps3Log("[NV2A] PFIFO_CACHE1_DMA_PUT = 0x%08X (kick pushbuffer, GET=0x%08X)", val, g_pfifo_get);
        ps3LogFlush();
        /* Decode pushbuffer from GET to PUT */
        nv2a_decode_pushbuffer();
        break;

    case NV_USER_DMA_PUT:
        g_pfifo_put = val;
        ps3Log("[NV2A] NV_USER_DMA_PUT (ch0) = 0x%08X (kick pushbuffer, GET=0x%08X)", val, g_pfifo_get);
        ps3LogFlush();
        nv2a_decode_pushbuffer();
        break;

    case NV_USER_DMA_PUT1:
        ps3Log("[NV2A] NV_USER_DMA_PUT1 (ch1) = 0x%08X", val);
        ps3LogFlush();
        break;

    case NV_USER_DMA_PUT2:
        ps3Log("[NV2A] NV_USER_DMA_PUT2 (ch2) = 0x%08X", val);
        ps3LogFlush();
        break;

    case NV_USER_DMA_PUT3:
        ps3Log("[NV2A] NV_USER_DMA_PUT3 (ch3) = 0x%08X", val);
        ps3LogFlush();
        break;

    case NV_PFIFO_CACHE1_DMA_GET:
        g_pfifo_get = val;
        break;

    case NV_PFIFO_CACHE1_DMA_INSTANCE:
        g_pfifo_instance = val;
        break;

    case NV_PGRAPH_ZSTENCILCLEARVALUE:
        g_clear_zstencil = val;
        g_nv2a_clear_zstencil = val;
        ps3Log("[NV2A] ZSTENCILCLEARVALUE = 0x%08X", val);
        ps3LogFlush();
        break;

    case NV_PGRAPH_SURFACE:
        g_pgraph_surface = val;
        ps3Log("[NV2A] SURFACE (flip counter) = 0x%08X", val);
        ps3LogFlush();
        break;

    case NV_PGRAPH_FIFO:
        g_pgraph_fifo = val;
        break;

    case NV_PCRTC_START:
        g_pcrct_start = val;
        ps3Log("[NV2A] PCRTC_START = 0x%08X (FLIP!)", val);
        ps3LogFlush();
        /* FLIP: signal frontend to clear framebuffer with clear_color */
        g_nv2a_flip_pending = 1;
        g_nv2a_flip_addr = val;
        break;

    case NV_PFB_CSTATUS:
        /* Installed memory size - return fixed value on read */
        break;

    default:
        ps3Log("[NV2A] Unknown register write: 0x%08X = 0x%08X (off=0x%05X)", guest_va, val, off);
        ps3LogFlush();
        break;
    }

    return 1; /* Handled - don't write to RAM */
}

/* NV2A MMIO write hook for specific registers that need immediate action */
int nv2a_mmio_write32_hook(uint32_t guest_va, uint32_t val)
{
    if (guest_va < NV2A_BASE || guest_va >= NV2A_BASE + NV2A_SIZE) {
        return 0; /* Not in NV2A range */
    }

    uint32_t off = guest_va - NV2A_BASE;

    /* PFIFO_CACHE1_DMA_PUT (0x003240) - kicks pushbuffer decode */
    if (off == NV_PFIFO_CACHE1_DMA_PUT) {
        g_pfifo_put = val;
        ps3Log("[NV2A] PFIFO_CACHE1_DMA_PUT = 0x%08X (kick pushbuffer, GET=0x%08X)", val, g_pfifo_get);
        ps3LogFlush();
        nv2a_decode_pushbuffer();
        return 1;
    }

    /* NV_USER_DMA_PUT (channel 0) also kicks pushbuffer */
    if (off == NV_USER_DMA_PUT) {
        g_pfifo_put = val;
        ps3Log("[NV2A] NV_USER_DMA_PUT (ch0) = 0x%08X (kick pushbuffer, GET=0x%08X)", val, g_pfifo_get);
        ps3LogFlush();
        nv2a_decode_pushbuffer();
        return 1;
    }

    /* Other registers just log for debugging */
    ps3Log("[NV2A] MMIO hook write: 0x%08X = 0x%08X", guest_va, val);
    ps3LogFlush();

    return 0; /* Not handled by hook, let nv2a_mmio_write32 handle it */
}

void vm_memcpy_to_guest(uint32_t guest_va, const void *host_src, size_t size)
{
    if (!g_vm_base) return;
    if (guest_va + size > XBOX_RAM_SIZE) return;
    uint8_t *dst = (uint8_t *)g_vm_base + guest_va;
    memcpy(dst, host_src, size);
}

void vm_memcpy_from_guest(void *host_dst, uint32_t guest_va, size_t size)
{
    if (!g_vm_base) return;
    if (guest_va + size > XBOX_RAM_SIZE) return;
    const uint8_t *src = (const uint8_t *)g_vm_base + guest_va;
    memcpy(host_dst, src, size);
}

void vm_get_info(vm_info_t *out)
{
    if (!out) return;
    out->base_ptr = g_vm_base;
    out->size = g_vm_size;
    out->mapped_sections = g_section_count;
    out->total_mapped_bytes = 0;
    for (int i = 0; i < g_section_count; i++) {
        if (g_sections[i].used) {
            out->total_mapped_bytes += g_sections[i].size;
        }
    }
}