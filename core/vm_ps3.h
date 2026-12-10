#ifndef XBOX_VM_PS3_H
#define XBOX_VM_PS3_H

#include <stdint.h>
#include <stddef.h>
#include <malloc.h>
#include "ps3_log.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * VM PS3 - Gestión de memoria huésped (Xbox 64 MB unificada)
 * ============================================================
 * Xbox original: 64 MB UMA (CPU + GPU comparten el mismo bloque)
 * PS3: 256 MB XDR. Reservamos 64 MB contiguos una sola vez.
 * ============================================================ */

#define XBOX_RAM_SIZE       (64 * 1024 * 1024)   /* 64 MB */
#define XBOX_RAM_BASE_GUEST 0x00000000           /* VA base del huésped */

/* Inicializa la VM: reserva bloque contiguo de 64 MB.
 * Debe llamarse una sola vez al arrancar el core.
 * Retorna 0 si OK, -1 si falla (memoria insuficiente). */
int vm_init(void);

/* Limpia la VM: libera el bloque reservado. */
void vm_shutdown(void);

/* Devuelve puntero host al bloque base (VA 0 del huésped). */
void *vm_get_base_ptr(void);

/* Traduce dirección virtual huésped (VA) a puntero host.
 * Retorna NULL si la VA está fuera de rango. */
void *vm_translate(uint32_t guest_va);

/* Mapea una sección del XBE en la VM.
 * guest_va: dirección virtual en el espacio del huésped (ej. 0x00010000)
 * host_ptr: puntero host a los datos (ej. buffer leído del disco)
 * size: tamaño en bytes
 * flags: permisos (VM_READ, VM_WRITE, VM_EXEC)
 * Retorna 0 si OK, -1 si solapa región inválida o fuera de rango. */
#define VM_READ  1
#define VM_WRITE 2
#define VM_EXEC  4
int vm_map_section(uint32_t guest_va, const void *host_ptr, size_t size, int flags);

/* Desmapea una sección (para recarga). */
void vm_unmap_section(uint32_t guest_va, size_t size);

/* ============================================================
 * NV2A MMIO (0xFD000000 - 0xFE000000, 16 MB)
 * Intercept writes to GPU registers for HLE clear/swap.
 * ============================================================ */
#define NV2A_BASE       0xFD000000u
#define NV2A_SIZE       0x01000000u

/* Key NV2A registers (offsets from NV2A_BASE) */
#define NV_PMC_BOOT_0           0x000000u
#define NV_PMC_INTR_0           0x000100u
#define NV_PMC_INTR_EN_0        0x000140u
#define NV_PFIFO_RAMHT          0x002210u
#define NV_PFIFO_CACHE1_STATUS  0x003214u
#define NV_PFIFO_CACHE1_DMA_PUSH 0x003220u
#define NV_PFIFO_CACHE1_DMA_INSTANCE 0x00322Cu
#define NV_PFIFO_CACHE1_DMA_PUT 0x003240u
#define NV_PFIFO_CACHE1_DMA_GET 0x003244u
#define NV_PFIFO_CACHE1_DMA_SUBROUTINE 0x00324Cu
#define NV_PFIFO_RUNOUT_STATUS  0x002400u
#define NV_PGRAPH_INTR          0x400100u
#define NV_PGRAPH_INTR_EN       0x400140u
#define NV_PGRAPH_STATUS        0x400700u
#define NV_PGRAPH_TRAPPED_ADDR  0x400704u
#define NV_PGRAPH_TRAPPED_DATA_LOW 0x400708u
#define NV_PGRAPH_SURFACE       0x400710u
#define NV_PGRAPH_INCREMENT     0x40071Cu
#define NV_PGRAPH_FIFO          0x400720u
#define NV_PGRAPH_COLORCLEARVALUE    0x40186Cu
#define NV_PGRAPH_ZSTENCILCLEARVALUE 0x401A88u
#define NV_PGRAPH_PATT_COLOR0  0x400B10u
#define NV_PFB_CSTATUS          0x10020Cu
#define NV_PFB_WBC              0x100410u
#define NV_PCRTC_INTR_0         0x600100u
#define NV_PCRTC_INTR_EN_0      0x600140u
#define NV_PCRTC_START          0x600800u
#define NV_PCRTC_RASTER         0x600808u
#define NV_PTIMER_TIME_0        0x009400u
#define NV_PTIMER_TIME_1        0x009410u
#define NV_PTIMER_ALARM_0       0x009420u
#define NV_PTIMER_INTR_0        0x009100u
#define NV_PTIMER_INTR_EN_0     0x009140u
#define NV_PVIDEO_BUFFER        0x008700u
#define NV_PVIDEO_STOP          0x008704u
#define NV_USER_DMA_PUT         0x800040u
#define NV_USER_DMA_GET         0x800044u
#define NV_USER_REF             0x800048u
#define NV_USER_DMA_PUT1        0x800080u  /* Channel 1 */
#define NV_USER_DMA_PUT2        0x8000C0u  /* Channel 2 */
#define NV_USER_DMA_PUT3        0x800100u  /* Channel 3 */

/* MMIO write handler: returns 1 if handled (don't write to RAM), 0 if not in MMIO range */
int nv2a_mmio_write32(uint32_t guest_va, uint32_t val);

/* NV2A MMIO write hook for specific registers (e.g., PFIFO_CACHE1_DMA_PUT kick) */
int nv2a_mmio_write32_hook(uint32_t guest_va, uint32_t val);

/* NV2A flip signal (defined in frontend) */
extern volatile int g_nv2a_flip_pending;
extern volatile uint32_t g_nv2a_flip_addr;

/* NV2A clear colors (updated by MMIO handler) */
extern uint32_t g_nv2a_clear_color;
extern uint32_t g_nv2a_clear_zstencil;

/* Video mode from AvSetDisplayMode */
extern uint32_t g_av_mode;

/* NV2A pushbuffer decode (exported for XeSubmitCommandBuffer HLE) */
extern void nv2a_decode_pushbuffer(void);

/* PCRTC_START shadow (for flip) */
extern uint32_t g_pcrct_start;
extern uint32_t g_pfifo_instance;

/* ============================================================
 * Helpers de acceso Little-Endian (Xbox es LE, PPU es BE)
 * Úsalos SIEMPRE para leer/escribir datos del huésped.
 * Nunca uses memcpy + cast directo.
 * ============================================================ */

/* Lectura 8/16/32 bits desde VA huésped (LE -> host BE) */
static inline uint8_t  vm_read8(uint32_t guest_va) {
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    return p ? *p : 0;
}

static inline uint16_t vm_read16(uint32_t guest_va) {
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (!p) return 0;
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t vm_read32(uint32_t guest_va) {
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (!p) return 0;
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Escritura 8/16/32 bits a VA huésped (host BE -> LE) */
static inline void vm_write8(uint32_t guest_va, uint8_t val) {
    if (guest_va >= 0xF0000000 && guest_va < 0xFFFFFFFF) {
        ps3Log("[VM-WRITE8-DEBUG] write: 0x%08X = 0x%02X", guest_va, val);
        ps3LogFlush();
    }
    if (guest_va >= NV2A_BASE && guest_va < NV2A_BASE + NV2A_SIZE) {
        ps3Log("[VM-WRITE8] NV2A write: 0x%08X = 0x%02X", guest_va, val);
        ps3LogFlush();
        nv2a_mmio_write32_hook(guest_va, val);
        return;
    }
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (p) *p = val;
}

static inline void vm_write16(uint32_t guest_va, uint16_t val) {
    if (guest_va >= 0xF0000000 && guest_va < 0xFFFFFFFF) {
        ps3Log("[VM-WRITE16-DEBUG] write: 0x%08X = 0x%04X", guest_va, val);
        ps3LogFlush();
    }
    if (guest_va >= NV2A_BASE && guest_va < NV2A_BASE + NV2A_SIZE) {
        ps3Log("[VM-WRITE16] NV2A write: 0x%08X = 0x%04X", guest_va, val);
        ps3LogFlush();
        nv2a_mmio_write32_hook(guest_va, val);
        return;
    }
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (p) {
        p[0] = val & 0xFF;
        p[1] = (val >> 8) & 0xFF;
    }
}

/* DEBUG: Log ALL vm_write32 calls to see if NV2A range is hit */
static inline void vm_write32(uint32_t guest_va, uint32_t val) {
    if (guest_va >= 0xF0000000 && guest_va < 0xFFFFFFFF) {
        ps3Log("[VM-WRITE32-DEBUG] write: 0x%08X = 0x%08X", guest_va, val);
        ps3LogFlush();
    }
    /* Check for pushbuffer RAM range (0xF3000000-0xF4000000) - Halo D3D8 pushbuffer */
    if (guest_va >= 0xF3000000 && guest_va < 0xF4000000) {
        ps3Log("[VM-WRITE32] PUSHBUF write: 0x%08X = 0x%08X", guest_va, val);
        ps3LogFlush();
        /* Auto-map and write to pushbuffer RAM */
        extern int ensure_pushbuf_mapped(void);
        extern void *g_pushbuf_base;
        if (ensure_pushbuf_mapped() == 0 && g_pushbuf_base) {
            uint32_t offset = guest_va - 0xF3000000;
            uint32_t *p = (uint32_t *)((uint8_t *)g_pushbuf_base + offset);
            *p = val;
            
            /* Check for FLIP_INCREMENT_WRITE method (0x0468) to trigger frame */
            if (offset >= 4) {
                uint32_t method = *(uint32_t *)((uint8_t *)g_pushbuf_base + offset - 4);
                uint32_t m_offset = method & 0x1FFF;
                if (m_offset == 0x0468) { /* NV20_FLIP_INCREMENT_WRITE */
                    ps3Log("[NV2A] Auto-kick: FLIP_INCREMENT_WRITE detected at pushbuf 0x%08X", guest_va);
                    ps3LogFlush();
                    extern volatile int g_nv2a_flip_pending;
                    extern volatile uint32_t g_nv2a_flip_addr;
                    extern uint32_t g_pcrct_start;
                    g_nv2a_flip_pending = 1;
                    g_nv2a_flip_addr = g_pcrct_start;
                    return;
                }
            }
            
            /* Call pushbuf write handler for aggressive trigger */
            extern void nv2a_on_pushbuf_write(void);
            nv2a_on_pushbuf_write();
            
            /* Heuristic: if we write to same address twice or pattern repeats, trigger decode */
            static uint32_t s_last_write_addr = 0;
            static int s_repeat_count = 0;
            if (guest_va == s_last_write_addr) {
                s_repeat_count++;
                if (s_repeat_count >= 3) {
                    extern volatile int g_nv2a_flip_pending;
                    extern volatile uint32_t g_nv2a_flip_addr;
                    extern uint32_t g_pcrct_start;
                    g_nv2a_flip_pending = 1;
                    g_nv2a_flip_addr = g_pcrct_start;
                    ps3Log("[NV2A] HEURISTIC KICK: repeat write at 0x%08X", guest_va);
                    ps3LogFlush();
                    s_repeat_count = 0;
                }
            } else {
                s_last_write_addr = guest_va;
                s_repeat_count = 0;
            }
            
            return;
        }
    }
    if (guest_va >= NV2A_BASE && guest_va < NV2A_BASE + NV2A_SIZE) {
        ps3Log("[VM-WRITE32] NV2A write: 0x%08X = 0x%08X", guest_va, val);
        ps3LogFlush();
        nv2a_mmio_write32(guest_va, val);
        return;
    }
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (p) {
        p[0] = val & 0xFF;
        p[1] = (val >> 8) & 0xFF;
        p[2] = (val >> 16) & 0xFF;
        p[3] = (val >> 24) & 0xFF;
    }
}

/* Block copy helpers (para cargar secciones XBE) */
void vm_memcpy_to_guest(uint32_t guest_va, const void *host_src, size_t size);
void vm_memcpy_from_guest(void *host_dst, uint32_t guest_va, size_t size);

/* ============================================================
 * Estado de la VM (para debug/telemetría)
 * ============================================================ */
typedef struct {
    void *base_ptr;
    size_t size;
    uint32_t mapped_sections;
    uint32_t total_mapped_bytes;
} vm_info_t;

void vm_get_info(vm_info_t *out);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_VM_PS3_H */
/* NV2A Declarations */
#define NV2A_BASE           0xFD000000u
#define NV2A_SIZE           0x01000000u
#define NV2A_PB_SIZE        0x100000
#define NV2A_PB_MASK        0xFFFFF

int nv2a_mmio_write32(uint32_t guest_va, uint32_t val);
uint32_t nv2a_mmio_read32(uint32_t guest_va);
void nv2a_decode_pushbuffer(void);
void nv2a_init(void);
void nv2a_shutdown(void);

#ifdef __cplusplus
extern "C" {
#endif

void nv2a_aggressive_frame_trigger(void);
void nv2a_on_pushbuf_write(void);
void nv2a_on_flip(void);

#ifdef __cplusplus
}
#endif

