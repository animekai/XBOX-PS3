#ifndef GAME_INFO_H
#define GAME_INFO_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define MAX_GAMES 256
#define MAX_PATH_LEN 1024
#define MAX_TITLE_LEN 128
#define MAX_GENRE_LEN 64
#define MAX_DESC_LEN 512
#define MAX_COVER_PATH 256

typedef struct {
    char path[MAX_PATH_LEN];
    char title[MAX_TITLE_LEN];
    char genre[MAX_GENRE_LEN];
    char developer[MAX_TITLE_LEN];
    char publisher[MAX_TITLE_LEN];
    char release_year[8];
    char description[MAX_DESC_LEN];
    char cover_path[MAX_COVER_PATH];
    uint64_t size_bytes;
    bool is_xiso;
    bool is_xbe;
    bool has_cover;
} game_info_t;

#ifdef __cplusplus
extern "C" {
#endif

/* Game info functions */
int game_info_load(const char *path, game_info_t *info);
int game_info_load_from_xbe(const char *xbe_path, game_info_t *info);
int game_info_load_from_xiso(const char *xiso_path, game_info_t *info);

#ifdef __cplusplus
}
#endif

/* Game info display state */
typedef enum {
    GAME_LIST = 0,
    GAME_INFO_SCREEN = 1,
    GAME_LOADING = 2
} game_ui_state_t;

extern game_info_t g_selected_game;
extern game_ui_state_t g_game_ui_state;

#endif /* GAME_INFO_H */