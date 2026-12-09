#include "game_info.h"
#include "vm_ps3.h"
#include "xbe_ps3.h"
#include "ps3_log.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <unistd.h>
#include <stdbool.h>

game_info_t g_selected_game = {0};
game_ui_state_t g_game_ui_state = GAME_LIST;

/* Extract game info from XBE header */
static int game_info_from_xbe(const char *xbe_path, game_info_t *info) {
    FILE *f = fopen(xbe_path, "rb");
    if (!f) return -1;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    uint8_t *buf = malloc(sz);
    if (!buf) { fclose(f); return -1; }
    if (fread(buf, 1, sz, f) != (size_t)sz) { free(buf); fclose(f); return -1; }
    fclose(f);

    uint32_t magic = *(uint32_t*)buf;
    if (magic != 0x48454258) { free(buf); return -1; }

    uint32_t cert_addr = *(uint32_t*)(buf + 0x184);
    uint32_t cert_size = *(uint32_t*)(buf + 0x188);

    if (cert_addr && cert_size > 0 && cert_size <= sz) {
        uint8_t *cert = buf + cert_addr;

        /* Title at offset 0x40 (UTF-16) */
        uint16_t *title_utf16 = (uint16_t*)(cert + 0x40);
        char title[128] = {0};
        for (int i = 0; i < 63 && title_utf16[i]; i++) {
            if (title_utf16[i] < 128) title[i] = (char)title_utf16[i];
        }
        strncpy(info->title, title, MAX_TITLE_LEN - 1);

        /* Publisher at 0x140 */
        uint16_t *pub_utf16 = (uint16_t*)(cert + 0x140);
        char publisher[128] = {0};
        for (int i = 0; i < 63 && pub_utf16[i]; i++) {
            if (pub_utf16[i] < 128) publisher[i] = (char)pub_utf16[i];
        }
        strncpy(info->publisher, publisher, MAX_TITLE_LEN - 1);

        /* Developer at 0x240 */
        uint16_t *dev_utf16 = (uint16_t*)(cert + 0x240);
        char developer[128] = {0};
        for (int i = 0; i < 63 && dev_utf16[i]; i++) {
            if (dev_utf16[i] < 128) developer[i] = (char)dev_utf16[i];
        }
        strncpy(info->developer, developer, MAX_TITLE_LEN - 1);

        /* Genre at 0x340 */
        uint16_t *genre_utf16 = (uint16_t*)(cert + 0x340);
        char genre[64] = {0};
        for (int i = 0; i < 31 && genre_utf16[i]; i++) {
            if (genre_utf16[i] < 128) genre[i] = (char)genre_utf16[i];
        }
        strncpy(info->genre, genre, MAX_GENRE_LEN - 1);

        /* Release date at 0x3C0 */
        uint32_t release = *(uint32_t*)(cert + 0x3C0);
        if (release) {
            int year = (release >> 16) & 0xFFFF;
            int month = (release >> 8) & 0xFF;
            int day = release & 0xFF;
            snprintf(info->release_year, 8, "%04d-%02d-%02d", year, month, day);
        }
    }

    free(buf);
    return 0;
}

int game_info_load_from_xbe(const char *xbe_path, game_info_t *info) {
    memset(info, 0, sizeof(game_info_t));
    strncpy(info->path, xbe_path, MAX_PATH_LEN - 1);
    info->is_xbe = true;
    info->is_xiso = false;

    FILE *f = fopen(xbe_path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        info->size_bytes = ftell(f);
        fclose(f);
    }

    return game_info_from_xbe(xbe_path, info);
}

int game_info_load_from_xiso(const char *xiso_path, game_info_t *info) {
    memset(info, 0, sizeof(game_info_t));
    strncpy(info->path, xiso_path, MAX_PATH_LEN - 1);
    info->is_xiso = true;
    info->is_xbe = false;

    FILE *f = fopen(xiso_path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        info->size_bytes = ftell(f);
        fclose(f);
    }

    char temp_xbe[1024];
    snprintf(temp_xbe, sizeof(temp_xbe), "/tmp/xbe_extract_%d.xbe", getpid());

    if (xdvdfs_extract_default_xbe_to_file(xiso_path, temp_xbe) == 0) {
        if (game_info_from_xbe(temp_xbe, info) == 0) {
            info->is_xiso = true;
            unlink(temp_xbe);
            return 0;
        }
        unlink(temp_xbe);
    }

    const char *fname = strrchr(xiso_path, '/');
    fname = fname ? fname + 1 : xiso_path;
    char *dot = strrchr(fname, '.');
    if (dot) *dot = '\0';
    strncpy(info->title, fname, MAX_TITLE_LEN - 1);

    return 0;
}

int game_info_load(const char *path, game_info_t *info) {
    if (!path || !info) return -1;

    const char *ext = strrchr(path, '.');
    if (ext && strcasecmp(ext, ".xbe") == 0) {
        return game_info_load_from_xbe(path, info);
    } else if (ext && (strcasecmp(ext, ".iso") == 0 || strcasecmp(ext, ".xiso") == 0)) {
        return game_info_load_from_xiso(path, info);
    }

    if (game_info_load_from_xbe(path, info) == 0) return 0;
    return game_info_load_from_xiso(path, info);
}