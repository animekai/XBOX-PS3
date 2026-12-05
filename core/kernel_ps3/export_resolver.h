#ifndef XBOX_KERNEL_EXPORT_RESOLVER_H
#define XBOX_KERNEL_EXPORT_RESOLVER_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * Export Resolver (basado en Xenia ExportResolver)
 * Resuelve imports por ordinal y nombre
 * ============================================================ */

#define MAX_EXPORT_TABLES 32
#define MAX_EXPORTS_PER_TABLE 600
#define MAX_EXPORT_NAME 96

typedef struct {
    uint16_t ordinal;
    const char *name;
    uint32_t address;      /* Dirección en memoria huésped (VA) */
    uint32_t thunk_address; /* Dirección del thunk (si aplica) */
    uint8_t implemented;    /* 1 = implementado, 0 = stub */
} export_entry_t;

typedef struct {
    const char *module_name;
    export_entry_t exports[MAX_EXPORTS_PER_TABLE];
    uint32_t count;
} export_table_t;

typedef struct {
    export_table_t tables[MAX_EXPORT_TABLES];
    uint32_t table_count;
} export_resolver_t;

/* Inicializa el resolver */
void export_resolver_init(export_resolver_t *resolver);

/* Registra una tabla de exports (ej. xboxkrnl, xapi, xam, etc.) */
int export_resolver_register_table(export_resolver_t *resolver,
                                   const char *module_name,
                                   const export_entry_t *exports,
                                   uint32_t count);

/* Busca export por ordinal en un módulo */
export_entry_t* export_resolver_get_by_ordinal(export_resolver_t *resolver,
                                               const char *module_name,
                                               uint16_t ordinal);

/* Busca export por nombre en un módulo */
export_entry_t* export_resolver_get_by_name(export_resolver_t *resolver,
                                            const char *module_name,
                                            const char *name);

/* Busca export global (en todos los módulos registrados) */
export_entry_t* export_resolver_find_global(export_resolver_t *resolver,
                                            const char *name);

/* Registra la tabla de exports de xboxkrnl */
void export_resolver_register_xboxkrnl(export_resolver_t *resolver);

/* Imprime estadísticas del resolver */
void export_resolver_dump_stats(export_resolver_t *resolver);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_KERNEL_EXPORT_RESOLVER_H */