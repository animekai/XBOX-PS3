#include "xboxkrnl_ordinals.h"
#include <string.h>

const char* xboxkrnl_get_name_by_ordinal(uint32_t ordinal)
{
    for (size_t i = 0; i < XBOXKRNL_ORDINAL_COUNT; i++) {
        if (g_xboxkrnl_ordinals[i].ordinal == ordinal) {
            return g_xboxkrnl_ordinals[i].name;
        }
    }
    return NULL;
}

uint32_t xboxkrnl_get_ordinal_by_name(const char *name)
{
    if (!name) return 0xFFFFFFFF;
    
    for (size_t i = 0; i < XBOXKRNL_ORDINAL_COUNT; i++) {
        if (g_xboxkrnl_ordinals[i].name && 
            strcasecmp(g_xboxkrnl_ordinals[i].name, name) == 0) {
            return g_xboxkrnl_ordinals[i].ordinal;
        }
    }
    return 0xFFFFFFFF;
}