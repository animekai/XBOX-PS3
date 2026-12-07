#ifndef XBOX_CORE_H
#define XBOX_CORE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * Xbox Core API - Interfaz pública del emulador
 * ============================================================
 * Frontend llama a estas funciones. El core es portable (C puro).
 * ============================================================ */

typedef struct xbox_core xbox_core_t;

/* Configuración de creación */
typedef struct {
    uint32_t ram_size;           /* 64 MB por defecto */
    uint32_t enable_trace;       /* Log de instrucciones */
    uint32_t max_cycles_per_frame; /* Límite de ciclos por frame (0 = ilimitado) */
} xbox_core_config_t;

/* Estado del frame */
typedef struct {
    uint32_t *framebuffer;       /* Puntero a VRAM (0xFD000000 en Xbox) */
    uint32_t width, height;
    uint32_t pitch;
    uint32_t format;             /* 0 = X8R8G8B8 */
} xbox_frame_t;

/* Input state (gamepad) */
typedef struct {
    uint16_t buttons;
    int16_t  lx, ly, rx, ry;
    uint8_t  lt, rt;
} xbox_input_t;

/* Códigos de botones Xbox */
#define XBOX_BTN_DPAD_UP       0x0001
#define XBOX_BTN_DPAD_DOWN     0x0002
#define XBOX_BTN_DPAD_LEFT     0x0004
#define XBOX_BTN_DPAD_RIGHT    0x0008
#define XBOX_BTN_START         0x0010
#define XBOX_BTN_BACK          0x0020
#define XBOX_BTN_LTHUMB        0x0040
#define XBOX_BTN_RTHUMB        0x0080
#define XBOX_BTN_LSHOULDER     0x0100
#define XBOX_BTN_RSHOULDER     0x0200
#define XBOX_BTN_A             0x1000
#define XBOX_BTN_B             0x2000
#define XBOX_BTN_X             0x4000
#define XBOX_BTN_Y             0x8000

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

/* Obtiene estadísticas de CPU */
void xbox_core_get_cpu_stats(xbox_core_t *core, void *out_stats);

/* Getters para estadísticas (para overlay UI) */
uint32_t xbox_core_get_instructions(xbox_core_t *core);
uint32_t xbox_core_get_cycles(xbox_core_t *core);
uint32_t xbox_core_get_eip(xbox_core_t *core);
uint32_t xbox_core_get_entry_point(xbox_core_t *core);

/* Verifica si CPU se detuvo (halt) */
int xbox_core_is_halted(xbox_core_t *core);

/* Reinicia emulador (soft reset) */
void xbox_core_reset(xbox_core_t *core);

/* Pausa/reanuda */
void xbox_core_pause(xbox_core_t *core);
void xbox_core_resume(xbox_core_t *core);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_CORE_H */