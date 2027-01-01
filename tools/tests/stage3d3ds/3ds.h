/* What platform/3ds/stage3d_pica.inc uses of libctru, citro3d and citro2d, for a PC: the names of their public interface
   and as much behind them as the cases look at (stage3d3ds.h). The numbers of the enums are the PICA200's where the
   program computes with them (3dbrew, "GPU/Internal Registers"). Only for tools/tests/test_stage3d3ds.py. */
#ifndef STAGE3D3DS_3DS_H
#define STAGE3D3DS_3DS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef int32_t Result;

/* ---- the PICA200's values ---- */
typedef enum { GPU_NEVER, GPU_ALWAYS, GPU_EQUAL, GPU_NOTEQUAL, GPU_LESS, GPU_LEQUAL, GPU_GREATER, GPU_GEQUAL } GPU_TESTFUNC;
typedef enum { GPU_WRITE_COLOR = 0x0F, GPU_WRITE_DEPTH = 0x10, GPU_WRITE_ALL = 0x1F } GPU_WRITEMASK;
typedef enum { GPU_STENCIL_KEEP, GPU_STENCIL_ZERO, GPU_STENCIL_REPLACE, GPU_STENCIL_INCR, GPU_STENCIL_DECR,
	GPU_STENCIL_INVERT, GPU_STENCIL_INCR_WRAP, GPU_STENCIL_DECR_WRAP } GPU_STENCILOP;
typedef enum { GPU_ZERO, GPU_ONE, GPU_SRC_COLOR, GPU_ONE_MINUS_SRC_COLOR, GPU_DST_COLOR, GPU_ONE_MINUS_DST_COLOR, GPU_SRC_ALPHA,
	GPU_ONE_MINUS_SRC_ALPHA, GPU_DST_ALPHA, GPU_ONE_MINUS_DST_ALPHA } GPU_BLENDFACTOR;
typedef enum { GPU_BLEND_ADD } GPU_BLENDEQUATION;
typedef enum { GPU_CULL_NONE, GPU_CULL_FRONT_CCW, GPU_CULL_BACK_CCW } GPU_CULLMODE;
typedef enum { GPU_LOGICOP_COPY = 3 } GPU_LOGICOP;
typedef enum { GPU_FRAGOPMODE_GL } GPU_FRAGOPMODE;
typedef enum { GPU_SCISSOR_DISABLE, GPU_SCISSOR_NORMAL = 3 } GPU_SCISSORMODE;
typedef enum { GPU_RGBA8, GPU_RGB8, GPU_RGBA5551, GPU_RGB565, GPU_RGBA4, GPU_LA8, GPU_HILO8, GPU_L8, GPU_A8, GPU_LA4, GPU_L4,
	GPU_A4, GPU_ETC1, GPU_ETC1A4 } GPU_TEXCOLOR;
typedef enum { GPU_TEX_2D, GPU_TEX_CUBE_MAP, GPU_TEX_SHADOW_2D, GPU_TEX_PROJECTION } GPU_TEXTURE_MODE_PARAM;
#define GPU_TEXTURE_MODE(v) ((v) << 28)
typedef enum { GPU_TEXFACE_2D, GPU_POSITIVE_X = 0, GPU_NEGATIVE_X, GPU_POSITIVE_Y, GPU_NEGATIVE_Y, GPU_POSITIVE_Z, GPU_NEGATIVE_Z } GPU_TEXFACE;
typedef enum { GPU_NEAREST, GPU_LINEAR } GPU_TEXTURE_FILTER_PARAM;
typedef enum { GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_BORDER, GPU_REPEAT, GPU_MIRRORED_REPEAT } GPU_TEXTURE_WRAP_PARAM;
typedef enum { GPU_BYTE, GPU_UNSIGNED_BYTE, GPU_SHORT, GPU_FLOAT } GPU_FORMATS;
typedef enum { GPU_RB_RGBA8 } GPU_COLORBUF;
#define GPU_RB_DEPTH16 0
#define GPU_RB_DEPTH24 2
#define GPU_RB_DEPTH24_STENCIL8 3
typedef enum { GPU_TRIANGLES } GPU_Primitive_t;
typedef enum { GPU_VERTEX_SHADER, GPU_GEOMETRY_SHADER } GPU_SHADER_TYPE;
typedef enum { GPU_NO_FOG = 0, GPU_FOG = 5 } GPU_FOGMODE;
typedef enum { GPU_PLAIN_DENSITY } GPU_GASMODE;
typedef enum { GPU_PRIMARY_COLOR = 0, GPU_FRAGMENT_PRIMARY_COLOR, GPU_FRAGMENT_SECONDARY_COLOR, GPU_TEXTURE0, GPU_TEXTURE1, GPU_TEXTURE2, GPU_TEXTURE3, GPU_PREVIOUS_BUFFER = 13, GPU_CONSTANT, GPU_PREVIOUS } GPU_TEVSRC;
typedef enum { GPU_REPLACE, GPU_MODULATE, GPU_ADD, GPU_ADD_SIGNED, GPU_INTERPOLATE, GPU_SUBTRACT, GPU_DOT3_RGB, GPU_DOT3_RGBA,
	GPU_MULTIPLY_ADD, GPU_ADD_MULTIPLY } GPU_COMBINEFUNC;
typedef enum { GPU_TEVSCALE_1, GPU_TEVSCALE_2, GPU_TEVSCALE_4 } GPU_TEVSCALE;
typedef enum { GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA,
	GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_ONE_MINUS_SRC_R, GPU_TEVOP_RGB_SRC_G = 8, GPU_TEVOP_RGB_ONE_MINUS_SRC_G, GPU_TEVOP_RGB_SRC_B = 12,
	GPU_TEVOP_RGB_ONE_MINUS_SRC_B } GPU_TEVOP_RGB;
typedef enum { GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_A_SRC_R, GPU_TEVOP_A_ONE_MINUS_SRC_R, GPU_TEVOP_A_SRC_G,
	GPU_TEVOP_A_ONE_MINUS_SRC_G, GPU_TEVOP_A_SRC_B, GPU_TEVOP_A_ONE_MINUS_SRC_B } GPU_TEVOP_A;
#define GPU_TEV_BUFFER_WRITE_CONFIG(s0, s1, s2, s3) ((s0) | ((s1) << 1) | ((s2) << 2) | ((s3) << 3))

/* ---- libctru: the shader binary ---- */
typedef enum { RESULT_POSITION = 0, RESULT_NORMALQUAT, RESULT_COLOR, RESULT_TEXCOORD0, RESULT_TEXCOORD0W, RESULT_TEXCOORD1,
	RESULT_TEXCOORD2, RESULT_VIEW = 8 } DVLE_outputAttribute_t;
typedef struct { int unused; } DVLE_s;
typedef struct { const u32 *code, *desc; u32 codeSize, descSize; DVLE_s DVLE[1]; } DVLB_s;
typedef struct { const DVLB_s *dvlb; } shaderProgram_s;
DVLB_s *DVLB_ParseFile(u32 *data, u32 size);
void DVLB_Free(DVLB_s *dvlb);
Result shaderProgramInit(shaderProgram_s *p);
Result shaderProgramFree(shaderProgram_s *p);
Result shaderProgramSetVsh(shaderProgram_s *p, DVLE_s *dvle);

void *linearAlloc(size_t size);
void linearFree(void *mem);
u32 linearSpaceFree(void);
Result GSPGPU_FlushDataCache(const void *address, u32 size);
Result GSPGPU_InvalidateDataCache(const void *address, u32 size);
extern char hostVideo[6 << 20]; /* the video memory of a case that asks for its two banks (stage3d3ds.h, twoBanks) */
#define OS_VRAM_VADDR ((uintptr_t)hostVideo)
#define OS_VRAM_SIZE (6u << 20)
typedef enum { VRAM_ALLOC_A = 1, VRAM_ALLOC_B = 2, VRAM_ALLOC_ANY = 3 } vramAllocPos;
void *vramAlloc(size_t size);
void *vramAllocAt(size_t size, vramAllocPos bank);
void vramFree(void *mem);
u32 vramSpaceFree(void);
extern u32 gpuCmdBufOffset, gpuCmdBufSize;

/* ---- citro3d ---- */
typedef struct {
	void *data;
	GPU_TEXCOLOR fmt;
	size_t size;
	u16 width, height;
	u32 param;
	u8 maxLevel, minLevel;
} C3D_Tex;
typedef struct { void *data[6]; } C3D_TexCube;
typedef struct { u16 width, height; u8 maxLevel; GPU_TEXCOLOR format; GPU_TEXTURE_MODE_PARAM type; bool onVram; } C3D_TexInitParams;
typedef struct { void *colorBuf, *depthBuf; u16 width, height; int colorFmt, depthFmt; bool block32; u8 colorMask, depthMask; } C3D_FrameBuf;
typedef struct C3D_RenderTarget { C3D_FrameBuf frameBuf; bool ownsDepth; } C3D_RenderTarget;
typedef enum { C3D_CLEAR_COLOR = 1, C3D_CLEAR_DEPTH = 2, C3D_CLEAR_ALL = 3 } C3D_ClearBits;
typedef enum { C3D_RGB = 1, C3D_Alpha = 2, C3D_Both = 3 } C3D_TexEnvMode;
typedef struct { int srcRgb[3], srcAlpha[3], opRgb[3], opAlpha[3], funcRgb, funcAlpha, scaleRgb, scaleAlpha; u32 color; } C3D_TexEnv;
typedef struct { int count; struct { int reg, format, size; } loader[12]; } C3D_AttrInfo;
typedef struct { int bufCount; struct { const void *data; ptrdiff_t stride; int count; u64 permutation; } buffer[12]; } C3D_BufInfo;
typedef struct { u32 data[256]; } C3D_FogLut; /* (128 on the console: the steps are packed in) */
#define C3D_UNSIGNED_SHORT 1
bool C3D_TexInit(C3D_Tex *tex, u16 width, u16 height, GPU_TEXCOLOR format);
bool C3D_TexInitMipmap(C3D_Tex *tex, u16 width, u16 height, GPU_TEXCOLOR format);
bool C3D_TexInitVRAM(C3D_Tex *tex, u16 width, u16 height, GPU_TEXCOLOR format);
bool C3D_TexInitWithParams(C3D_Tex *tex, C3D_TexCube *cube, C3D_TexInitParams p);
u32 C3D_TexCalcTotalSize(u32 size, int maxLevel);
int C3D_TexCalcMaxLevel(u32 width, u32 height);
void *C3D_TexGetImagePtr(C3D_Tex *tex, void *data, int level, u32 *size);
void *C3D_Tex2DGetImagePtr(C3D_Tex *tex, int level, u32 *size);
void C3D_TexSetFilter(C3D_Tex *tex, GPU_TEXTURE_FILTER_PARAM mag, GPU_TEXTURE_FILTER_PARAM min);
void C3D_TexSetFilterMipmap(C3D_Tex *tex, GPU_TEXTURE_FILTER_PARAM filter);
void C3D_TexSetWrap(C3D_Tex *tex, GPU_TEXTURE_WRAP_PARAM s, GPU_TEXTURE_WRAP_PARAM t);
void C3D_TexGenerateMipmap(C3D_Tex *tex, GPU_TEXFACE face);
void C3D_TexFlush(C3D_Tex *tex);
void C3D_TexDelete(C3D_Tex *tex);
void C3D_TexBind(int unit, C3D_Tex *tex);
C3D_RenderTarget *C3D_RenderTargetCreateFromTex(C3D_Tex *tex, GPU_TEXFACE face, int level, int depthFmt);
void C3D_RenderTargetDelete(C3D_RenderTarget *t);
void C3D_RenderTargetClear(C3D_RenderTarget *t, C3D_ClearBits bits, u32 color, u32 depth);
void C3D_FrameBufClear(C3D_FrameBuf *fb, C3D_ClearBits bits, u32 color, u32 depth);
void C3D_FrameBufTex(C3D_FrameBuf *fb, C3D_Tex *tex, GPU_TEXFACE face, int level);
void C3D_SetFrameBuf(C3D_FrameBuf *fb);
u32 C3D_CalcDepthBufSize(u32 width, u32 height, int fmt);
void C3D_FrameBufDepth(C3D_FrameBuf *fb, void *depth, int fmt);
bool C3D_FrameBegin(u8 flags);
void C3D_FrameEnd(u8 flags);
void C3D_FrameSplit(u8 flags);
void C3D_FrameSync(void);
bool C3D_FrameDrawOn(C3D_RenderTarget *t);
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h);
void C3D_SetScissor(GPU_SCISSORMODE mode, u32 left, u32 top, u32 right, u32 bottom);
void C3D_DepthMap(bool zbuffer, float scale, float offset);
void C3D_FragOpMode(GPU_FRAGOPMODE mode);
void C3D_ColorLogicOp(GPU_LOGICOP op);
void C3D_StencilTest(bool enable, GPU_TESTFUNC f, int ref, int inputMask, int writeMask);
void C3D_StencilOp(GPU_STENCILOP sfail, GPU_STENCILOP dfail, GPU_STENCILOP pass);
void C3D_CullFace(GPU_CULLMODE mode);
void C3D_DepthTest(bool enable, GPU_TESTFUNC f, GPU_WRITEMASK mask);
void C3D_AlphaTest(bool enable, GPU_TESTFUNC f, int ref);
void C3D_AlphaBlend(GPU_BLENDEQUATION c, GPU_BLENDEQUATION a, GPU_BLENDFACTOR sc, GPU_BLENDFACTOR dc, GPU_BLENDFACTOR sa, GPU_BLENDFACTOR da);
void C3D_BindProgram(shaderProgram_s *p);
void C3D_FVUnifSet(GPU_SHADER_TYPE type, int id, float x, float y, float z, float w);
void AttrInfo_Init(C3D_AttrInfo *info);
int AttrInfo_AddLoader(C3D_AttrInfo *info, int reg, GPU_FORMATS format, int count);
void BufInfo_Init(C3D_BufInfo *info);
int BufInfo_Add(C3D_BufInfo *info, const void *data, ptrdiff_t stride, int attribs, u64 permutation);
void C3D_SetAttrInfo(C3D_AttrInfo *info);
void C3D_SetBufInfo(C3D_BufInfo *info);
void C3D_DrawElements(GPU_Primitive_t p, int count, int type, const void *indices);
C3D_TexEnv *C3D_GetTexEnv(int id);
void C3D_TexEnvInit(C3D_TexEnv *env);
void C3D_TexEnvSrc(C3D_TexEnv *env, C3D_TexEnvMode mode, GPU_TEVSRC s0, GPU_TEVSRC s1, GPU_TEVSRC s2);
void C3D_TexEnvOpRgb(C3D_TexEnv *env, GPU_TEVOP_RGB o0, GPU_TEVOP_RGB o1, GPU_TEVOP_RGB o2);
void C3D_TexEnvOpAlpha(C3D_TexEnv *env, GPU_TEVOP_A o0, GPU_TEVOP_A o1, GPU_TEVOP_A o2);
void C3D_TexEnvFunc(C3D_TexEnv *env, C3D_TexEnvMode mode, GPU_COMBINEFUNC f);
void C3D_TexEnvScale(C3D_TexEnv *env, int mode, GPU_TEVSCALE s);
void C3D_TexEnvColor(C3D_TexEnv *env, u32 color);
void C3D_TexEnvBufUpdate(int mode, int mask);
void C3D_TexEnvBufColor(u32 color);
void FogLut_FromArray(C3D_FogLut *lut, const float data[256]);
void C3D_FogGasMode(GPU_FOGMODE fog, GPU_GASMODE gas, bool flip);
void C3D_FogColor(u32 color);
void C3D_FogLutBind(C3D_FogLut *lut);

/* the light of a pixel: what the cases ask for is what it is told (stage3d3ds.h) */
typedef struct { float x, y, z, w; } C3D_FVec;
static inline C3D_FVec FVec4_New(float x, float y, float z, float w) { return (C3D_FVec){x, y, z, w}; }
typedef struct { u32 data[256]; } C3D_LightLut;
typedef struct { C3D_LightLut lut; float bias, scale; } C3D_LightLutDA;
typedef float (*C3D_LightLutFunc)(float x, float param);
typedef float (*C3D_LightLutFuncDA)(float dist, float arg0, float arg1);
typedef struct { float ambient[3], diffuse[3], specular0[3], specular1[3], emission[3]; } C3D_Material;
typedef struct C3D_LightEnv { int unused; } C3D_LightEnv;
typedef struct C3D_Light { bool on; C3D_FVec position; float color[3]; } C3D_Light;
typedef enum { GPU_BUMP_NOT_USED, GPU_BUMP_AS_BUMP } GPU_BUMPMODE;
typedef enum { GPU_LUT_D0, GPU_LUT_D1, GPU_LUT_SP, GPU_LUT_FR } GPU_LIGHTLUTID;
typedef enum { GPU_NO_FRESNEL, GPU_PRI_ALPHA_FRESNEL } GPU_FRESNELSEL;
typedef enum { GPU_LUTINPUT_NH, GPU_LUTINPUT_VH, GPU_LUTINPUT_NV, GPU_LUTINPUT_LN } GPU_LIGHTLUTINPUT;
void C3D_LightEnvInit(C3D_LightEnv *env);
void C3D_LightEnvBind(C3D_LightEnv *env);
void C3D_LightEnvBumpMode(C3D_LightEnv *env, GPU_BUMPMODE mode);
void C3D_LightEnvAmbient(C3D_LightEnv *env, float r, float g, float b);
void C3D_LightEnvMaterial(C3D_LightEnv *env, const C3D_Material *m);
void C3D_LightEnvLut(C3D_LightEnv *env, GPU_LIGHTLUTID id, GPU_LIGHTLUTINPUT input, bool negative, C3D_LightLut *lut);
void LightLut_FromArray(C3D_LightLut *lut, float *data);
void LightLut_FromFunc(C3D_LightLut *lut, C3D_LightLutFunc func, float param, bool negative);
void LightLut_Phong(C3D_LightLut *lut, float shininess);
void LightLutDA_Create(C3D_LightLutDA *lut, C3D_LightLutFuncDA func, float from, float to, float arg0, float arg1);
void C3D_LightEnvBumpSel(C3D_LightEnv *env, int texUnit);
void C3D_LightEnvBumpNormalZ(C3D_LightEnv *env, bool on);
void C3D_LightEnvFresnel(C3D_LightEnv *env, GPU_FRESNELSEL selector);
void C3D_LightEnvClampHighlights(C3D_LightEnv *env, bool clamp);
int C3D_LightInit(C3D_Light *l, C3D_LightEnv *env);
void C3D_LightEnable(C3D_Light *l, bool on);
void C3D_LightPosition(C3D_Light *l, C3D_FVec *position);
void C3D_LightColor(C3D_Light *l, float r, float g, float b);
void C3D_LightAmbient(C3D_Light *l, float r, float g, float b);
void C3D_LightDiffuse(C3D_Light *l, float r, float g, float b);
void C3D_LightSpecular0(C3D_Light *l, float r, float g, float b);
void C3D_LightSpecular1(C3D_Light *l, float r, float g, float b);
void C3D_LightDistAttn(C3D_Light *l, C3D_LightLutDA *lut);

typedef struct { int unused; } C3D_ProcTex;
typedef struct { u32 data[128]; } C3D_ProcTexLut;
typedef struct { u32 color[256], diff[256]; } C3D_ProcTexColorLut;
typedef enum { GPU_PT_CLAMP_TO_ZERO, GPU_PT_CLAMP_TO_EDGE, GPU_PT_REPEAT } GPU_PROCTEX_CLAMP;
typedef enum { GPU_PT_U } GPU_PROCTEX_MAPFUNC;
typedef enum { GPU_PT_NONE } GPU_PROCTEX_SHIFT;
typedef enum { GPU_LUT_NOISE = 0, GPU_LUT_RGBMAP = 2 } GPU_PROCTEX_LUTID;
#define C3D_ProcTex_UV 3
void C3D_ProcTexInit(C3D_ProcTex *p, int offset, int length);
void C3D_ProcTexClamp(C3D_ProcTex *p, GPU_PROCTEX_CLAMP u, GPU_PROCTEX_CLAMP v);
void C3D_ProcTexCombiner(C3D_ProcTex *p, bool separate, GPU_PROCTEX_MAPFUNC rgb, GPU_PROCTEX_MAPFUNC a);
void C3D_ProcTexShift(C3D_ProcTex *p, GPU_PROCTEX_SHIFT u, GPU_PROCTEX_SHIFT v);
void C3D_ProcTexNoiseCoefs(C3D_ProcTex *p, int mode, float amplitude, float frequency, float phase);
void C3D_ProcTexLodBias(C3D_ProcTex *p, float bias);
void C3D_ProcTexBind(int coord, C3D_ProcTex *p);
void C3D_ProcTexLutBind(GPU_PROCTEX_LUTID id, C3D_ProcTexLut *lut);
void C3D_ProcTexColorLutBind(C3D_ProcTexColorLut *lut);
void ProcTexLut_FromArray(C3D_ProcTexLut *lut, const float data[129]);
void ProcTexColorLut_Write(C3D_ProcTexColorLut *lut, const u32 *colors, int offset, int length);

/* ---- citro2d ---- */
typedef struct { u16 width, height; float left, top, right, bottom; } Tex3DS_SubTexture;
typedef struct { C3D_Tex *tex; const Tex3DS_SubTexture *subtex; } C2D_Image;
void C2D_Flush(void);
void C2D_Prepare(void);
bool C2D_DrawImageAt(C2D_Image img, float x, float y, float depth, const void *tint, float sx, float sy);
#endif
