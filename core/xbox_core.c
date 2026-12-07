/*
 * xbox_core.c - Núcleo principal del emulador Xbox
 * 
 * Une VM, CPU, XBE loader y Kernel HLE.
 * API pública para el frontend PS3.
 */

#include "xbox_core.h"
#include "vm_ps3.h"
#include "cpu_interp.h"
#include "xbe_ps3.h"
#include "kernel_ps3/kernel_ps3.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct xbox_core {
    cpu_state_t cpu;
    xbe_context_t xbe;
    xbox_core_config_t config;
    xbox_input_t input;
    xbox_frame_t frame;
    int running;
    int paused;
    uint32_t frames_rendered;
    uint64_t total_cycles;
};

/* Dirección del framebuffer en memoria Xbox (VRAM) - al final de los 64MB */
#define XBOX_FRAMEBUFFER_ADDR (XBOX_RAM_SIZE - XBOX_FRAMEBUFFER_SIZE)
#define XBOX_FRAMEBUFFER_SIZE (640 * 480 * 4)

xbox_core_t *xbox_core_create(const xbox_core_config_t *config)
{
    xbox_core_t *core = calloc(1, sizeof(xbox_core_t));
    if (!core) return NULL;

    if (config) {
        core->config = *config;
    } else {
        core->config.ram_size = 64 * 1024 * 1024;
        core->config.enable_trace = 0;
        core->config.max_cycles_per_frame = 2000000; /* ~2M ciclos/frame @ 733MHz/60Hz */
    }

    /* Inicializar VM */
    if (vm_init() != 0) {
        free(core);
        return NULL;
    }

    /* Inicializar CPU */
    cpu_init(&core->cpu);

    /* Inicializar Kernel HLE */
    if (kernel_init() != 0) {
        vm_shutdown();
        free(core);
        return NULL;
    }

    /* Configurar framebuffer en VM */
    core->frame.width = 640;
    core->frame.height = 480;
    core->frame.pitch = 640 * 4;
    core->frame.format = 0; /* X8R8G8B8 */
    core->frame.framebuffer = (uint32_t *)vm_translate(XBOX_FRAMEBUFFER_ADDR);
    
    /* Mapear región de framebuffer si no existe */
    if (!core->frame.framebuffer) {
        vm_map_section(XBOX_FRAMEBUFFER_ADDR, NULL, XBOX_FRAMEBUFFER_SIZE, VM_READ | VM_WRITE);
        core->frame.framebuffer = (uint32_t *)vm_translate(XBOX_FRAMEBUFFER_ADDR);
    }

    core->running = 0;
    core->paused = 0;
    core->frames_rendered = 0;
    core->total_cycles = 0;

    return core;
}

void xbox_core_destroy(xbox_core_t *core)
{
    if (!core) return;

    xbe_free(&core->xbe);
    kernel_shutdown();
    vm_shutdown();
    free(core);
}

/* Prepara la CPU para arrancar la imagen recién cargada. */
static void xbox_core_prepare_cpu(xbox_core_t *core)
{
    uint32_t entry = xbe_get_entry_point(&core->xbe);

    cpu_init(&core->cpu);
    cpu_set_eip(&core->cpu, entry);

    /* Pila de huésped: 1 MB cerca del final de la RAM de 64 MB. La RAM ya
     * está a cero; el rango se usa directamente vía vm_translate. */
    uint32_t stack_top = 0x03FFF000u;
    cpu_set_reg(&core->cpu, REG_ESP, stack_top);
    cpu_set_reg(&core->cpu, REG_EBP, stack_top);

    core->total_cycles = 0;
    core->frames_rendered = 0;

    ps3Log("[EMU] CPU preparada: EIP=0x%08X ESP=0x%08X", entry, stack_top);
    ps3LogFlush();
}

int xbox_core_load_xbe(xbox_core_t *core, const char *path)
{
    if (!core || !path) return -1;
    int ret = xbe_load_from_file(&core->xbe, path);
    if (ret == 0) xbox_core_prepare_cpu(core);
    return ret;
}

int xbox_core_load_xbe_buffer(xbox_core_t *core, const uint8_t *buf, size_t size)
{
    if (!core || !buf) return -1;
    int ret = xbe_load_from_buffer(&core->xbe, buf, size);
    if (ret == 0) xbox_core_prepare_cpu(core);
    return ret;
}

int xbox_core_run_frame(xbox_core_t *core, uint32_t max_cycles)
{
    if (!core || core->paused) return 0;
    if (!core->xbe.loaded) return -1;

    uint32_t cycles_to_run = max_cycles ? max_cycles : core->config.max_cycles_per_frame;
    if (cycles_to_run == 0) cycles_to_run = 2000000;

    /* Ejecutar CPU */
    uint32_t cycles = cpu_run(&core->cpu, cycles_to_run / 10); /* Aprox 10 ciclos/instr */
    core->total_cycles += cycles;

    /* Actualizar tick count del kernel */
    g_kernel.tick_count += cycles / 733000; /* Aprox 1ms = 733k ciclos */

    /* Simular VBlank interrupt cada ~16.67ms (60Hz) */
    static uint32_t vblank_counter = 0;
    vblank_counter += cycles;
    if (vblank_counter >= 12200000) { /* ~16.6ms @ 733MHz */
        vblank_counter = 0;
        /* Trigger VBlank interrupt (IRQ 0) */
        /* TODO: implementar interrupciones reales */
    }

    core->frames_rendered++;
    return 0;
}

int xbox_core_get_framebuffer(xbox_core_t *core, xbox_frame_t *out)
{
    if (!core || !out) return -1;
    *out = core->frame;
    return 0;
}

void xbox_core_set_input(xbox_core_t *core, const xbox_input_t *input)
{
    if (core && input) {
        core->input = *input;
    }
}

void xbox_core_get_cpu_stats(xbox_core_t *core, void *out_stats)
{
    if (core && out_stats) {
        cpu_get_stats(&core->cpu, (cpu_stats_t *)out_stats);
    }
}

void xbox_core_reset(xbox_core_t *core)
{
    if (!core) return;
    
    xbe_free(&core->xbe);
    cpu_init(&core->cpu);
    kernel_shutdown();
    kernel_init();
    
    core->frames_rendered = 0;
    core->total_cycles = 0;
    core->paused = 0;
}

void xbox_core_pause(xbox_core_t *core)
{
    if (core) core->paused = 1;
}

void xbox_core_resume(xbox_core_t *core)
{
    if (core) core->paused = 0;
}

uint32_t xbox_core_get_instructions(xbox_core_t *core)
{
    return core ? core->cpu.instructions_executed : 0;
}

uint32_t xbox_core_get_cycles(xbox_core_t *core)
{
    return core ? core->cpu.cycles_executed : 0;
}

uint32_t xbox_core_get_eip(xbox_core_t *core)
{
    return core ? core->cpu.eip : 0;
}

uint32_t xbox_core_get_entry_point(xbox_core_t *core)
{
    return core ? xbe_get_entry_point(&core->xbe) : 0;
}

int xbox_core_is_halted(xbox_core_t *core)
{
    return core ? core->cpu.halt : 0;
}