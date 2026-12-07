/*
 * kernel_ps3.c - Kernel HLE para Xbox en PS3
 * 
 * Implementa las APIs de xboxkrnl.exe, kernel32, ntdll, xapi
 * necesarias para bootear Tetris Worlds.
 * Basado en la arquitectura de Xenia (xboxkrnl module).
 */

#include "kernel_ps3.h"
#include "vm_ps3.h"
#include "cpu_interp.h"
#include "export_resolver.h"
#include "xboxkrnl_ordinals.h"
#include "d3d8_hle.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <malloc.h>

/* Estado global del kernel */
kernel_state_t g_kernel = {0};

/* Export resolver global */
static export_resolver_t g_export_resolver;

/* ============================================================
 * Inicialización / Limpieza
 * ============================================================ */
int kernel_init(void)
{
    ps3Log("[KERNEL] Inicializando kernel HLE...");
    memset(&g_kernel, 0, sizeof(g_kernel));
    
    /* Inicializar export resolver */
    ps3Log("[KERNEL] Inicializando export resolver...");
    export_resolver_init(&g_export_resolver);
    ps3Log("[KERNEL] Registrando xboxkrnl exports...");
    export_resolver_register_xboxkrnl(&g_export_resolver);
    ps3Log("[KERNEL] Dump stats...");
    export_resolver_dump_stats(&g_export_resolver);
    ps3Log("[KERNEL] Export resolver listo");
    
    /* Inicializar D3D8 HLE */
    d3d8_hle_init();
    
    /* Reservar heap para VirtualAlloc (16 MB) */
    g_kernel.heap_size = 16 * 1024 * 1024;
    g_kernel.heap_base = memalign(64 * 1024, g_kernel.heap_size);
    if (!g_kernel.heap_base) {
        ps3Log("[KERNEL] ERROR: No se pudo reservar heap");
        return -1;
    }
    memset(g_kernel.heap_base, 0, g_kernel.heap_size);
    g_kernel.heap_used = 0;
    
    g_kernel.tick_count = 0;
    g_kernel.perf_counter = 0;
    g_kernel.thread_id_counter = 1;
    
    ps3Log("[KERNEL] Kernel HLE inicializado OK");
    return 0;
}

void kernel_shutdown(void)
{
    if (g_kernel.heap_base) {
        free(g_kernel.heap_base);
        g_kernel.heap_base = NULL;
    }
    memset(&g_kernel, 0, sizeof(g_kernel));
}

/* ============================================================
 * Syscall dispatcher (INT 0x2E)
 * ============================================================ */
uint32_t kernel_syscall(cpu_state_t *cpu, uint32_t syscall_num, uint32_t *args)
{
    (void)cpu;
    
    /* Mapeo básico de syscalls Xbox (subset) */
    switch (syscall_num) {
        case 0x0001: /* NtCreateFile */
            return 0xC0000034; /* STATUS_OBJECT_NAME_NOT_FOUND (stub) */
        case 0x0002: /* NtReadFile */
            return 0xC0000001; /* STATUS_UNSUCCESSFUL */
        case 0x0003: /* NtWriteFile */
            return 0xC0000001;
        case 0x0004: /* NtClose */
            return 0;
        case 0x0005: /* NtQueryInformationFile */
            return 0xC0000001;
        case 0x0006: /* NtSetInformationFile */
            return 0xC0000001;
        case 0x0007: /* NtQueryDirectoryFile */
            return 0xC0000001;
        case 0x0008: /* NtCreateDirectoryObject */
            return 0xC0000001;
        default:
            return 0xC0000002; /* STATUS_NOT_IMPLEMENTED */
    }
}

/* ============================================================
 * Export Resolution (basado en Xenia ExportResolver)
 * ============================================================ */
export_entry_t* kernel_get_export(const char *module_name, uint16_t ordinal)
{
    return export_resolver_get_by_ordinal(&g_export_resolver, module_name, ordinal);
}

export_entry_t* kernel_get_export_by_name(const char *module_name, const char *name)
{
    return export_resolver_get_by_name(&g_export_resolver, module_name, name);
}

export_entry_t* kernel_find_export_global(const char *name)
{
    return export_resolver_find_global(&g_export_resolver, name);
}

/* Marca un export como implementado y asigna su dirección */
void kernel_set_export_address(const char *module_name, uint16_t ordinal, uint32_t guest_addr)
{
    export_entry_t *entry = export_resolver_get_by_ordinal(&g_export_resolver, module_name, ordinal);
    if (entry) {
        entry->address = guest_addr;
        entry->implemented = 1;
    }
}

/* ============================================================
 * Tiempo
 * ============================================================ */
uint32_t XeGetTickCount(void)
{
    /* Simular ~1ms por tick */
    return g_kernel.tick_count++;
}

uint64_t KeQueryPerformanceCounter(uint64_t *frequency)
{
    if (frequency) *frequency = 733000000ULL; /* 733 MHz Xbox CPU */
    return g_kernel.perf_counter++;
}

uint32_t KeQuerySystemTime(void)
{
    return (uint32_t)(g_kernel.perf_counter / 733000);
}

/* ============================================================
 * Memoria
 * ============================================================ */
void *MmAllocateContiguousMemory(size_t size, uint32_t alignment)
{
    if (!g_kernel.heap_base) return NULL;
    
    uintptr_t addr = (uintptr_t)g_kernel.heap_base + g_kernel.heap_used;
    uintptr_t aligned = (addr + alignment - 1) & ~(alignment - 1);
    size_t offset = aligned - (uintptr_t)g_kernel.heap_base;
    
    if (offset + size > g_kernel.heap_size) return NULL;
    
    g_kernel.heap_used = offset + size;
    return (void *)aligned;
}

void MmFreeContiguousMemory(void *ptr)
{
    /* En este stub simple no liberamos realmente (bump allocator) */
    (void)ptr;
}

void *VirtualAlloc(void *addr, size_t size, uint32_t allocation_type, uint32_t protect)
{
    (void)protect;
    (void)allocation_type;
    
    if (!g_kernel.heap_base) return NULL;
    
    uintptr_t base = (uintptr_t)g_kernel.heap_base;
    uintptr_t end = base + g_kernel.heap_size;
    uintptr_t requested = (uintptr_t)addr;
    
    if (addr && (requested < base || requested + size > end)) return NULL;
    
    if (!addr) {
        requested = base + g_kernel.heap_used;
    }
    
    requested = (requested + 0xFFF) & ~0xFFF; /* Alinear a 4KB */
    
    if (requested + size > end) return NULL;
    
    g_kernel.heap_used = (requested - base) + size;
    memset((void *)requested, 0, size);
    return (void *)requested;
}

int VirtualFree(void *addr, size_t size, uint32_t free_type)
{
    (void)addr; (void)size; (void)free_type;
    return 1; /* Stub */
}

void *MmPersistContiguousMemory(void *ptr, size_t size, uint32_t flags)
{
    (void)flags;
    /* En PS3, la memoria ya es contigua físicamente.
     * Esta función en Xbox mapea memoria física a virtual.
     * En PS3 solo retornamos el mismo puntero. */
    return ptr;
}

/* ============================================================
 * Threads
 * ============================================================ */
uint32_t CreateThread(void *security, uint32_t stack_size,
                      void *start_addr, void *param,
                      uint32_t flags, uint32_t *thread_id)
{
    (void)security; (void)stack_size; (void)flags;
    
    uint32_t tid = g_kernel.thread_id_counter++;
    if (thread_id) *thread_id = tid;
    
    /* En Fase 1: single-threaded, solo guardamos info */
    /* TODO: implementar threading real en Fase 2 */
    
    return tid; /* Retorna thread handle (simplificado = tid) */
}

int CloseHandle(uint32_t handle)
{
    (void)handle;
    return 1;
}

uint32_t GetCurrentThreadId(void)
{
    return 1; /* Main thread */
}

int SetThreadPriority(uint32_t thread_handle, int priority)
{
    (void)thread_handle; (void)priority;
    return 1;
}

uint32_t Sleep(uint32_t milliseconds)
{
    /* Busy wait simple para Fase 1 */
    uint64_t start = g_kernel.perf_counter;
    uint64_t target = milliseconds * 733000; /* ciclos aprox */
    while (g_kernel.perf_counter - start < target) {
        __asm__ volatile("" ::: "memory");
    }
    return 0;
}

/* ============================================================
 * Sincronización (stubs)
 * ============================================================ */
uint32_t KeInitializeEvent(void *event, int type, int initial_state)
{
    (void)event; (void)type; (void)initial_state;
    return 0;
}

uint32_t KeSetEvent(void *event, int increment, int wait)
{
    (void)event; (void)increment; (void)wait;
    return 0;
}

uint32_t KeWaitForSingleObject(void *object, int wait_reason,
                               int wait_mode, int alertable,
                               uint64_t *timeout)
{
    (void)object; (void)wait_reason; (void)wait_mode;
    (void)alertable; (void)timeout;
    return 0;
}

/* ============================================================
 * Debug/Logging
 * ============================================================ */
void DbgPrint(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

void XeLog(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

/* ============================================================
 * Video/Input (stubs)
 * ============================================================ */
uint32_t XGetVideoMode(void)
{
    return 0; /* 640x480 @ 60Hz */
}

uint32_t XGetGamepadState(uint32_t port, void *state)
{
    (void)port; (void)state;
    return 0xC0000001; /* Not connected */
}

uint32_t XInputGetState(uint32_t user_index, void *state)
{
    (void)user_index; (void)state;
    return 0xC0000001;
}

/* ============================================================
 * Filesystem (stubs)
 * ============================================================ */
uint32_t NtCreateFile(void *file_handle, uint32_t access,
                      void *object_attr, void *io_status,
                      void *alloc_size, uint32_t file_attr,
                      uint32_t share_access, uint32_t create_disp,
                      uint32_t create_options, void *ea_buffer,
                      uint32_t ea_length)
{
    (void)file_handle; (void)access; (void)object_attr; (void)io_status;
    (void)alloc_size; (void)file_attr; (void)share_access; (void)create_disp;
    (void)create_options; (void)ea_buffer; (void)ea_length;
    return 0xC0000034; /* STATUS_OBJECT_NAME_NOT_FOUND */
}

uint32_t NtReadFile(uint32_t handle, void *event, void *apc,
                    void *apc_context, void *io_status,
                    void *buffer, uint32_t length,
                    uint64_t *offset, void *key)
{
    (void)handle; (void)event; (void)apc; (void)apc_context;
    (void)io_status; (void)buffer; (void)length; (void)offset; (void)key;
    return 0xC0000001;
}

uint32_t NtClose(uint32_t handle)
{
    (void)handle;
    return 0;
}

/* ============================================================
 * Audio (stubs)
 * ============================================================ */
uint32_t XAudioCreate(void *device, uint32_t flags)
{
    (void)device; (void)flags;
    return 0;
}

uint32_t XAudioSubmit(void *buffer, uint32_t size)
{
    (void)buffer; (void)size;
    return 0;
}

/* ============================================================
 * Utilidades (stubs)
 * ============================================================ */
uint32_t RtlGetVersion(void *version_info)
{
    (void)version_info;
    return 0;
}

uint32_t RtlInitializeCriticalSection(void *cs)
{
    (void)cs;
    return 0;
}

uint32_t RtlEnterCriticalSection(void *cs)
{
    (void)cs;
    return 0;
}

uint32_t RtlLeaveCriticalSection(void *cs)
{
    (void)cs;
    return 0;
}

uint32_t RtlDeleteCriticalSection(void *cs)
{
    (void)cs;
    return 0;
}