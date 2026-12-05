#include "export_resolver.h"
#include "xboxkrnl_ordinals.h"
#include "ps3_log.h"
#include <string.h>
#include <stdio.h>

/* Forward declaration de las tablas de exports */
static export_entry_t g_xboxkrnl_exports[MAX_EXPORTS_PER_TABLE];
static uint32_t g_xboxkrnl_export_count = 0;

/* Inicializa la tabla de exports de xboxkrnl */
static void init_xboxkrnl_exports(void)
{
    if (g_xboxkrnl_export_count > 0) return;
    
    ps3Log("[EXPORT] Inicializando xboxkrnl ordinals (count=%d)...", XBOXKRNL_ORDINAL_COUNT);
    
    for (size_t i = 0; i < XBOXKRNL_ORDINAL_COUNT; i++) {
        const xboxkrnl_ordinal_entry_t *entry = &g_xboxkrnl_ordinals[i];
        if (!entry->name) continue;
        
        g_xboxkrnl_exports[g_xboxkrnl_export_count].ordinal = entry->ordinal;
        g_xboxkrnl_exports[g_xboxkrnl_export_count].name = entry->name;
        g_xboxkrnl_exports[g_xboxkrnl_export_count].address = 0;
        g_xboxkrnl_exports[g_xboxkrnl_export_count].thunk_address = 0;
        g_xboxkrnl_exports[g_xboxkrnl_export_count].implemented = 0;
        g_xboxkrnl_export_count++;
    }
    ps3Log("[EXPORT] xboxkrnl exports inicializados: %u", g_xboxkrnl_export_count);
}

void export_resolver_init(export_resolver_t *resolver)
{
    if (!resolver) return;
    memset(resolver, 0, sizeof(export_resolver_t));
    init_xboxkrnl_exports();
}

int export_resolver_register_table(export_resolver_t *resolver,
                                   const char *module_name,
                                   const export_entry_t *exports,
                                   uint32_t count)
{
    if (!resolver || !module_name || !exports || count == 0) return -1;
    if (resolver->table_count >= MAX_EXPORT_TABLES) return -1;
    if (count > MAX_EXPORTS_PER_TABLE) return -1;
    
    export_table_t *table = &resolver->tables[resolver->table_count];
    table->module_name = module_name;
    table->count = count;
    memcpy(table->exports, exports, count * sizeof(export_entry_t));
    resolver->table_count++;
    return 0;
}

export_entry_t* export_resolver_get_by_ordinal(export_resolver_t *resolver,
                                               const char *module_name,
                                               uint16_t ordinal)
{
    if (!resolver || !module_name) return NULL;
    
    for (uint32_t i = 0; i < resolver->table_count; i++) {
        export_table_t *table = &resolver->tables[i];
        if (strcasecmp(table->module_name, module_name) == 0) {
            for (uint32_t j = 0; j < table->count; j++) {
                if (table->exports[j].ordinal == ordinal) {
                    return &table->exports[j];
                }
            }
        }
    }
    return NULL;
}

export_entry_t* export_resolver_get_by_name(export_resolver_t *resolver,
                                            const char *module_name,
                                            const char *name)
{
    if (!resolver || !module_name || !name) return NULL;
    
    for (uint32_t i = 0; i < resolver->table_count; i++) {
        export_table_t *table = &resolver->tables[i];
        if (strcasecmp(table->module_name, module_name) == 0) {
            for (uint32_t j = 0; j < table->count; j++) {
                if (table->exports[j].name && 
                    strcasecmp(table->exports[j].name, name) == 0) {
                    return &table->exports[j];
                }
            }
        }
    }
    return NULL;
}

export_entry_t* export_resolver_find_global(export_resolver_t *resolver,
                                            const char *name)
{
    if (!resolver || !name) return NULL;
    
    for (uint32_t i = 0; i < resolver->table_count; i++) {
        export_table_t *table = &resolver->tables[i];
        for (uint32_t j = 0; j < table->count; j++) {
            if (table->exports[j].name && 
                strcasecmp(table->exports[j].name, name) == 0) {
                return &table->exports[j];
            }
        }
    }
    return NULL;
}

void export_resolver_register_xboxkrnl(export_resolver_t *resolver)
{
    init_xboxkrnl_exports();
    ps3Log("[EXPORT] Registrando xboxkrnl: %u exports", g_xboxkrnl_export_count);
    int ret = export_resolver_register_table(resolver, "xboxkrnl", g_xboxkrnl_exports, g_xboxkrnl_export_count);
    ps3Log("[EXPORT] Registro xboxkrnl: %s (table_count=%u)", ret == 0 ? "OK" : "FAIL", resolver ? resolver->table_count : 0);
}

void export_resolver_dump_stats(export_resolver_t *resolver)
{
    if (!resolver) return;
    
    uint32_t total_exports = 0;
    uint32_t implemented = 0;
    
    for (uint32_t i = 0; i < resolver->table_count; i++) {
        export_table_t *table = &resolver->tables[i];
        uint32_t impl = 0;
        for (uint32_t j = 0; j < table->count; j++) {
            if (table->exports[j].implemented) impl++;
        }
        total_exports += table->count;
        implemented += impl;
        ps3Log("[EXPORT] %s: %u exports, %u implemented", 
               table->module_name, table->count, impl);
    }
    ps3Log("[EXPORT] Total: %u exports, %u implemented (%.1f%%)",
           total_exports, implemented, 
           total_exports ? (100.0 * implemented / total_exports) : 0.0);
}