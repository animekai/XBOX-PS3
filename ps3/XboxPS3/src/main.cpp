/*
 * XboxPS3 - dashboard GCM/RSX (Fase 0)
 * Interfaz limpia inspirada en el dashboard de xbased:
 *   Dashboard / Games / Memory / Settings / Online / About
 *
 * No contiene ningun nucleo de emulacion: el core Xbox se anadira en la
 * Fase 1. La salida de emergencia es START + SELECT en cualquier pantalla.
 */
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cstdarg>
#include <cmath>
#include <ctime>
#include <malloc.h>
#include <unistd.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <sys/stat.h>
#include <io/pad.h>
#include <rsx/rsx.h>
#include <rsx/gcm_sys.h>

#include "ps3_log.h"
#include "xbox_core.h"
#include "xbe_ps3.h"

#ifndef PKG_BUILD_STAMP
#define PKG_BUILD_STAMP "v0.1 (dev)"
#endif
#ifndef PKG_FILE_NAME
#define PKG_FILE_NAME "XboxPS3_v0.1.pkg"
#endif

/* ============================================================
 * CONSTANTES Y TEMA XBOX
 * ============================================================ */
static const int FB_W = 1280, FB_H = 720, FB_PITCH = 1280;

#define COL_BG      0xFF07100A   /* fondo casi negro con tinte verde */
#define COL_BG2     0xFF0C1A0D
#define COL_PANEL   0xFF122412
#define COL_PANEL2  0xFF173017
#define COL_BORDER  0xFF2C5A2C
#define COL_GREEN   0xFF107C10   /* verde Xbox clasico */
#define COL_LIME    0xFF8DC63F   /* verde Xbox 360 */
#define COL_TEXT    0xFFE9F5E9
#define COL_DIM     0xFF9DB89D
#define COL_MUTED   0xFF6E876E
#define COL_GOLD    0xFFFFD24A
#define COL_RED     0xFFFF4B5C
#define COL_CYAN    0xFF5BD6E8

/* ============================================================
 * FUENTE BITMAP 5x7 (copia EXACTA de SaturnPS3 indices 0-39, que funciona en BE)
 * 0-9: digitos, 10-35: A-Z, 36: ':', 37: '-', 38: '+', 39: espacio/default
 * añadidos 40-45: '/', '.', '_', '(', ')', '='
 * ============================================================ */
static const uint8_t F57[46][5] = {
    /* 0-9 */
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},
    /* A-P (10-25) */
    {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},
    {0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},
    {0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},
    /* Q-Z (26-35) */
    {0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
    /* 36 ':' (copia exacta Saturn) */ {0x00,0x36,0x36,0x00,0x00},
    /* 37 '-' (copia exacta Saturn) */ {0x08,0x08,0x08,0x08,0x08},
    /* 38 '+' (copia exacta Saturn) */ {0x08,0x1C,0x3E,0x1C,0x08},
    /* 39 espacio/default (copia exacta Saturn) */ {0x00,0x00,0x00,0x00,0x00},
    /* 40 '/' */ {0x20,0x10,0x08,0x04,0x02},
    /* 41 '.' */ {0x00,0x60,0x60,0x00,0x00},
    /* 42 '_' */ {0x40,0x40,0x40,0x40,0x40},
    /* 43 '(' */ {0x00,0x1C,0x22,0x41,0x00},
    /* 44 ')' */ {0x00,0x41,0x22,0x1C,0x00},
    /* 45 '=' */ {0x14,0x14,0x14,0x14,0x14}
};
static int gi(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return 10 + c - 'A';
    if (c >= 'a' && c <= 'z') return 10 + c - 'a';
    if (c == ':') return 36;
    if (c == '-') return 37;
    if (c == '+') return 38;
    if (c == '/') return 40;
    if (c == '.') return 41;
    if (c == '_') return 42;
    if (c == '(') return 43;
    if (c == ')') return 44;
    if (c == '=') return 45;
    return 39;
}

static void rect(uint32_t *fb, int x, int y, int w, int h, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > FB_W ? FB_W : x + w;
    int y1 = y + h > FB_H ? FB_H : y + h;
    for (int j = y0; j < y1; j++) {
        uint32_t *row = fb + j * FB_PITCH;
        for (int i = x0; i < x1; i++) row[i] = col;
    }
}

static void txt(uint32_t *fb, uint32_t col, int x, int y, int s, const char *t) {
    for (int i = 0; t[i]; i++) {
        int g = gi(t[i]);
        for (int c = 0; c < 5; c++) for (int w = 0; w < 7; w++)
            if (F57[g][c] & (1 << w))
                rect(fb, x + (i * 6 + c) * s, y + w * s, s, s, col);
    }
}

static int text_width(const char *t, int s) {
    return (int)strlen(t) * 6 * s;
}

static void txt_center(uint32_t *fb, uint32_t col, int cx, int y, int s, const char *t) {
    txt(fb, col, cx - text_width(t, s) / 2, y, s, t);
}

static void txtf(uint32_t *fb, uint32_t col, int x, int y, int s, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    txt(fb, col, x, y, s, buf);
}

static void line(uint32_t *fb, int x0, int y0, int x1, int y1, int t, uint32_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        rect(fb, x0 - t / 2, y0 - t / 2, t, t, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Logotipo de Xbox: esfera verde con la X recortada. Sustituye al corazon
 * como indicador visual de que el dashboard sigue vivo. */
static void xbox_logo(uint32_t *fb, int cx, int cy, int r,
                      uint32_t sph, uint32_t hi, uint32_t bg) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)(sqrtf((float)(r * r - dy * dy)));
        uint32_t col = (dy < -r / 3) ? hi : sph;
        rect(fb, cx - dx, cy + dy, dx * 2 + 1, 1, col);
    }
    int t = r / 3;
    if (t < 2) t = 2;
    int d = (r * 7) / 10;
    line(fb, cx - d, cy - d, cx + d, cy + d, t, bg);
    line(fb, cx - d, cy + d, cx + d, cy - d, t, bg);
}

static void panel(uint32_t *fb, int x, int y, int w, int h, uint32_t fill, uint32_t border) {
    rect(fb, x, y, w, h, border);
    rect(fb, x + 2, y + 2, w - 4, h - 4, fill);
}

/* ============================================================
 * ESTADO
 * ============================================================ */
struct Game {
    char name[96];
    char path[384];
    char kind[8];
    unsigned long long size;
};

static Game g_games[128];
static int g_ngames = 0;
static int g_gamesel = 0;
static int g_tab = 0;          /* 0 Dashboard, 1 Games, 2 Memory, 3 Settings, 4 Online, 5 About */
static bool g_detail = false;
static int g_settingsel = 0;
static bool g_show_fps = true;
static bool g_vsync = true;
static char g_toast[160] = {0};
static time_t g_toast_until = 0;

/* ============================================================
 * EMULACION - Fase 1
 * ============================================================ */
static xbox_core_t *g_core = NULL;
static bool g_emulating = false;
static bool g_fake_boot = false;     /* Modo fake boot: simula éxito sin ejecutar CPU real */
static bool g_safe_mode = false;     /* Modo seguro: evita CPU real, usa fake boot */
static xbox_frame_t g_frame;
static xbox_input_t g_input;
static uint32_t g_emu_frames = 0;
static uint64_t g_emu_start_us = 0;

/* NV2A flip handling (defined in vm_ps3.c) */
extern volatile int g_nv2a_flip_pending;
extern volatile uint32_t g_nv2a_flip_addr;

/* Pad state global (para acceso desde emu_run_frame) */
static padInfo g_pinfo;
static padData g_pdata;

/* NV2A clear color (updated by VM MMIO handler) */
extern uint32_t g_nv2a_clear_color;

/* NV2A set core for pushbuffer decode */
extern "C" void nv2a_set_core(xbox_core_t *core);

static void emu_init(void) {
    if (g_core) return;
    xbox_core_config_t cfg = {0};
    cfg.ram_size = 64 * 1024 * 1024;
    cfg.enable_trace = 0;
    cfg.max_cycles_per_frame = 2000000;
    g_core = xbox_core_create(&cfg);
    if (g_core) nv2a_set_core(g_core);
    if (!g_core) {
        ps3Log("[EMU] ERROR: xbox_core_create failed");
    } else {
        ps3Log("[EMU] Core creado OK");
    }
}

static void emu_shutdown(void) {
    if (g_core) {
        xbox_core_destroy(g_core);
        g_core = NULL;
        ps3Log("[EMU] Core destruido");
    }
    g_emulating = false;
}

static int emu_load_game(const char *path) {
    ps3Log("[EMU] === INICIO CARGA JUEGO ===");
    ps3LogFlush();
    
    /* Siempre destruir core anterior antes de cargar uno nuevo */
    if (g_core) {
        emu_shutdown();
    }
    
    ps3Log("[EMU] Inicializando core...");
    ps3LogFlush();
    emu_init();
    
    if (!g_core) {
        ps3Log("[EMU] ERROR: g_core es NULL tras emu_init");
        ps3LogFlush();
        return -1;
    }
    
    ps3Log("[EMU] Cargando XBE: %s", path);
    ps3LogFlush();
    
    int ret = xbox_core_load_xbe(g_core, path);
    ps3Log("[EMU] xbox_core_load_xbe retorno: %d", ret);
    ps3LogFlush();
    
    if (ret != 0) {
        ps3Log("[EMU] ERROR: xbox_core_load_xbe failed: %d", ret);
        ps3LogFlush();
        return ret;
    }
    
    uint32_t entry = xbox_core_get_entry_point(g_core);
    ps3Log("[EMU] XBE cargado OK, entry=0x%08X", entry);
    ps3LogFlush();
    
    ps3Log("[EMU] === CARGA COMPLETADA ===");
    ps3LogFlush();
    return 0;
}

static void emu_run_frame(void) {
    if (!g_core || !g_emulating) return;
    
    /* R3+L3 SIEMPRE sale al dashboard (garantizado) */
    if (g_pdata.BTN_L3 && g_pdata.BTN_R3) {
        ps3Log("[EMU] Salida dashboard R3+L3");
        ps3LogFlush();
        emu_shutdown();
        return;
    }
    
    /* START+SELECT SIEMPRE sale del modo emulación (garantizado) */
    if (g_pdata.BTN_SELECT && g_pdata.BTN_START) {
        ps3Log("[EMU] Salida de emergencia START+SELECT");
        ps3LogFlush();
        emu_shutdown();
        return;
    }
    
    /* L2+R2 = Toggle safe mode (fake boot) */
    static bool prev_l2r2 = false;
    bool cur_l2r2 = (g_pdata.BTN_L2 && g_pdata.BTN_R2);
    if (cur_l2r2 && !prev_l2r2) {
        g_safe_mode = !g_safe_mode;
        g_fake_boot = g_safe_mode;
        ps3Log("[TELEMETRY] L2+R2 pressed -> Safe mode: %s (fake boot: %s)", g_safe_mode ? "ON" : "OFF", g_fake_boot ? "ON" : "OFF");
        ps3LogFlush();
    }
    prev_l2r2 = cur_l2r2;
    
    /* O (Circle) = salir de emulación si está en modo fake boot */
    if (g_fake_boot && g_pdata.BTN_CIRCLE) {
        ps3Log("[TELEMETRY] Circle pressed in fake boot -> exit");
        ps3LogFlush();
        emu_shutdown();
        return;
    }
    
    /* Track button presses for telemetry */
    static uint32_t prev_buttons = 0;
    uint32_t cur_buttons = 0;
    if (g_pdata.BTN_UP)       cur_buttons |= 1u << 0;
    if (g_pdata.BTN_DOWN)     cur_buttons |= 1u << 1;
    if (g_pdata.BTN_LEFT)     cur_buttons |= 1u << 2;
    if (g_pdata.BTN_RIGHT)    cur_buttons |= 1u << 3;
    if (g_pdata.BTN_CROSS)    cur_buttons |= 1u << 4;
    if (g_pdata.BTN_CIRCLE)   cur_buttons |= 1u << 5;
    if (g_pdata.BTN_TRIANGLE) cur_buttons |= 1u << 6;
    if (g_pdata.BTN_SQUARE)   cur_buttons |= 1u << 7;
    if (g_pdata.BTN_L1)       cur_buttons |= 1u << 8;
    if (g_pdata.BTN_R1)       cur_buttons |= 1u << 9;
    if (g_pdata.BTN_START)    cur_buttons |= 1u << 10;
    if (g_pdata.BTN_SELECT)   cur_buttons |= 1u << 11;
    if (g_pdata.BTN_L2)       cur_buttons |= 1u << 12;
    if (g_pdata.BTN_R2)       cur_buttons |= 1u << 13;
    if (g_pdata.BTN_L3)       cur_buttons |= 1u << 14;
    if (g_pdata.BTN_R3)       cur_buttons |= 1u << 15;
    
    uint32_t press = cur_buttons & ~prev_buttons;
    uint32_t release = prev_buttons & ~cur_buttons;
    if (press) {
        ps3Log("[TELEMETRY] Press: 0x%04X (UP=%d DOWN=%d LEFT=%d RIGHT=%d CROSS=%d CIRCLE=%d TRI=%d SQ=%d L1=%d R1=%d START=%d SEL=%d L2=%d R2=%d L3=%d R3=%d)",
               press,
               press & 1, press & 2, press & 4, press & 8, press & 16, press & 32, press & 64, press & 128,
               press & 256, press & 512, press & 1024, press & 2048, press & 4096, press & 8192, press & 16384, press & 32768);
        ps3LogFlush();
    }
    if (release) {
        ps3Log("[TELEMETRY] Release: 0x%04X", release);
        ps3LogFlush();
    }
    prev_buttons = cur_buttons;
    
    /* Mapear input PS3 -> Xbox */
    g_input.buttons = 0;
    if (g_pdata.BTN_UP)       g_input.buttons |= XBOX_BTN_DPAD_UP;
    if (g_pdata.BTN_DOWN)     g_input.buttons |= XBOX_BTN_DPAD_DOWN;
    if (g_pdata.BTN_LEFT)     g_input.buttons |= XBOX_BTN_DPAD_LEFT;
    if (g_pdata.BTN_RIGHT)    g_input.buttons |= XBOX_BTN_DPAD_RIGHT;
    if (g_pdata.BTN_START)    g_input.buttons |= XBOX_BTN_START;
    if (g_pdata.BTN_SELECT)   g_input.buttons |= XBOX_BTN_BACK;
    if (g_pdata.BTN_L1)       g_input.buttons |= XBOX_BTN_LSHOULDER;
    if (g_pdata.BTN_R1)       g_input.buttons |= XBOX_BTN_RSHOULDER;
    if (g_pdata.BTN_CROSS)    g_input.buttons |= XBOX_BTN_A;
    if (g_pdata.BTN_CIRCLE)   g_input.buttons |= XBOX_BTN_B;
    if (g_pdata.BTN_SQUARE)   g_input.buttons |= XBOX_BTN_X;
    if (g_pdata.BTN_TRIANGLE) g_input.buttons |= XBOX_BTN_Y;
    if (g_pdata.BTN_L2)       g_input.buttons |= 0x00000100;  /* L2 -> White */
    if (g_pdata.BTN_R2)       g_input.buttons |= 0x00000200;  /* R2 -> Black */
    /* Analog sticks */
    g_input.lx = (int16_t)((g_pdata.ANA_L_H - 128) * 256);
    g_input.ly = (int16_t)((g_pdata.ANA_L_V - 128) * 256);
    g_input.rx = (int16_t)((g_pdata.ANA_R_H - 128) * 256);
    g_input.ry = (int16_t)((g_pdata.ANA_R_V - 128) * 256);
    
    xbox_core_set_input(g_core, &g_input);
    
    if (g_fake_boot) {
        /* MODO FAKE BOOT: Simula frame sin ejecutar CPU real */
        static uint32_t fake_frame_counter = 0;
        fake_frame_counter++;
        
        if (fake_frame_counter % 60 == 0) {
            ps3Log("[EMU] [FAKE BOOT] Frame %u simulado (sin CPU real)", fake_frame_counter);
            ps3LogFlush();
        }
        
        /* Simular framebuffer verde simple */
        if (xbox_core_get_framebuffer(g_core, &g_frame) == 0) {
            if (g_frame.framebuffer) {
                for (int y = 0; y < g_frame.height; y++) {
                    uint32_t *row = g_frame.framebuffer + y * (g_frame.pitch / 4);
                    for (int x = 0; x < g_frame.width; x++) {
                        row[x] = 0xFF003300;  /* Verde Xbox */
                    }
                }
            }
        }
        g_emu_frames++;
        return;
    }
    
    /* MODO REAL: Ejecutar CPU con watchdog */
    static uint32_t frame_log_counter = 0;
    if ((frame_log_counter++ % 60) == 0) {
        ps3Log("[EMU] Frame %u: ejecutando CPU real...", g_emu_frames);
        ps3LogFlush();
    }
    
    /* Mapear input PS3 -> Xbox */
    g_input.buttons = 0;
    if (g_pdata.BTN_UP)       g_input.buttons |= XBOX_BTN_DPAD_UP;
    if (g_pdata.BTN_DOWN)     g_input.buttons |= XBOX_BTN_DPAD_DOWN;
    if (g_pdata.BTN_LEFT)     g_input.buttons |= XBOX_BTN_DPAD_LEFT;
    if (g_pdata.BTN_RIGHT)    g_input.buttons |= XBOX_BTN_DPAD_RIGHT;
    if (g_pdata.BTN_START)    g_input.buttons |= XBOX_BTN_START;
    if (g_pdata.BTN_SELECT)   g_input.buttons |= XBOX_BTN_BACK;
    if (g_pdata.BTN_L1)       g_input.buttons |= XBOX_BTN_LSHOULDER;
    if (g_pdata.BTN_R1)       g_input.buttons |= XBOX_BTN_RSHOULDER;
    if (g_pdata.BTN_CROSS)    g_input.buttons |= XBOX_BTN_A;
    if (g_pdata.BTN_CIRCLE)   g_input.buttons |= XBOX_BTN_B;
    if (g_pdata.BTN_SQUARE)   g_input.buttons |= XBOX_BTN_X;
    if (g_pdata.BTN_TRIANGLE) g_input.buttons |= XBOX_BTN_Y;
    if (g_pdata.BTN_L2)       g_input.buttons |= 0x00000100;  /* L2 -> White */
    if (g_pdata.BTN_R2)       g_input.buttons |= 0x00000200;  /* R2 -> Black */
    /* Analog sticks */
    g_input.lx = (int16_t)((g_pdata.ANA_L_H - 128) * 256);
    g_input.ly = (int16_t)((g_pdata.ANA_L_V - 128) * 256);
    g_input.rx = (int16_t)((g_pdata.ANA_R_H - 128) * 256);
    g_input.ry = (int16_t)((g_pdata.ANA_R_V - 128) * 256);
    
    xbox_core_set_input(g_core, &g_input);
    
    /* Si la CPU se detuvo (runaway/halt), congelar la imagen en vez de volver
     * al dashboard: el usuario puede salir con START+SELECT. */
    static int halt_logged = 0;
    if (xbox_core_is_halted(g_core)) {
        if (!halt_logged) {
            halt_logged = 1;
            ps3Log("[EMU] CPU detenida (halt); imagen congelada. START+SELECT para salir.");
            ps3LogFlush();
        }
        return;
    }
    halt_logged = 0;

    /* Ejecutar frame con watchdog */
    static uint32_t run_log_counter = 0;
    int log_this = ((run_log_counter++ % 60) == 0);
    if (log_this) {
        ps3Log("[EMU] Ejecutando frame %u (CPU run)...", g_emu_frames + 1);
        ps3LogFlush();
    }
    
    xbox_core_run_frame(g_core, 2000000);
    
    uint32_t cycles = g_core ? xbox_core_get_cycles(g_core) : 0;
    if (log_this) {
        ps3Log("[EMU] Frame %u completado, ciclos: %u", g_emu_frames + 1, cycles);
        ps3LogFlush();
    }
    
    /* Obtener framebuffer */
    if (xbox_core_get_framebuffer(g_core, &g_frame) == 0) {
        g_emu_frames++;
        if (log_this) {
            ps3Log("[EMU] Framebuffer OK, frames totales: %u", g_emu_frames);
            ps3LogFlush();
        }
    } else {
        ps3Log("[EMU] ERROR: xbox_core_get_framebuffer fallo");
        ps3LogFlush();
    }

    /* NV2A flip handling: clear framebuffer with clear color, then present */
    if (g_nv2a_flip_pending) {
        if (g_frame.framebuffer) {
            uint32_t w = g_frame.width;
            uint32_t h = g_frame.height;
            uint32_t pitch = g_frame.pitch / 4;
            uint32_t clear_c = g_nv2a_clear_color;
            for (uint32_t y = 0; y < h; y++) {
                uint32_t *row = g_frame.framebuffer + y * pitch;
                for (uint32_t x = 0; x < w; x++) row[x] = clear_c;
            }
        }
        ps3Log("[NV2A] FLIP done: cleared %ux%u @ 0x%08X with 0x%08X",
               g_frame.width, g_frame.height, g_nv2a_flip_addr, g_nv2a_clear_color);
        ps3LogFlush();
        g_nv2a_flip_pending = 0;
    }
}

static void emu_blit_to_rsx(uint32_t *fb) {
    if (!g_emulating || !g_frame.framebuffer) return;
    
    /* Escalar 640x480 -> 1280x720 (centrado) */
    int src_w = g_frame.width;
    int src_h = g_frame.height;
    int src_pitch = g_frame.pitch / 4;
    int dst_x = (FB_W - src_w * 2) / 2;  /* 2x scale */
    int dst_y = (FB_H - src_h * 2) / 2;
    
    for (int y = 0; y < src_h; y++) {
        uint32_t *src_row = g_frame.framebuffer + y * src_pitch;
        for (int x = 0; x < src_w; x++) {
            uint32_t px = src_row[x];
            /* 2x2 scale */
            int dx = dst_x + x * 2;
            int dy = dst_y + y * 2;
            if (dx >= 0 && dx + 1 < FB_W && dy >= 0 && dy + 1 < FB_H) {
                fb[dy * FB_PITCH + dx] = px;
                fb[dy * FB_PITCH + dx + 1] = px;
                fb[(dy + 1) * FB_PITCH + dx] = px;
                fb[(dy + 1) * FB_PITCH + dx + 1] = px;
            }
        }
    }
}

static const char *TABS[6] = {"DASHBOARD", "GAMES", "MEMORY", "SETTINGS", "ONLINE", "ABOUT"};

/* Ajustes: sub-pestanas como xbased (Video / Audio / System / Interface) */
static const char *SET_TABS[4] = {"VIDEO", "AUDIO", "SYSTEM", "INTERFACE"};
static int g_settab = 0;
static bool g_anim = true;
static bool g_mute = false;

struct Setting {
    const char *label;
    char value[28];
    bool toggle;
    bool *flag;
};

static Setting g_settings[4][4] = {
    { {"RESOLUCION", "720P 60HZ", false, NULL},
      {"VSYNC",      "ON",        true,  &g_vsync},
      {"FILTRO",     "LINEAL",    false, NULL},
      {"PANTALLA",   "COMPLETA",  false, NULL} },
    { {"SALIDA",     "ESTEREO",   false, NULL},
      {"VOLUMEN",    "80",        false, NULL},
      {"SILENCIO",   "NO",        true,  &g_mute},
      {"LATENCIA",   "BAJA",      false, NULL} },
    { {"IDIOMA",     "ESPANOL",   false, NULL},
      {"REGION",     "AUTO",      false, NULL},
      {"BIOS",       "NO REQUERIDA", false, NULL},
      {"CONSOLA",    "XBOX",      false, NULL} },
    { {"TEMA",       "XBOX GREEN", false, NULL},
      {"MOSTRAR FPS","ON",        true,  &g_show_fps},
      {"ANIMACION",  "ON",        true,  &g_anim},
      {"LOG",        "ON",        false, NULL} },
};

static void toast(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast, sizeof(g_toast), fmt, ap);
    va_end(ap);
    g_toast_until = time(NULL) + 4;
    ps3Log("[UI] %s", g_toast);
}

static uint64_t now_us(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec * 1000000ULL + (uint64_t)nsec / 1000ULL;
}

static void mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

static void fmt_size(unsigned long long bytes, char *out, size_t n) {
    if (bytes >= (1ULL << 30))
        snprintf(out, n, "%.1f GB", (double)bytes / (double)(1ULL << 30));
    else if (bytes >= (1ULL << 20))
        snprintf(out, n, "%.0f MB", (double)bytes / (double)(1ULL << 20));
    else
        snprintf(out, n, "%.0f KB", (double)bytes / 1024.0);
}

static int has_default_xbe(const char *dir) {
    char p[512];
    snprintf(p, sizeof(p), "%s/default.xbe", dir);
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void add_game(const char *name, const char *path, const char *kind,
                     unsigned long long size) {
    if (g_ngames >= (int)(sizeof(g_games) / sizeof(g_games[0]))) return;
    Game *g = &g_games[g_ngames++];
    snprintf(g->name, sizeof(g->name), "%s", name);
    snprintf(g->path, sizeof(g->path), "%s", path);
    snprintf(g->kind, sizeof(g->kind), "%s", kind);
    g->size = size;
}

static void scan_dir(const char *dir, int depth) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char full[512];
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 2) {
                if (has_default_xbe(full))
                    add_game(e->d_name, full, "XBE", 0);
                else
                    scan_dir(full, depth + 1);
            }
            continue;
        }
        const char *ext = strrchr(e->d_name, '.');
        if (!ext) continue;
        if (strcasecmp(ext, ".iso") == 0 || strcasecmp(ext, ".xiso") == 0)
            add_game(e->d_name, full, "XISO", (unsigned long long)st.st_size);
        else if (strcasecmp(ext, ".xbe") == 0)
            add_game(e->d_name, full, "XBE", (unsigned long long)st.st_size);
    }
    closedir(d);
}

static int game_cmp(const void *a, const void *b) {
    const Game *ga = (const Game *)a;
    const Game *gb = (const Game *)b;
    return strcasecmp(ga->name, gb->name);
}

static void scan_games(void) {
    g_ngames = 0;
    scan_dir("/dev_hdd0/ROMS/XBOX", 0);
    if (g_ngames > 1)
        qsort(g_games, (size_t)g_ngames, sizeof(Game), game_cmp);
    if (g_gamesel >= g_ngames) g_gamesel = g_ngames > 0 ? g_ngames - 1 : 0;
    ps3Log("[SCAN] %s: %d entradas Xbox", "/dev_hdd0/ROMS/XBOX", g_ngames);
    for (int i = 0; i < g_ngames && i < 10; i++)
        ps3Log("[SCAN]   %d) %s [%s]", i, g_games[i].name, g_games[i].kind);
}

/* ============================================================
 * DIBUJO COMUN
 * ============================================================ */
static void draw_background(uint32_t *fb) {
    for (int y = 0; y < FB_H; y++) {
        uint32_t col = (y < FB_H / 2) ? COL_BG : COL_BG2;
        uint32_t *row = fb + y * FB_PITCH;
        for (int x = 0; x < FB_W; x++) row[x] = col;
    }
}

static void draw_header(uint32_t *fb) {
    rect(fb, 0, 0, FB_W, 92, COL_PANEL);
    rect(fb, 0, 90, FB_W, 2, COL_GREEN);
    xbox_logo(fb, 46, 46, 20, COL_GREEN, COL_LIME, COL_PANEL);
    txt(fb, COL_TEXT, 84, 26, 6, "XBOX");
    txt(fb, COL_LIME, 84, 74, 1, "PS3 DASHBOARD - PHASE 0");

    int x = 330;
    for (int i = 0; i < 6; i++) {
        int w = text_width(TABS[i], 3) + 28;
        if (i == g_tab) {
            rect(fb, x - 8, 30, w, 34, COL_GREEN);
            txt(fb, 0xFFFFFFFF, x, 38, 3, TABS[i]);
        } else {
            txt(fb, COL_DIM, x, 38, 3, TABS[i]);
        }
        x += w + 6;
    }
}

static void draw_footer(uint32_t *fb, const char *hint, bool beat, const char *fpsText) {
    rect(fb, 0, FB_H - 48, FB_W, 48, COL_PANEL);
    rect(fb, 0, FB_H - 50, FB_W, 2, COL_GREEN);
    txt(fb, COL_MUTED, 24, FB_H - 36, 1, hint);
    txt(fb, COL_GOLD, 24, FB_H - 20, 1, "START + SELECT: SALIR DE EMERGENCIA");
    if (g_show_fps)
        txt(fb, COL_DIM, 1030, FB_H - 30, 2, fpsText);
    xbox_logo(fb, 1228, FB_H - 24, beat ? 13 : 10, COL_GREEN, COL_LIME, COL_PANEL);
}

static void draw_toast(uint32_t *fb) {
    if (!g_toast[0] || time(NULL) >= g_toast_until) return;
    int w = text_width(g_toast, 3) + 40;
    int x = (FB_W - w) / 2;
    panel(fb, x, FB_H - 130, w, 54, COL_GREEN, COL_LIME);
    txt(fb, 0xFFFFFFFF, x + 20, FB_H - 113, 3, g_toast);
}

/* ============================================================
 * PANTALLA DE CARGA CON PUNTOS ANIMADOS
 * ============================================================ */
static int g_loading_active = 0;
static uint64_t g_loading_start_us = 0;
static const char *g_loading_text = "Cargando";

static void loading_screen_start(void) {
    g_loading_active = 1;
    g_loading_start_us = now_us();
    ps3Log("[UI] Loading screen START");
    ps3LogFlush();
}

static void loading_screen_stop(void) {
    g_loading_active = 0;
    ps3Log("[UI] Loading screen STOP");
    ps3LogFlush();
}

static void draw_loading_screen(uint32_t *fb) {
    if (!g_loading_active) return;
    
    uint64_t elapsed = now_us() - g_loading_start_us;
    int dots = (elapsed / 400000) % 4;  /* Cambia cada 400ms: 0,1,2,3 */
    
    char text[64];
    snprintf(text, sizeof(text), "Cargando");
    for (int i = 0; i < dots; i++) {
        strcat(text, ".");
    }
    
    int w = text_width(text, 4) + 80;
    int h = 120;
    int x = (FB_W - w) / 2;
    int y = (FB_H - h) / 2;
    
    /* Fondo negro semi-transparente */
    rect(fb, 0, 0, FB_W, FB_H, 0xCC000000);
    
    /* Panel de carga */
    panel(fb, x, y, w, h, 0xFF001100, 0xFF004400);
    
    /* Texto "Cargando..." */
    txt(fb, 0xFFFFFFFF, x + (w - text_width(text, 4)) / 2, y + 30, 4, text);
    
    /* Mensaje adicional */
    txt(fb, 0xFFCCCCCC, x + (w - text_width("Presiona R3+L3 para cancelar", 2)) / 2, y + 80, 2, "Presiona R3+L3 para cancelar");
}


/* ============================================================
 * PANTALLAS
 * ============================================================ */
static void draw_dashboard(uint32_t *fb, time_t now) {
    txt(fb, COL_TEXT, 64, 130, 8, "XBOX");
    txt(fb, COL_LIME, 66, 200, 6, "PLAYSTATION 3 EDITION");
    txt(fb, COL_DIM, 66, 246, 2, "Interfaz del dashboard - nucleo de emulacion en Fase 1");

    const int cy = 300, ch = 150, gap = 24;
    const int cw = (FB_W - 64 * 2 - gap * 2) / 3;
    const char *titles[3] = {"GAMES", "MEMORY", "NETWORK"};
    char vals[3][64];
    snprintf(vals[0], sizeof(vals[0]), "%d TITULOS", g_ngames);
    snprintf(vals[1], sizeof(vals[1]), "64 MB XBOX / 256 MB PS3");
    snprintf(vals[2], sizeof(vals[2]), "OFFLINE");
    uint32_t accents[3] = {COL_LIME, COL_CYAN, COL_GOLD};
    for (int i = 0; i < 3; i++) {
        int x = 64 + i * (cw + gap);
        panel(fb, x, cy, cw, ch, COL_PANEL2, COL_BORDER);
        rect(fb, x + 2, cy + 2, cw - 4, 4, accents[i]);
        txt(fb, COL_DIM, x + 20, cy + 24, 3, titles[i]);
        int val_scale = (i == 1) ? 2 : 3;  /* Memory: texto mas pequeno */
        txt(fb, accents[i], x + 20, cy + 66, val_scale, vals[i]);
        txt(fb, COL_MUTED, x + 20, cy + 108, 2, (i == 0) ? "BIBLIOTECA DE JUEGOS"
                                                       : (i == 1) ? "RAM UNIFICADA XBOX"
                                                                  : "INSIGNIA / SYSTEM LINK");
    }

    panel(fb, 64, 480, FB_W - 128, 150, COL_PANEL, COL_BORDER);
    txt(fb, COL_LIME, 84, 498, 3, "RECIENTES");
    if (g_ngames == 0) {
        txt(fb, COL_MUTED, 84, 540, 3, "NO HAY JUEGOS EN /DEV_HDD0/ROMS/XBOX");
        txt(fb, COL_MUTED, 84, 576, 2, "COPIA XISO/ISO O CARPETAS CON DEFAULT.XBE Y PULSA TRIANGULO");
    } else {
        for (int i = 0; i < g_ngames && i < 4; i++) {
            char line[128];
            snprintf(line, sizeof(line), "%s  [%s]", g_games[i].name, g_games[i].kind);
            txt(fb, i == 0 ? COL_TEXT : COL_DIM, 84, 536 + i * 24, 2, line);
        }
    }

    /* Mostrar version del PKG en lugar de reloj */
    const char *ver = PKG_BUILD_STAMP;
    txt(fb, COL_DIM, FB_W - 64 - text_width(ver, 3), 140, 3, ver);
    txt(fb, COL_MUTED, FB_W - 64 - text_width("XBOXPS300 - FASE 0", 2), 174, 2,
        "XBOXPS300 - FASE 0");
}

static void draw_games(uint32_t *fb) {
    txt(fb, COL_TEXT, 64, 122, 5, "GAMES");
    txtf(fb, COL_DIM, 64, 168, 2, "%d TITULOS  -  /DEV_HDD0/ROMS/XBOX", g_ngames);

    const int lx = 64, ly = 204, lw = 730, lh = 420;
    panel(fb, lx, ly, lw, lh, COL_PANEL, COL_BORDER);

    if (g_ngames == 0) {
        txt_center(fb, COL_MUTED, lx + lw / 2, ly + 150, 3, "NO SE ENCONTRARON JUEGOS");
        txt_center(fb, COL_MUTED, lx + lw / 2, ly + 196, 2, "XISO/ISO O CARPETAS CON DEFAULT.XBE");
        txt_center(fb, COL_MUTED, lx + lw / 2, ly + 224, 2, "TRIANGULO PARA REESCANEAR");
    } else {
        int page = g_gamesel / 10;
        int first = page * 10;
        for (int i = 0; i < 10; i++) {
            int idx = first + i;
            if (idx >= g_ngames) break;
            int y = ly + 14 + i * 39;
            if (idx == g_gamesel) {
                rect(fb, lx + 8, y - 4, lw - 16, 34, COL_GREEN);
                txt(fb, 0xFFFFFFFF, lx + 22, y + 2, 3, ">");
            }
            txt(fb, idx == g_gamesel ? 0xFFFFFFFF : COL_TEXT, lx + 52, y + 2, 3,
                g_games[idx].name);
            txt(fb, idx == g_gamesel ? 0xFFDFFFDF : COL_MUTED, lx + lw - 92, y + 4, 2,
                g_games[idx].kind);
        }
        txtf(fb, COL_MUTED, lx + 20, ly + lh - 30, 2, "PAGINA %d/%d", page + 1,
             (g_ngames + 9) / 10);
    }

    const int px = lx + lw + 24, pw = FB_W - 64 - px;
    panel(fb, px, ly, pw, lh, COL_PANEL2, COL_BORDER);
    txt(fb, COL_LIME, px + 20, ly + 20, 2, "DETALLE");
    if (g_ngames > 0) {
        const Game *g = &g_games[g_gamesel];
        char sz[32];
        fmt_size(g->size, sz, sizeof(sz));
        txt(fb, COL_TEXT, px + 20, ly + 60, 2, g->name);
        txtf(fb, COL_DIM, px + 20, ly + 100, 1, "TIPO: %s", g->kind);
        txtf(fb, COL_DIM, px + 20, ly + 120, 1, "TAMANO: %s", g->size ? sz : "CARPETA XBE");
        txt(fb, COL_DIM, px + 20, ly + 140, 1, "RUTA:");
        txt(fb, COL_MUTED, px + 20, ly + 158, 1, g->path);
        rect(fb, px + 20, ly + 190, pw - 40, 2, COL_BORDER);
        txt(fb, COL_GOLD, px + 20, ly + 210, 1, "ESTADO DEL NUCLEO");
        txt(fb, COL_TEXT, px + 20, ly + 230, 1, "FASE 1: INTERPRETE + GPU SOFTWARE");
        txt(fb, COL_MUTED, px + 20, ly + 250, 1, "LA EMULACION AUN NO ESTA INCLUIDA");
        txt(fb, COL_LIME, px + 20, ly + 280, 2, "X: ABRIR FICHA");
    } else {
        txt(fb, COL_MUTED, px + 20, ly + 80, 2, "SIN SELECCION");
    }
}

static void draw_detail(uint32_t *fb) {
    const int x = 64, y = 130, w = FB_W - 128, h = 494;
    panel(fb, x, y, w, h, COL_PANEL, COL_BORDER);
    rect(fb, x + 2, y + 2, w - 4, 5, COL_LIME);

    if (g_ngames == 0) {
        txt(fb, COL_TEXT, x + 32, y + 32, 3, "SIN JUEGO SELECCIONADO");
        return;
    }
    const Game *g = &g_games[g_gamesel];
    char sz[32];
    fmt_size(g->size, sz, sizeof(sz));

    txt(fb, COL_TEXT, x + 32, y + 40, 4, g->name);
    txtf(fb, COL_LIME, x + 32, y + 96, 2, "%s", g->kind);
    txtf(fb, COL_DIM, x + 32, y + 136, 2, "TAMANO: %s", g->size ? sz : "CARPETA XBE");
    txt(fb, COL_DIM, x + 32, y + 168, 1, "RUTA:");
    txt(fb, COL_MUTED, x + 32, y + 190, 1, g->path);

    rect(fb, x + 32, y + 230, w - 64, 2, COL_BORDER);
    txt(fb, COL_GOLD, x + 32, y + 250, 2, "NUCLEO DE EMULACION - FASE 1");
    txt(fb, COL_TEXT, x + 32, y + 280, 1, "EL FRONTEND YA ESTA LIMPIO Y SEPARADO DEL CORE SATURN.");
    txt(fb, COL_TEXT, x + 32, y + 304, 1, "LA SIGUIENTE FASE ANADE INTERPRETE X86, MEMORIA HUESPED Y GPU SOFTWARE.");
    txt(fb, COL_MUTED, x + 32, y + 328, 1, "TELEMETRIA: /DEV_HDD0/XBOXPS3.LOG");

    txt(fb, COL_LIME, x + 32, y + 370, 2, "O: VOLVER     L1/R1: PESTANA");
}

static void draw_memory(uint32_t *fb) {
    txt(fb, COL_TEXT, 64, 122, 5, "MEMORY");
    txt(fb, COL_DIM, 64, 168, 2, "MEMORIA UNIFICADA XBOX Y ALMACENAMIENTO PS3");

    panel(fb, 64, 212, 560, 200, COL_PANEL, COL_BORDER);
    txt(fb, COL_LIME, 88, 236, 3, "XBOX RAM");
    txt(fb, COL_TEXT, 88, 286, 5, "64 MB");
    rect(fb, 88, 342, 512, 22, COL_PANEL2);
    rect(fb, 90, 344, 300, 18, COL_GREEN);
    txt(fb, COL_DIM, 88, 380, 1, "UMA: CPU Y GPU COMPARTEN EL MISMO BLOQUE");

    panel(fb, 656, 212, FB_W - 64 - 656, 200, COL_PANEL, COL_BORDER);
    txt(fb, COL_LIME, 680, 236, 3, "PS3 RAM");
    txt(fb, COL_TEXT, 680, 286, 5, "256 MB");
    rect(fb, 680, 342, 512, 22, COL_PANEL2);
    rect(fb, 682, 344, 200, 18, COL_CYAN);
    txt(fb, COL_DIM, 680, 380, 1, "XDR: RESERVAR BLOQUE HUESPED CONTIGUO");

    panel(fb, 64, 436, FB_W - 128, 150, COL_PANEL2, COL_BORDER);
    txt(fb, COL_LIME, 88, 456, 2, "ALMACENAMIENTO");
    txt(fb, COL_TEXT, 88, 490, 1, "JUEGOS:   /DEV_HDD0/ROMS/XBOX");
    txt(fb, COL_TEXT, 88, 510, 1, "SAVES:    /DEV_HDD0/XBOXPS3/SAVES");
    txt(fb, COL_TEXT, 88, 530, 1, "CACHE:    /DEV_HDD0/XBOXPS3/CACHE");
    txtf(fb, COL_DIM, 88, 550, 1, "TITULOS DETECTADOS: %d", g_ngames);
}

static void draw_settings(uint32_t *fb) {
    txt(fb, COL_TEXT, 64, 122, 5, "SETTINGS");
    txt(fb, COL_DIM, 64, 168, 2, "CONFIGURACION GLOBAL - ESTILO XBASED");

    /* Sub-pestanas Video / Audio / System / Interface */
    int tx = 64;
    for (int i = 0; i < 4; i++) {
        int w = text_width(SET_TABS[i], 2) + 26;
        if (i == g_settab) {
            rect(fb, tx, 196, w, 28, COL_GREEN);
            txt(fb, 0xFFFFFFFF, tx + 13, 202, 2, SET_TABS[i]);
        } else {
            rect(fb, tx, 196, w, 28, COL_PANEL2);
            txt(fb, COL_DIM, tx + 13, 202, 2, SET_TABS[i]);
        }
        tx += w + 8;
    }

    panel(fb, 64, 240, FB_W - 128, 320, COL_PANEL, COL_BORDER);
    for (int i = 0; i < 4; i++) {
        int y = 268 + i * 62;
        if (i == g_settingsel) {
            rect(fb, 80, y - 10, FB_W - 160, 50, COL_GREEN);
            txt(fb, 0xFFFFFFFF, 100, y, 3, ">");
        }
        Setting *s = &g_settings[g_settab][i];
        txt(fb, i == g_settingsel ? 0xFFFFFFFF : COL_TEXT, 136, y, 3, s->label);
        txt(fb, i == g_settingsel ? 0xFFDFFFDF : COL_LIME,
            FB_W - 100 - text_width(s->value, 3), y, 3, s->value);
        if (s->toggle)
            txt(fb, COL_MUTED, FB_W - 62, y + 6, 2, "X");
    }
    txt(fb, COL_MUTED, 64, 584, 2, "IZQUIERDA/DERECHA: SUB-PESTANA   ARRIBA/ABAJO: OPCION   X: CAMBIAR");
    txt(fb, COL_MUTED, 64, 612, 2, "BIOS: XBOX NO NECESITA BIOS (A DIFERENCIA DEL CORE SATURN)");
}

static void draw_online(uint32_t *fb) {
    txt(fb, COL_TEXT, 64, 122, 5, "ONLINE");
    txt(fb, COL_DIM, 64, 168, 2, "XBOX LIVE / INSIGNIA / SYSTEM LINK");

    panel(fb, 64, 212, 540, 180, COL_PANEL, COL_BORDER);
    txt(fb, COL_RED, 88, 236, 3, "ESTADO: OFFLINE");
    txt(fb, COL_TEXT, 88, 286, 2, "INSIGNIA: NO CONFIGURADO");
    txt(fb, COL_TEXT, 88, 312, 2, "SYSTEM LINK: DISPONIBLE EN FASE 4");
    txt(fb, COL_MUTED, 88, 348, 2, "X: PROBAR CONEXION");

    panel(fb, 628, 212, FB_W - 64 - 628, 180, COL_PANEL2, COL_BORDER);
    txt(fb, COL_LIME, 652, 236, 3, "CUENTA");
    txt(fb, COL_TEXT, 652, 286, 2, "JUGADOR: LOCAL");
    txt(fb, COL_TEXT, 652, 312, 2, "GAMERTAG: XBOXPS3");
    txt(fb, COL_TEXT, 652, 338, 2, "XBOX LIVE: NO DISPONIBLE");

    panel(fb, 64, 416, FB_W - 128, 160, COL_PANEL, COL_BORDER);
    txt(fb, COL_LIME, 88, 436, 3, "RED");
    txt(fb, COL_TEXT, 88, 480, 2, "LA EMULACION ONLINE REQUIERE EL NUCLEO Y EL SISTEMA DE RED XBOX.");
    txt(fb, COL_TEXT, 88, 506, 2, "ESTA PANTALLA QUEDA PREPARADA PARA INSIGNIA Y XLink KAI.");
    txt(fb, COL_MUTED, 88, 544, 2, "PS3: HEN (FTP 21)");
}

static void draw_about(uint32_t *fb) {
    txt(fb, COL_TEXT, 64, 122, 5, "ABOUT");
    txt(fb, COL_DIM, 64, 168, 2, "XBOXPS3 - DASHBOARD GCM/RSX PARA PLAYSTATION 3");

    panel(fb, 64, 212, FB_W - 128, 360, COL_PANEL, COL_BORDER);
    txt(fb, COL_LIME, 88, 236, 3, "XBOXPS3");
    txt(fb, COL_TEXT, 88, 280, 2, "VERSION:   V0.1 - FASE 0 (INTERFAZ)");
    txtf(fb, COL_TEXT, 88, 306, 2, "BUILD:     %s", PKG_BUILD_STAMP);
    txt(fb, COL_TEXT, 88, 332, 2, "BASE:      XBASED 1.2.28 (GPL-3.0)");
    txt(fb, COL_TEXT, 88, 358, 2, "FRONTEND:  RSX/GCM DIRECTO, TIPOGRAFIA BITMAP 5X7");
    txt(fb, COL_TEXT, 88, 384, 2, "TITLE ID:  XBOXPS300");
    txt(fb, COL_TEXT, 88, 410, 2, "LOG:       /DEV_HDD0/XBOXPS3.LOG");
    txt(fb, COL_TEXT, 88, 436, 2, "JUEGOS:    /DEV_HDD0/ROMS/XBOX");
    txt(fb, COL_MUTED, 88, 484, 2, "EL NUCLEO XBOX SE IMPLEMENTARA EN LAS SIGUIENTES FASES:");
    txt(fb, COL_MUTED, 88, 510, 2, "INTERPRETE X86, MEMORIA HUESPED, GPU SOFTWARE Y JIT.");
    txt(fb, COL_GOLD, 88, 548, 2, "SALIDA DE EMERGENCIA: START + SELECT");
}

/* ============================================================
 * Boot video fade-in state (video playback simplified for now)
 * ============================================================ */
static bool g_boot_video_played = false;
static uint64_t g_fade_start_us = 0;
static const uint64_t FADE_DURATION_US = 1000000; /* 1 segundo */

/* ============================================================
 * MAIN
 * ============================================================ */
int main(int argc, char **argv) {
    (void)argc; (void)argv;
    ps3LogInit(PKG_FILE_NAME, PKG_BUILD_STAMP);
    ps3HeartbeatStart();
    ps3SetStage("RSX_INIT");

    void *host_addr = memalign(1024 * 1024, 1024 * 1024);
    gcmContextData *ctx = NULL;
    rsxInit(&ctx, 0x10000, 1024 * 1024, host_addr);

    videoConfiguration vcfg;
    memset(&vcfg, 0, sizeof(vcfg));
    vcfg.resolution = VIDEO_RESOLUTION_720;
    vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    vcfg.pitch = FB_W * 4;
    videoConfigure(0, &vcfg, NULL, 0);
    gcmSetFlipMode(GCM_FLIP_VSYNC);

    uint32_t *buf[2];
    uint32_t off[2];
    for (int i = 0; i < 2; i++) {
        buf[i] = (uint32_t *)rsxMemalign(64, FB_W * FB_H * 4);
        rsxAddressToOffset(buf[i], &off[i]);
        gcmSetDisplayBuffer(i, off[i], FB_PITCH * 4, FB_W, FB_H);
    }
    gcmResetFlipStatus();

    ioPadInit(7);
    memset(&g_pinfo, 0, sizeof(g_pinfo));
    memset(&g_pdata, 0, sizeof(g_pdata));

    ps3SetStage("DATA_DIRS");
    mkdirs("/dev_hdd0/xboxps3");
    mkdirs("/dev_hdd0/xboxps3/saves");
    mkdirs("/dev_hdd0/xboxps3/cache");
    ps3Log("[BOOT] datos en /dev_hdd0/xboxps3");

    ps3SetStage("ROM_SCAN");
    scan_games();

    int curBuf = 0;
    uint64_t fpsStart = now_us();
    unsigned fpsFrames = 0;
    char fpsText[32] = "FPS --.-";
    bool run = true;
    uint32_t prev = 0;
    int cooldown = 0;

    ps3SetStage("MAIN_LOOP");
    ps3Log("[BOOT] dashboard listo");

    /* Boot sequence: delay 10s -> video 10s -> fade 1s -> dashboard */
    enum { BOOT_DELAY, BOOT_VIDEO, BOOT_FADE, BOOT_DONE } boot_phase = BOOT_DELAY;
    uint64_t phase_start = now_us();
    const uint64_t DELAY_DURATION_US = 10000000;  /* 10s */
    const uint64_t VIDEO_DURATION_US = 10000000;  /* 10s */
    const uint64_t FADE_DURATION_US = 1000000;    /* 1s */

    ps3Log("[BOOT] Iniciando secuencia: delay 10s -> video 10s -> fade 1s");

    while (run) {
        uint64_t now_time = now_us();
        uint64_t elapsed = now_time - phase_start;

        /* Handle boot phases with frame rendering */
        if (boot_phase == BOOT_DELAY) {
            if (elapsed >= DELAY_DURATION_US) {
                boot_phase = BOOT_VIDEO;
                phase_start = now_time;
                ps3Log("[BOOT] Delay completado, iniciando video...");
            }
        } else if (boot_phase == BOOT_VIDEO) {
            if (elapsed >= VIDEO_DURATION_US) {
                boot_phase = BOOT_FADE;
                phase_start = now_time;
                ps3Log("[BOOT] Video completado, iniciando fade-in...");
            }
        } else if (boot_phase == BOOT_FADE) {
            if (elapsed >= FADE_DURATION_US) {
                boot_phase = BOOT_DONE;
                ps3Log("[BOOT] Fade-in completado");
            }
        }

        sysUtilCheckCallback();
        ioPadGetInfo(&g_pinfo);
        sysUtilCheckCallback();
        ioPadGetInfo(&g_pinfo);

        if (cooldown > 0) cooldown--;

        uint32_t now = 0;
        if (g_pinfo.status[0] && ioPadGetData(0, &g_pdata) == 0) {
            if (g_pdata.BTN_UP || g_pdata.ANA_L_V < 90)       now |= 1u << 0;
            if (g_pdata.BTN_DOWN || g_pdata.ANA_L_V > 166)    now |= 1u << 1;
            if (g_pdata.BTN_LEFT)                            now |= 1u << 2;
            if (g_pdata.BTN_RIGHT)                           now |= 1u << 3;
            if (g_pdata.BTN_CROSS)                           now |= 1u << 4;
            if (g_pdata.BTN_CIRCLE)                          now |= 1u << 5;
            if (g_pdata.BTN_TRIANGLE)                        now |= 1u << 6;
            if (g_pdata.BTN_SQUARE)                          now |= 1u << 7;
            if (g_pdata.BTN_L1)                              now |= 1u << 8;
            if (g_pdata.BTN_R1)                              now |= 1u << 9;
            if (g_pdata.BTN_START)                           now |= 1u << 10;
            if (g_pdata.BTN_SELECT)                          now |= 1u << 11;

            uint32_t press = now & ~prev;
            prev = now;

            /* Salida de emergencia: START + SELECT */
            if (g_pdata.BTN_SELECT && g_pdata.BTN_START) {
                ps3Log("[UI] salida de emergencia START+SELECT");
                run = false;
                break;
            }

            if (cooldown == 0) {
                if (press & ((1u << 8) | (1u << 9))) {
                    int dir = (press & (1u << 9)) ? 1 : -1;
                    g_tab = (g_tab + dir + 6) % 6;
                    g_detail = false;
                    ps3Log("[UI] pestana=%s", TABS[g_tab]);
                    cooldown = 10;
                } else if (!g_emulating && !g_detail) {
                    if (g_tab == 1) {
                        if (press & (1u << 0)) {
                            if (g_ngames > 0) g_gamesel = (g_gamesel + g_ngames - 1) % g_ngames;
                            cooldown = 7;
                        } else if (press & (1u << 1)) {
                            if (g_ngames > 0) g_gamesel = (g_gamesel + 1) % g_ngames;
                            cooldown = 7;
                        } else if (press & (1u << 6)) {
                            scan_games();
                            toast("BIBLIOTECA REESCANEADA: %d TITULOS", g_ngames);
                            cooldown = 20;
                        } else if (press & (1u << 4)) {
                            if (g_ngames > 0) {
                                /* Lanzar emulacion */
                                toast("CARGANDO: %s", g_games[g_gamesel].name);
                                if (emu_load_game(g_games[g_gamesel].path) == 0) {
                                    g_emulating = true;
                                    g_detail = false;
                                    g_emu_frames = 0;
                                    g_emu_start_us = now_us();
                                    ps3Log("[EMU] Iniciando emulacion: %s", g_games[g_gamesel].name);
                                } else {
                                    toast("ERROR CARGANDO XBE");
                                }
                            } else {
                                toast("NO HAY JUEGOS PARA ABRIR");
                            }
                            cooldown = 14;
                        }
                    } else if (g_tab == 3) {
                        if (press & (1u << 2)) {
                            g_settab = (g_settab + 3) % 4;
                            g_settingsel = 0;
                            cooldown = 10;
                        } else if (press & (1u << 3)) {
                            g_settab = (g_settab + 1) % 4;
                            g_settingsel = 0;
                            cooldown = 10;
                        } else if (press & (1u << 0)) {
                            g_settingsel = (g_settingsel + 3) % 4;
                            cooldown = 7;
                        } else if (press & (1u << 1)) {
                            g_settingsel = (g_settingsel + 1) % 4;
                            cooldown = 7;
                        } else if (press & (1u << 4)) {
                            Setting *s = &g_settings[g_settab][g_settingsel];
                            if (s->toggle && s->flag) {
                                *s->flag = !*s->flag;
                                snprintf(s->value, sizeof(s->value), "%s",
                                         *s->flag ? "ON" : "OFF");
                                toast("%s: %s", s->label, s->value);
                            } else {
                                toast("%s: VALOR FIJO EN FASE 0", s->label);
                            }
                            cooldown = 14;
                        }
                    } else if (g_tab == 0) {
                        if (press & (1u << 4)) {
                            g_tab = 1;
                            cooldown = 14;
                        }
                    } else if (g_tab == 2) {
                        if (press & (1u << 4)) {
                            g_tab = 0;
                            cooldown = 14;
                        }
                    } else if (g_tab == 4) {
                        if (press & (1u << 4)) {
                            toast("RED NO CONFIGURADA EN FASE 0");
                            cooldown = 14;
                        }
                    }
                } else if (g_emulating) {
                    /* Modo emulacion: O (Circle) o START+SELECT para salir */
                    if (press & (1u << 5)) {  /* Circle */
                        ps3Log("[EMU] Saliendo de emulacion (Circle)");
                        emu_shutdown();
                        cooldown = 12;
                    }
                } else {
                    /* Ficha de juego: solo navegacion, sin lanzar nada */
                    if (press & (1u << 5)) {
                        g_detail = false;
                        cooldown = 12;
                    } else if (press & (1u << 4)) {
                        toast("INTERFAZ SIN FUNCIONES EN FASE 0");
                        cooldown = 16;
                    }
                }
            }
        }

        bool beat = (now_us() / 500000ULL) & 1u;
        uint32_t *fb = buf[curBuf];

        /* Boot sequence rendering */
        if (boot_phase != BOOT_DONE) {
            /* Render boot progress screen */
            draw_background(fb);
            
            if (boot_phase == BOOT_DELAY) {
                uint64_t elapsed = now_us() - phase_start;
                int remaining = (int)((DELAY_DURATION_US - elapsed) / 1000000) + 1;
                char msg[64];
                snprintf(msg, sizeof(msg), "Sincronizando monitor... %ds", remaining);
                txt(fb, COL_LIME, FB_W/2 - 140, FB_H/2 - 40, 3, msg);
                txt(fb, COL_DIM, FB_W/2 - 180, FB_H/2 + 20, 2, "Por favor espere mientras el monitor sincroniza HDMI...");
            } else if (boot_phase == BOOT_VIDEO) {
                uint64_t elapsed = now_us() - phase_start;
                int elapsed_s = (int)(elapsed / 1000000);
                float pulse = 0.5f + 0.5f * sinf(elapsed * 0.00001f);
                char msg[64];
                snprintf(msg, sizeof(msg), "Cargando Xbox... %ds / 10s", elapsed_s);
                txt(fb, COL_LIME, FB_W/2 - 160, FB_H/2 - 60, 3, "XBOX");
                txt(fb, COL_TEXT, FB_W/2 - 120, FB_H/2 + 20, 2, msg);
                /* Animated progress bar */
                int bar_w = (int)((elapsed * 500ULL) / VIDEO_DURATION_US);
                int bar_x = FB_W/2 - 250;
                int bar_y = FB_H/2 + 50;
                for (int y = bar_y; y < bar_y + 20; y++) {
                    uint32_t *row = fb + y * FB_W;
                    for (int x = FB_W/2 - 250; x < FB_W/2 - 250 + bar_w; x++) row[x] = COL_LIME;
                }
                /* Pulsing Xbox logo */
                uint32_t logo_color = (uint32_t)(COL_GREEN * pulse);
                txt(fb, logo_color, FB_W/2 - 60, FB_H/2 - 60, 4, "XBOX");
            } else if (boot_phase == BOOT_FADE) {
                /* Fade from black - dashboard with alpha */
                draw_background(fb);
                draw_header(fb);
                if (g_detail) {
                    draw_detail(fb);
                } else {
                    switch (g_tab) {
                        case 0: draw_dashboard(fb, time(NULL)); break;
                        case 1: draw_games(fb); break;
                        case 2: draw_memory(fb); break;
                        case 3: draw_settings(fb); break;
                        case 4: draw_online(fb); break;
                        default: draw_about(fb); break;
                    }
                }
                draw_footer(fb, "Cargando...", beat, fpsText);
                
                uint64_t elapsed = now_us() - phase_start;
                uint32_t alpha = 255 - (uint32_t)((elapsed * 255ULL) / FADE_DURATION_US);
                for (int y = 0; y < FB_H; y++) {
                    uint32_t *row = fb + y * FB_W;
                    for (int x = 0; x < FB_W; x++) {
                        uint32_t pixel = row[x];
                        uint32_t r = (pixel >> 16) & 0xFF;
                        uint32_t g = (pixel >> 8) & 0xFF;
                        uint32_t b = pixel & 0xFF;
                        r = (r * (255 - alpha)) / 255;
                        g = (g * (255 - alpha)) / 255;
                        b = (b * (255 - alpha)) / 255;
                        row[x] = (r << 16) | (g << 8) | b;
                    }
                }
            }
        } else if (g_emulating) {
            /* Modo emulacion: ejecutar frame y blit */
            draw_background(fb);
            emu_run_frame();
            emu_blit_to_rsx(fb);
            
            /* Overlay info emulacion */
            char emu_info[128];
            snprintf(emu_info, sizeof(emu_info), "EMULANDO: %s  Frame: %u", 
                     g_games[g_gamesel].name, g_emu_frames);
            txt(fb, COL_LIME, 20, 20, 2, emu_info);
            txt(fb, COL_DIM, 20, 44, 1, "O (Circle) para volver al dashboard");
            txtf(fb, COL_DIM, 20, 60, 1, "CPU: %u instr, %u ciclos", 
                 g_core ? xbox_core_get_instructions(g_core) : 0,
                 g_core ? xbox_core_get_cycles(g_core) : 0);
        } else {
            draw_background(fb);
            draw_header(fb);

            if (g_detail) {
                draw_detail(fb);
                draw_footer(fb, "O: VOLVER   L1/R1: PESTANA   SOLO INTERFAZ (FASE 0)", beat, fpsText);
            } else {
                switch (g_tab) {
                    case 0: draw_dashboard(fb, time(NULL));
                            draw_footer(fb, "X: ABRIR GAMES   L1/R1: PESTANA", beat, fpsText);
                            break;
                    case 1: draw_games(fb);
                            draw_footer(fb, "X: ABRIR   TRIANGULO: REESCANEAR   L1/R1: PESTANA", beat, fpsText);
                            break;
                    case 2: draw_memory(fb);
                            draw_footer(fb, "L1/R1: PESTANA   X: VOLVER AL DASHBOARD", beat, fpsText);
                            break;
                    case 3: draw_settings(fb);
                            draw_footer(fb, "X: CAMBIAR   ARRIBA/ABAJO: SELECCIONAR   L1/R1: PESTANA", beat, fpsText);
                            break;
                    case 4: draw_online(fb);
                            draw_footer(fb, "X: PROBAR RED   L1/R1: PESTANA", beat, fpsText);
                            break;
                    default: draw_about(fb);
                            draw_footer(fb, "L1/R1: PESTANA   START + SELECT: SALIR", beat, fpsText);
                            break;
                }
            }
        }

        uint64_t t = now_us();
        fpsFrames++;
        if (t - fpsStart >= 1000000ULL) {
            double secs = (double)(t - fpsStart) / 1000000.0;
            snprintf(fpsText, sizeof(fpsText), "FPS %4.1f", (double)fpsFrames / secs);
            fpsStart = t;
            fpsFrames = 0;
        }

        gcmSetFlip(ctx, curBuf);
        rsxFlushBuffer(ctx);
        int guard = 0;
        while (gcmGetFlipStatus() != 0) {
            sysUtilCheckCallback();
            usleep(200);
            if (++guard > 5000) break;
        }
        gcmResetFlipStatus();
        curBuf ^= 1;
    }

    if (g_emulating) emu_shutdown();
    ps3HeartbeatStop();
    ioPadEnd();
    ps3SetStage("EXIT");
    ps3Log("[UI] FIN");
    ps3LogFlush();
    return 0;
}
