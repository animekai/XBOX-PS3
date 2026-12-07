#ifndef XBOX_XBE_PS3_H
#define XBOX_XBE_PS3_H

#include <stdint.h>
#include <stddef.h>
#include "cpu_interp.h"
#include "xbox_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * XBE Loader PS3 - Carga de ejecutables Xbox (.xbe)
 * ============================================================
 * Formato XBE: cabecera + secciones + tabla de importación + TLS
 * Referencia: xbased/native/xbox/xbe.cpp
 * ============================================================ */

#define XBE_MAGIC           0x48454258  /* "XBEH" little-endian */
#define XBE_MAX_SECTIONS    512
#define XBE_MAX_LIBRARIES   48

/* ============================================================
 * HLE de imports del kernel (tabla de thunks XBE)
 * ============================================================
 * Cada entrada de la tabla de thunks (kernel_thunk_addr) contiene
 * 0x80000000 | ordinal mientras no está resuelta. Sustituimos cada una por
 * una dirección de trampolín en la RAM huésped; cuando la CPU salta allí,
 * cpu_interp la intercepta y devuelve al llamador (de momento eax=0).
 */
#define HLE_STUB_BASE       0x03F00000u   /* dentro de los 64 MB, bajo la pila */
#define HLE_STUB_STRIDE     16u
#define HLE_DATA_BASE       0x03E00000u   /* celdas para exports de datos */
#define HLE_DATA_STRIDE     0x40u
#define HLE_MAX_ORDINALS    512

extern uint32_t g_hle_ordinal[HLE_MAX_ORDINALS];
extern uint16_t g_hle_argbytes[HLE_MAX_ORDINALS]; /* stdcall: bytes a limpiar */
extern uint8_t  g_hle_abi[HLE_MAX_ORDINALS];
extern const char *g_hle_name[HLE_MAX_ORDINALS];
extern int      g_hle_count;

/* Tamaño real de una entrada de cabecera de sección XBE (xemu-xbe.h) */
#define XBE_SECTION_HDR_SIZE 56
/* Tamaño real de una entrada del array de versiones de librería */
#define XBE_LIBRARY_HDR_SIZE 16
#define XBE_MAX_IMPORTS     256

/* Flags de sección */
#define XBE_SECTION_WRITABLE    0x00000001
#define XBE_SECTION_PRELOAD     0x00000002
#define XBE_SECTION_EXECUTABLE  0x00000004
#define XBE_SECTION_INSERTED    0x00000008
#define XBE_SECTION_HEAD_PAGE_READONLY  0x00000010
#define XBE_SECTION_TAIL_PAGE_READONLY  0x00000020

/* Estructura de sección XBE (32 bytes) */
typedef struct {
    uint32_t flags;
    uint32_t virtual_addr;   /* VA en espacio huésped */
    uint32_t virtual_size;   /* Tamaño en memoria */
    uint32_t raw_addr;       /* Offset en archivo */
    uint32_t raw_size;       /* Tamaño en archivo */
    uint32_t name_addr;      /* VA del nombre (opcional) */
    uint32_t name_size;
    uint32_t reserved;
} xbe_section_t;

/* Entrada de importación (thunk) */
typedef struct {
    uint32_t ordinal;
    uint32_t hint;
    uint32_t name_addr;      /* VA del nombre */
} xbe_import_t;

/* Descriptor de biblioteca importada */
typedef struct {
    uint32_t name_addr;      /* VA del nombre de la DLL (ej. "xboxkrnl.exe") */
    uint32_t timestamp;
    uint32_t import_table_addr; /* VA de array de xbe_import_t */
    uint32_t import_count;
} xbe_library_t;

/* Cabecera XBE completa (parseada) */
typedef struct {
    uint32_t magic;
    uint8_t  digital_sig[256];
    uint32_t base_addr;          /* Image base (ej. 0x00010000) */
    uint32_t size_of_headers;
    uint32_t size_of_image;      /* Tamaño total en memoria */
    uint32_t size_of_image_committed;
    uint32_t entry_point;        /* VA del entry point (OEP) */
    uint32_t tls_addr;           /* VA del TLS directory */
    uint32_t tls_size;
    uint32_t pe_stack_commit;
    uint32_t pe_heap_reserve;
    uint32_t pe_heap_commit;
    uint32_t pe_base_addr;
    uint32_t pe_size_of_image;
    uint32_t pe_checksum;
    uint32_t timestamp;
    uint32_t cert_addr;          /* VA del certificado */
    uint32_t num_sections;
    uint32_t sections_addr;      /* VA del array de secciones */
    uint32_t num_libraries;
    uint32_t libraries_addr;     /* VA del array de librerías */
    uint32_t kernel_thunk_addr;  /* VA del kernel thunk table */

    /* Datos parseados (punteros a memoria huésped ya mapeada) */
    xbe_section_t *sections;
    xbe_library_t *libraries;
    xbe_import_t *imports;
    uint32_t import_count;
    char **library_names;        /* Nombres resueltos */
} xbe_header_t;

/* Contexto de carga XBE */
typedef struct {
    xbe_header_t header;
    uint32_t entry_point;        /* VA final del entry point */
    int loaded;
} xbe_context_t;

/* Inicializa contexto XBE */
void xbe_context_init(xbe_context_t *ctx);

/* Carga XBE desde archivo en disco.
 * path: ruta completa al .xbe o .iso/.xiso (busca default.xbe dentro)
 * Retorna 0 si OK, -1 si error. */
int xbe_load_from_file(xbe_context_t *ctx, const char *path);

/* Carga XBE desde buffer en memoria (ya leído) */
int xbe_load_from_buffer(xbe_context_t *ctx, const uint8_t *buf, size_t size);

/* Libera recursos del XBE */
void xbe_free(xbe_context_t *ctx);

/* Obtiene entry point (VA huésped) */
uint32_t xbe_get_entry_point(const xbe_context_t *ctx);

/* Obtiene base address de la imagen */
uint32_t xbe_get_base_addr(const xbe_context_t *ctx);

/* Obtiene tamaño total de la imagen en memoria */
uint32_t xbe_get_image_size(const xbe_context_t *ctx);

/* Lista secciones para debug/telemetría */
int xbe_get_sections(const xbe_context_t *ctx, xbe_section_t *out, int max_sections);

/* Lista librerías importadas */
int xbe_get_libraries(const xbe_context_t *ctx, char **out_names, int max_libs);

/* Verifica si es XBE válido (magic) */
int xbe_is_valid(const uint8_t *buf, size_t size);

/* Obtiene entry point del XBE */
uint32_t xbe_get_entry_point(const xbe_context_t *ctx);

/* Libera recursos del XBE */
void xbe_free(xbe_context_t *ctx);

/* Obtiene base address de la imagen */
uint32_t xbe_get_base_addr(const xbe_context_t *ctx);

/* Obtiene tamaño total de la imagen en memoria */
uint32_t xbe_get_image_size(const xbe_context_t *ctx);

/* Obtiene entry point (VA huésped) */
uint32_t xbe_get_entry_point(const xbe_context_t *ctx);

/* Obtiene estadísticas de CPU */
void xbe_get_stats(const cpu_state_t *cpu, cpu_stats_t *out);

/* Extrae default.xbe de ISO/XISO (offset 0) */
int xbe_extract_from_iso(const char *iso_path, uint8_t **out_buf, size_t *out_size);

/* Extrae XBE desde offset específico en archivo ISO/XISO */
int xbe_extract_from_iso_at_offset(const char *iso_path, uint8_t **out_buf, size_t *out_size, uint32_t offset);

/* Escaneo completo buscando XBE magic en archivo */
int scan_and_load_xbe(xbe_context_t *ctx, const char *path);

/* Detecta magic extract-xiso ("xiso!") */
int detect_extract_xiso_magic(const char *path);

/* Detecta magic XISO en cualquier offset del archivo */
int detect_xiso_magic_anywhere(const char *path);

/* Detecta magic "XISO" (0x4F534958 LE) en los primeros 16KB del archivo */
int detect_xiso_magic(const char *path);

/* Carga XBE desde buffer */
int xbe_load_from_buffer(xbe_context_t *ctx, const uint8_t *buf, size_t size);

/* Carga XBE desde archivo */
int xbe_load_from_file(xbe_context_t *ctx, const char *path);

/* Carga XBE directo desde archivo */
int xbe_load_from_file_direct(xbe_context_t *ctx, const char *path);

/* Crea instancia del core */
xbox_core_t *xbox_core_create(const xbox_core_config_t *config);

/* Destruye instancia */
void xbox_core_destroy(xbox_core_t *core);

/* Carga XBE desde archivo */
int xbox_core_load_xbe(xbox_core_t *core, const char *path);

/* Carga XBE desde buffer */
int xbox_core_load_xbe_buffer(xbox_core_t *core, const uint8_t *buf, size_t size);

/* Ejecuta un frame completo (VBlank a VBlank) */
int xbox_core_run_frame(xbox_core_t *core, uint32_t max_cycles);

/* Obtiene framebuffer actual para blit a RSX */
int xbox_core_get_framebuffer(xbox_core_t *core, xbox_frame_t *out);

/* Establece input */
void xbox_core_set_input(xbox_core_t *core, const xbox_input_t *input);

/* Reinicia emulador (soft reset) */
void xbox_core_reset(xbox_core_t *core);

/* Pausa/reanuda */
void xbox_core_pause(xbox_core_t *core);
void xbox_core_resume(xbox_core_t *core);

/* Obtiene estadísticas de CPU */
void xbox_core_get_cpu_stats(xbox_core_t *core, void *out_stats);

/* Pausa/reanuda */
void xbox_core_pause(xbox_core_t *core);
void xbox_core_resume(xbox_core_t *core);

/* Obtiene estadísticas de CPU */
void xbox_core_get_cpu_stats(xbox_core_t *core, void *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_XBE_PS3_H */