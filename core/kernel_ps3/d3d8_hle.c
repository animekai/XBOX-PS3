/*
 * d3d8_hle.c - Minimal D3D8 HLE for Xbox on PS3
 * Solo lo indispensable: Direct3DCreate8, CreateDevice, Present, Clear
 */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "vm_ps3.h"
#include "ps3_log.h"

#define D3D_SDK_VERSION 220

typedef uint32_t D3DCOLOR;
typedef uint32_t DWORD;
typedef int32_t  INT;
typedef uint32_t UINT;
typedef float    FLOAT;
typedef void*    HANDLE;
typedef void*    HWND;
typedef uint32_t BOOL;

typedef enum { D3DDEVTYPE_HAL = 1, D3DDEVTYPE_REF = 2 } D3DDEVTYPE;
typedef enum { D3DSWAPEFFECT_DISCARD = 1 } D3DSWAPEFFECT;
typedef enum { D3DFMT_X8R8G8B8 = 22 } D3DFORMAT;
typedef enum { D3DMULTISAMPLE_NONE = 0 } D3DMULTISAMPLE_TYPE;
typedef enum { D3DCREATE_SOFTWARE_VERTEXPROCESSING = 0x20 } D3DCREATE;

typedef struct {
    UINT BackBufferWidth;
    UINT BackBufferHeight;
    D3DFORMAT BackBufferFormat;
    UINT BackBufferCount;
    UINT MultiSampleType;
    DWORD MultiSampleQuality;
    UINT SwapEffect;
    HWND hDeviceWindow;
    BOOL Windowed;
    BOOL EnableAutoDepthStencil;
    UINT AutoDepthStencilFormat;
    DWORD Flags;
    UINT FullScreen_RefreshRateInHz;
    UINT PresentationInterval;
} D3DPRESENT_PARAMETERS;

/* ============================================================
 * VTables (COM interfaces) - minimal
 * ============================================================ */
struct IDirect3D8;
struct IDirect3DDevice8;

struct IDirect3D8 {
    uint32_t (*QueryInterface)(struct IDirect3D8*, void*, void**);
    uint32_t (*AddRef)(struct IDirect3D8*);
    uint32_t (*Release)(struct IDirect3D8*);
    uint32_t (*CreateDevice)(struct IDirect3D8*, UINT, UINT, void*, DWORD, void*, struct IDirect3DDevice8**);
};

struct IDirect3DDevice8 {
    uint32_t (*QueryInterface)(struct IDirect3DDevice8*, void*, void**);
    uint32_t (*AddRef)(struct IDirect3DDevice8*);
    uint32_t (*Release)(struct IDirect3DDevice8*);
    uint32_t (*Present)(struct IDirect3DDevice8*, void*, void*, void*, void*);
    uint32_t (*Clear)(struct IDirect3DDevice8*, DWORD, void*, DWORD, DWORD, float, DWORD);
    uint32_t (*BeginScene)(struct IDirect3DDevice8*);
    uint32_t (*EndScene)(struct IDirect3DDevice8*);
    uint32_t (*SetRenderState)(struct IDirect3DDevice8*, DWORD, DWORD);
    uint32_t (*CreateVertexBuffer)(struct IDirect3DDevice8*, UINT, DWORD, DWORD, DWORD, void**);
    uint32_t (*CreateIndexBuffer)(struct IDirect3DDevice8*, UINT, DWORD, DWORD, DWORD, void**);
    uint32_t (*CreateTexture)(struct IDirect3DDevice8*, UINT, UINT, UINT, DWORD, DWORD, DWORD, void**);
    uint32_t (*SetStreamSource)(struct IDirect3DDevice8*, UINT, void*, UINT);
    uint32_t (*SetIndices)(struct IDirect3DDevice8*, void*, UINT);
    uint32_t (*SetVertexShader)(struct IDirect3DDevice8*, DWORD);
    uint32_t (*SetVertexDeclaration)(struct IDirect3DDevice8*, DWORD);
    uint32_t (*SetTexture)(struct IDirect3DDevice8*, DWORD, void*);
    uint32_t (*DrawPrimitiveUP)(struct IDirect3DDevice8*, DWORD, UINT, void*, UINT);
    uint32_t (*DrawIndexedPrimitiveUP)(struct IDirect3DDevice8*, DWORD, UINT, UINT, UINT, void*, DWORD, void*, UINT);
    uint32_t (*SetTextureStageState)(struct IDirect3DDevice8*, DWORD, DWORD, DWORD);
    uint32_t (*SetSamplerState)(struct IDirect3DDevice8*, DWORD, DWORD, DWORD);
    uint32_t (*SetTransform)(struct IDirect3DDevice8*, DWORD, void*);
    uint32_t (*SetViewport)(struct IDirect3DDevice8*, void*);
};

/* ============================================================
 * Implementación
 * ============================================================ */
typedef struct {
    struct IDirect3D8 vtbl;
    int refcount;
} d3d8_t;

typedef struct {
    struct IDirect3DDevice8 vtbl;
    int refcount;
} d3d8_device_t;

static d3d8_t g_d3d8 = {0};
static d3d8_device_t g_d3d8_device = {0};

/* Forward declarations */
static uint32_t d3d8_QueryInterface(struct IDirect3D8* This, void* riid, void** ppvObj);
static uint32_t d3d8_AddRef(struct IDirect3D8* This);
static uint32_t d3d8_Release(struct IDirect3D8* This);
static uint32_t d3d8_CreateDevice(struct IDirect3D8* This, UINT Adapter, UINT DeviceType,
                                   void* hFocusWindow, DWORD BehaviorFlags, void* pPresentationParameters,
                                   struct IDirect3DDevice8** ppReturnedDeviceInterface);

static uint32_t dev_QueryInterface(struct IDirect3DDevice8* This, void* riid, void** ppvObj);
static uint32_t dev_AddRef(struct IDirect3DDevice8* This);
static uint32_t dev_Release(struct IDirect3DDevice8* This);
static uint32_t dev_Present(struct IDirect3DDevice8* This, void* pSourceRect, void* pDestRect,
                            void* hDestWindowOverride, void* pDirtyRegion);
static uint32_t dev_Clear(struct IDirect3DDevice8* This, DWORD Count, void* pRects,
                          DWORD Flags, DWORD Color, float Z, DWORD Stencil);
static uint32_t dev_BeginScene(struct IDirect3DDevice8* This);
static uint32_t dev_EndScene(struct IDirect3DDevice8* This);
static uint32_t dev_SetRenderState(struct IDirect3DDevice8* This, DWORD State, DWORD Value);
static uint32_t dev_CreateVertexBuffer(struct IDirect3DDevice8* This, UINT Length, DWORD Usage, DWORD FVF, DWORD Pool, void** ppVertexBuffer);
static uint32_t dev_CreateIndexBuffer(struct IDirect3DDevice8* This, UINT Length, DWORD Usage, DWORD Format, DWORD Pool, void** ppIndexBuffer);
static uint32_t dev_CreateTexture(struct IDirect3DDevice8* This, UINT Width, UINT Height, UINT Levels, DWORD Usage, DWORD Format, DWORD Pool, void** ppTexture);
static uint32_t dev_SetStreamSource(struct IDirect3DDevice8* This, UINT StreamNumber, void* pStreamData, UINT Stride);
static uint32_t dev_SetIndices(struct IDirect3DDevice8* This, void* pIndexData, UINT BaseVertexIndex);
static uint32_t dev_SetVertexShader(struct IDirect3DDevice8* This, DWORD Handle);
static uint32_t dev_SetVertexDeclaration(struct IDirect3DDevice8* This, DWORD Handle);
static uint32_t dev_SetTexture(struct IDirect3DDevice8* This, DWORD Stage, void* pTexture);
static uint32_t dev_DrawPrimitiveUP(struct IDirect3DDevice8* This, DWORD PrimitiveType, UINT PrimitiveCount, void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
static uint32_t dev_DrawIndexedPrimitiveUP(struct IDirect3DDevice8* This, DWORD PrimitiveType, UINT MinIndex, UINT NumVertices, UINT PrimitiveCount, void* pIndexData, DWORD IndexDataFormat, void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
static uint32_t dev_SetTextureStageState(struct IDirect3DDevice8* This, DWORD Stage, DWORD Type, DWORD Value);
static uint32_t dev_SetSamplerState(struct IDirect3DDevice8* This, DWORD Sampler, DWORD Type, DWORD Value);
static uint32_t dev_SetTransform(struct IDirect3DDevice8* This, DWORD State, void* pMatrix);
static uint32_t dev_SetViewport(struct IDirect3DDevice8* This, void* pViewport);

/* ============================================================
 * VTable initialization
 * ============================================================ */
static const struct IDirect3D8 g_d3d8_vtbl = {
    .QueryInterface = d3d8_QueryInterface,
    .AddRef = d3d8_AddRef,
    .Release = d3d8_Release,
    .CreateDevice = d3d8_CreateDevice,
};

static const struct IDirect3DDevice8 g_dev_vtbl = {
    .QueryInterface = dev_QueryInterface,
    .AddRef = dev_AddRef,
    .Release = dev_Release,
    .Present = dev_Present,
    .Clear = dev_Clear,
    .BeginScene = dev_BeginScene,
    .EndScene = dev_EndScene,
    .SetRenderState = dev_SetRenderState,
    .CreateVertexBuffer = dev_CreateVertexBuffer,
    .CreateIndexBuffer = dev_CreateIndexBuffer,
    .CreateTexture = dev_CreateTexture,
    .SetStreamSource = dev_SetStreamSource,
    .SetIndices = dev_SetIndices,
    .SetVertexShader = dev_SetVertexShader,
    .SetVertexDeclaration = dev_SetVertexDeclaration,
    .SetTexture = dev_SetTexture,
    .DrawPrimitiveUP = dev_DrawPrimitiveUP,
    .DrawIndexedPrimitiveUP = dev_DrawIndexedPrimitiveUP,
    .SetTextureStageState = dev_SetTextureStageState,
    .SetSamplerState = dev_SetSamplerState,
    .SetTransform = dev_SetTransform,
    .SetViewport = dev_SetViewport,
};

/* ============================================================
 * Implementación de métodos
 * ============================================================ */
static uint32_t d3d8_QueryInterface(struct IDirect3D8* This, void* riid, void** ppvObj) {
    return 0x80004002; /* E_NOINTERFACE */
}

static uint32_t d3d8_AddRef(struct IDirect3D8* This) {
    return ++g_d3d8.refcount;
}

static uint32_t d3d8_Release(struct IDirect3D8* This) {
    if (--g_d3d8.refcount == 0) return 0;
    return g_d3d8.refcount;
}

static uint32_t d3d8_CreateDevice(struct IDirect3D8* This, UINT Adapter, UINT DeviceType,
                                   void* hFocusWindow, DWORD BehaviorFlags,
                                   void* pPresentationParameters,
                                   struct IDirect3DDevice8** ppReturnedDeviceInterface) {
    ps3Log("[D3D8] CreateDevice: Adapter=%u Flags=0x%X", Adapter, BehaviorFlags);

    g_d3d8_device.vtbl = g_dev_vtbl;
    g_d3d8_device.refcount = 1;
    *ppReturnedDeviceInterface = (void*)&g_d3d8_device;

    ps3Log("[D3D8] CreateDevice OK");
    return 0; /* D3D_OK */
}

static uint32_t dev_QueryInterface(struct IDirect3DDevice8* This, void* riid, void** ppvObj) {
    return 0x80004002;
}

static uint32_t dev_AddRef(struct IDirect3DDevice8* This) {
    return ++g_d3d8_device.refcount;
}

static uint32_t dev_Release(struct IDirect3DDevice8* This) {
    if (--g_d3d8_device.refcount == 0) return 0;
    return g_d3d8_device.refcount;
}

/* ============================================================
 * Exportación D3D8: Direct3DCreate8
 * ============================================================ */
void* Direct3DCreate8(UINT SDKVersion) {
    ps3Log("[D3D8] Direct3DCreate8(SDKVersion=%u)", SDKVersion);
    if (SDKVersion != 220) return NULL;

    g_d3d8.vtbl = g_d3d8_vtbl;
    g_d3d8.refcount = 1;
    return (void*)&g_d3d8;
}

/* ============================================================
 * D3D8 Device method implementations - Rendering pipeline
 * ============================================================ */

static uint32_t dev_CreateVertexBuffer(struct IDirect3DDevice8* This, UINT Length, DWORD Usage, DWORD FVF, DWORD Pool, void** ppVertexBuffer) {
    ps3Log("[D3D8] CreateVertexBuffer: Length=%u FVF=0x%X", Length, FVF);
    *ppVertexBuffer = malloc(Length);
    return *ppVertexBuffer ? 0 : 0x8007000E;
}

static uint32_t dev_CreateIndexBuffer(struct IDirect3DDevice8* This, UINT Length, DWORD Usage, DWORD Format, DWORD Pool, void** ppIndexBuffer) {
    ps3Log("[D3D8] CreateIndexBuffer: Length=%u Format=%u", Length, Format);
    *ppIndexBuffer = malloc(Length);
    return *ppIndexBuffer ? 0 : 0x8007000E;
}

static uint32_t dev_CreateTexture(struct IDirect3DDevice8* This, UINT Width, UINT Height, UINT Levels, DWORD Usage, DWORD Format, DWORD Pool, void** ppTexture) {
    ps3Log("[D3D8] CreateTexture: %ux%u Levels=%u Format=%u", Width, Height, Levels, Format);
    *ppTexture = malloc(Width * Height * 4);
    return *ppTexture ? 0 : 0x8007000E;
}

static uint32_t dev_SetStreamSource(struct IDirect3DDevice8* This, UINT StreamNumber, void* pStreamData, UINT Stride) {
    ps3Log("[D3D8] SetStreamSource: Stream=%u Stride=%u", StreamNumber, Stride);
    return 0;
}

static uint32_t dev_SetIndices(struct IDirect3DDevice8* This, void* pIndexData, UINT BaseVertexIndex) {
    ps3Log("[D3D8] SetIndices: BaseVertexIndex=%u", BaseVertexIndex);
    return 0;
}

static uint32_t dev_SetVertexShader(struct IDirect3DDevice8* This, DWORD Handle) {
    ps3Log("[D3D8] SetVertexShader: Handle=0x%X", Handle);
    return 0;
}

static uint32_t dev_SetVertexDeclaration(struct IDirect3DDevice8* This, DWORD Handle) {
    ps3Log("[D3D8] SetVertexDeclaration: Handle=0x%X", Handle);
    return 0;
}

static uint32_t dev_SetTexture(struct IDirect3DDevice8* This, DWORD Stage, void* pTexture) {
    ps3Log("[D3D8] SetTexture: Stage=%u", Stage);
    return 0;
}

static uint32_t dev_DrawPrimitiveUP(struct IDirect3DDevice8* This, DWORD PrimitiveType, UINT PrimitiveCount, void* pVertexStreamZeroData, UINT VertexStreamZeroStride) {
    ps3Log("[D3D8] DrawPrimitiveUP: Type=%u Count=%u Stride=%u", PrimitiveType, PrimitiveCount, VertexStreamZeroStride);
    
    if (PrimitiveType != 4) { // D3DPT_TRIANGLELIST = 4
        ps3Log("[D3D8] Unsupported primitive type: %u", PrimitiveType);
        return 0;
    }
    
    uint32_t* fb = (uint32_t*)vm_translate(0x03F00000);
    if (!fb) return 0;
    
    uint8_t* vdata = (uint8_t*)vm_translate((uint32_t)pVertexStreamZeroData);
    if (!vdata) return 0;
    
    // Assume FVF: XYZ (12 bytes) + optional color (4 bytes) = 16 or 20+ bytes
    // For simplicity, assume stride contains at least XYZ (12 bytes)
    int stride = VertexStreamZeroStride;
    if (stride < 12) stride = 12;
    
    uint32_t* fb_ptr = fb;
    int fb_w = 640, fb_h = 480;
    
    for (UINT i = 0; i < PrimitiveCount; i++) {
        float* v0 = (float*)(vdata + i * 3 * stride);
        float* v1 = (float*)(vdata + i * 3 * stride + stride);
        float* v2 = (float*)(vdata + i * 3 * stride + 2 * stride);
        
        // Simple screen-space triangle (assume already transformed to screen space)
        int x0 = (int)v0[0], y0 = (int)v0[1];
        int x1 = (int)v1[0], y1 = (int)v1[1];
        int x2 = (int)v2[0], y2 = (int)v2[1];
        
        // Clamp to screen
        x0 = x0 < 0 ? 0 : (x0 >= 640 ? 639 : x0);
        x1 = x1 < 0 ? 0 : (x1 >= 640 ? 639 : x1);
        x2 = x2 < 0 ? 0 : (x2 >= 640 ? 639 : x2);
        y0 = y0 < 0 ? 0 : (y0 >= 480 ? 479 : y0);
        y1 = y1 < 0 ? 0 : (y1 >= 480 ? 479 : y1);
        y2 = y2 < 0 ? 0 : (y2 >= 480 ? 479 : y2);
        
        // Simple flat color (white)
        uint32_t color = 0xFFFFFFFF;
        
        // Draw triangle using simple bounding box rasterization
        int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
        int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
        int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
        int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
        
        if (minx < 0) minx = 0;
        if (maxx >= 640) maxx = 639;
        if (miny < 0) miny = 0;
        if (maxy >= 480) maxy = 479;
        
        // Edge functions for triangle rasterization
        int dx12 = x1 - x2, dy12 = y1 - y2;
        int dx20 = x2 - x0, dy20 = y2 - y0;
        int dx01 = x0 - x1, dy01 = y0 - y1;
        
        int bias0 = dx12 * (-y0) + dy12 * (x0);
        int bias1 = dx20 * (-y1) + dy20 * (y1);
        int bias2 = dx01 * (-y2) + dy01 * (x2);
        
        for (int y = miny; y <= maxy; y++) {
            for (int x = minx; x <= maxx; x++) {
                int w0 = dx12 * y + dy12 * x + bias0;
                int w1 = dx20 * y + dy20 * x + bias1;
                int w2 = dx01 * y + dy01 * x + bias2;
                
                if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
                    fb[y * 640 + x] = 0xFFFF0000; // Red triangle
                }
            }
        }
    }
    
    return 0;
}

static uint32_t dev_DrawIndexedPrimitiveUP(struct IDirect3DDevice8* This, DWORD PrimitiveType, UINT MinIndex, UINT NumVertices, UINT PrimitiveCount, void* pIndexData, DWORD IndexDataFormat, void* pVertexStreamZeroData, UINT VertexStreamZeroStride) {
    ps3Log("[D3D8] DrawIndexedPrimitiveUP: Type=%u Count=%u Vertices=%u Stride=%u", PrimitiveType, PrimitiveCount, NumVertices, VertexStreamZeroStride);
    return 0;
}


/* ============================================================
 * Inicialización D3D8 HLE
 * ============================================================ */
void d3d8_hle_init(void) {
    ps3Log("[D3D8] HLE inicializado (minimal)");
    g_d3d8.vtbl = g_d3d8_vtbl;
    g_d3d8.refcount = 0;
    memset(&g_d3d8_device, 0, sizeof(g_d3d8_device));
}

/* ============================================================
 * Original D3D8 Device methods (used by vtable)
 * ============================================================ */
static uint32_t dev_Present(struct IDirect3DDevice8* This, void* pSourceRect, void* pDestRect,
                            void* hDestWindowOverride, void* pDirtyRegion) {
    ps3Log("[D3D8] Present");
    return 0; /* Nuestro blit en main.cpp ya hace el present al RSX */
}

static uint32_t dev_Clear(struct IDirect3DDevice8* This, DWORD Count, void* pRects,
                          DWORD Flags, DWORD Color, float Z, DWORD Stencil) {
    ps3Log("[D3D8] Clear: Flags=0x%X Color=0x%08X Z=%f Stencil=%u", Flags, Color, Z, Stencil);
    uint32_t* fb = (uint32_t*)vm_translate(0x03F00000);
    if (fb) {
        uint32_t c = Color | 0xFF000000;
        for (int i = 0; i < 640*480; i++) ((uint32_t*)fb)[i] = c;
    }
    return 0;
}

static uint32_t dev_BeginScene(struct IDirect3DDevice8* This) {
    ps3Log("[D3D8] BeginScene");
    return 0;
}

static uint32_t dev_EndScene(struct IDirect3DDevice8* This) {
    ps3Log("[D3D8] EndScene");
    return 0;
}

static uint32_t dev_SetRenderState(struct IDirect3DDevice8* This, DWORD State, DWORD Value) {
    ps3Log("[D3D8] SetRenderState: State=%u Value=0x%X", State, Value);
    return 0;
}

static uint32_t dev_SetTextureStageState(struct IDirect3DDevice8* This, DWORD Stage, DWORD Type, DWORD Value) {
    ps3Log("[D3D8] SetTextureStageState: Stage=%u Type=%u Value=0x%X", Stage, Type, Value);
    return 0;
}

static uint32_t dev_SetSamplerState(struct IDirect3DDevice8* This, DWORD Sampler, DWORD Type, DWORD Value) {
    ps3Log("[D3D8] SetSamplerState: Sampler=%u Type=%u Value=0x%X", Sampler, Type, Value);
    return 0;
}

static uint32_t dev_SetTransform(struct IDirect3DDevice8* This, DWORD State, void* pMatrix) {
    ps3Log("[D3D8] SetTransform: State=%u", State);
    return 0;
}

static uint32_t dev_SetViewport(struct IDirect3DDevice8* This, void* pViewport) {
    ps3Log("[D3D8] SetViewport");
    return 0;
}