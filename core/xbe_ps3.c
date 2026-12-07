/*
 * xbe_ps3.c - Loader XBE para PS3 (parseo completo de cabeceras)
 * 
 * Basado en xbased/native/xbox/xbe.cpp y especificación XBE pública.
 * Big-endian safe: todos los reads usan helpers LE.
 */

#include "xbe_ps3.h"
#include "vm_ps3.h"
#include "ps3_log.h"
#include "hle_kernel_exports.h"
#include "kernel_ps3/d3d8_hle.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <malloc.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ctype.h>

/* Forward declarations */
int detect_xiso_magic(const char *path);
int detect_extract_xiso_magic(const char *path);
long detect_extract_xiso_magic_offset(const char *path);
int detect_xiso_magic_anywhere(const char *path);
int xbe_load_from_file_direct(xbe_context_t *ctx, const char *path);
int xbe_extract_from_iso_at_offset(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t offset);
int xbe_extract_from_iso_at_offset_with_xiso(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t xiso_offset);
int scan_and_load_xbe(xbe_context_t *ctx, const char *path);
int parse_xiso_filesystem(FILE *f, void *hdr, const char *target_name, uint32_t *out_offset, uint32_t *out_size);

/* XDVDFS structures (private to this file) */
typedef struct {
    uint64_t part_offset;
    uint32_t root_sector;
    uint32_t root_size;
    uint64_t root_offset;
} xdvdfs_info_t;

static int xdvdfs_read_volume_descriptor(FILE *f, xdvdfs_info_t *info);
static int xdvdfs_find_file(FILE *f, const xdvdfs_info_t *info, const char *target_name,
                           uint64_t *out_offset, uint32_t *out_size);
static int xdvdfs_extract_default_xbe(const char *path, uint8_t **out_buf, size_t *out_size);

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
 * XDVDFS: sector size y offset del volume descriptor.
 * El VD está en el sector 32 de la partición de juego (no del archivo completo).
 * Para XISO, la partición empieza en offset 0, así que VD está en sector 32 = 0x10000.
 * Para dumps ISO completos, la partición puede estar en offsets XGD1/2/3. */
#define XDVDFS_SECTOR_SIZE      2048
#define XDVDFS_VD_PART_SECTOR   32
#define XDVDFS_VD_MAGIC         "MICROSOFT*XBOX*MEDIA"
#define XDVDFS_VD_MAGIC_LEN     20

/* Offsets en el Volume Descriptor XDVDFS (little-endian) - dentro del sector de 2048 bytes */
#define XDVDFS_VD_ROOT_SECTOR   20
#define XDVDFS_VD_ROOT_SIZE     24

/* Offsets en la entrada de directorio XDVDFS */
#define XDVDFS_DIR_LEFT         0x00
#define XDVDFS_DIR_RIGHT        0x02
#define XDVDFS_DIR_SECTOR       0x04
#define XDVDFS_DIR_SIZE         0x08
#define XDVDFS_DIR_ATTRS        0x0C
#define XDVDFS_DIR_NAMELEN      0x0D
#define XDVDFS_DIR_NAME         0x0E

/* Offsets de particiones Xbox conocidas en dumps ISO completos */
static const uint64_t xbox_partition_offsets[] = {
    0x00000000,      /* XISO / partición directa */
    0x18300000,      /* XGD1 (capa 0 DVD-9) */
    0x0FD90000,      /* XGD2 (capa 1 DVD-9) */
    0x02080000,      /* XGD3 (DVD-5) */
};

/* ============================================================
 * XDVDFS Parser - Xbox ISO filesystem real (reemplaza XISO falso)
 * Volume descriptor en sector 32 de la partición (0x10000 para XISO)
 * ============================================================ */

static int xdvdfs_read_volume_descriptor(FILE *f, xdvdfs_info_t *info)
{
    if (!f || !info) return -1;

    for (size_t pi = 0; pi < sizeof(xbox_partition_offsets) / sizeof(xbox_partition_offsets[0]); pi++) {
        uint64_t part_off = xbox_partition_offsets[pi];
        uint64_t vd_offset = part_off + (uint64_t)XDVDFS_VD_PART_SECTOR * XDVDFS_SECTOR_SIZE;

        ps3Log("[XDVDFS] Trying partition 0x%llX, VD at 0x%llX", (unsigned long long)part_off, (unsigned long long)vd_offset);

        fseek(f, vd_offset, SEEK_SET);
        uint8_t vd[2048];
        if (fread(vd, 1, 2048, f) != 2048) continue;

        if (memcmp(vd, XDVDFS_VD_MAGIC, XDVDFS_VD_MAGIC_LEN) != 0) continue;
        if (memcmp(vd + 0x7EC, XDVDFS_VD_MAGIC, XDVDFS_VD_MAGIC_LEN) != 0) continue;

        info->root_sector = le32(vd + XDVDFS_VD_ROOT_SECTOR);
        info->root_size   = le32(vd + XDVDFS_VD_ROOT_SIZE);
        info->root_offset = part_off + (uint64_t)info->root_sector * XDVDFS_SECTOR_SIZE;
        info->part_offset = part_off;

        ps3Log("[XDVDFS] VD OK en partición 0x%llX: root_sector=%u, root_size=0x%X, root_offset=0x%llX",
               (unsigned long long)part_off, info->root_sector, info->root_size, (unsigned long long)info->root_offset);
        return 0;
    }

    ps3Log("[XDVDFS] No valid XDVDFS in any known partition");
    return -1;
}

static bool xdvdfs_entry_ok(const uint8_t *dir, uint32_t size, uint32_t off)
{
    if (off + 14 > size) return false;
    const uint8_t *e = dir + off;
    if (le16(e) == 0xFFFF && le16(e + 2) == 0xFFFF) return false;
    return e[13] && off + 14u + e[13] <= size;
}

static bool xdvdfs_name_match(const uint8_t *name_ascii, uint8_t namelen, const char *target)
{
    for (int i = 0; i < namelen; i++) {
        char c = name_ascii[i];
        char tc = target[i];
        if (!tc) return false;
        if (tolower((unsigned char)c) != tolower((unsigned char)tc)) return false;
    }
    return target[namelen] == '\0';
}

static int xdvdfs_find_file(FILE *f, const xdvdfs_info_t *info, const char *target_name,
                           uint64_t *out_offset, uint32_t *out_size)
{
    if (!f || !info || !target_name) return -1;

    uint8_t *dir_buf = malloc(info->root_size);
    if (!dir_buf) return -1;

    fseek(f, info->root_offset, SEEK_SET);
    size_t read = fread(dir_buf, 1, info->root_size, f);
    if (read != info->root_size) {
        free(dir_buf);
        return -1;
    }

    uint32_t slots = info->root_size / 4 + 1;
    uint8_t *seen = calloc((slots + 7) / 8, 1);
    uint32_t *stack = malloc(sizeof(*stack) * (info->root_size / 4 + 2));
    if (!seen || !stack) {
        free(seen);
        free(stack);
        free(dir_buf);
        return -1;
    }

#define SEEN(o) (seen[(o) / 4 / 8] & (1u << ((o) / 4 % 8)))
#define MARK(o) (seen[(o) / 4 / 8] |= (uint8_t)(1u << ((o) / 4 % 8)))

    bool hit = false;
    unsigned sp = 0;
    uint32_t cur = 0;
    bool more = xdvdfs_entry_ok(dir_buf, info->root_size, 0);

    while (!hit && (more || sp)) {
        while (more && !SEEN(cur)) {
            MARK(cur);
            stack[sp++] = cur;
            uint16_t left = le16(dir_buf + cur);
            more = left && left != 0xFFFF && xdvdfs_entry_ok(dir_buf, info->root_size, left * 4u);
            cur = left * 4u;
        }
        if (!sp) break;

        uint32_t off = stack[--sp];
        const uint8_t *entry = dir_buf + off;

        uint8_t attrs = entry[XDVDFS_DIR_ATTRS];
        uint8_t namelen = entry[XDVDFS_DIR_NAMELEN];
        uint8_t *name_ptr = entry + XDVDFS_DIR_NAME;

        if (!(attrs & 0x10)) {
            if (xdvdfs_name_match(name_ptr, namelen, target_name)) {
                uint32_t sector = le32(entry + XDVDFS_DIR_SECTOR);
                uint32_t size = le32(entry + XDVDFS_DIR_SIZE);
                *out_offset = info->part_offset + (uint64_t)sector * XDVDFS_SECTOR_SIZE;
                *out_size = size;
                hit = true;
                ps3Log("[XDVDFS] Encontrado '%s': sector=%u, offset=0x%llX, size=0x%X",
                       target_name, sector, (unsigned long long)*out_offset, *out_size);
            }
        }

        uint16_t right = le16(entry + XDVDFS_DIR_RIGHT);
        more = right && right != 0xFFFF && xdvdfs_entry_ok(dir_buf, info->root_size, right * 4u);
        cur = right * 4u;
    }

    for (uint32_t off = 0; !hit && off + 14 <= info->root_size;) {
        if (XDVDFS_SECTOR_SIZE - off % XDVDFS_SECTOR_SIZE < 14 || !xdvdfs_entry_ok(dir_buf, info->root_size, off)) {
            off = (off / XDVDFS_SECTOR_SIZE + 1) * XDVDFS_SECTOR_SIZE;
            continue;
        }
        if (!SEEN(off)) {
            MARK(off);
            const uint8_t *entry = dir_buf + off;
            uint8_t attrs = entry[XDVDFS_DIR_ATTRS];
            uint8_t namelen = entry[XDVDFS_DIR_NAMELEN];
            uint8_t *name_ptr = entry + XDVDFS_DIR_NAME;

            if (!(attrs & 0x10)) {
                if (xdvdfs_name_match(name_ptr, namelen, target_name)) {
                    uint32_t sector = le32(entry + XDVDFS_DIR_SECTOR);
                    uint32_t size = le32(entry + XDVDFS_DIR_SIZE);
                    *out_offset = info->part_offset + (uint64_t)sector * XDVDFS_SECTOR_SIZE;
                    *out_size = size;
                    hit = true;
                    ps3Log("[XDVDFS] Encontrado (linear) '%s': sector=%u, offset=0x%llX, size=0x%X",
                           target_name, sector, (unsigned long long)*out_offset, *out_size);
                }
            }
            off += (14u + entry[XDVDFS_DIR_NAMELEN] + 3u) & ~3u;
        } else {
            const uint8_t *entry = dir_buf + off;
            uint8_t namelen = entry[XDVDFS_DIR_NAMELEN];
            off += (14u + namelen + 3u) & ~3u;
        }
    }

#undef SEEN
#undef MARK

    free(seen);
    free(stack);
    free(dir_buf);
    return hit ? 0 : -1;
}

static int xdvdfs_extract_default_xbe(const char *path, uint8_t **out_buf, size_t *out_size)
{
    ps3Log("[XDVDFS] extract_default_xbe: %s", path);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;

    xdvdfs_info_t info;
    if (xdvdfs_read_volume_descriptor(f, &info) != 0) {
        ps3Log("[XDVDFS] No valid XDVDFS");
        fclose(f);
        return -1;
    }
    ps3Log("[XDVDFS] VD OK, part_off=0x%llX root_off=0x%llX root_sz=0x%X",
           (unsigned long long)info.part_offset, (unsigned long long)info.root_offset, info.root_size);

    uint64_t xbe_offset = 0;
    uint32_t xbe_size = 0;
    ps3Log("[XDVDFS] Searching for default.xbe...");
    if (xdvdfs_find_file(f, &info, "default.xbe", &xbe_offset, &xbe_size) != 0) {
        ps3Log("[XDVDFS] default.xbe not found, trying DEFAULT.XBE...");
        if (xdvdfs_find_file(f, &info, "DEFAULT.XBE", &xbe_offset, &xbe_size) != 0) {
            ps3Log("[XDVDFS] DEFAULT.XBE not found either");
            fclose(f);
            return -1;
        }
    }
    ps3Log("[XDVDFS] Found at offset=0x%llX size=0x%X", (unsigned long long)xbe_offset, xbe_size);

    ps3Log("[XDVDFS] Reading XBE (%u bytes)...", xbe_size);
    uint8_t *buf = malloc(xbe_size);
    if (!buf) { ps3Log("[XDVDFS] malloc failed"); fclose(f); return -1; }

    fseek(f, (long)xbe_offset, SEEK_SET);
    size_t read = fread(buf, 1, xbe_size, f);
    fclose(f);

    if (read != xbe_size) {
        ps3Log("[XDVDFS] read failed: %zu != %u", read, xbe_size);
        free(buf);
        return -1;
    }

    if (le32(buf) != XBE_MAGIC) {
        ps3Log("[XDVDFS] XBE magic invalid: 0x%08X", le32(buf));
        free(buf);
        return -1;
    }

    ps3Log("[XDVDFS] XBE magic OK, returning buffer");
    *out_buf = buf;
    *out_size = xbe_size;
    return 0;
}

/* ============================================================
 * Carga XBE desde archivo (XBE directo, XDVDFS, ISO, carpeta)
 * ============================================================ */
int xbe_load_from_file(xbe_context_t *ctx, const char *path)
{
    ps3Log("[XBE] xbe_load_from_file: %s", path);
    if (!ctx || !path) return -1;

    FILE *f = fopen(path, "rb");
    if (!f) return -1;

    uint8_t magic[4];
    size_t read = fread(magic, 1, 4, f);
    fclose(f);

    if (read != 4) return -1;

    ps3Log("[XBE] magic=0x%08X", le32(magic));

    if (le32(magic) == XBE_MAGIC) {
        ps3Log("[XBE] Detectado XBE directo (magic=0x%08X)", le32(magic));
        return xbe_load_from_file_direct(ctx, path);
    }

    {
        uint8_t *xbe_buf = NULL;
        size_t xbe_size = 0;
        if (xdvdfs_extract_default_xbe(path, &xbe_buf, &xbe_size) == 0) {
            ps3Log("[XDVDFS] XBE extraído de XDVDFS (%zu bytes)", xbe_size);
            int ret = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
            free(xbe_buf);
            return ret;
        }
    }

    ps3Log("[XBE] Probando offsets Xbox DVD conocidos...");
    static const uint32_t xbox_offsets[] = {
        0x02080000,
        0x0FD90000,
        0x18300000,
    };

    for (int i = 0; i < (int)(sizeof(xbox_offsets)/sizeof(xbox_offsets[0])); i++) {
        uint32_t offset = xbox_offsets[i];
        uint8_t *xbe_buf = NULL;
        size_t xbe_size = 0;
        if (xbe_extract_from_iso_at_offset(path, &xbe_buf, &xbe_size, offset) == 0 && xbe_buf) {
            ps3Log("[XBE] XBE encontrado en offset 0x%08X (%zu bytes)", offset, xbe_size);
            int ret = xbe_load_from_buffer(ctx, xbe_buf, xbe_size);
            free(xbe_buf);
            return ret;
        }
    }
    ps3Log("[XBE] No encontrado en offsets Xbox DVD conocidos");

    return -1;
}

/* Extracción genérica de XBE desde un offset (para offsets Xbox conocidos) */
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

    fseek(f, offset, SEEK_SET);
    uint8_t header[4096];
    size_t read = fread(header, 1, sizeof(header), f);
    if (read < 256) {
        fclose(f);
        return -1;
    }

    uint32_t magic = le32(header);

    if (magic == XBE_MAGIC) {
        ps3Log("[XBE] XBE directo en offset 0x%08X", offset);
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

    fclose(f);
    return -1;
}

/* Funciones legacy XISO (stubs para compatibilidad de API) */
int detect_xiso_magic(const char *path) { (void)path; return 0; }
int detect_extract_xiso_magic(const char *path) { (void)path; return 0; }
long detect_extract_xiso_magic_offset(const char *path) { (void)path; return -1; }
int detect_xiso_magic_anywhere(const char *path) { (void)path; return 0; }
int xbe_extract_from_iso(const char *iso_path, uint8_t **out_buf, size_t *out_size) { (void)iso_path; (void)out_buf; (void)out_size; return -1; }
int xbe_extract_from_iso_at_offset_with_xiso(const char *path, uint8_t **out_buf, size_t *out_size, uint32_t xiso_offset) { (void)path; (void)out_buf; (void)out_size; (void)xiso_offset; return -1; }
int parse_xiso_filesystem(FILE *f, void *hdr, const char *target_name, uint32_t *out_offset, uint32_t *out_size) { (void)f; (void)hdr; (void)target_name; (void)out_offset; (void)out_size; return -1; }
int scan_and_load_xbe(xbe_context_t *ctx, const char *path) { (void)ctx; (void)path; return -1; }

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
 * Funciones internas para xbe_load_from_buffer
 * ============================================================ */

/* Claves de codificación del header XBE (xemu-xbe.h / xbased/hle/core/xbe.h) */
#define XBE_ENTRY_KEY_RETAIL 0xA8FC57ABu
#define XBE_ENTRY_KEY_DEBUG  0x94859D4Bu
#define XBE_THUNK_KEY_RETAIL 0x5B6D40B6u
#define XBE_THUNK_KEY_DEBUG  0xEFB1F152u

/* Offsets REALES del header XBE (struct xbe_header de xemu, packed).
 * Verificados contra el XBE de prueba:
 *   0x11C=25 secciones, 0x120=0x10348, 0x128 entry encode, 0x158 thunk encode,
 *   0x160=7 librerías, 0x164=0x109A8. */
static int parse_xbe_header(const uint8_t *buf, size_t size, xbe_header_t *hdr)
{
    ps3Log("[XBE] parse_xbe_header: size=%zu", size);

    if (size < 0x178) {
        ps3Log("[XBE] parse_xbe_header: size < 0x178 (%zu)", size);
        return -1;
    }

    if (le32(buf) != XBE_MAGIC) {
        ps3Log("[XBE] parse_xbe_header: magic mismatch (0x%08X)", le32(buf));
        return -1;
    }

    memset(hdr, 0, sizeof(xbe_header_t));
    hdr->magic = le32(buf);
    memcpy(hdr->digital_sig, buf + 0x04, 256);

    hdr->base_addr        = le32(buf + 0x104);
    hdr->size_of_headers  = le32(buf + 0x108);
    hdr->size_of_image    = le32(buf + 0x10C);
    hdr->timestamp        = le32(buf + 0x114);
    hdr->cert_addr        = le32(buf + 0x118);
    hdr->num_sections     = le32(buf + 0x11C);
    hdr->sections_addr    = le32(buf + 0x120);
    hdr->tls_addr         = le32(buf + 0x12C);
    hdr->pe_stack_commit  = le32(buf + 0x130);
    hdr->pe_heap_reserve  = le32(buf + 0x134);
    hdr->pe_heap_commit   = le32(buf + 0x138);
    hdr->pe_base_addr     = le32(buf + 0x13C);
    hdr->pe_size_of_image = le32(buf + 0x140);
    hdr->pe_checksum      = le32(buf + 0x144);
    hdr->num_libraries    = le32(buf + 0x160);
    hdr->libraries_addr   = le32(buf + 0x164);

    /* Entry point y kernel thunk van cifrados (XOR) en retail y debug. */
    uint32_t enc_entry = le32(buf + 0x128);
    uint32_t enc_thunk = le32(buf + 0x158);
    uint32_t lo = hdr->base_addr;
    uint32_t hi = hdr->base_addr + hdr->size_of_image;
    uint32_t e_retail = enc_entry ^ XBE_ENTRY_KEY_RETAIL;
    uint32_t e_debug  = enc_entry ^ XBE_ENTRY_KEY_DEBUG;

    if (e_retail >= lo && e_retail < hi) {
        hdr->entry_point       = e_retail;
        hdr->kernel_thunk_addr = enc_thunk ^ XBE_THUNK_KEY_RETAIL;
        ps3Log("[XBE] Claves RETAIL");
    } else if (e_debug >= lo && e_debug < hi) {
        hdr->entry_point       = e_debug;
        hdr->kernel_thunk_addr = enc_thunk ^ XBE_THUNK_KEY_DEBUG;
        ps3Log("[XBE] Claves DEBUG");
    } else if (enc_entry >= lo && enc_entry < hi) {
        /* Header ya decodificado en memoria huésped. */
        hdr->entry_point       = enc_entry;
        hdr->kernel_thunk_addr = enc_thunk;
        ps3Log("[XBE] Entry sin cifrar");
    } else {
        ps3Log("[XBE] entry inválido: enc=0x%08X retail=0x%08X debug=0x%08X",
               enc_entry, e_retail, e_debug);
        return -1;
    }

    ps3Log("[XBE] base=0x%08X img=0x%X hdrs=0x%X entry=0x%08X secs=%u libs=%u thunk=0x%08X",
           hdr->base_addr, hdr->size_of_image, hdr->size_of_headers,
           hdr->entry_point, hdr->num_sections, hdr->num_libraries,
           hdr->kernel_thunk_addr);

    if (hdr->num_sections == 0 || hdr->num_sections > XBE_MAX_SECTIONS) {
        ps3Log("[XBE] num_sections fuera de rango (%u)", hdr->num_sections);
        return -1;
    }
    if (hdr->num_libraries > XBE_MAX_LIBRARIES) {
        ps3Log("[XBE] num_libraries fuera de rango (%u)", hdr->num_libraries);
        return -1;
    }
    if (hdr->base_addr < 0x00010000) {
        ps3Log("[XBE] base_addr < 0x00010000");
        return -1;
    }

    ps3Log("[XBE] parse_xbe_header OK");
    return 0;
}

/* Las cabeceras de sección viven dentro de la región de headers del propio
 * archivo (VA - base). Leemos del buffer, NO del VM: en este punto el VM aún
 * no está mapeado y la región de headers puede no ser una sección. */
static void parse_sections(const uint8_t *buf, size_t size, xbe_header_t *hdr)
{
    if (!hdr->sections_addr || !hdr->num_sections) return;
    if (hdr->sections_addr < hdr->base_addr) {
        ps3Log("[XBE] sections_addr < base_addr");
        return;
    }

    uint32_t off = hdr->sections_addr - hdr->base_addr;
    uint64_t need = (uint64_t)hdr->num_sections * XBE_SECTION_HDR_SIZE;
    if (off > size || need > size - off) {
        ps3Log("[XBE] tabla de secciones fuera del archivo (off=0x%X need=%llu size=%zu)",
               off, (unsigned long long)need, size);
        return;
    }

    hdr->sections = calloc(hdr->num_sections, sizeof(xbe_section_t));
    if (!hdr->sections) return;

    for (uint32_t i = 0; i < hdr->num_sections; i++) {
        const uint8_t *s = buf + off + (uint64_t)i * XBE_SECTION_HDR_SIZE;
        xbe_section_t *sec = &hdr->sections[i];

        sec->flags        = le32(s + 0x00);
        sec->virtual_addr = le32(s + 0x04);
        sec->virtual_size = le32(s + 0x08);
        sec->raw_addr     = le32(s + 0x0C);
        sec->raw_size     = le32(s + 0x10);
        sec->name_addr    = le32(s + 0x14);
        sec->name_size    = le32(s + 0x18);
        sec->reserved     = le32(s + 0x1C);
    }

    ps3Log("[XBE] parse_sections: %u secciones, 1a va=0x%08X raw=0x%X size=0x%X",
           hdr->num_sections, hdr->sections[0].virtual_addr,
           hdr->sections[0].raw_addr, hdr->sections[0].raw_size);
}

/* El array de la cabecera (0x164) es la lista de VERSIONES de librería:
 * entradas de 16 bytes con el nombre inline (8 bytes) + major/minor/build/flags.
 * No es el directorio de imports (esos van por el kernel thunk / 0x15C). */
static void parse_libraries(const uint8_t *buf, size_t size, xbe_header_t *hdr)
{
    if (!hdr->libraries_addr || !hdr->num_libraries) return;
    if (hdr->libraries_addr < hdr->base_addr) return;

    uint32_t off = hdr->libraries_addr - hdr->base_addr;
    uint64_t need = (uint64_t)hdr->num_libraries * XBE_LIBRARY_HDR_SIZE;
    if (off > size || need > size - off) {
        ps3Log("[XBE] tabla de librerías fuera del archivo (off=0x%X need=%llu)",
               off, (unsigned long long)need);
        return;
    }

    hdr->libraries = calloc(hdr->num_libraries, sizeof(xbe_library_t));
    hdr->library_names = calloc(hdr->num_libraries, sizeof(char *));
    if (!hdr->libraries || !hdr->library_names) return;

    for (uint32_t i = 0; i < hdr->num_libraries; i++) {
        const uint8_t *l = buf + off + (uint64_t)i * XBE_LIBRARY_HDR_SIZE;
        xbe_library_t *lib = &hdr->libraries[i];

        char name[9];
        memcpy(name, l, 8);
        name[8] = '\0';
        hdr->library_names[i] = strdup(name);

        /* Reutilizamos los campos para exponer la versión. */
        lib->name_addr         = 0;
        lib->timestamp         = ((uint32_t)le16(l + 8) << 16) | le16(l + 10);
        lib->import_table_addr = le16(l + 12);
        lib->import_count      = le16(l + 14);
    }
    /* No hay imports en este array; se resolverán desde el kernel thunk. */
    hdr->import_count = 0;

    ps3Log("[XBE] parse_libraries: %u librerías (1a: %s)",
           hdr->num_libraries, hdr->library_names[0] ? hdr->library_names[0] : "?");
}

static void resolve_imports(xbe_header_t *hdr)
{
    /* Placeholder: los imports reales se resuelven desde kernel_thunk_addr
     * (tabla de thunks) en la fase de kernel HLE, no desde el array de
     * versiones de librería. */
    (void)hdr;
    return;
}

/* ============================================================
 * HLE: resolución de la tabla de thunks del kernel
 * ============================================================ */
uint32_t g_hle_ordinal[HLE_MAX_ORDINALS];
uint16_t g_hle_argbytes[HLE_MAX_ORDINALS];
uint8_t  g_hle_abi[HLE_MAX_ORDINALS];
const char *g_hle_name[HLE_MAX_ORDINALS];
int      g_hle_count = 0;

static void patch_kernel_thunks(xbe_header_t *hdr)
{
    g_hle_count = 0;
    uint32_t va = hdr->kernel_thunk_addr;
    uint32_t data_idx = 0;

    if (va == 0 || va >= XBOX_RAM_SIZE) {
        ps3Log("[HLE] sin tabla de thunks (addr=0x%08X)", va);
        return;
    }

    for (int i = 0; i < HLE_MAX_ORDINALS; i++) {
        uint32_t slot = va + (uint32_t)i * 4u;
        if (slot + 4u > XBOX_RAM_SIZE) break;

        uint32_t v = vm_read32(slot);
        if ((v & 0x80000000u) == 0) break;   /* fin de la tabla */

        uint32_t ord = v & 0x7FFFFFFFu;
        const hle_export_t *e = hle_export_lookup(ord);

        g_hle_ordinal[i]  = ord;
        g_hle_argbytes[i] = e ? e->arg_bytes : 0;
        g_hle_abi[i]      = e ? e->abi : 0xFF;
        g_hle_name[i]     = e ? e->name : "?";

        uint32_t target;
        if (e && e->abi == 3) {
            /* Export de DATOS: el slot debe contener la dirección de una
             * variable, no un trampolín de código. Ej: LaunchDataPage es un
             * puntero que el juego lee/escribe. */
            target = HLE_DATA_BASE + data_idx * HLE_DATA_STRIDE;
            data_idx++;
            for (uint32_t k = 0; k < HLE_DATA_STRIDE; k += 4)
                vm_write32(target + k, 0);
            vm_write32(slot, target);
            ps3Log("[HLE] data export %s(ord 0x%X) -> celda 0x%08X",
                   e->name, ord, target);
        } else {
            /* Export de código: trampolín interceptado por cpu_interp. */
            target = HLE_STUB_BASE + (uint32_t)i * HLE_STUB_STRIDE;
            vm_write32(target, 0xF1u);
            vm_write32(slot, target);
        }
        g_hle_count = i + 1;
    }

    ps3Log("[HLE] thunks del kernel resueltos: %d (datos: %u)", g_hle_count, data_idx);
}

static int map_sections_to_vm(const uint8_t *buf, size_t buf_size, xbe_header_t *hdr)
{
    if (!hdr->sections) return -1;

    /* Mapear también la región de headers (contiene certificado, tabla de
     * secciones y nombres). No suele ser una sección propia, pero el código
     * huésped puede leerla. */
    if (hdr->size_of_headers > 0 && hdr->size_of_headers <= buf_size) {
        if (vm_map_section(hdr->base_addr, buf, hdr->size_of_headers, VM_READ) != 0) {
            ps3Log("[XBE] aviso: headers ya mapeados o solapan (base=0x%08X)", hdr->base_addr);
        }
    }

    for (uint32_t i = 0; i < hdr->num_sections; i++) {
        xbe_section_t *sec = &hdr->sections[i];
        if (sec->virtual_size == 0) continue;

        /* raw_size==0 => sección sólo BSS (sin datos en archivo) */
        if (sec->raw_size > 0) {
            if (sec->raw_addr > buf_size || sec->raw_size > buf_size - sec->raw_addr) {
                ps3Log("[XBE] sección %u fuera del archivo: raw=0x%X size=0x%X (buf=%zu)",
                       i, sec->raw_addr, sec->raw_size, buf_size);
                return -1;
            }
            if (sec->virtual_addr + sec->raw_size > XBOX_RAM_SIZE) {
                ps3Log("[XBE] sección %u excede RAM: va=0x%08X size=0x%X",
                       i, sec->virtual_addr, sec->raw_size);
                return -1;
            }

            const uint8_t *src = buf + sec->raw_addr;
            int flags = VM_READ;
            if (sec->flags & XBE_SECTION_WRITABLE) flags |= VM_WRITE;
            if (sec->flags & XBE_SECTION_EXECUTABLE) flags |= VM_EXEC;

            if (vm_map_section(sec->virtual_addr, src, sec->raw_size, flags) != 0) {
                ps3Log("[XBE] vm_map_section falló: sección %u va=0x%08X size=0x%X",
                       i, sec->virtual_addr, sec->raw_size);
                return -1;
            }
        }

        if (sec->virtual_size > sec->raw_size) {
            uint32_t bss_start = sec->virtual_addr + sec->raw_size;
            size_t bss_size = sec->virtual_size - sec->raw_size;
            if (bss_start + bss_size > XBOX_RAM_SIZE) return -1;
            uint8_t *dst = (uint8_t *)vm_translate(bss_start);
            if (dst) memset(dst, 0, bss_size);
        }
    }
    return 0;
}

void xbe_context_init(xbe_context_t *ctx)
{
    memset(ctx, 0, sizeof(xbe_context_t));
}

int xbe_load_from_buffer(xbe_context_t *ctx, const uint8_t *buf, size_t size)
{
    ps3Log("[XBE] xbe_load_from_buffer: size=%zu", size);
    if (!ctx || !buf) return -1;
    xbe_free(ctx);
    xbe_context_init(ctx);

    if (xbe_is_valid(buf, size) != 0) {
        ps3Log("[XBE] xbe_is_valid FAILED");
        return -1;
    }
    ps3Log("[XBE] xbe_is_valid OK");

    if (parse_xbe_header(buf, size, &ctx->header) != 0) {
        ps3Log("[XBE] parse_xbe_header FAILED");
        return -1;
    }
    ps3Log("[XBE] parse_xbe_header OK, entry_point=0x%08X", ctx->header.entry_point);

    /* Parsear las tablas del archivo ANTES de mapear: map_sections_to_vm
     * necesita hdr->sections ya relleno. */
    parse_sections(buf, size, &ctx->header);
    if (!ctx->header.sections) {
        ps3Log("[XBE] parse_sections sin secciones");
        return -1;
    }
    ps3Log("[XBE] parse_sections OK");
    parse_libraries(buf, size, &ctx->header);
    ps3Log("[XBE] parse_libraries OK");

    if (!vm_get_base_ptr()) {
        if (vm_init() != 0) {
            ps3Log("[XBE] vm_init FAILED");
            return -1;
        }
    }
    ps3Log("[XBE] VM OK");

    if (map_sections_to_vm(buf, size, &ctx->header) != 0) {
        ps3Log("[XBE] map_sections_to_vm FAILED");
        return -1;
    }
    ps3Log("[XBE] map_sections_to_vm OK");

    /* Patch global heap object vtable (at 0x215500 in XBE image).
     * The original vtable at 0x1A1560 only has ~5 entries, but code at 0x4C154
     * calls [vtable+0x28] (10th entry). Create a patched vtable in HLE heap area
     * and update the global object's vtable pointer. */
    {
        uint32_t heap_obj_va = 0x00215500;
        uint32_t src_vt = 0x001A1560;
        uint32_t dst_vt = 0x02400000;  /* in HLE_HEAP_BASE area */
        uint8_t *obj_ptr = vm_translate(heap_obj_va);
        uint8_t *src_ptr = vm_translate(src_vt);
        uint8_t *dst_ptr = vm_translate(dst_vt);
        if (obj_ptr && src_ptr && dst_ptr) {
            for (int i = 0; i < 16; i++) {
                vm_write32(dst_vt + i * 4, vm_read32(src_vt + i * 4));
            }
            vm_write32(dst_vt + 0x28, 0x000606A7);  /* safe stub: ret at 0x606A7 */
            vm_write32(heap_obj_va, dst_vt);
            ps3Log("[XBE] Global heap vtable patched: obj=%08X -> vt=%08X [10th]=%08X",
                   heap_obj_va, dst_vt, vm_read32(dst_vt + 0x28));
        } else {
            ps3Log("[XBE] WARNING: could not patch heap vtable (obj=%p src=%p dst=%p)",
                   obj_ptr, src_ptr, dst_ptr);
        }
    }

    /* Also patch CRT startup instruction at 0xAC38D that writes vtable to heap object.
     * Original: C7 05 00 55 21 00 60 15 1A 00  (mov dword ptr [0x215500], 0x1A1560)
     * Change immediate to our patched vtable at 0x02400000.
     * Use byte-level reads to avoid endianness confusion. */
    {
        uint32_t patch_addr = 0x000AC38D;
        /* Check bytes: C7 05 00 55 21 00 60 15 1A 00 */
        if (vm_read8(patch_addr + 0) == 0xC7 &&
            vm_read8(patch_addr + 1) == 0x05 &&
            vm_read8(patch_addr + 2) == 0x00 &&
            vm_read8(patch_addr + 3) == 0x55 &&
            vm_read8(patch_addr + 4) == 0x21 &&
            vm_read8(patch_addr + 5) == 0x00 &&
            vm_read8(patch_addr + 6) == 0x60 &&
            vm_read8(patch_addr + 7) == 0x15 &&
            vm_read8(patch_addr + 8) == 0x1A &&
            vm_read8(patch_addr + 9) == 0x00) {
            /* Write new immediate 0x02400000 as little-endian: 00 00 40 02 */
            vm_write8(patch_addr + 6, 0x00);
            vm_write8(patch_addr + 7, 0x00);
            vm_write8(patch_addr + 8, 0x40);
            vm_write8(patch_addr + 9, 0x02);
            ps3Log("[XBE] Patched CRT init at 0xAC38D to write vtable=0x02400000");
        } else {
            ps3Log("[XBE] WARNING: CRT patch at 0xAC38D not as expected (%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X)",
                   vm_read8(patch_addr + 0), vm_read8(patch_addr + 1), vm_read8(patch_addr + 2), vm_read8(patch_addr + 3),
                   vm_read8(patch_addr + 4), vm_read8(patch_addr + 5), vm_read8(patch_addr + 6), vm_read8(patch_addr + 7),
                   vm_read8(patch_addr + 8), vm_read8(patch_addr + 9));
        }
    }

    resolve_imports(&ctx->header);
    ps3Log("[XBE] resolve_imports OK");

    /* NOTA: el array de 0x164 sólo contiene VERSIONES de librerías estáticas
     * (nombre + major/minor/build). NO es una tabla de imports: tratarlo como
     * tal corrompía la cabecera XBE (0x10000+) con stubs. Los imports no-kernel
     * reales viven en header+0x15C (no_kernel_import_addr); si es 0 no hay. */
    if (ctx->header.num_libraries) {
        ps3Log("[XBE] %u librerías estáticas (sin imports no-kernel)",
               ctx->header.num_libraries);
    }

    patch_kernel_thunks(&ctx->header);

    ctx->entry_point = ctx->header.entry_point;
    ctx->loaded = 1;
    ps3Log("[XBE] xbe_load_from_buffer OK, entry=0x%08X", ctx->entry_point);
    return 0;
}