#ifndef XBOX_KERNEL_PS3_H
#define XBOX_KERNEL_PS3_H

#include <stdint.h>
#include <stddef.h>
#include "cpu_interp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * Kernel HLE PS3 - Implementación de APIs Xbox kernel
 * ============================================================
 * Solo las funciones necesarias para boot Tetris Worlds.
 * Llamadas desde CPU via INT 0x2E (syscall) o thunks directos.
 * ============================================================ */

/* Contexto del kernel (estado global) */
typedef struct {
    uint32_t tick_count;           /* GetTickCount */
    uint64_t perf_counter;         /* KeQueryPerformanceCounter */
    uint32_t thread_id_counter;    /* Para CreateThread */
    void *heap_base;               /* Heap para VirtualAlloc */
    size_t heap_size;
    size_t heap_used;
} kernel_state_t;

extern kernel_state_t g_kernel;

/* Inicializa kernel HLE */
int kernel_init(void);

/* Limpia kernel */
void kernel_shutdown(void);

/* Dispatch de syscall (INT 0x2E) desde CPU */
uint32_t kernel_syscall(cpu_state_t *cpu, uint32_t syscall_num, uint32_t *args);

/* ============================================================
 * xboxkrnl.exe exports (thunks directos)
 * ============================================================ */

/* Tiempo */
uint32_t XeGetTickCount(void);
uint64_t KeQueryPerformanceCounter(uint64_t *frequency);
uint32_t KeQuerySystemTime(void);

/* Memoria */
void *MmAllocateContiguousMemory(size_t size, uint32_t alignment);
void MmFreeContiguousMemory(void *ptr);
void *VirtualAlloc(void *addr, size_t size, uint32_t allocation_type, uint32_t protect);
int VirtualFree(void *addr, size_t size, uint32_t free_type);
void *MmPersistContiguousMemory(void *ptr, size_t size, uint32_t flags);

/* Threads */
uint32_t CreateThread(void *security, uint32_t stack_size,
                      void *start_addr, void *param,
                      uint32_t flags, uint32_t *thread_id);
int CloseHandle(uint32_t handle);
uint32_t GetCurrentThreadId(void);
int SetThreadPriority(uint32_t thread_handle, int priority);
uint32_t Sleep(uint32_t milliseconds);

/* Sincronización */
uint32_t KeInitializeEvent(void *event, int type, int initial_state);
uint32_t KeSetEvent(void *event, int increment, int wait);
uint32_t KeWaitForSingleObject(void *object, int wait_reason,
                               int wait_mode, int alertable,
                               uint64_t *timeout);

/* Debug/Logging */
void DbgPrint(const char *fmt, ...);
void XeLog(const char *fmt, ...);

/* Video/Input (stubs) */
uint32_t XGetVideoMode(void);
uint32_t XGetGamepadState(uint32_t port, void *state);
uint32_t XInputGetState(uint32_t user_index, void *state);

/* Filesystem */
uint32_t NtCreateFile(void *file_handle, uint32_t access,
                      void *object_attr, void *io_status,
                      void *alloc_size, uint32_t file_attr,
                      uint32_t share_access, uint32_t create_disp,
                      uint32_t create_options, void *ea_buffer,
                      uint32_t ea_length);
uint32_t NtReadFile(uint32_t handle, void *event, void *apc,
                    void *apc_context, void *io_status,
                    void *buffer, uint32_t length,
                    uint64_t *offset, void *key);
uint32_t NtClose(uint32_t handle);

/* Audio */
uint32_t XAudioCreate(void *device, uint32_t flags);
uint32_t XAudioSubmit(void *buffer, uint32_t size);

/* Utilidades */
uint32_t RtlGetVersion(void *version_info);
uint32_t RtlInitializeCriticalSection(void *cs);
uint32_t RtlEnterCriticalSection(void *cs);
uint32_t RtlLeaveCriticalSection(void *cs);
uint32_t RtlDeleteCriticalSection(void *cs);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_KERNEL_PS3_H */