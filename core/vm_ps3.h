#ifndef XBOX_VM_PS3_H
#define XBOX_VM_PS3_H

#include <stdint.h>
#include <stddef.h>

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
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (p) *p = val;
}

static inline void vm_write16(uint32_t guest_va, uint16_t val) {
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (p) {
        p[0] = val & 0xFF;
        p[1] = (val >> 8) & 0xFF;
    }
}

static inline void vm_write32(uint32_t guest_va, uint32_t val) {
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