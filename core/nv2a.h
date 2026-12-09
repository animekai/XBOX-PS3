#ifndef NV2A_H
#define NV2A_H

#include <stdint.h>
#include <stdbool.h>

/* NV2A Register Base Addresses */
#define NV2A_BASE           0xFD000000u
#define NV2A_SIZE           0x01000000u

/* Key NV2A Register Offsets */
#define NV_PFIFO_RAMHT              0x002210
#define NV_PFIFO_CACHE1_STATUS      0x003214
#define NV_PFIFO_CACHE1_DMA_PUSH    0x003220
#define NV_PFIFO_CACHE1_DMA_INSTANCE 0x00322C
#define NV_PFIFO_CACHE1_DMA_PUT     0x003240
#define NV_PFIFO_CACHE1_DMA_GET     0x003244
#define NV_PFIFO_CACHE1_DMA_SUBROUTINE 0x00324C
#define NV_PFIFO_RUNOUT_STATUS      0x002400

#define NV_PGRAPH_INTR              0x400100
#define NV_PGRAPH_INTR_EN           0x400140
#define NV_PGRAPH_STATUS            0x400700
#define NV_PGRAPH_TRAPPED_ADDR      0x400704
#define NV_PGRAPH_TRAPPED_DATA_LOW  0x400708
#define NV_PGRAPH_SURFACE           0x400710
#define NV_PGRAPH_INCREMENT         0x40071C
#define NV_PGRAPH_FIFO              0x400720
#define NV_PGRAPH_COLORCLEARVALUE   0x40186C
#define NV_PGRAPH_ZSTENCILCLEARVALUE 0x401A88

#define NV_PFB_CSTATUS              0x10020C

#define NV_PCRTC_INTR_0             0x600100
#define NV_PCRTC_INTR_EN_0          0x600140
#define NV_PCRTC_START              0x600800
#define NV_PCRTC_RASTER             0x600808

#define NV_PVIDEO_BUFFER            0x008700
#define NV_PVIDEO_STOP              0x008704

#define NV_USER_DMA_PUT             0x800040
#define NV_USER_DMA_GET             0x800044
#define NV_USER_REF                 0x800048
#define NV_USER_DMA_PUT1            0x800080
#define NV_USER_DMA_PUT2            0x8000C0
#define NV_USER_DMA_PUT3            0x800100

/* NV2A Method Offsets */
#define NV_SET_OBJECT               0x00000000
#define NV11_SET_SURFACE_FORMAT     0x0180
#define NV10_CLEAR_SURFACE          0x0140
#define NV20_KELVIN                 0x1D00
#define NV20_CLEAR_SURFACE          0x1800
#define NV20_FLIP_INCREMENT_WRITE   0x0468

#define NV01_SUBCHANNEL             0x0000
#define NV01_SUBCHANNEL_METHOD      0x00000000

#define NV10_CLEAR_SURFACE          0x0140
#define NV11_SET_SURFACE_FORMAT     0x0180
#define NV20_KELVIN                 0x1D00
#define NV20_CLEAR_SURFACE          0x1800
#define NV20_FLIP_INCREMENT_WRITE   0x0468

/* Kelvin methods */
#define KELVIN_SET_SURFACE_COLOR      0x0200
#define KELVIN_SET_SURFACE_ZETA       0x0204
#define KELVIN_CLEAR_SURFACE          0x0250
#define KELVIN_BEGIN_END              0x0300
#define KELVIN_DRAW_ARRAYS            0x0304

#define NV01_SUBCHANNEL             0x0000
#define NV11_SET_SURFACE_FORMAT     0x0180
#define NV10_CLEAR_SURFACE          0x0140

#define NV01_SUBCHANNEL             0x0000
#define NV01_SUBCHANNEL_METHOD      0x00000000

#define NV11_SET_SURFACE_FORMAT     0x0180
#define NV10_CLEAR_SURFACE          0x0140
#define NV20_KELVIN                 0x1D00
#define NV20_CLEAR_SURFACE          0x1800
#define NV20_FLIP_INCREMENT_WRITE   0x0468

#define NV01_SUBCHANNEL             0x0000
#define NV01_SUBCHANNEL_METHOD      0x00000000

/* Method encoding */
#define NV_METHOD_SUBCHANNEL_SHIFT  13
#define NV_METHOD_OFFSET_MASK       0x1FFF
#define NV_METHOD_COUNT_MASK        0x7FF

/* NV2A State */
#define NV2A_RAMIN_SIZE         0x100000
#define NV2A_RAMIN_BASE         0x700000
#define NV2A_VRAM_SIZE          0x04000000

/* Pushbuffer */
#define NV2A_PB_SIZE            0x100000
#define NV2A_PB_MASK            0xFFFFF

/* NV2A Framebuffer */
#define NV2A_FRAMEBUFFER_ADDR   0xFD000000
#define NV20_FRAMEBUFFER_SIZE   (640 * 480 * 4)

/* NV2A State */
typedef struct {
    uint32_t regs[NV2A_SIZE / 4];
    uint8_t *vram;
    uint8_t *ramin;
    uint8_t *framebuffer;
    
    /* PFIFO */
    uint32_t pfifo_put;
    uint32_t pfifo_get;
    uint32_t pfifo_instance;
    uint8_t *pushbuffer;
    
    /* PGRAPH */
    uint32_t pgraph_class;
    uint32_t pgraph_surface;
    uint32_t pgraph_color_clear;
    uint32_t pgraph_z_clear;
    
    /* Framebuffer */
    uint32_t framebuffer_addr;
    uint32_t framebuffer_size;
    uint8_t *fb_ptr;
    
    /* PFIFO state */
    uint32_t pfifo_put;
    uint32_t pfifo_get;
    uint32_t pfifo_instance;
    uint8_t *pushbuffer_base;
    
    bool initialized;
} nv2a_state_t;

/* Function declarations */
void nv2a_init(void);
void nv2a_shutdown(void);
void nv2a_mmio_write32(uint32_t guest_va, uint32_t val);
uint32_t nv2a_mmio_read32(uint32_t guest_va);
void nv2a_decode_pushbuffer(void);
void nv2a_update_irq(void);

extern nv2a_state_t g_nv2a;

#endif /* NV2A_H */
