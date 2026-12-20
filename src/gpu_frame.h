#ifndef LW_GPU_FRAME_H
#define LW_GPU_FRAME_H
#include "lw.h"

#define LW_GPU_LINE_INTS 68     /* 17 RGBA texels per line */
#define LW_GPU_MAX_TILES 8192
#define LW_GPU_MAX_IDX (4096 * 32)

/* Everything the GPU renderer needs for one frame. */
typedef struct {
    s32 line[LW_VIS_H][LW_GPU_LINE_INTS];
    s32 tiles[LW_GPU_MAX_TILES][16];
    int ntiles;
    s32 line_list[LW_VIS_H][2];   /* offset, count into idx */
    u16 idx[LW_GPU_MAX_IDX];
    u16 c123_vram[0x8000];
    u16 roz_vram[0x8000];
    u16 road[0x10000];
    u32 palette[0x2001];
} lw_gpu_frame;

void lw_video_set_gpu(int on);
int  lw_video_gpu(void);
const lw_gpu_frame *lw_video_gpu_frame(void);

#endif
