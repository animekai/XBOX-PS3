#ifndef XBOX_D3D8_HLE_H
#define XBOX_D3D8_HLE_H

#include <stdint.h>

#define D3D_SDK_VERSION 220

void d3d8_hle_init(void);
void* Direct3DCreate8(uint32_t SDKVersion);
int d3d8_hle_resolve_imports(void* xbe_buf, size_t xbe_size);

#endif