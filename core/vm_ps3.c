/*
 * vm_ps3.c - Gestión de memoria huésped Xbox (64 MB UMA) para PS3
 * 
 * Reserva un bloque contiguo de 64 MB una sola vez.
 * Traduce VA huésped (0x00000000 - 0x03FFFFFF) a puntero host.
 * Helpers LE explícitos para big-endian PPU.
 */

#include "vm_ps3.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <malloc.h>

/* Bloque principal de 64 MB */
static void *g_vm_base = NULL;
static size_t g_vm_size = 0;

/* Registro simple de secciones mapeadas (para debug/telemetría) */
#define MAX_SECTIONS 64
static struct {
    uint32_t guest_va;
    size_t size;
    int flags;
    int used;
} g_sections[MAX_SECTIONS];
static int g_section_count = 0;

int vm_init(void)
{
    if (g_vm_base) {
        /* Ya inicializada */
        return 0;
    }

    /* Reservar 64 MB contiguos, alineado a 64 KB (para GCM/DMA si hace falta) */
    g_vm_base = memalign(64 * 1024, XBOX_RAM_SIZE);
    if (!g_vm_base) {
        return -1;
    }

    /* Limpiar a cero (simula RAM fresca al encender Xbox) */
    memset(g_vm_base, 0, XBOX_RAM_SIZE);
    g_vm_size = XBOX_RAM_SIZE;
    g_section_count = 0;
    memset(g_sections, 0, sizeof(g_sections));

    return 0;
}

void vm_shutdown(void)
{
    if (g_vm_base) {
        free(g_vm_base);
        g_vm_base = NULL;
        g_vm_size = 0;
        g_section_count = 0;
    }
}

void *vm_get_base_ptr(void)
{
    return g_vm_base;
}

void *vm_translate(uint32_t guest_va)
{
    if (!g_vm_base) return NULL;
    if (guest_va >= XBOX_RAM_SIZE) return NULL;
    return (uint8_t *)g_vm_base + guest_va;
}

int vm_map_section(uint32_t guest_va, const void *host_ptr, size_t size, int flags)
{
    if (!g_vm_base) return -1;
    if (guest_va + size > XBOX_RAM_SIZE) return -1;
    if (!host_ptr && size > 0) return -1;

    /* Verificar solapamiento con secciones existentes */
    for (int i = 0; i < g_section_count; i++) {
        if (!g_sections[i].used) continue;
        uint32_t existing_va = g_sections[i].guest_va;
        size_t existing_size = g_sections[i].size;
        if (guest_va < existing_va + existing_size &&
            guest_va + size > existing_va) {
            return -1; /* Solapamiento */
        }
    }

    /* Copiar datos a la VM */
    if (host_ptr && size > 0) {
        uint8_t *dst = (uint8_t *)g_vm_base + guest_va;
        memcpy(dst, host_ptr, size);
    }

    /* Registrar sección */
    if (g_section_count < MAX_SECTIONS) {
        g_sections[g_section_count].guest_va = guest_va;
        g_sections[g_section_count].size = size;
        g_sections[g_section_count].flags = flags;
        g_sections[g_section_count].used = 1;
        g_section_count++;
    }

    return 0;
}

void vm_unmap_section(uint32_t guest_va, size_t size)
{
    for (int i = 0; i < g_section_count; i++) {
        if (g_sections[i].used &&
            g_sections[i].guest_va == guest_va &&
            g_sections[i].size == size) {
            g_sections[i].used = 0;
            /* Opcional: limpiar memoria */
            uint8_t *dst = (uint8_t *)g_vm_base + guest_va;
            memset(dst, 0, size);
            break;
        }
    }
}

void vm_memcpy_to_guest(uint32_t guest_va, const void *host_src, size_t size)
{
    if (!g_vm_base) return;
    if (guest_va + size > XBOX_RAM_SIZE) return;
    uint8_t *dst = (uint8_t *)g_vm_base + guest_va;
    memcpy(dst, host_src, size);
}

void vm_memcpy_from_guest(void *host_dst, uint32_t guest_va, size_t size)
{
    if (!g_vm_base) return;
    if (guest_va + size > XBOX_RAM_SIZE) return;
    const uint8_t *src = (const uint8_t *)g_vm_base + guest_va;
    memcpy(host_dst, src, size);
}

void vm_get_info(vm_info_t *out)
{
    if (!out) return;
    out->base_ptr = g_vm_base;
    out->size = g_vm_size;
    out->mapped_sections = g_section_count;
    out->total_mapped_bytes = 0;
    for (int i = 0; i < g_section_count; i++) {
        if (g_sections[i].used) {
            out->total_mapped_bytes += g_sections[i].size;
        }
    }
}