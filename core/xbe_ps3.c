/*
 * xbe_ps3.c - Loader XBE para PS3 (parseo completo de cabeceras)
 * 
 * Basado en xbased/native/xbox/xbe.cpp y especificación XBE pública.
 * Big-endian safe: todos los reads usan helpers LE.
 */

#include "xbe_ps3.h"
#include "vm_ps3.h"
#include "ps3_log.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <malloc.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

/* Forward declarations - defined in this file */
int detect_xiso_magic(const char *path);
int detect_extract_xiso_magic(const char *path);
long detect_extract_xiso_magic_offset(const char *path);
int detect_xiso_magic_anywhere(const char *path);
int xbe_load_from_file_direct(xbe_context_t *ctx, const char *path);
int xbe_extract_from_iso_at_offset(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t offset);
int xbe_extract_from_iso_at_offset_with_xiso(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t xiso_offset);
int scan_and_load_xbe(xbe_context_t *ctx, const char *path);
int xbe_load_from_file_direct(xbe_context_t *ctx, const char *path);
int xbe_extract_from_iso(const char *iso_path, uint8_t **out_buf, size_t *out_size);

/* ============================================================
 * Helpers de lectura LE desde buffer
 * ============================================================ */
static inline uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint16_t le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t le32_from_guest(uint32_t guest_va) {
    return vm_read32(guest_va);
}

static inline uint16_t le16_from_guest(uint32_t guest_va) {
    return vm_read16(guest_va);
}

/* ============================================================
 * XISO structures (para extracción de default.xbe)
 * ============================================================ */
typedef struct {
    uint32_t magic;           /* "XISO" o "xiso!" */
    uint32_t header_size;     /* Tamaño del header XISO */
    uint32_t data_offset;     /* Offset a los datos */
    uint32_t root_dir_offset; /* Offset al directorio raíz */
    uint32_t root_dir_size;   /* Tamaño del directorio raíz */
    uint8_t  padding[0x100 - 0x14];
} xiso_header_t;

/* Entrada de directorio XISO */
typedef struct {
    uint32_t name_offset;
    uint32_t data_offset;
    uint32_t data_size;
    uint32_t flags;
    uint32_t name_size;
} xiso_dir_entry_t;

static inline const char *read_cstring_from_guest(uint32_t guest_va) {
    static char buf[256];
    uint8_t *p = (uint8_t *)vm_translate(guest_va);
    if (!p) return NULL;
    int i = 0;
    while (i < 255 && p[i]) {
        buf[i] = p[i];
        i++;
    }
    buf[i] = '\0';
    return buf;
}

/* ============================================================
 * Parsing de cabecera XBE desde buffer host (archivo crudo)
 * ============================================================ */
static int parse_xbe_header(const uint8_t *buf, size_t size, xbe_header_t *hdr)
{
    if (size < 0x178) return -1; /* Tamaño mínimo cabecera */

    if (le32(buf) != XBE_MAGIC) return -1;

    memset(hdr, 0, sizeof(xbe_header_t));
    hdr->magic = le32(buf);
    memcpy(hdr->digital_sig, buf + 0x04, 256);

    /* Offsets en la cabecera (little-endian) */
    hdr->base_addr           = le32(buf + 0x104);
    hdr->size_of_headers     = le32(buf + 0x108);
    hdr->size_of_image       = le32(buf + 0x10C);
    hdr->size_of_image_committed = le32(buf + 0x110);
    hdr->entry_point         = le32(buf + 0x114);
    hdr->tls_addr            = le32(buf + 0x118);
    hdr->tls_size            = le32(buf + 0x11C);
    hdr->pe_stack_commit     = le32(buf + 0x120);
    hdr->pe_heap_reserve     = le32(buf + 0x124);
    hdr->pe_heap_commit      = le32(buf + 0x128);
    hdr->pe_base_addr        = le32(buf + 0x12C);
    hdr->pe_size_of_image    = le32(buf + 0x130);
    hdr->pe_checksum         = le32(buf + 0x134);
    hdr->timestamp           = le32(buf + 0x138);
    hdr->cert_addr           = le32(buf + 0x13C);
    hdr->num_sections        = le32(buf + 0x140);
    hdr->sections_addr       = le32(buf + 0x144);
    hdr->num_libraries       = le32(buf + 0x148);
    hdr->libraries_addr      = le32(buf + 0x14C);
    hdr->kernel_thunk_addr   = le32(buf + 0x150);

    /* Validaciones básicas */
    if (hdr->num_sections > XBE_MAX_SECTIONS) return -1;
    if (hdr->num_libraries > XBE_MAX_LIBRARIES) return -1;
    if (hdr->base_addr < 0x00010000) return -1; /* Debe estar en rango usuario */

    return 0;
}

/* ============================================================
 * Parsing de secciones (desde buffer host)
 * ============================================================ */
static void parse_sections(const uint8_t *buf, xbe_header_t *hdr)
{
    if (!hdr->sections_addr || !hdr->num_sections) return;

    uint32_t sections_va = hdr->sections_addr;
    hdr->sections = calloc(hdr->num_sections, sizeof(xbe_section_t));
    if (!hdr->sections) return;

    for (uint32_t i = 0; i < hdr->num_sections; i++) {
        uint32_t sec_va = sections_va + i * 32;
        xbe_section_t *sec = &hdr->sections[i];

        sec->flags        = le32_from_guest(sec_va + 0x00);
        sec->virtual_addr = le32_from_guest(sec_va + 0x04);
        sec->virtual_size = le32_from_guest(sec_va + 0x08);
        sec->raw_addr     = le32_from_guest(sec_va + 0x0C);
        sec->raw_size     = le32_from_guest(sec_va + 0x10);
        sec->name_addr    = le32_from_guest(sec_va + 0x14);
        sec->name_size    = le32_from_guest(sec_va + 0x18);
        sec->reserved     = le32_from_guest(sec_va + 0x1C);
    }
}

/* ============================================================
 * Parsing de librerías importadas
 * ============================================================ */
static void parse_libraries(const uint8_t *buf, xbe_header_t *hdr)
{
    if (!hdr->libraries_addr || !hdr->num_libraries) return;

    uint32_t libs_va = hdr->libraries_addr;
    hdr->libraries = calloc(hdr->num_libraries, sizeof(xbe_library_t));
    hdr->library_names = calloc(hdr->num_libraries, sizeof(char *));
    if (!hdr->libraries || !hdr->library_names) return;

    uint32_t total_imports = 0;

    for (uint32_t i = 0; i < hdr->num_libraries; i++) {
        uint32_t lib_va = libs_va + i * 16;
        xbe_library_t *lib = &hdr->libraries[i];

        lib->name_addr        = le32_from_guest(lib_va + 0x00);
        lib->timestamp        = le32_from_guest(lib_va + 0x04);
        lib->import_table_addr = le32_from_guest(lib_va + 0x08);
        lib->import_count     = le32_from_guest(lib_va + 0x0C);

        /* Leer nombre de la DLL */
        const char *name = read_cstring_from_guest(lib->name_addr);
        if (name) {
            hdr->library_names[i] = strdup(name);
        }

        total_imports += lib->import_count;
    }
    hdr->import_count = total_imports;
}

/* ============================================================
 * Resolución de imports (kernel thunks)
 * ============================================================ */
static void resolve_imports(xbe_header_t *hdr)
{
    if (!hdr->import_count) return;

    hdr->imports = calloc(hdr->import_count, sizeof(xbe_import_t));
    if (!hdr->imports) return;

    uint32_t idx = 0;
    for (uint32_t i = 0; i < hdr->num_libraries; i++) {
        xbe_library_t *lib = &hdr->libraries[i];
        if (!lib->import_table_addr) continue;

        for (uint32_t j = 0; j < lib->import_count && idx < hdr->import_count; j++) {
            uint32_t imp_va = lib->import_table_addr + j * 12;
            xbe_import_t *imp = &hdr->imports[idx++];
            imp->ordinal = le32_from_guest(imp_va + 0x00);
            imp->hint = le32_from_guest(imp_va + 0x04);
            imp->name_addr = le32_from_guest(imp_va + 0x08);
        }
    }
}

/* ============================================================
 * Mapeo de secciones en VM
 * ============================================================ */
static int map_sections_to_vm(const uint8_t *buf, size_t buf_size, xbe_header_t *hdr)
{
    for (uint32_t i = 0; i < hdr->num_sections; i++) {
        xbe_section_t *sec = &hdr->sections[i];
        if (sec->raw_size == 0) continue;

        if (sec->raw_addr + sec->raw_size > buf_size) {
            return -1; /* Sección fuera del buffer */
        }

        const uint8_t *src = buf + sec->raw_addr;
        int flags = VM_READ;
        if (sec->flags & XBE_SECTION_WRITABLE) flags |= VM_WRITE;
        if (sec->flags & XBE_SECTION_EXECUTABLE) flags |= VM_EXEC;

        if (vm_map_section(sec->virtual_addr, src, sec->raw_size, flags) != 0) {
            return -1;
        }

        /* Zero-fill si virtual_size > raw_size (BSS) */
        if (sec->virtual_size > sec->raw_size) {
            uint32_t bss_start = sec->virtual_addr + sec->raw_size;
            size_t bss_size = sec->virtual_size - sec->raw_size;
            uint8_t *dst = (uint8_t *)vm_translate(bss_start);
            if (dst) memset(dst, 0, bss_size);
        }
    }
    return 0;
}

/* ============================================================
 * API pública
 * ============================================================ */
void xbe_context_init(xbe_context_t *ctx)
{
    memset(ctx, 0, sizeof(xbe_context_t));
}

int xbe_load_from_buffer(xbe_context_t *ctx, const uint8_t *buf, size_t size)
{
    if (!ctx || !buf) return -1;
    xbe_free(ctx);
    xbe_context_init(ctx);

    if (xbe_is_valid(buf, size) != 0) return -1;

    /* Parsear cabecera */
    if (parse_xbe_header(buf, size, &ctx->header) != 0) return -1;

    /* Mapear secciones en VM (necesita VM inicializada) */
    if (!vm_get_base_ptr()) {
        if (vm_init() != 0) return -1;
    }
    if (map_sections_to_vm(buf, size, &ctx->header) != 0) return -1;

    /* Parsear secciones, librerías, imports (desde VM ya mapeada) */
    parse_sections(buf, &ctx->header);

    /* Parsear secciones, librerías, imports (desde VM ya mapeada) */
    parse_libraries(buf, &ctx->header);
    resolve_imports(&ctx->header);

    ctx->entry_point = ctx->header.entry_point;
    ctx->loaded = 1;
    return 0;
}

int xbe_load_from_file(xbe_context_t *ctx, const char *path)
{
    if (!path) return -1;

    ps3Log("[XBE] Cargando archivo: %s", path);

    /* Primero verificar si es directorio con default.xbe */
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        ps3Log("[XBE] Directorio detectado, buscando default.xbe...");
        ps3LogFlush();
        char xbe_path[1024];
        snprintf(xbe_path, sizeof(xbe_path), "%s/default.xbe", path);
        if (stat(xbe_path, &st) == 0 && S_ISREG(st.st_mode)) {
            ps3Log("[XBE] Encontrado default.xbe en directorio");
            ps3LogFlush();
            return xbe_load_from_file_direct(ctx, xbe_path);
        }
        ps3Log("[XBE] ERROR: default.xbe no encontrado en directorio");
        return -1;
    }

    /* Primero verificar si es XBE directo (leer magic en offset 0) */
    FILE *f = fopen(path, "rb");
    if (!f) {
        ps3Log("[XBE] ERROR: No se puede abrir %s", path);
        return -1;
    }

    uint8_t magic[4];
    size_t read = fread(magic, 1, 4, f);
    fclose(f);

    if (read == 4 && le32(magic) == XBE_MAGIC) {
        /* Es XBE directo, cargar normalmente */
        ps3Log("[XBE] Detectado XBE directo (magic=0x%08X)", le32(magic));
        return xbe_load_from_file_direct(ctx, path);
    }

    ps3Log("[XBE] No es XBE directo (magic=0x%08X), intentando detección flexible...", le32(magic));
    ps3LogFlush();

    /* ESTRATEGIA 1: XISO estándar (magic "XISO" en offset 0) */
    ps3Log("[XBE] ESTRATEGIA 1: XISO estándar...");
    ps3LogFlush();
    if (detect_xiso_magic(path)) {
        ps3Log("[XBE] XISO estándar detectado, extrayendo...");
        ps3LogFlush();
        uint8_t *xbe_buf = NULL;
        size_t xbe_size = 0;
        int ret = xbe_extract_from_iso(path, &xbe_buf, &xbe_size);
        if (ret == 0 && xbe_buf) {
            ps3Log("[XBE] XBE extraido de XISO estándar (%zu bytes)", xbe_size);
            ps3LogFlush();
            ret = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
            free(xbe_buf);
            return ret;
        }
        ps3Log("[XBE] Falló extracción XISO estándar");
        ps3LogFlush();
    }

    /* ESTRATEGIA 2: XISO extract-xiso (magic "xiso!" en cualquier offset) */
    ps3Log("[XBE] ESTRATEGIA 2: Formato extract-xiso...");
    ps3LogFlush();
    long xiso_offset = detect_extract_xiso_magic_offset(path);
    if (xiso_offset >= 0) {
        ps3Log("[XBE] Formato extract-xiso detectado en offset 0x%lX, parseando XISO filesystem...", xiso_offset);
        ps3LogFlush();
        uint8_t *xbe_buf = NULL;
        size_t xbe_size = 0;
        int ret = xbe_extract_from_iso_at_offset(path, &xbe_buf, &xbe_size, (uint32_t)xiso_offset);
        if (ret == 0 && xbe_buf) {
            ps3Log("[XBE] XBE extraido de extract-xiso (%zu bytes)", xbe_size);
            ps3LogFlush();
            ret = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
            free(xbe_buf);
            return ret;
        }
        ps3Log("[XBE] Falló extracción extract-xiso en offset 0x%lX", xiso_offset);
        ps3LogFlush();
    }

    /* ESTRATEGIA 3: XISO con magic en cualquier offset (primeros 64KB) */
    ps3Log("[XBE] ESTRATEGIA 3: XISO magic en offset variable...");
    ps3LogFlush();
    if (detect_xiso_magic_anywhere(path)) {
        ps3Log("[XBE] XISO con magic en offset no estándar, extrayendo...");
        ps3LogFlush();
        uint8_t *xbe_buf = NULL;
        size_t xbe_size = 0;
        int ret = xbe_extract_from_iso(path, &xbe_buf, &xbe_size);
        if (ret == 0 && xbe_buf) {
            ps3Log("[XBE] XBE extraido de XISO offset variable (%zu bytes)", xbe_size);
            ps3LogFlush();
            ret = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
            free(xbe_buf);
            return ret;
        }
        ps3Log("[XBE] Falló extracción XISO offset variable");
        ps3LogFlush();
    }

    /* ESTRATEGIA 4: Offsets Xbox DVD conocidos (XGD1/XGD2/XGD3) */
    ps3Log("[XBE] ESTRATEGIA 4: Offsets Xbox DVD conocidos...");
    ps3LogFlush();
    static const uint32_t xbox_offsets[] = {
        0x00000000,  /* Partición directa / XISO offset 0 */
        0x02080000,  /* XGD3 */
        0x0FD90000,  /* XGD2 */
        0x18300000,  /* XGD1 */
    };
    
    for (int i = 0; i < (int)(sizeof(xbox_offsets)/sizeof(xbox_offsets[0])); i++) {
        uint32_t offset = xbox_offsets[i];
        uint8_t *xbe_buf = NULL;
        size_t xbe_size = 0;
        int ret = xbe_extract_from_iso_at_offset(path, &xbe_buf, &xbe_size, offset);
        if (ret == 0 && xbe_buf) {
            ps3Log("[XBE] XBE encontrado en offset 0x%08X (%zu bytes)", offset, xbe_size);
            ps3LogFlush();
            int ret2 = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
            free(xbe_buf);
            return ret2;
        }
    }
    ps3Log("[XBE] No encontrado en offsets Xbox DVD conocidos");
    ps3LogFlush();

    /* ESTRATEGIA 5: Escaneo completo buscando magic XBE */
    ps3Log("[XBE] ESTRATEGIA 5: Escaneo completo buscando XBE magic...");
    ps3LogFlush();
    if (scan_and_load_xbe(ctx, path)) {
        return 0;
    }

    ps3Log("[XBE] ERROR: No se pudo cargar XBE de ningún formato conocido");
    ps3LogFlush();
    return -1;
}


/* Detecta magic "XISO" (0x4F534958 LE) en los primeros 16KB del archivo */
int detect_xiso_magic(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    
    const size_t max_scan = 16384; /* 16KB - XISO magic usually at offset 0 */
    uint8_t buf[16384];
    size_t read = fread(buf, 1, max_scan, f);
    fclose(f);
    
    if (read < 4) return 0;
    
    ps3Log("[XBE] Escaneando %u bytes para magic XISO...", (unsigned)read);
    ps3Log("[XBE] Primeros 32 bytes: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X ...",
           buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7],
           buf[8], buf[9], buf[10], buf[11], buf[12], buf[13], buf[14], buf[15]);
    ps3LogFlush();
    
    /* Buscar "XISO" magic (0x4F534958 LE) */
    for (size_t i = 0; i + 4 <= read; i += 4) {
        if (le32(buf + i) == 0x4F534958) { /* "XISO" LE */
            ps3Log("[XBE] Magic XISO encontrado en offset 0x%zX", i);
            return 1;
        }
    }
    ps3Log("[XBE] Magic XISO NO encontrado en primeros %u bytes", (unsigned)read);
    return 0;
}

/* Detecta magic "xiso!" (extract-xiso format) en el archivo
 * Devuelve offset donde se encontró "xiso!" (>=0) o -1 si no encontrado */
long detect_extract_xiso_magic_offset(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    
    const size_t max_scan = 65536; /* 64KB */
    uint8_t *buf = malloc(max_scan);
    if (!buf) {
        fclose(f);
        return -1;
    }
    size_t read = fread(buf, 1, max_scan, f);
    fclose(f);
    
    if (read < 8) {
        free(buf);
        return -1;
    }
    
    ps3Log("[XBE] Escaneando %u bytes para magic extract-xiso...", (unsigned)read);
    ps3LogFlush();
    
    /* Buscar "xiso!" (0x216F736978 LE) en los primeros 64KB */
    for (size_t i = 0; i + 5 <= read; i++) {
        if (buf[i] == 'x' && buf[i+1] == 'i' && buf[i+2] == 's' && buf[i+3] == 'o' && buf[i+4] == '!') {
            ps3Log("[XBE] Magic extract-xiso encontrado en offset 0x%zX", i);
            ps3LogFlush();
            free(buf);
            return (long)i;
        }
    }
    free(buf);
    return -1;
}

/* Wrapper de compatibilidad: solo bool */
int detect_extract_xiso_magic(const char *path)
{
    return detect_extract_xiso_magic_offset(path) >= 0 ? 1 : 0;
}

/* ============================================================
 * Detecta magic "XISO" (0x4F534958 LE) en cualquier offset del archivo
 * ============================================================ */
int detect_xiso_magic_anywhere(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    if (size <= 0) {
        fclose(f);
        return 0;
    }
    
    const size_t chunk_size = 65536;
    uint8_t *buf = malloc(chunk_size);
    if (!buf) {
        fclose(f);
        return 0;
    }
    
    ps3Log("[XBE] Escaneo completo buscando magic XISO...");
    
    int found = 0;
    for (long offset = 0; offset < size; offset += chunk_size) {
        size_t to_read = (size - offset > chunk_size) ? chunk_size : (size - offset);
        fseek(f, offset, SEEK_SET);
        size_t read = fread(buf, 1, to_read, f);
        if (read < 4) break;
        
        for (size_t i = 0; i + 4 <= read; i += 4) {
            if (le32(buf + i) == 0x4F534958) { /* "XISO" LE */
                ps3Log("[XBE] Magic XISO encontrado en offset 0x%lX", offset + i);
                free(buf);
                fclose(f);
                return 1;
            }
        }
    }
    
    free(buf);
    fclose(f);
    ps3Log("[XBE] Magic XISO NO encontrado en todo el archivo");
    return 0;
}

/* ============================================================
 * Extrae XBE desde un offset específico en el archivo
 * Si el offset tiene magic XISO/xiso!, parsea el filesystem
 * ============================================================ */
int xbe_extract_from_iso_at_offset(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t offset)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    
    if (offset >= (uint32_t)file_size) {
        fclose(f);
        return -1;
    }
    
    /* Leer 4KB en el offset para detectar formato */
    fseek(f, offset, SEEK_SET);
    uint8_t header[4096];
    size_t read = fread(header, 1, sizeof(header), f);
    if (read < 256) {
        fclose(f);
        return -1;
    }
    
    uint32_t magic = le32(header);
    
    /* Caso 1: XBE directo en el offset */
    if (magic == XBE_MAGIC) {
        ps3Log("[XBE] XBE directo encontrado en offset 0x%08X", offset);
        uint32_t image_size = le32(header + 0x10C);
        if (image_size == 0 || image_size > 100 * 1024 * 1024) {
            fclose(f);
            return -1;
        }
        if (image_size > (uint32_t)(file_size - offset)) image_size = file_size - offset;
        
        uint8_t *buf = malloc(image_size);
        if (!buf) { fclose(f); return -1; }
        fseek(f, offset, SEEK_SET);
        if (fread(buf, 1, image_size, f) != image_size) { free(buf); fclose(f); return -1; }
        fclose(f);
        *out_buf = buf; *out_size = image_size; return 0;
    }
    
    /* Caso 2: XISO estándar (magic "XISO") en el offset */
    if (magic == 0x4F534958) { /* "XISO" LE */
        ps3Log("[XBE] XISO estándar detectado en offset 0x%08X", offset);
        fclose(f);
        /* Reutilizar la lógica de extracción XISO completa */
        return xbe_extract_from_iso_at_offset_with_xiso(path, out_buf, out_size, offset);
    }
    
    /* Caso 3: extract-xiso (magic "xiso!") en el offset */
    if (header[0] == 'x' && header[1] == 'i' && header[2] == 's' && header[3] == 'o' && header[4] == '!') {
        ps3Log("[XBE] Formato extract-xiso detectado en offset 0x%08X", offset);
        fclose(f);
        return xbe_extract_from_iso_at_offset_with_xiso(path, out_buf, out_size, offset);
    }
    
    fclose(f);
    return -1;
}

/* Extracción XBE desde XISO filesystem (en offset dado) */
int xbe_extract_from_iso_at_offset_with_xiso(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t xiso_offset)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    
    /* Leer header XISO */
    fseek(f, xiso_offset, SEEK_SET);
    uint8_t hdr_buf[256];
    if (fread(hdr_buf, 1, 256, f) != 256) { fclose(f); return -1; }
    
    xiso_header_t xiso_hdr;
    memcpy(&xiso_hdr, hdr_buf, sizeof(xiso_header_t));
    xiso_hdr.magic = le32((uint8_t*)&xiso_hdr.magic);
    xiso_hdr.header_size = le32((uint8_t*)&xiso_hdr.header_size);
    xiso_hdr.data_offset = le32((uint8_t*)&xiso_hdr.data_offset);
    xiso_hdr.root_dir_offset = le32((uint8_t*)&xiso_hdr.root_dir_offset);
    xiso_hdr.root_dir_size = le32((uint8_t*)&xiso_hdr.root_dir_size);
    
    /* Offsets en XISO son relativos al inicio del archivo XISO */
    xiso_hdr.data_offset += xiso_offset;
    xiso_hdr.root_dir_offset += xiso_offset;
    
    ps3Log("[XBE] XISO: data_off=0x%X, root_off=0x%X, root_sz=0x%X", 
           xiso_hdr.data_offset, xiso_hdr.root_dir_offset, xiso_hdr.root_dir_size);
    
    /* Buscar default.xbe en el filesystem XISO */
    uint32_t xbe_offset = 0, xbe_size = 0;
    if (parse_xiso_filesystem(f, &xiso_hdr, "default.xbe", &xbe_offset, &xbe_size) == 0) {
        ps3Log("[XBE] Encontrado default.xbe en offset 0x%X, size=0x%X", xbe_offset, xbe_size);
        
        uint8_t *buf = malloc(xbe_size);
        if (!buf) { fclose(f); return -1; }
        
        fseek(f, xbe_offset, SEEK_SET);
        if (fread(buf, 1, xbe_size, f) != xbe_size) { free(buf); fclose(f); return -1; }
        fclose(f);
        
        if (le32(buf) != XBE_MAGIC) { free(buf); return -1; }
        
        *out_buf = buf;
        *out_size = xbe_size;
        ps3Log("[XBE] default.xbe extraido OK (%u bytes)", xbe_size);
        return 0;
    }
    
    ps3Log("[XBE] ERROR: default.xbe no encontrado en XISO");
    fclose(f);
    return -1;
}

/* ============================================================
 * Escaneo completo buscando magic XBE en todo el archivo
 * Último recurso para cargar cualquier formato
 * ============================================================ */
int scan_and_load_xbe(xbe_context_t *ctx, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    
    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    if (file_size <= 0) {
        fclose(f);
        return -1;
    }
    
    const size_t chunk_size = 65536;
    uint8_t *buf = malloc(chunk_size);
    if (!buf) {
        fclose(f);
        return -1;
    }
    
    ps3Log("[XBE] Escaneo completo buscando XBE magic en %ld bytes...", file_size);
    
    for (long offset = 0; offset < file_size; offset += chunk_size) {
        size_t to_read = (file_size - offset > chunk_size) ? chunk_size : (file_size - offset);
        fseek(f, offset, SEEK_SET);
        size_t read = fread(buf, 1, to_read, f);
        if (read < 4) break;
        
        for (size_t i = 0; i + 4 <= read; i += 4) {
            if (le32(buf + i) == XBE_MAGIC) {
                ps3Log("[XBE] XBE magic encontrado en offset 0x%lX", offset + i);
                free(buf);
                fclose(f);
                
                /* Cargar XBE desde este offset */
                uint8_t *xbe_buf = NULL;
                size_t xbe_size = 0;
                int ret = xbe_extract_from_iso_at_offset(path, &xbe_buf, &xbe_size, offset + i);
                if (ret == 0 && xbe_buf) {
                    int ret2 = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
                    free(xbe_buf);
                    return ret2;
                }
                return -1;
            }
        }
    }
    
    free(buf);
    fclose(f);
    return -1;
}

/* Carga XBE directo desde archivo (sin extracción) */
int xbe_load_from_file_direct(xbe_context_t *ctx, const char *path)
{
    if (!path) return -1;

    FILE *f = fopen(path, "rb");
    if (!f) return -1;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0 || size > 100 * 1024 * 1024) {
        fclose(f);
        return -1;
    }

    uint8_t *buf = malloc(size);
    if (!buf) {
        fclose(f);
        return -1;
    }

    size_t read = fread(buf, 1, size, f);
    fclose(f);

    if (read != (size_t)size) {
        free(buf);
        return -1;
    }

    int ret = xbe_load_from_buffer(ctx, buf, size);
    free(buf);
    return ret;
}

void xbe_free(xbe_context_t *ctx)
{
    if (!ctx || !ctx->loaded) return;

    if (ctx->header.sections) free(ctx->header.sections);
    if (ctx->header.libraries) free(ctx->header.libraries);
    if (ctx->header.imports) free(ctx->header.imports);
    if (ctx->header.library_names) {
        for (uint32_t i = 0; i < ctx->header.num_libraries; i++) {
            if (ctx->header.library_names[i]) free(ctx->header.library_names[i]);
        }
        free(ctx->header.library_names);
    }
    memset(ctx, 0, sizeof(xbe_context_t));
}

int xbe_is_valid(const uint8_t *buf, size_t size)
{
    if (size < 4) return -1;
    return (le32(buf) == XBE_MAGIC) ? 0 : -1;
}

uint32_t xbe_get_entry_point(const xbe_context_t *ctx)
{
    return ctx ? ctx->entry_point : 0;
}

uint32_t xbe_get_base_addr(const xbe_context_t *ctx)
{
    return ctx ? ctx->header.base_addr : 0;
}

uint32_t xbe_get_image_size(const xbe_context_t *ctx)
{
    return ctx ? ctx->header.size_of_image : 0;
}

int xbe_get_sections(const xbe_context_t *ctx, xbe_section_t *out, int max_sections)
{
    if (!ctx || !ctx->loaded || !out) return 0;
    int n = ctx->header.num_sections < max_sections ? ctx->header.num_sections : max_sections;
    memcpy(out, ctx->header.sections, n * sizeof(xbe_section_t));
    return n;
}

int xbe_get_libraries(const xbe_context_t *ctx, char **out_names, int max_libs)
{
    if (!ctx || !ctx->loaded || !out_names) return 0;
    int n = ctx->header.num_libraries < max_libs ? ctx->header.num_libraries : max_libs;
    for (int i = 0; i < n; i++) {
        out_names[i] = ctx->header.library_names[i] ? ctx->header.library_names[i] : "unknown";
    }
    return n;
}

/* ============================================================
 * Extracción de default.xbe de ISO/XISO
 * ============================================================ */

int parse_xiso_filesystem(FILE *f, xiso_header_t *hdr, const char *target_name, uint32_t *out_offset, uint32_t *out_size)
{
    if (!f || !hdr || !target_name) return -1;
    
    /* Leer directorio raíz */
    fseek(f, hdr->root_dir_offset, SEEK_SET);
    uint8_t *dir_buf = malloc(hdr->root_dir_size);
    if (!dir_buf) return -1;
    
    size_t read = fread(dir_buf, 1, hdr->root_dir_size, f);
    if (read != hdr->root_dir_size) {
        free(dir_buf);
        return -1;
    }
    
    /* Parsear entradas de directorio */
    uint32_t num_entries = hdr->root_dir_size / sizeof(xiso_dir_entry_t);
    for (uint32_t i = 0; i < num_entries; i++) {
        xiso_dir_entry_t *entry = (xiso_dir_entry_t *)(dir_buf + i * sizeof(xiso_dir_entry_t));
        
        /* Leer nombre del archivo */
        char name[256];
        uint32_t name_off = entry->name_offset;
        fseek(f, name_off, SEEK_SET);
        fread(name, 1, entry->name_size, f);
        name[entry->name_size] = '\0';
        
        if (strcasecmp(name, target_name) == 0) {
            *out_offset = entry->data_offset;
            *out_size = entry->data_size;
            free(dir_buf);
            return 0;
        }
    }
    
    free(dir_buf);
    return -1;
}

int xbe_extract_from_iso(const char *iso_path, uint8_t **out_buf, size_t *out_size)
{
    if (!iso_path || !out_buf || !out_size) return -1;

    FILE *f = fopen(iso_path, "rb");
    if (!f) return -1;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size < 0x1000) {
        fclose(f);
        return -1;
    }

    /* Leer primeros 64KB para detectar XISO en cualquier offset */
    uint8_t scan_buf[65536];
    size_t scan_size = (size > 65536) ? 65536 : size;
    fread(scan_buf, 1, scan_size, f);
    fseek(f, 0, SEEK_SET);

    /* Buscar magic "XISO" (0x4F534958 LE) en los primeros 64KB */
    long xiso_offset = -1;
    for (size_t i = 0; i + 4 <= scan_size; i += 4) {
        if (le32(scan_buf + i) == 0x4F534958) { /* "XISO" LE */
            xiso_offset = i;
            ps3Log("[XBE] Magic XISO encontrado en offset 0x%lX", xiso_offset);
            break;
        }
    }

    if (xiso_offset >= 0) {
        ps3Log("[XBE] Detectado formato XISO en offset 0x%lX", xiso_offset);
        
        /* Leer header XISO desde el offset encontrado */
        fseek(f, xiso_offset, SEEK_SET);
        uint8_t header[256];
        fread(header, 1, 256, f);
        
        xiso_header_t xiso_hdr;
        memcpy(&xiso_hdr, header, sizeof(xiso_header_t));
        xiso_hdr.magic = le32((uint8_t*)&xiso_hdr.magic);
        xiso_hdr.header_size = le32((uint8_t*)&xiso_hdr.header_size);
        xiso_hdr.data_offset = le32((uint8_t*)&xiso_hdr.data_offset);
        xiso_hdr.root_dir_offset = le32((uint8_t*)&xiso_hdr.root_dir_offset);
        xiso_hdr.root_dir_size = le32((uint8_t*)&xiso_hdr.root_dir_size);
        
        /* Los offsets en XISO son relativos al inicio del archivo XISO */
        xiso_hdr.data_offset += xiso_offset;
        xiso_hdr.root_dir_offset += xiso_offset;
        
        ps3Log("[XBE] XISO: data_off=0x%X, root_off=0x%X, root_sz=0x%X", 
               xiso_hdr.data_offset, xiso_hdr.root_dir_offset, xiso_hdr.root_dir_size);
        
        /* Buscar default.xbe en el filesystem XISO */
        uint32_t xbe_offset = 0, xbe_size = 0;
        if (parse_xiso_filesystem(f, &xiso_hdr, "default.xbe", &xbe_offset, &xbe_size) == 0) {
            ps3Log("[XBE] Encontrado default.xbe en offset 0x%X, size=0x%X", xbe_offset, xbe_size);
            
            uint8_t *buf = malloc(xbe_size);
            if (!buf) {
                fclose(f);
                return -1;
            }
            
            fseek(f, xbe_offset, SEEK_SET);
            size_t read = fread(buf, 1, xbe_size, f);
            fclose(f);
            
            if (read != xbe_size) {
                free(buf);
                return -1;
            }
            
            /* Verificar XBE magic */
            if (le32(buf) != XBE_MAGIC) {
                free(buf);
                return -1;
            }
            
            *out_buf = buf;
            *out_size = xbe_size;
            ps3Log("[XBE] default.xbe extraido OK (%u bytes)", xbe_size);
            return 0;
        }
        
        ps3Log("[XBE] ERROR: default.xbe no encontrado en XISO");
        fclose(f);
        return -1;
    }
    
    /* ISO estándar (Xbox DVD) - buscar en offset conocido 0x18300000 para XGD1, etc.
     * Para Fase 1: intentar leer todo el archivo y buscar "default.xbe" string */
    ps3Log("[XBE] Detectado ISO estándar, probando offsets conocidos de Xbox DVD...");

    /* Offsets conocidos de particiones Xbox en DVDs:
     * XGD1:  0x18300000 (404 MB) - DVD-9 capa 0
     * XGD2:  0x0FD90000 (260 MB) - DVD-9 capa 1  
     * XGD3:  0x02080000 (34 MB)  - DVD-5
     * Algunos dumps usan offset 0 (partición directa) */
    static const uint32_t xbox_offsets[] = {
        0x00000000,  /* Partición directa / XISO */
        0x02080000,  /* XGD3 */
        0x0FD90000,  /* XGD2 */
        0x18300000,  /* XGD1 */
    };
    
    uint8_t *xbe_buf = NULL;
    size_t xbe_size = 0;
    int found = 0;
    
    for (int i = 0; i < (int)(sizeof(xbox_offsets) / sizeof(xbox_offsets[0])); i++) {
        uint32_t offset = xbox_offsets[i];
        
        if (offset >= (uint32_t)size) continue;
        
        /* Leer 4KB en el offset para verificar XBE magic */
        uint8_t test_buf[4096];
        fseek(f, offset, SEEK_SET);
        size_t r = fread(test_buf, 1, sizeof(test_buf), f);
        if (r < 4) continue;
        
        if (le32(test_buf) == XBE_MAGIC) {
            ps3Log("[XBE] XBE magic encontrado en offset 0x%08X (probando offset 0x%08X)", offset, offset);
            
            /* Leer cabecera XBE para obtener tamaño real */
            uint32_t xbe_hdr_size = le32(test_buf + 0x10C); /* size_of_image */
            if (xbe_hdr_size == 0 || xbe_hdr_size > (size - offset)) {
                xbe_hdr_size = size - offset; /* Fallback */
            }
            
            /* Limitar a máximo razonable (20 MB para XBE típico) */
            if (xbe_hdr_size > 20 * 1024 * 1024) xbe_hdr_size = 20 * 1024 * 1024;
            
            xbe_buf = malloc(xbe_hdr_size);
            if (!xbe_buf) continue;
            
            fseek(f, offset, SEEK_SET);
            size_t r = fread(xbe_buf, 1, xbe_hdr_size, f);
            fclose(f);
            
            if (r != xbe_hdr_size) {
                free(xbe_buf);
                xbe_buf = NULL;
                continue;
            }
            
            if (le32(xbe_buf) != XBE_MAGIC) {
                free(xbe_buf);
                xbe_buf = NULL;
                continue;
            }
            
            xbe_size = xbe_hdr_size;
            found = 1;
            ps3Log("[XBE] XBE extraido OK desde offset 0x%08X (%zu bytes)", offset, xbe_size);
            break;
        }
    }
    
    if (!found) {
        ps3Log("[XBE] XBE magic no encontrado en offsets conocidos");
        fclose(f);
        return -1;
    }
    
    *out_buf = xbe_buf;
    *out_size = xbe_size;
    return 0;
}

/* ============================================================
 * Instrucciones básicas de CPU (necesarias para boot)
 * ============================================================ */
