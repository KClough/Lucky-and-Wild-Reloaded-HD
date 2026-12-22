/* Mac stand-in for the parts of libctru that n3ds/video_3ds.c uses: renders its quads in software (stub.c). */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#define CPU_TICKS_PER_MSEC 268111.856
u64 svcGetSystemTick(void);
static inline void *linearAlloc(size_t n) { return calloc(1, n); }
static inline void gfxSet3D(bool on) { (void)on; }
static inline void gfxSetWide(bool on) { (void)on; }
typedef enum { GFX_TOP, GFX_BOTTOM } gfxScreen_t;
typedef enum { GFX_LEFT, GFX_RIGHT } gfx3dSide_t;
#define GX_TRANSFER_FLIP_VERT(x) 0
#define GX_TRANSFER_OUT_TILED(x) 0
#define GX_TRANSFER_RAW_COPY(x) 0
#define GX_TRANSFER_IN_FORMAT(x) 0
#define GX_TRANSFER_OUT_FORMAT(x) 0
#define GX_TRANSFER_SCALING(x) 0
#define GX_TRANSFER_FMT_RGBA8 0
#define GX_TRANSFER_FMT_RGB8 0
#define GX_TRANSFER_SCALE_XY 0
#define GX_TRANSFER_SCALE_X 0
