/* platform/3ds/stage3d_pica.inc on a PC: the hardware Stage3D path with a citro3d that writes down every draw and clear
   (draws, clears) and a PICA200 vertex unit that runs the programs it is given (pica_run). A case (case_*.c next to this
   file) includes it, gives AGAL and draws as flash/stage3d.c does, and looks at what came out; it prints what is wrong
   and returns 1. Run by tools/tests/test_stage3d3ds.py.

   The vertex unit is written from 3dbrew ("GPU/Shader Instruction Set") and picasso's manual. It stops at what a console
   gets wrong though an emulator may not: two different input registers in one instruction (picasso's manual, "Command
   Reference"). */
#include <malloc.h>
#ifdef _WIN32 /* (its malloc is aligned to 16 already) */
#define aligned_alloc(alignment, size) malloc(size)
#define malloc_usable_size _msize
#endif
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "3ds.h"
#include "platform/3ds/pica.h"
#include "platform/common/gpuview.h"
#include "flash/stage3d.h"

/* ---- what platform/3ds/gpu.c has above its #include of the file ---- */
typedef struct { C3D_RenderTarget *target; bool fresh; } Target;
typedef struct { float x, y, s; float tint[4]; } Place;
static uint32_t renderFrame = 1;
static bool s3dHasFrame, s3dComposited[2];
static Target lower;
static int currentBlend = -1;
static struct { bool on; } run;
static const C3D_Tex *boundTex;
static const GpuField *fieldNow;
static bool inRender;
static int splits;
#define SPLIT_BUDGET 24
static u32 __C3D_Context[4096]; /* (nothing is known of it here: the file then keeps to citro3d's own calls) */
static const uint8_t mortonX[8] = {0, 1, 4, 5, 16, 17, 20, 21};
const StereoField *Port_stage3dShape(void);
bool Gpu3ds_vramRoom(size_t bytes);
void *Gpu3ds_linearAlloc(size_t bytes);
static int pow2(int v, int least)
{
	int p = least;
	while (p < v) {
		p <<= 1;
	}
	return p;
}
static char lastNote[512];
static void pica_note(const char *format, ...)
{
	va_list a;
	va_start(a, format);
	vsnprintf(lastNote, sizeof lastNote, format, a);
	va_end(a);
}
static void copy_now(const void *from, void *to, size_t bytes) { memcpy(to, from, bytes); }
static void dma_now(const void *from, void *to, size_t bytes) { memcpy(to, from, bytes); }
static void restart_queue(void) {}
static void blend(int mode) { (void)mode; }
static void quad_plain(C3D_Tex *tex, int pw, int ph, float ox, float oy, const GpuCmd *c, float dx, const Place *pl)
{
	(void)tex, (void)pw, (void)ph, (void)ox, (void)oy, (void)c, (void)dx, (void)pl;
}
#include "platform/3ds/stage3d_pica.inc"

/* ---- the rest of the program ---- */
const StereoField *Port_stage3dShape(void) { return NULL; }
uint32_t Stage3D_bufferGen;
const As3Class As3Bytes_class;
bool Gpu3ds_vramRoom(size_t bytes) { (void)bytes; return true; }
void *Gpu3ds_linearAlloc(size_t bytes) { return linearAlloc(bytes); }
void Port_note(const char *text) { snprintf(lastNote, sizeof lastNote, "%s", text); }
float Port_sceneScale = 1, Port_sceneOffX, Port_sceneOffY, Port_lowerStageX, Port_lowerStageY, Port_lowerStageW, Port_lowerStageH;
bool Port_stereo, Port_lowerStageSkip3d;
int32_t Stereo_maxShift;
bool Stereo_wanted;
BitmapData *Gpu_screen;

/* ---- citro3d, writing down ---- */
typedef struct {
	const DVLB_s *program;
	float c[96][4];
	C3D_AttrInfo attr;
	C3D_BufInfo buf;
	int count;
	const u16 *indices;
	bool alphaTest;
	GPU_TESTFUNC alphaFunc;
	int alphaRef;
	int depthFunc; /* GPU_ALWAYS without a test */
	u32 viewport[4];
	C3D_TexEnv env[6];
	int kept[2]; /* the stages whose colour and whose alpha go to the combiner buffer */
	C3D_Tex *tex[3];
	const C3D_FrameBuf *target;
	float fog[256]; /* the fog table: what is seen of the picture at each depth, then the step to the next */
	bool lit;
	C3D_Light light[8];
} Drawn;
typedef struct { C3D_ClearBits bits; u32 color, depth; const C3D_FrameBuf *target; } Cleared;
static Drawn now, draws[256];
static Cleared clears[64];
static int drawCount, clearCount, programsLive;
static C3D_Light *lightOf[8];
static int lightCount;
u32 gpuCmdBufOffset, gpuCmdBufSize = 1 << 20;

void *linearAlloc(size_t size) { return aligned_alloc(16, (size + 15) & ~(size_t)15); }
void linearFree(void *mem) /* what the GPU would still read there is something else now */
{
	if (mem != NULL) {
		memset(mem, 0xDD, malloc_usable_size(mem));
		free(mem);
	}
}
u32 linearSpaceFree(void) { return 32u << 20; }
u32 vramSpaceFree(void) { return 4u << 20; }
Result GSPGPU_FlushDataCache(const void *address, u32 size) { (void)address, (void)size; return 0; }
Result GSPGPU_InvalidateDataCache(const void *address, u32 size) { (void)address, (void)size; return 0; }

/* The video memory as two banks of 3 MB, for a case that sets twoBanks; else each block is the PC's own. As in libctru a block that
   may lie in both goes to the one with more room, the first at a tie. */
static bool twoBanks;
char hostVideo[6 << 20] __attribute__((aligned(128)));
static struct { size_t at, size; } videoBlocks[64];
static size_t video_used(int bank)
{
	size_t sum = 0;
	for (int i = 0; i < 64; i++) {
		sum += videoBlocks[i].size != 0 && (int)(videoBlocks[i].at / (3 << 20)) == bank ? videoBlocks[i].size : 0;
	}
	return sum;
}
static void *video_in(size_t size, int bank)
{
	size_t at = (size_t)bank * (3 << 20);
	size = (size + 127) & ~(size_t)127;
	for (int i = 0; i < 64; i++) { /* (past each block that is in the way, from the first again) */
		if (videoBlocks[i].size != 0 && at < videoBlocks[i].at + videoBlocks[i].size && videoBlocks[i].at < at + size) {
			at = videoBlocks[i].at + videoBlocks[i].size, i = -1;
		}
	}
	for (int i = 0; i < 64 && at + size <= (size_t)(bank + 1) * (3 << 20); i++) {
		if (videoBlocks[i].size == 0) {
			videoBlocks[i].at = at, videoBlocks[i].size = size;
			return hostVideo + at;
		}
	}
	return NULL;
}
void *vramAllocAt(size_t size, vramAllocPos bank)
{
	if (!twoBanks) {
		return malloc(size);
	}
	const int first = bank == VRAM_ALLOC_ANY ? video_used(0) > video_used(1) : bank == VRAM_ALLOC_B;
	void *p = video_in(size, first);
	return p == NULL && bank == VRAM_ALLOC_ANY ? video_in(size, !first) : p;
}
void *vramAlloc(size_t size) { return vramAllocAt(size, VRAM_ALLOC_ANY); }
void vramFree(void *mem)
{
	if (!twoBanks) {
		free(mem);
		return;
	}
	for (int i = 0; i < 64; i++) {
		if (videoBlocks[i].size != 0 && hostVideo + videoBlocks[i].at == (char *)mem) {
			videoBlocks[i].size = 0;
		}
	}
}

/* the binary as libctru's shbin.c reads it: "DVLB", the number of entries, their offsets, then "DVLP" */
DVLB_s *DVLB_ParseFile(u32 *data, u32 size)
{
	(void)size;
	const u32 *dvlp = data + 2 + data[1];
	DVLB_s *b = calloc(1, sizeof *b);
	b->code = dvlp + dvlp[2] / 4, b->codeSize = dvlp[3];
	b->desc = dvlp + dvlp[4] / 4, b->descSize = dvlp[5];
	programsLive++;
	return b;
}
void DVLB_Free(DVLB_s *dvlb) { free(dvlb); programsLive--; }
Result shaderProgramInit(shaderProgram_s *p) { p->dvlb = NULL; return 0; }
Result shaderProgramFree(shaderProgram_s *p) { p->dvlb = NULL; return 0; }
Result shaderProgramSetVsh(shaderProgram_s *p, DVLE_s *dvle)
{
	p->dvlb = (const DVLB_s *)((const char *)dvle - offsetof(DVLB_s, DVLE));
	return 0;
}
void C3D_BindProgram(shaderProgram_s *p) { now.program = p->dvlb; }
void C3D_FVUnifSet(GPU_SHADER_TYPE type, int id, float x, float y, float z, float w)
{
	(void)type;
	now.c[id][0] = x, now.c[id][1] = y, now.c[id][2] = z, now.c[id][3] = w;
}
static bool tex_init(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR format, int levels)
{
	memset(t, 0, sizeof *t);
	t->width = w, t->height = h, t->fmt = format, t->maxLevel = (u8)levels;
	t->size = (size_t)w * h * 4;
	t->data = calloc(2, t->size);
	return t->data != NULL;
}
bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR format) { return tex_init(t, w, h, format, 0); }
bool C3D_TexInitMipmap(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR format) { return tex_init(t, w, h, format, 1); }
bool C3D_TexInitVRAM(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR format)
{
	const bool made = tex_init(t, w, h, format, 0);
	if (made && twoBanks) {
		free(t->data);
		t->data = vramAlloc(t->size);
	}
	return made && t->data != NULL;
}
static C3D_TexCube *cubeMade;
bool C3D_TexInitWithParams(C3D_Tex *t, C3D_TexCube *cube, C3D_TexInitParams p)
{
	if (cube != NULL && twoBanks) { /* (each face is a block of its own) */
		for (int i = 0; i < 6; i++) {
			cube->data[i] = vramAlloc((size_t)p.width * p.height * 4);
		}
		cubeMade = cube;
	}
	return tex_init(t, p.width, p.height, p.format, p.maxLevel);
}
u32 C3D_TexCalcTotalSize(u32 size, int maxLevel) { return maxLevel ? size * 2 : size; }
int C3D_TexCalcMaxLevel(u32 width, u32 height)
{
	int level = 0;
	for (u32 side = width < height ? width : height; side >= 16; side >>= 1) { /* (the smallest is 8 x 8) */
		level++;
	}
	return level;
}
void *C3D_TexGetImagePtr(C3D_Tex *t, void *data, int level, u32 *size) /* one behind the other */
{
	size_t at = 0, pixels = (size_t)t->width * t->height * 4;
	for (int i = 0; i < level; i++, pixels /= 4) {
		at += pixels;
	}
	if (size != NULL) {
		*size = (u32)pixels;
	}
	return (char *)data + at;
}
void *C3D_Tex2DGetImagePtr(C3D_Tex *t, int level, u32 *size) { (void)level; if (size) { *size = (u32)t->size; } return t->data; }
void C3D_TexSetFilter(C3D_Tex *t, GPU_TEXTURE_FILTER_PARAM mag, GPU_TEXTURE_FILTER_PARAM min) { (void)t, (void)mag, (void)min; }
void C3D_TexSetFilterMipmap(C3D_Tex *t, GPU_TEXTURE_FILTER_PARAM filter) { (void)t, (void)filter; }
void C3D_TexSetWrap(C3D_Tex *t, GPU_TEXTURE_WRAP_PARAM s, GPU_TEXTURE_WRAP_PARAM u) { (void)t, (void)s, (void)u; }
void C3D_TexGenerateMipmap(C3D_Tex *t, GPU_TEXFACE face) { (void)t, (void)face; }
void C3D_TexFlush(C3D_Tex *t) { (void)t; }
void C3D_TexDelete(C3D_Tex *t)
{
	if ((char *)t->data >= hostVideo && (char *)t->data < hostVideo + sizeof hostVideo) {
		vramFree(t->data);
	} else {
		linearFree(t->data);
	}
	t->data = NULL;
}
void C3D_TexBind(int unit, C3D_Tex *t) { now.tex[unit] = t; }
u32 C3D_CalcDepthBufSize(u32 width, u32 height, int fmt) { return width * height * (fmt == GPU_RB_DEPTH16 ? 2u : 4u); }
C3D_RenderTarget *C3D_RenderTargetCreateFromTex(C3D_Tex *t, GPU_TEXFACE face, int level, int depthFmt)
{
	(void)face, (void)level;
	C3D_RenderTarget *r = calloc(1, sizeof *r);
	r->frameBuf.colorBuf = t->data, r->frameBuf.width = t->width, r->frameBuf.height = t->height;
	r->frameBuf.depthFmt = depthFmt;
	if (twoBanks && depthFmt >= 0) { /* citro3d: the other bank first, then the picture's own */
		const bool second = (char *)t->data >= hostVideo + sizeof hostVideo / 2;
		const size_t size = C3D_CalcDepthBufSize(t->width, t->height, depthFmt);
		r->frameBuf.depthBuf = vramAllocAt(size, second ? VRAM_ALLOC_A : VRAM_ALLOC_B);
		if (r->frameBuf.depthBuf == NULL) {
			r->frameBuf.depthBuf = vramAllocAt(size, second ? VRAM_ALLOC_B : VRAM_ALLOC_A);
		}
		r->ownsDepth = true;
	}
	return r;
}
void C3D_RenderTargetDelete(C3D_RenderTarget *t)
{
	if (t->ownsDepth) {
		vramFree(t->frameBuf.depthBuf);
	}
	free(t);
}
void C3D_RenderTargetClear(C3D_RenderTarget *t, C3D_ClearBits bits, u32 color, u32 depth)
{
	C3D_FrameBufClear(&t->frameBuf, bits, color, depth);
}
void C3D_FrameBufClear(C3D_FrameBuf *fb, C3D_ClearBits bits, u32 color, u32 depth) { clears[clearCount++ & 63] = (Cleared){bits, color, depth, fb}; }
void C3D_FrameBufTex(C3D_FrameBuf *fb, C3D_Tex *t, GPU_TEXFACE face, int level)
{
	(void)level;
	fb->colorBuf = twoBanks && cubeMade != NULL ? cubeMade->data[face] : t->data, fb->width = t->width, fb->height = t->height;
}
void C3D_SetFrameBuf(C3D_FrameBuf *fb) { now.target = fb; }
void C3D_FrameBufDepth(C3D_FrameBuf *fb, void *depth, int fmt) { fb->depthBuf = depth, fb->depthFmt = fmt; }
bool C3D_FrameBegin(u8 flags) { (void)flags; return true; }
void C3D_FrameEnd(u8 flags) { (void)flags; }
void C3D_FrameSplit(u8 flags) { (void)flags; }
bool C3D_FrameDrawOn(C3D_RenderTarget *t) { now.target = &t->frameBuf; return true; }
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h) { now.viewport[0] = x, now.viewport[1] = y, now.viewport[2] = w, now.viewport[3] = h; }
void C3D_SetScissor(GPU_SCISSORMODE m, u32 l, u32 t, u32 r, u32 b) { (void)m, (void)l, (void)t, (void)r, (void)b; }
void C3D_DepthMap(bool z, float scale, float offset) { (void)z, (void)scale, (void)offset; }
void C3D_FragOpMode(GPU_FRAGOPMODE m) { (void)m; }
void C3D_ColorLogicOp(GPU_LOGICOP op) { (void)op; }
void C3D_StencilTest(bool on, GPU_TESTFUNC f, int ref, int in, int out) { (void)on, (void)f, (void)ref, (void)in, (void)out; }
void C3D_StencilOp(GPU_STENCILOP s, GPU_STENCILOP d, GPU_STENCILOP p) { (void)s, (void)d, (void)p; }
void C3D_CullFace(GPU_CULLMODE m) { (void)m; }
void C3D_DepthTest(bool on, GPU_TESTFUNC f, GPU_WRITEMASK mask) { (void)mask; now.depthFunc = on ? f : GPU_ALWAYS; }
void C3D_AlphaTest(bool on, GPU_TESTFUNC f, int ref) { now.alphaTest = on, now.alphaFunc = f, now.alphaRef = ref; }
void C3D_AlphaBlend(GPU_BLENDEQUATION c, GPU_BLENDEQUATION a, GPU_BLENDFACTOR sc, GPU_BLENDFACTOR dc, GPU_BLENDFACTOR sa, GPU_BLENDFACTOR da)
{
	(void)c, (void)a, (void)sc, (void)dc, (void)sa, (void)da;
}
void AttrInfo_Init(C3D_AttrInfo *i) { memset(i, 0, sizeof *i); }
int AttrInfo_AddLoader(C3D_AttrInfo *i, int reg, GPU_FORMATS format, int count)
{
	i->loader[i->count].reg = reg, i->loader[i->count].format = format, i->loader[i->count].size = count;
	return i->count++;
}
void BufInfo_Init(C3D_BufInfo *i) { memset(i, 0, sizeof *i); }
int BufInfo_Add(C3D_BufInfo *i, const void *data, ptrdiff_t stride, int attribs, u64 permutation)
{
	i->buffer[i->bufCount].data = data, i->buffer[i->bufCount].stride = stride;
	i->buffer[i->bufCount].count = attribs, i->buffer[i->bufCount].permutation = permutation;
	return i->bufCount++;
}
void C3D_SetAttrInfo(C3D_AttrInfo *i) { now.attr = *i; }
void C3D_SetBufInfo(C3D_BufInfo *i) { now.buf = *i; }
void C3D_DrawElements(GPU_Primitive_t p, int count, int type, const void *indices)
{
	(void)p, (void)type;
	now.count = count, now.indices = indices;
	for (int i = 0; i < lightCount && i < 8; i++) {
		now.light[i] = *lightOf[i];
	}
	draws[drawCount++ & 255] = now;
}
C3D_TexEnv *C3D_GetTexEnv(int id) { return &now.env[id]; }
void C3D_TexEnvInit(C3D_TexEnv *e)
{
	memset(e, 0, sizeof *e);
	e->srcRgb[0] = e->srcAlpha[0] = GPU_PREVIOUS;
	e->color = 0xFFFFFFFFu;
}
void C3D_TexEnvSrc(C3D_TexEnv *e, C3D_TexEnvMode m, GPU_TEVSRC a, GPU_TEVSRC b, GPU_TEVSRC c)
{
	if (m & C3D_RGB) { e->srcRgb[0] = a, e->srcRgb[1] = b, e->srcRgb[2] = c; }
	if (m & C3D_Alpha) { e->srcAlpha[0] = a, e->srcAlpha[1] = b, e->srcAlpha[2] = c; }
}
void C3D_TexEnvOpRgb(C3D_TexEnv *e, GPU_TEVOP_RGB a, GPU_TEVOP_RGB b, GPU_TEVOP_RGB c) { e->opRgb[0] = a, e->opRgb[1] = b, e->opRgb[2] = c; }
void C3D_TexEnvOpAlpha(C3D_TexEnv *e, GPU_TEVOP_A a, GPU_TEVOP_A b, GPU_TEVOP_A c) { e->opAlpha[0] = a, e->opAlpha[1] = b, e->opAlpha[2] = c; }
void C3D_TexEnvFunc(C3D_TexEnv *e, C3D_TexEnvMode m, GPU_COMBINEFUNC f)
{
	if (m & C3D_RGB) { e->funcRgb = f; }
	if (m & C3D_Alpha) { e->funcAlpha = f; }
}
void C3D_TexEnvScale(C3D_TexEnv *e, int m, GPU_TEVSCALE s)
{
	if (m & C3D_RGB) { e->scaleRgb = s; }
	if (m & C3D_Alpha) { e->scaleAlpha = s; }
}
void C3D_TexEnvColor(C3D_TexEnv *e, u32 color) { e->color = color; }
void C3D_TexEnvBufUpdate(int mode, int mask)
{
	now.kept[0] = mode & C3D_RGB ? mask : now.kept[0];
	now.kept[1] = mode & C3D_Alpha ? mask : now.kept[1];
}
void C3D_TexEnvBufColor(u32 color) { (void)color; }
void FogLut_FromArray(C3D_FogLut *lut, const float data[256]) { memcpy(lut->data, data, sizeof lut->data); } /* (kept as floats here) */
void C3D_FogGasMode(GPU_FOGMODE f, GPU_GASMODE g, bool flip) { (void)f, (void)g, (void)flip; }
void C3D_FogColor(u32 color) { (void)color; }
void C3D_FogLutBind(C3D_FogLut *lut) { memcpy(now.fog, lut->data, sizeof now.fog); }
void C3D_LightEnvInit(C3D_LightEnv *e) { memset(e, 0, sizeof *e); }
void C3D_LightEnvBind(C3D_LightEnv *e) { now.lit = e != NULL; }
void C3D_LightEnvBumpMode(C3D_LightEnv *e, GPU_BUMPMODE m) { (void)e, (void)m; }
void C3D_LightEnvAmbient(C3D_LightEnv *e, float r, float g, float b) { (void)e, (void)r, (void)g, (void)b; }
void C3D_LightEnvMaterial(C3D_LightEnv *e, const C3D_Material *m) { (void)e, (void)m; }
void C3D_LightEnvLut(C3D_LightEnv *e, GPU_LIGHTLUTID id, GPU_LIGHTLUTINPUT in, bool negative, C3D_LightLut *lut) { (void)e, (void)id, (void)in, (void)negative, (void)lut; }
void LightLut_FromArray(C3D_LightLut *lut, float *data) { (void)lut, (void)data; }
void LightLut_FromFunc(C3D_LightLut *lut, C3D_LightLutFunc func, float param, bool negative) { (void)lut, (void)func, (void)param, (void)negative; }
void LightLut_Phong(C3D_LightLut *lut, float shininess) { (void)lut, (void)shininess; }
void LightLutDA_Create(C3D_LightLutDA *lut, C3D_LightLutFuncDA func, float from, float to, float arg0, float arg1) { (void)lut, (void)func, (void)from, (void)to, (void)arg0, (void)arg1; }
void C3D_LightEnvBumpSel(C3D_LightEnv *e, int unit) { (void)e, (void)unit; }
void C3D_LightEnvBumpNormalZ(C3D_LightEnv *e, bool on) { (void)e, (void)on; }
void C3D_LightEnvFresnel(C3D_LightEnv *e, GPU_FRESNELSEL which) { (void)e, (void)which; }
void C3D_LightEnvClampHighlights(C3D_LightEnv *e, bool on) { (void)e, (void)on; }
int C3D_LightInit(C3D_Light *l, C3D_LightEnv *e) { (void)e; memset(l, 0, sizeof *l); l->on = true; lightOf[lightCount & 7] = l; return lightCount++; }
void C3D_LightEnable(C3D_Light *l, bool on) { l->on = on; }
void C3D_LightPosition(C3D_Light *l, C3D_FVec *p) { l->position = *p; }
void C3D_LightColor(C3D_Light *l, float r, float g, float b) { l->color[0] = r, l->color[1] = g, l->color[2] = b; }
void C3D_LightAmbient(C3D_Light *l, float r, float g, float b) { (void)l, (void)r, (void)g, (void)b; }
void C3D_LightDiffuse(C3D_Light *l, float r, float g, float b) { C3D_LightColor(l, r, g, b); }
void C3D_LightSpecular0(C3D_Light *l, float r, float g, float b) { (void)l, (void)r, (void)g, (void)b; }
void C3D_LightSpecular1(C3D_Light *l, float r, float g, float b) { (void)l, (void)r, (void)g, (void)b; }
void C3D_LightDistAttn(C3D_Light *l, C3D_LightLutDA *lut) { (void)l, (void)lut; }
void C3D_ProcTexInit(C3D_ProcTex *p, int offset, int length) { (void)p, (void)offset, (void)length; }
void C3D_ProcTexClamp(C3D_ProcTex *p, GPU_PROCTEX_CLAMP u, GPU_PROCTEX_CLAMP v) { (void)p, (void)u, (void)v; }
void C3D_ProcTexCombiner(C3D_ProcTex *p, bool separate, GPU_PROCTEX_MAPFUNC rgb, GPU_PROCTEX_MAPFUNC a) { (void)p, (void)separate, (void)rgb, (void)a; }
void C3D_ProcTexShift(C3D_ProcTex *p, GPU_PROCTEX_SHIFT u, GPU_PROCTEX_SHIFT v) { (void)p, (void)u, (void)v; }
void C3D_ProcTexNoiseCoefs(C3D_ProcTex *p, int mode, float amplitude, float frequency, float phase) { (void)p, (void)mode, (void)amplitude, (void)frequency, (void)phase; }
void C3D_ProcTexLodBias(C3D_ProcTex *p, float bias) { (void)p, (void)bias; }
void C3D_ProcTexBind(int coord, C3D_ProcTex *p) { (void)coord, (void)p; }
void C3D_ProcTexLutBind(GPU_PROCTEX_LUTID id, C3D_ProcTexLut *lut) { (void)id, (void)lut; }
void C3D_ProcTexColorLutBind(C3D_ProcTexColorLut *lut) { (void)lut; }
void ProcTexLut_FromArray(C3D_ProcTexLut *lut, const float data[129]) { (void)lut, (void)data; }
void ProcTexColorLut_Write(C3D_ProcTexColorLut *lut, const u32 *colors, int offset, int length) { (void)lut, (void)colors, (void)offset, (void)length; }
void C2D_Flush(void) {}
void C2D_Prepare(void) {}
bool C2D_DrawImageAt(C2D_Image i, float x, float y, float d, const void *tint, float sx, float sy)
{
	(void)i, (void)x, (void)y, (void)d, (void)tint, (void)sx, (void)sy;
	return true;
}

/* ---- the vertex unit ---- */
typedef struct {
	float v[16][4], c[96][4], r[16][4], o[16][4];
	int a0[2];
	bool cmp[2];
	char fault[96]; /* what a console does not do as asked; "" for none */
} PicaUnit;

static float *pica_register(PicaUnit *u, int n)
{
	static float nothing[4];
	return n < 0x10 ? u->v[n] : n < 0x20 ? u->r[n - 0x10] : n < 0x80 ? u->c[n - 0x20] : nothing;
}

static void pica_source(PicaUnit *u, int n, uint32_t desc, int which, float out[4])
{
	static const int swizzleAt[2] = {5, 14}, negateAt[2] = {4, 13};
	const float *from = pica_register(u, n);
	int swizzle = (int)(desc >> swizzleAt[which]) & 0xFF;
	for (int i = 0; i < 4; i++) {
		float f = from[(swizzle >> (6 - 2 * i)) & 3];
		out[i] = (desc >> negateAt[which]) & 1 ? -f : f;
	}
}

/* a product with 0 is 0 on the PICA, with infinity too */
static float pica_mul(float a, float b)
{
	return a == 0 || b == 0 ? 0 : a * b;
}

static bool pica_compare(int op, float a, float b)
{
	return op == 0 ? a == b : op == 1 ? a != b : op == 2 ? a < b : op == 3 ? a <= b : op == 4 ? a > b : op == 5 ? a >= b : true;
}

/* the instructions from `at` to `end`; false: END was met */
static bool pica_block(PicaUnit *u, const u32 *code, u32 size, const u32 *desc, u32 at, u32 end)
{
	while (at < end && at < size && u->fault[0] == 0) {
		u32 w = code[at];
		int op = (int)(w >> 26);
		u32 to = (w >> 10) & 0xFFF, num = w & 0xFF;
		bool x = u->cmp[0] == ((w >> 25) & 1), y = u->cmp[1] == ((w >> 24) & 1);
		int how = (int)(w >> 22) & 3;
		bool holds = how == 0 ? x || y : how == 1 ? x && y : how == 2 ? x : y;
		if (op == 0x22) { /* END */
			return false;
		}
		if (op == 0x21) { /* NOP */
			at++;
			continue;
		}
		if (op == 0x28) { /* IFC: up to DST, else NUM instructions from there */
			if (!pica_block(u, code, size, desc, holds ? at + 1 : to, holds ? to : to + num)) {
				return false;
			}
			at = to + num;
			continue;
		}
		if (op == 0x2C) { /* JMPC */
			at = holds ? to : at + 1;
			continue;
		}
		u32 d = desc[(w & 0x7F) * 2]; /* a descriptor has two words */
		int s1 = (int)(w >> 12) & 0x7F, s2 = (int)(w >> 7) & 0x1F, idx = (int)(w >> 19) & 3;
		bool two = op <= 0x04 || (op >= 0x08 && op <= 0x0D && op != 0x0B) || op == 0x2E || op == 0x2F;
		if (two && s1 < 0x10 && s2 < 0x10 && s1 != s2) {
			snprintf(u->fault, sizeof u->fault, "instruction %u reads v%d and v%d", (unsigned)at, s1, s2);
			return false;
		}
		if (idx != 0 && s1 >= 0x20) {
			s1 = 0x20 + ((s1 - 0x20 + (idx < 3 ? u->a0[idx - 1] : 0)) & 0x7F);
		}
		float a[4], b[4], r[4] = {0, 0, 0, 0};
		pica_source(u, s1, d, 0, a);
		pica_source(u, s2, d, 1, b);
		if (op == 0x2E || op == 0x2F) { /* CMP */
			u->cmp[0] = pica_compare((int)(w >> 24) & 7, a[0], b[0]);
			u->cmp[1] = pica_compare((int)(w >> 21) & 7, a[1], b[1]);
			at++;
			continue;
		}
		for (int i = 0; i < 4; i++) {
			switch (op) {
			case 0x00: r[i] = a[i] + b[i]; break;
			case 0x01: r[i] = pica_mul(a[0], b[0]) + pica_mul(a[1], b[1]) + pica_mul(a[2], b[2]); break;
			case 0x02: r[i] = pica_mul(a[0], b[0]) + pica_mul(a[1], b[1]) + pica_mul(a[2], b[2]) + pica_mul(a[3], b[3]); break;
			case 0x05: r[i] = exp2f(a[0]); break;
			case 0x06: r[i] = log2f(a[0]); break;
			case 0x08: r[i] = pica_mul(a[i], b[i]); break;
			case 0x09: r[i] = a[i] >= b[i]; break;
			case 0x0A: r[i] = a[i] < b[i]; break;
			case 0x0B: r[i] = floorf(a[i]); break;
			case 0x0C: r[i] = a[i] > b[i] ? a[i] : b[i]; break;
			case 0x0D: r[i] = a[i] < b[i] ? a[i] : b[i]; break;
			case 0x0E: r[i] = 1 / a[0]; break;
			case 0x0F: r[i] = 1 / sqrtf(a[0]); break;
			case 0x12: case 0x13: r[i] = a[i]; break;
			default: snprintf(u->fault, sizeof u->fault, "instruction %u: opcode %02x", (unsigned)at, op); return false;
			}
		}
		if (op == 0x12) { /* MOVA */
			for (int i = 0; i < 2; i++) {
				if (d & (8u >> i)) {
					u->a0[i] = (int)r[i];
				}
			}
		} else {
			int dst = (int)(w >> 21) & 0x1F;
			float *out = dst < 0x10 ? u->o[dst] : u->r[dst - 0x10];
			for (int i = 0; i < 4; i++) {
				if (d & (8u >> i)) {
					out[i] = r[i];
				}
			}
		}
		at++;
	}
	return u->fault[0] == 0;
}

static void pica_run(PicaUnit *u, const DVLB_s *p)
{
	pica_block(u, p->code, p->codeSize, p->desc, 0, p->codeSize);
}

/* vertex n (an index) of a draw, its attributes read as the console reads them */
static void pica_vertex(PicaUnit *u, const Drawn *d, int n)
{
	memset(u, 0, sizeof *u);
	memcpy(u->c, d->c, sizeof u->c);
	for (int b = 0; b < d->buf.bufCount; b++) {
		const char *at = (const char *)d->buf.buffer[b].data + (ptrdiff_t)n * d->buf.buffer[b].stride;
		for (int k = 0; k < d->buf.buffer[b].count; k++) { /* four bits each: an attribute, or 12 to 15 for 4 to 16 bytes left out */
			const int which = (int)(d->buf.buffer[b].permutation >> (4 * k)) & 15;
			if (which >= 12) {
				at += 4 * (which - 11);
				continue;
			}
			const bool bytes = d->attr.loader[which].format == GPU_UNSIGNED_BYTE;
			float *v = u->v[d->attr.loader[which].reg];
			v[3] = 1;
			for (int c = 0; c < d->attr.loader[which].size; c++) {
				v[c] = bytes ? ((const u8 *)at)[c] : ((const float *)(const void *)at)[c];
			}
			at += d->attr.loader[which].size * (bytes ? 1 : 4);
		}
	}
	pica_run(u, d->program);
}

/* ---- AGAL and Stage3D's calls ---- */
typedef struct { uint8_t bytes[7 + 24 * 200]; int length; } Agal;
typedef struct { int type, index; const char *swizzle; int indexType; char component; int offset; } AgalSource; /* index register: indexType != 0 */
#define SRC(type, index, swizzle) ((AgalSource){type, index, swizzle, 0, 0, 0})
#define VA(n) SRC(AGAL_REG_ATTRIBUTE, n, "xyzw")
#define VC(n) SRC(AGAL_REG_CONSTANT, n, "xyzw")
#define VT(n) SRC(AGAL_REG_TEMP, n, "xyzw")
/* vc[va<n>.<component> + offset] */
#define VC_AT(n, component, offset) ((AgalSource){AGAL_REG_CONSTANT, n, "xyzw", 1, component, offset})
#define NONE ((AgalSource){-1, 0, "xyzw", 0, 0, 0})

static void agal_put(Agal *p, uint32_t v, int bytes)
{
	for (int i = 0; i < bytes; i++) {
		p->bytes[p->length++] = (uint8_t)(v >> (8 * i));
	}
}

static void agal_begin(Agal *p, bool fragment)
{
	p->length = 0;
	agal_put(p, 0xA0, 1);
	agal_put(p, 1, 4);
	agal_put(p, 0xA1, 1);
	agal_put(p, fragment, 1);
}

static int agal_component(char c)
{
	return c == 'x' ? 0 : c == 'y' ? 1 : c == 'z' ? 2 : 3;
}

static void agal_source(Agal *p, AgalSource s)
{
	if (s.type < 0) {
		agal_put(p, 0, 4), agal_put(p, 0, 4);
		return;
	}
	uint32_t swizzle = 0;
	for (int i = 0; i < 4; i++) {
		swizzle |= (uint32_t)agal_component(s.swizzle[i]) << (2 * i);
	}
	agal_put(p, (uint32_t)s.index, 2);
	agal_put(p, (uint32_t)s.offset, 1);
	agal_put(p, swizzle, 1);
	uint32_t high = (uint32_t)s.type;
	if (s.indexType) { /* the index register is an attribute here (AGAL_REG_ATTRIBUTE) */
		high |= (uint32_t)AGAL_REG_ATTRIBUTE << 8 | (uint32_t)agal_component(s.component) << 16 | 1u << 31;
	}
	agal_put(p, high, 4);
}

/* one instruction; mask: "xy" and so on */
static void agal(Agal *p, uint32_t opcode, int dstType, int dstIndex, const char *mask, AgalSource a, AgalSource b)
{
	uint32_t m = 0;
	for (const char *c = mask; *c; c++) {
		m |= 1u << agal_component(*c);
	}
	agal_put(p, opcode, 4);
	agal_put(p, (uint32_t)dstIndex, 2);
	agal_put(p, m, 1);
	agal_put(p, (uint32_t)dstType, 1);
	agal_source(p, a);
	agal_source(p, b);
}

/* tex ft<dst>, v<varying>, fs<sampler> <2d, linear, clamp> */
static void agal_tex(Agal *p, int dst, int varying, int sampler)
{
	agal_put(p, AGAL_TEX, 4);
	agal_put(p, (uint32_t)dst | 0xFu << 16 | (uint32_t)AGAL_REG_TEMP << 24, 4);
	agal_source(p, SRC(AGAL_REG_VARYING, varying, "xyzw"));
	agal_put(p, (uint32_t)sampler, 4);
	agal_put(p, (uint32_t)AGAL_REG_SAMPLER | 1u << 28, 4);
}

static As3Bytes *agal_bytes(const Agal *p)
{
	As3Bytes *b = calloc(1, sizeof *b);
	b->data = malloc((size_t)p->length);
	memcpy(b->data, p->bytes, (size_t)p->length);
	b->length = (uint32_t)p->length;
	return b;
}

/* the commands in the queue drawn into a target of 64x64 (RTT slot `rtt`, or the back buffer at -1), as s3d_replay_frame does */
static void replay(int rtt)
{
	static C3D_RenderTarget screen;
	drawCount = clearCount = 0;
	s3d_fog_init();
	s3d_replay_target(rtt >= 0 ? &s3dRtts[rtt].rt->frameBuf : &screen.frameBuf, 64, 64, (int8_t)rtt, 0, 0, NULL, -1);
}

/* an empty queue and in it one opaque draw with a program */
static S3DCmd *one_draw(S3DVProg *program)
{
	s3dCmdCount = 1;
	S3DCmd *c = s3d_cmd_at(0);
	memset(c, 0, sizeof *c);
	c->rtIdx = c->rttTex[0] = c->rttTex[1] = c->shadowRtt = c->cubeRtt = -1;
	c->vprog = program;
	static float corners[3 * 4]; /* (a draw without a buffer for what its program reads, or without indices, is left out) */
	static uint16_t indices[3] = {0, 1, 2};
	c->ibo = indices;
	for (int i = 0; i < S3D_MAX_SLOTS; i++) {
		if (program != NULL && (program->attrMask >> i & 1) != 0) {
			c->vbo[i] = corners, c->attrFmt[i] = 4, c->attrStride[i] = 4;
		}
	}
	c->blendSrc = 1, c->colorMask = 15, c->depthMask = true, c->idxCount = 3;
	c->scissorWidth = -1;
	c->stencilFrontCompare = c->stencilBackCompare = AGAL_CMP_ALWAYS;
	c->stencilFrontPass = c->stencilFrontDepthFail = c->stencilFrontStencilFail = AGAL_STENCIL_KEEP;
	c->stencilBackPass = c->stencilBackDepthFail = c->stencilBackStencilFail = AGAL_STENCIL_KEEP;
	return c;
}

/* compiles a vertex program and runs it once on what u holds: v, and c as the program's constants; the renderer adds its
   own constants. NULL when the program is left to the CPU */
static S3DVProg *run_vertex(const Agal *p, PicaUnit *u, uint8_t texVary, uint64_t flags)
{
	S3DVProg *program = s3d_get_vprog(agal_bytes(p), texVary, flags);
	if (program != NULL) {
		S3DCmd *c = one_draw(program);
		c->vconstCount = program->maxConst;
		memcpy(c->vconst, u->c, sizeof c->vconst);
		replay(-1);
		memcpy(u->c, draws[0].c, sizeof u->c);
		pica_run(u, program->prog.dvlb);
	}
	return program;
}

/* ---- a whole draw, and its pixel ---- */
/* a List of floats, for constants and buffers */
static As3List floats(const float *items, uint32_t n)
{
	static const As3Class any;
	return (As3List){.klass = &any, .items = (AnyBox *)(void *)items, .length = n, .capacity = n, .compact = 5};
}

/* one triangle given to the renderer as Context3D.drawTriangles gives it: position va0, texture coordinates va1 (v0), the
   fragment constants fc (28 registers) and two textures of one colour each (0xAARRGGBB). false: it is left to the CPU */
static bool whole_draw(const Agal *fragment, const float fc[28][4], const uint32_t colour[2])
{
	static const float corners[3 * 5] = {0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}, count[2] = {5, 5}, nothing[4];
	static const float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	static BitmapData back, pictures[2];
	static uint32_t serial;
	Agal v;
	agal_begin(&v, false);
	agal(&v, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	agal(&v, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	back.width = back.height = 64;
	As3List buffer = floats(corners, 15), index = floats((const float[]){0, 1, 2}, 3), constants = floats(matrix, 16), fcs = floats(fc[0], 28 * 4);
	AnyBox buffers[2] = {any_box(any_obj(&buffer)), any_box(any_obj(&buffer))}, textures[2];
	for (int i = 0; i < 2; i++) {
		pictures[i].width = pictures[i].height = 8;
		pictures[i].solid = pictures[i].transparent = true;
		pictures[i].solidColor = colour[i];
		pictures[i].serial = ++serial;
		textures[i] = any_box(any_obj(&pictures[i]));
	}
	As3List b = floats(nothing, 2), t = b, offsets, formats, strides;
	b.items = buffers, t.items = textures, b.compact = t.compact = 0;
	offsets = floats((const float[]){0, 3}, 2), formats = floats((const float[]){3, 2}, 2), strides = floats(count, 2);
	s3dCmdCount = 0;
	const int keep = AGAL_STENCIL_KEEP, always = AGAL_CMP_ALWAYS;
	if (!s3d_hw_draw(&back, NULL, NULL, agal_bytes(&v), agal_bytes(fragment), &b, &offsets, &formats, &strides, &constants, &fcs, &t, NULL, &index, 0, 1,
			1, 0, 0, true, always, 15, 0, 0, -1, -1, always, keep, keep, keep, always, keep, keep, keep, 0, 255, 255)) {
		return false;
	}
	replay(-1);
	return true;
}

/* the six combiner stages for a pixel (3dbrew, "GPU/Internal Registers", texture environment): 0..255 after each */
static void tev_pixel(const Drawn *d, const uint32_t colour[2], float out[4])
{
	float previous[4] = {0}, buffer[4] = {0}, next[4] = {0}; /* what a stage puts into the buffer the one after the next reads */
	for (int stage = 0; stage < 6; stage++) {
		const C3D_TexEnv *e = &d->env[stage];
		float in[3][4], made[4];
		for (int s = 0; s < 3; s++) {
			for (int k = 0; k < 4; k++) {
				const int source = k < 3 ? e->srcRgb[s] : e->srcAlpha[s], op = k < 3 ? e->opRgb[s] : e->opAlpha[s];
				float from[4] = {0};
				for (int c = 0; c < 4; c++) {
					const uint32_t t = source == GPU_TEXTURE1 ? colour[1] : colour[0];
					from[c] = source == GPU_PREVIOUS ? previous[c] : source == GPU_PREVIOUS_BUFFER ? buffer[c] : source == GPU_CONSTANT ? (float)(e->color >> (8 * c) & 255) / 255.0f :
						source == GPU_TEXTURE0 || source == GPU_TEXTURE1 ? (float)(t >> (c == 3 ? 24 : 16 - 8 * c) & 255) / 255.0f : 0.0f;
				}
				const int kind = op >> 1, which = k < 3 ? (kind == 0 ? k : kind == 1 ? 3 : kind == 2 ? 0 : kind == 4 ? 1 : 2) : (kind == 0 ? 3 : kind - 1);
				in[s][k] = (op & 1) != 0 ? 1.0f - from[which] : from[which];
			}
		}
		for (int k = 0; k < 4; k++) {
			const float a = in[0][k], b = in[1][k], c = in[2][k];
			float v = a;
			switch (k < 3 ? e->funcRgb : e->funcAlpha) {
			case GPU_REPLACE: v = a; break;
			case GPU_MODULATE: v = a * b; break;
			case GPU_ADD: v = a + b; break;
			case GPU_ADD_SIGNED: v = a + b - 0.5f; break;
			case GPU_INTERPOLATE: v = a * c + b * (1 - c); break;
			case GPU_SUBTRACT: v = a - b; break;
			case GPU_MULTIPLY_ADD: v = a * b + c; break;
			case GPU_ADD_MULTIPLY: v = fminf(a + b, 1) * c; break;
			default: v = -1; break; /* (DOT3: no case needs it) */
			}
			v *= (float)(1 << (k < 3 ? e->scaleRgb : e->scaleAlpha));
			made[k] = v < 0 ? 0 : v > 1 ? 1 : roundf(v * 255) / 255;
		}
		memcpy(previous, made, sizeof previous);
		memcpy(buffer, next, sizeof buffer);
		for (int k = 0; k < 4; k++) {
			next[k] = (d->kept[k / 3] >> stage & 1) != 0 ? made[k] : next[k];
		}
	}
	memcpy(out, previous, sizeof previous);
}
