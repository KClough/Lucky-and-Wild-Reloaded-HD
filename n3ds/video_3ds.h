#ifndef LW_VIDEO_3DS_H
#define LW_VIDEO_3DS_H
#include "lw.h"
#include <stdio.h>
typedef struct { int quads, batches, sprites, built, evicted, tex_kb, cells, roadrows, stale, why, lost, view; float fill; u64 decode, build, wait; } lwv_stats;
extern lwv_stats lwv;
void lwv_open(void);
void lwv_close(void);
extern bool lwv_skip;      /* do not draw the next picture */
extern float lwv_slider, lwv_strength;      /* 3D: 0-1 from the slider; how deep, 1 = 7 pixels an eye */
extern bool lwv_half, lwv_notrim;      /* tests: 3D with half the columns, as when the GPU is late; draw hidden cells too */
extern bool lwv_exact;      /* pixel-exact picture: one game pixel a screen pixel, with a border */
extern bool lwv_sight; extern float lwv_sight_x, lwv_sight_y;      /* a sight of our own, for a game that draws none (Steel Gunner) */
extern FILE *lwv_dump;      /* list the next picture's sprites here */
#endif
