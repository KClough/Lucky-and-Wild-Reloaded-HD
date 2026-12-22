#pragma once
#include "3ds.h"
typedef enum { GPU_RGBA8, GPU_RGBA5551 } GPU_TEXCOLOR;
enum { GPU_NEAREST, GPU_LINEAR, GPU_REPEAT, GPU_CLAMP_TO_EDGE, GPU_FLOAT, GPU_CULL_NONE, GPU_TEXTURE0, GPU_REPLACE, GPU_GREATER, GPU_GEQUAL, GPU_BLEND_ADD,
       GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO, GPU_WRITE_COLOR, GPU_WRITE_ALL, GPU_TRIANGLES, C3D_UNSIGNED_SHORT, C3D_Both, GPU_VERTEX_SHADER,
       GPU_SCISSOR_NORMAL, GPU_RB_RGBA8, GPU_RB_DEPTH16, C3D_CLEAR_ALL };
#define C3D_DEFAULT_CMDBUF_SIZE 0x40000
typedef struct { void *data; u16 width, height; GPU_TEXCOLOR fmt; int wrap; } C3D_Tex;
typedef struct { struct { u16 width, height; } frameBuf; int eye; } C3D_RenderTarget;
typedef struct { int dummy; } DVLB_s_inner;
typedef struct { DVLB_s_inner DVLE[1]; } DVLB_s;
typedef struct { void *vertexShader; } shaderProgram_s;
typedef struct { int n; } C3D_AttrInfo;
typedef struct { const void *p; int stride; } C3D_BufInfo;
typedef struct { int d; } C3D_TexEnv;
bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR f);
void C3D_TexDelete(C3D_Tex *t);
static inline void C3D_TexSetFilter(C3D_Tex *t, int a, int b) { (void)t; (void)a; (void)b; }
void C3D_TexSetWrap(C3D_Tex *t, int a, int b);
static inline DVLB_s *DVLB_ParseFile(u32 *p, u32 n) { (void)p; (void)n; static DVLB_s d; return &d; }
static inline void shaderProgramInit(shaderProgram_s *p) { (void)p; }
static inline void shaderProgramSetVsh(shaderProgram_s *p, void *d) { (void)p; (void)d; }
static inline int shaderInstanceGetUniformLocation(void *s, const char *n) { (void)s; (void)n; return 0; }
static inline void AttrInfo_Init(C3D_AttrInfo *a) { (void)a; }
static inline void AttrInfo_AddLoader(C3D_AttrInfo *a, int r, int f, int n) { (void)a; (void)r; (void)f; (void)n; }
C3D_RenderTarget *C3D_RenderTargetCreate(int w, int h, int c, int d);
static inline void C3D_RenderTargetDelete(C3D_RenderTarget *t) { free(t); }
void C3D_RenderTargetSetOutput(C3D_RenderTarget *t, gfxScreen_t s, gfx3dSide_t e, u32 f);
static inline void C3D_FrameSync(void) {}
float C3D_GetDrawingTime(void);
static inline void C3D_BindProgram(shaderProgram_s *p) { (void)p; }
static inline void C3D_SetAttrInfo(C3D_AttrInfo *a) { (void)a; }
C3D_BufInfo *C3D_GetBufInfo(void);
static inline void BufInfo_Init(C3D_BufInfo *b) { (void)b; }
static inline void BufInfo_Add(C3D_BufInfo *b, const void *p, int stride, int n, u32 perm) { b->p = p; b->stride = stride; (void)n; (void)perm; }
static inline void C3D_CullFace(int c) { (void)c; }
static inline C3D_TexEnv *C3D_GetTexEnv(int i) { static C3D_TexEnv e[6]; return &e[i]; }
static inline void C3D_TexEnvInit(C3D_TexEnv *e) { (void)e; }
static inline void C3D_TexEnvSrc(C3D_TexEnv *e, int m, int a, int b, int c) { (void)e; (void)m; (void)a; (void)b; (void)c; }
static inline void C3D_TexEnvFunc(C3D_TexEnv *e, int m, int f) { (void)e; (void)m; (void)f; }
static inline void C3D_AlphaTest(bool on, int f, int r) { (void)on; (void)f; (void)r; }
static inline void C3D_AlphaBlend(int a, int b, int c, int d, int e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
void C3D_RenderTargetClear(C3D_RenderTarget *t, int m, u32 c, u32 d);
void C3D_FrameDrawOn(C3D_RenderTarget *t);
void C3D_SetScissor(int m, int a, int b, int c, int d);
void C3D_FVUnifSet(int t, int id, float x, float y, float z, float w);
void C3D_DepthTest(bool on, int f, int w);
void C3D_TexBind(int unit, C3D_Tex *t);
void C3D_DrawElements(int prim, int count, int type, const void *idx);
static inline bool C3D_FrameBegin(int f) { (void)f; return true; }
void C3D_FrameEnd(int f);
static inline void C3D_Init(int n) { (void)n; }
static inline void C3D_Fini(void) {}
/* stub.c: the last picture of each eye, 400x240 (view 1/2) or 800x240 (view 0), RGBA8 */
extern u32 stub_eye[2][800 * 240]; extern int stub_w, stub_eyes; extern double stub_px;
