/* Real-3DS PICA200 / Stage3D hardware diagnostic v2 (Surgical Bisection of #07, #16, #18).
 *
 * v1 proved on real New 3DS that 15/18 tests PASS (including pica.h basic shaders, Fog,
 * LightEnv, GPU_BUMP_AS_BUMP, s3d_tex_bind(1,NULL), 6-stage TEV, FrameSplit, RT-in-frame,
 * Stereo shared depth, Full Basic_Fire F0), and ONLY #07, #16, #18 hung.
 * v2 splits #07, #16, and #18 into 17 atomic single-cause tests.
 */
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../../platform/3ds/pica.h"
#include "ref_shbin.h"
#include "math_ref_shbin.h"

enum {
	OP_MOV = 0,
	OP_ADD = 1,
	OP_SUB = 2,
	OP_MUL = 3,
	OP_RCP = 5,
	OP_MIN = 6,
	OP_MAX = 7,
	OP_RSQ = 10,
	OP_LOG = 12,
	OP_EXP = 13,
	OP_DP3 = 18,
	OP_DP4 = 19,
	OP_NEG = 21,
	OP_SGE = 41,
	OP_SLT = 42,
	OP_FLR = 46
};

#define DISPLAY_TRANSFER_FLAGS \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#define DIAG_DIR "sdmc:/3ds/stage3d_diag"
#define DIAG_LOG "sdmc:/3ds/stage3d_diag/diag_v3.log"
#define DIAG_LAST "sdmc:/3ds/stage3d_diag/last_run_v3.txt"

typedef struct {
	const char *name;
	bool (*fn)(void);
} DiagTest;

static C3D_RenderTarget *gTop;
static C3D_RenderTarget *gS3d;
static C3D_Tex gS3dTex;
static C3D_Tex gTexChecker;
static C3D_Tex gTexNormal;
static C3D_Tex gTexDummy;
static bool gReady;

typedef struct { float x, y, z, w; } VtxPos4;
typedef struct { float u, v; } VtxUv2;
typedef struct { float x, y, z; float u, v; } VtxPos3Uv2;
typedef struct {
	float x, y, z;
	float nx, ny, nz;
	float tx, ty, tz;
	float u, v;
	float pad0, pad1; /* 52 bytes */
} VtxFloor;

static VtxPos4 *gVboPos4;
static VtxUv2 *gVboUv2;
static VtxPos3Uv2 *gVboPos3Uv2;
static VtxFloor *gVboFloor;
static u16 *gIboQuad;

static DVLB_s *gMathRefDvlb;
static shaderProgram_s gMathRefProg;

extern struct { u32 words[128]; } __C3D_Context;
static int gCtxTexVerified;

static void diag_log_str(const char *s)
{
	FILE *f = fopen(DIAG_LOG, "a");
	if (f != NULL) {
		fputs(s, f);
		fflush(f);
		fclose(f);
	}
}

static void diag_set_last(int idx)
{
	FILE *f = fopen(DIAG_LAST, "w");
	if (f != NULL) {
		fprintf(f, "%d\n", idx);
		fflush(f);
		fclose(f);
	}
}

static int diag_read_last(void)
{
	int v = -1;
	FILE *f = fopen(DIAG_LAST, "r");
	if (f != NULL) {
		if (fscanf(f, "%d", &v) != 1) {
			v = -1;
		}
		fclose(f);
	}
	return v;
}

static void diag_tex_unbind(int unit)
{
	if (unit <= 0) {
		C3D_TexBind(0, NULL);
		return;
	}
	if (unit > 2) {
		return;
	}
	uintptr_t raw = (uintptr_t)&__C3D_Context;
	__asm__("" : "+r"(raw));
	volatile u32 *ctx = (volatile u32 *)raw;
	if (gCtxTexVerified == 0) {
		C3D_TexBind(unit, &gTexDummy);
		if ((ctx[8] & 1u) != 0u &&
			ctx[70 + unit] == (u32)(uintptr_t)&gTexDummy &&
			(ctx[8] & (1u << (23 + unit))) != 0u) {
			gCtxTexVerified = 1;
		} else {
			gCtxTexVerified = -1;
		}
	}
	if (gCtxTexVerified == 1) {
		if ((ctx[8] & 1u) != 0u) {
			ctx[70 + unit] = 0u;
			ctx[8] |= (1u << (23 + unit));
		}
		return;
	}
	C3D_TexBind(unit, &gTexDummy);
}

static bool emit_mov(PicaProgram *pp, uint8_t dst, uint8_t mask, uint8_t src, uint8_t swz, bool neg)
{
	PicaOp op = {OP_MOV, dst, mask, src, swz, neg, 0, 0, false, 0};
	return Pica_programAdd(pp, &op);
}

static bool emit_un(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask, uint8_t src, uint8_t swz, bool neg)
{
	PicaOp op = {agal, dst, mask, src, swz, neg, 0, 0, false, 0};
	return Pica_programAdd(pp, &op);
}

static bool emit_bin(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask,
	uint8_t src1, uint8_t swz1, bool neg1, uint8_t src2, uint8_t swz2, bool neg2)
{
	PicaOp op = {agal, dst, mask, src1, swz1, neg1, src2, swz2, neg2, 0};
	return Pica_programAdd(pp, &op);
}

typedef struct {
	DVLB_s *dvlb;
	shaderProgram_s prog;
	bool ok;
} BuiltProg;

static BuiltProg build_pica_prog(const PicaShader *sh)
{
	BuiltProg bp;
	memset(&bp, 0, sizeof bp);
	uint32_t bin[1024];
	uint32_t sz = Pica_writeShader(sh, bin, sizeof bin);
	if (sz == 0) {
		return bp;
	}
	u32 *heap = (u32 *)malloc(sz);
	if (heap == NULL) {
		return bp;
	}
	memcpy(heap, bin, sz);
	bp.dvlb = DVLB_ParseFile(heap, sz);
	if (bp.dvlb == NULL) {
		free(heap);
		return bp;
	}
	shaderProgramInit(&bp.prog);
	shaderProgramSetVsh(&bp.prog, &bp.dvlb->DVLE[0]);
	bp.ok = true;
	return bp;
}

static void free_pica_prog(BuiltProg *bp)
{
	if (bp->ok) {
		shaderProgramFree(&bp->prog);
		DVLB_Free(bp->dvlb);
		bp->ok = false;
	}
}

static void reset_to_c2d(void)
{
	C3D_LightEnvBind(NULL);
	C3D_TexBind(0, NULL);
	diag_tex_unbind(1);
	diag_tex_unbind(2);
	C3D_FragOpMode(GPU_FRAGOPMODE_GL);
	C3D_ColorLogicOp(GPU_LOGICOP_COPY);
	C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
	C3D_DepthMap(true, -1.0f, 0.0f);
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	for (int st = 0; st < 6; st++) {
		C3D_TexEnvInit(C3D_GetTexEnv(st));
	}
	C3D_TexEnvBufUpdate(C3D_Both, 0);
	C3D_TexEnvBufColor(0);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_CullFace(GPU_CULL_NONE);
	C2D_Prepare();
}

static void blit_s3d_to_top(void)
{
	Tex3DS_SubTexture sub = {400, 240, 0.0f, 240.0f / 256.0f, 400.0f / 512.0f, 0.0f};
	C2D_Image img = {&gS3dTex, &sub};
	C2D_TargetClear(gTop, C2D_Color32(0, 0, 0, 0xFF));
	C2D_SceneBegin(gTop);
	C2D_DrawImageAt(img, 0.0f, 0.0f, 0.0f, NULL, 1.0f, 1.0f);
	C2D_Flush();
}

static void setup_s3d_state(void)
{
	C3D_SetFrameBuf(&gS3d->frameBuf);
	C3D_SetViewport(0, 0, 400, 240);
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	C3D_DepthMap(true, -1.0f, 0.0f);
	C3D_FragOpMode(GPU_FRAGOPMODE_GL);
	C3D_ColorLogicOp(GPU_LOGICOP_COPY);
	C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
	C3D_LightEnvBind(NULL);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_DepthTest(true, GPU_LEQUAL, GPU_WRITE_ALL);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
}

static BuiltProg make_tex2d_prog(void)
{
	PicaShader sh;
	Pica_shaderInit(&sh);
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	emit_mov(&sh.program, PICA_DST_TEMP(14), 0xE, PICA_SRC_VERTEX_ATTR(0), id, false);
	emit_mov(&sh.program, PICA_DST_TEMP(14), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false);
	emit_mov(&sh.program, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(14), id, false);
	emit_mov(&sh.program, PICA_DST_TEMP(13), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), true);
	emit_mov(&sh.program, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13), id, false);
	emit_mov(&sh.program, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_VERTEX_ATTR(1), id, false);
	Pica_programEnd(&sh.program);
	sh.outputs[0].type = RESULT_POSITION; sh.outputs[0].reg = 0; sh.outputs[0].mask = 0xF;
	sh.outputs[1].type = RESULT_TEXCOORD0; sh.outputs[1].reg = 1; sh.outputs[1].mask = 0xF;
	sh.outputCount = 2;
	sh.inputMask = 0x3;
	return build_pica_prog(&sh);
}

static bool run_tex_buf_test(C3D_AttrInfo *attr, C3D_BufInfo *buf, BuiltProg *bp)
{
	for (int f = 0; f < 3; f++) {
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_Flush();
		C3D_FrameBufClear(&gS3d->frameBuf, C3D_CLEAR_ALL, 0xFF102030u, 0x00FFFFFFu);
		setup_s3d_state();
		C3D_BindProgram(&bp->prog);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
		C3D_SetAttrInfo(attr);
		C3D_SetBufInfo(buf);
		C3D_TexBind(0, &gTexChecker);
		for (int st = 0; st < 6; st++) {
			C3D_TexEnvInit(C3D_GetTexEnv(st));
		}
		C3D_TexEnv *e0 = C3D_GetTexEnv(0);
		C3D_TexEnvSrc(e0, C3D_Both, GPU_TEXTURE0, 0, 0);
		C3D_TexEnvFunc(e0, C3D_Both, GPU_REPLACE);
		C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, gIboQuad);
		C3D_FrameSplit(0);
		reset_to_c2d();
		blit_s3d_to_top();
		C3D_FrameEnd(0);
	}
	C3D_FrameSync();
	return true;
}

/* ---- Part A: Bisecting #07 (BufInfo) --------------------------------------------- */

/* 01: 2 separate VBOs, NO padding nibbles */
static bool t01_2stream_diff_vbos(void)
{
	BuiltProg bp = make_tex2d_prog();
	if (!bp.ok) {
		return false;
	}
	C3D_AttrInfo attr;
	AttrInfo_Init(&attr);
	AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 4);
	AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 2);
	C3D_BufInfo buf;
	BufInfo_Init(&buf);
	BufInfo_Add(&buf, gVboPos4, sizeof(VtxPos4), 1, 0x0);
	BufInfo_Add(&buf, gVboUv2, sizeof(VtxUv2), 1, 0x1);
	bool ok = run_tex_buf_test(&attr, &buf, &bp);
	free_pica_prog(&bp);
	return ok;
}

/* 02: 2-stream same VBO WITH full trailing pad to 52B */
static bool t02_2stream_same_vbo_off(void)
{
	BuiltProg bp = make_tex2d_prog();
	if (!bp.ok) {
		return false;
	}
	C3D_AttrInfo attr;
	AttrInfo_Init(&attr);
	AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3);
	AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 2);
	C3D_BufInfo buf;
	BufInfo_Init(&buf);
	/* Stream 0: pos(12) + 16(F) + 16(F) + 8(D) = 52B; Stream 1: 16(F)+16(F)+4(C)+uv(8)+8(D) = 52B */
	BufInfo_Add(&buf, gVboFloor, sizeof(VtxFloor), 4, 0xDFF0);
	BufInfo_Add(&buf, gVboFloor, sizeof(VtxFloor), 5, 0xD1CFF);
	bool ok = run_tex_buf_test(&attr, &buf, &bp);
	free_pica_prog(&bp);
	return ok;
}

/* 03: SINGLE stream WITH padding nibbles + trailing 0xD pad = 52B (0xD1DF0) */
static bool t03_1stream_pad_nibbles(void)
{
	BuiltProg bp = make_tex2d_prog();
	if (!bp.ok) {
		return false;
	}
	C3D_AttrInfo attr;
	AttrInfo_Init(&attr);
	AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3);
	AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 2);
	C3D_BufInfo buf;
	BufInfo_Init(&buf);
	/* pos(12) + 16(F) + 8(D) + uv(8) + 8(D) = 52B == stride */
	BufInfo_Add(&buf, gVboFloor, sizeof(VtxFloor), 5, 0xD1DF0);
	bool ok = run_tex_buf_test(&attr, &buf, &bp);
	free_pica_prog(&bp);
	return ok;
}

/* 04: SINGLE stream 4-attr stride 52 + trailing 0xD pad = 52B (0xD3210) */
static bool t04_1stream_4attr_52b(void)
{
	PicaShader sh;
	Pica_shaderInit(&sh);
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	emit_mov(&sh.program, PICA_DST_TEMP(14), 0xE, PICA_SRC_VERTEX_ATTR(0), id, false);
	emit_mov(&sh.program, PICA_DST_TEMP(14), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false);
	emit_mov(&sh.program, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(14), id, false);
	emit_mov(&sh.program, PICA_DST_TEMP(13), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), true);
	emit_mov(&sh.program, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13), id, false);
	emit_mov(&sh.program, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_VERTEX_ATTR(3), id, false);
	Pica_programEnd(&sh.program);
	sh.outputs[0].type = RESULT_POSITION; sh.outputs[0].reg = 0; sh.outputs[0].mask = 0xF;
	sh.outputs[1].type = RESULT_TEXCOORD0; sh.outputs[1].reg = 1; sh.outputs[1].mask = 0xF;
	sh.outputCount = 2;
	sh.inputMask = 0x0F;
	BuiltProg bp = build_pica_prog(&sh);
	if (!bp.ok) {
		return false;
	}
	C3D_AttrInfo attr;
	AttrInfo_Init(&attr);
	AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3);
	AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 3);
	AttrInfo_AddLoader(&attr, 2, GPU_FLOAT, 3);
	AttrInfo_AddLoader(&attr, 3, GPU_FLOAT, 2);
	C3D_BufInfo buf;
	BufInfo_Init(&buf);
	BufInfo_Add(&buf, gVboFloor, sizeof(VtxFloor), 5, 0xD3210);
	bool ok = run_tex_buf_test(&attr, &buf, &bp);
	free_pica_prog(&bp);
	return ok;
}

/* ---- Part B: Bisecting #16 (1 opcode per test!) ---------------------------------- */

static bool run_flat_vsh_test(const PicaShader *sh, bool usePrimaryColor)
{
	BuiltProg bp = build_pica_prog(sh);
	if (!bp.ok) {
		return false;
	}
	for (int f = 0; f < 3; f++) {
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_Flush();
		C3D_FrameBufClear(&gS3d->frameBuf, C3D_CLEAR_ALL, 0xFF181028u, 0x00FFFFFFu);
		setup_s3d_state();
		C3D_BindProgram(&bp.prog);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 0, 0.2f, 0.9f, 0.4f, 1.0f);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 92, 0.0f, 0.0f, 0.0f, 1e-6f);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
		C3D_AttrInfo attr;
		AttrInfo_Init(&attr);
		AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 4);
		C3D_BufInfo buf;
		BufInfo_Init(&buf);
		BufInfo_Add(&buf, gVboPos4, sizeof(VtxPos4), 1, 0x0);
		C3D_SetAttrInfo(&attr);
		C3D_SetBufInfo(&buf);
		for (int st = 0; st < 6; st++) {
			C3D_TexEnvInit(C3D_GetTexEnv(st));
		}
		C3D_TexEnv *e0 = C3D_GetTexEnv(0);
		C3D_TexEnvColor(e0, 0xFF40D0FFu);
		C3D_TexEnvSrc(e0, C3D_Both, usePrimaryColor ? GPU_PRIMARY_COLOR : GPU_CONSTANT, 0, 0);
		C3D_TexEnvFunc(e0, C3D_Both, GPU_REPLACE);
		C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, gIboQuad);
		C3D_FrameSplit(0);
		reset_to_c2d();
		blit_s3d_to_top();
		C3D_FrameEnd(0);
	}
	C3D_FrameSync();
	free_pica_prog(&bp);
	return true;
}

static void init_flat_sh(PicaShader *sh)
{
	Pica_shaderInit(sh);
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	emit_mov(&sh->program, PICA_DST_TEMP(0), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false);
	emit_mov(&sh->program, PICA_DST_TEMP(1), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false);
	(void)id;
}

static void finish_flat_sh(PicaShader *sh)
{
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	emit_mov(&sh->program, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_VERTEX_ATTR(0), id, false);
	Pica_programEnd(&sh->program);
	sh->outputs[0].type = RESULT_POSITION;
	sh->outputs[0].reg = 0;
	sh->outputs[0].mask = 0xF;
	sh->outputCount = 1;
	sh->inputMask = 0x1;
}

/* 05: OP_RCP alone */
static bool t05_op_rcp(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	emit_un(&sh.program, OP_RCP, PICA_DST_TEMP(2), 0x8, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 0, 0, 0), false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 06: OP_RSQ alone */
static bool t06_op_rsq(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	emit_un(&sh.program, OP_RSQ, PICA_DST_TEMP(2), 0x8, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 0, 0, 0), false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 07: OP_LOG + OP_EXP alone */
static bool t07_op_log_exp(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	emit_un(&sh.program, OP_LOG, PICA_DST_TEMP(2), 0x8, PICA_SRC_TEMP(1), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_un(&sh.program, OP_EXP, PICA_DST_TEMP(2), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 08: OP_FLR alone */
static bool t08_op_flr(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	emit_un(&sh.program, OP_FLR, PICA_DST_TEMP(2), 0xF, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 1, 2, 3), false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 09: OP_SGE alone */
static bool t09_op_sge(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	emit_bin(&sh.program, OP_SGE, PICA_DST_TEMP(2), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
		PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 1, 2, 3), false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 10: OP_SLT alone */
static bool t10_op_slt(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	emit_bin(&sh.program, OP_SLT, PICA_DST_TEMP(2), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false,
		PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 1, 2, 3), false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 11: OP_DP3 + OP_MAX + OP_SUB alone */
static bool t11_op_dp3_max_sub(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	emit_bin(&sh.program, OP_DP3, PICA_DST_TEMP(2), 0x8, PICA_SRC_TEMP(1), id, false, PICA_SRC_TEMP(1), id, false);
	emit_bin(&sh.program, OP_MAX, PICA_DST_TEMP(2), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false,
		PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_bin(&sh.program, OP_SUB, PICA_DST_TEMP(2), 0xF, PICA_SRC_TEMP(1), id, false, PICA_SRC_TEMP(0), id, false);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 12: MOVA + relative c0[a0.x] alone */
static bool t12_op_mova_rel(void)
{
	PicaShader sh;
	init_flat_sh(&sh);
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	PicaOp mova = {PICA_AGAL_MOVA, 0, 0x8, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false, 0, id, false, 0};
	Pica_programAdd(&sh.program, &mova);
	PicaOp relMov = {OP_MOV, PICA_DST_TEMP(2), 0xF, PICA_SRC_CONSTANT(0), id, false, 0, 0, false, 1};
	Pica_programAdd(&sh.program, &relMov);
	finish_flat_sh(&sh);
	return run_flat_vsh_test(&sh, false);
}

/* 13: o0=POS + o1=COLOR (NO TEXCOORD0, NO math ops) */
static bool t13_pos_color_only(void)
{
	PicaShader sh;
	Pica_shaderInit(&sh);
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	emit_mov(&sh.program, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_VERTEX_ATTR(0), id, false);
	emit_mov(&sh.program, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_CONSTANT(0), id, false);
	Pica_programEnd(&sh.program);
	sh.outputs[0].type = RESULT_POSITION; sh.outputs[0].reg = 0; sh.outputs[0].mask = 0xF;
	sh.outputs[1].type = RESULT_COLOR; sh.outputs[1].reg = 1; sh.outputs[1].mask = 0xF;
	sh.outputCount = 2;
	sh.inputMask = 0x1;
	return run_flat_vsh_test(&sh, true);
}

/* ---- Part C: Bisecting #18 (Shepperd TBN + Bump) --------------------------------- */

static bool run_bump_vsh(BuiltProg *bp)
{
	static C3D_LightEnv env;
	static C3D_Light light;
	static C3D_LightLut specLut;
	C3D_LightEnvInit(&env);
	C3D_LightInit(&light, &env);
	C3D_LightEnable(&light, true);
	LightLut_Phong(&specLut, 16.0f);
	C3D_LightEnvLut(&env, GPU_LUT_D0, GPU_LUTINPUT_NH, false, &specLut);
	C3D_LightEnvBumpMode(&env, GPU_BUMP_AS_BUMP);
	C3D_LightEnvBumpSel(&env, 1);
	C3D_LightEnvBumpNormalZ(&env, true);
	C3D_LightEnvClampHighlights(&env, true);
	static const C3D_Material mtl = {{0, 0, 0}, {1, 1, 1}, {1, 1, 1}, {0, 0, 0}, {0, 0, 0}};
	C3D_LightEnvMaterial(&env, &mtl);
	C3D_FVec lpos = FVec4_New(0.0f, 0.0f, 1.0f, 0.0f);
	C3D_LightPosition(&light, &lpos);
	C3D_LightDiffuse(&light, 0.9f, 0.6f, 0.3f);
	C3D_LightSpecular0(&light, 0.5f, 0.5f, 0.5f);

	for (int f = 0; f < 3; f++) {
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_Flush();
		C3D_FrameBufClear(&gS3d->frameBuf, C3D_CLEAR_ALL, 0xFF101820u, 0x00FFFFFFu);
		setup_s3d_state();
		C3D_BindProgram(&bp->prog);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 92, 0.0f, 0.0f, 0.0f, 1e-6f);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
		C3D_AttrInfo attr;
		AttrInfo_Init(&attr);
		AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3);
		AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 3);
		AttrInfo_AddLoader(&attr, 2, GPU_FLOAT, 3);
		AttrInfo_AddLoader(&attr, 3, GPU_FLOAT, 2);
		C3D_BufInfo buf;
		BufInfo_Init(&buf);
		BufInfo_Add(&buf, gVboFloor, sizeof(VtxFloor), 5, 0xD3210);
		C3D_SetAttrInfo(&attr);
		C3D_SetBufInfo(&buf);
		C3D_LightEnvBind(&env);
		C3D_TexBind(0, &gTexChecker);
		C3D_TexBind(1, &gTexNormal);
		for (int st = 0; st < 6; st++) {
			C3D_TexEnvInit(C3D_GetTexEnv(st));
		}
		C3D_TexEnv *e0 = C3D_GetTexEnv(0);
		C3D_TexEnvColor(e0, 0xFF303030u);
		C3D_TexEnvSrc(e0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(e0, C3D_RGB, GPU_ADD);
		C3D_TexEnvSrc(e0, C3D_Alpha, GPU_CONSTANT, 0, 0);
		C3D_TexEnvFunc(e0, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnv *e1 = C3D_GetTexEnv(1);
		C3D_TexEnvSrc(e1, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
		C3D_TexEnvFunc(e1, C3D_RGB, GPU_MODULATE);
		C3D_TexEnvSrc(e1, C3D_Alpha, GPU_TEXTURE0, 0, 0);
		C3D_TexEnvFunc(e1, C3D_Alpha, GPU_REPLACE);
		C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, gIboQuad);
		C3D_FrameSplit(0);
		reset_to_c2d();
		blit_s3d_to_top();
		C3D_FrameEnd(0);
	}
	C3D_FrameSync();
	return true;
}

/* 14: 16 zero-movs + 4-attr 52B + 5 outputs + Bump (NO Shepperd math) */
static bool t14_zero16_5outs_bump(void)
{
	PicaShader sh;
	Pica_shaderInit(&sh);
	PicaProgram *pp = &sh.program;
	uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	for (int r = 0; r < 16; r++) {
		emit_mov(pp, PICA_DST_TEMP(r), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false);
	}
	emit_mov(pp, PICA_DST_TEMP(14), 0xE, PICA_SRC_VERTEX_ATTR(0), id, false);
	emit_mov(pp, PICA_DST_TEMP(14), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false);
	emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(14), id, false);
	emit_mov(pp, PICA_DST_TEMP(13), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), true);
	emit_mov(pp, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13), id, false);
	emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_VERTEX_ATTR(3), id, false);
	emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_VERTEX_ATTR(3), id, false);
	emit_mov(pp, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 1), false);
	emit_mov(pp, PICA_DST_OUTPUT(4), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 1, 0), false);
	Pica_programEnd(pp);
	sh.outputs[0].type = RESULT_POSITION; sh.outputs[0].reg = 0; sh.outputs[0].mask = 0xF;
	sh.outputs[1].type = RESULT_TEXCOORD0; sh.outputs[1].reg = 1; sh.outputs[1].mask = 0xF;
	sh.outputs[2].type = RESULT_TEXCOORD1; sh.outputs[2].reg = 2; sh.outputs[2].mask = 0xF;
	sh.outputs[3].type = RESULT_NORMALQUAT; sh.outputs[3].reg = 3; sh.outputs[3].mask = 0xF;
	sh.outputs[4].type = RESULT_VIEW; sh.outputs[4].reg = 4; sh.outputs[4].mask = 0xF;
	sh.outputCount = 5;
	sh.inputMask = 0x0F;
	BuiltProg bp = build_pica_prog(&sh);
	if (!bp.ok) {
		return false;
	}
	bool ok = run_bump_vsh(&bp);
	free_pica_prog(&bp);
	return ok;
}

/* 15: Shepperd 1st half ONLY (DP3 + MAX + RSQ + MUL + SUB, dummy quat output) */
static bool t15_shepperd_half1(void)
{
	PicaShader sh;
	Pica_shaderInit(&sh);
	PicaProgram *pp = &sh.program;
	uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
	for (int r = 0; r < 16; r++) {
		emit_mov(pp, PICA_DST_TEMP(r), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false);
	}
	emit_mov(pp, PICA_DST_TEMP(14), 0xE, PICA_SRC_VERTEX_ATTR(0), idSwz, false);
	emit_mov(pp, PICA_DST_TEMP(14), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false);
	emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(14), idSwz, false);
	emit_mov(pp, PICA_DST_TEMP(13), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), true);
	emit_mov(pp, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13), idSwz, false);
	emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_VERTEX_ATTR(3), idSwz, false);
	emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_VERTEX_ATTR(3), idSwz, false);
	emit_mov(pp, PICA_DST_TEMP(2), 0xE, PICA_SRC_VERTEX_ATTR(1), idSwz, false);
	emit_mov(pp, PICA_DST_TEMP(0), 0xE, PICA_SRC_VERTEX_ATTR(2), idSwz, false);
	emit_bin(pp, OP_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(2), idSwz, false, PICA_SRC_TEMP(2), idSwz, false);
	emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_un(pp, OP_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_bin(pp, OP_MUL, PICA_DST_TEMP(2), 0xE, PICA_SRC_TEMP(2), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_bin(pp, OP_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(0), idSwz, false);
	emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_un(pp, OP_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_bin(pp, OP_MUL, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	emit_bin(pp, OP_MUL, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 2, 0, 3), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 0, 1, 3), false);
	emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0xE, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 0, 1, 3), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 2, 0, 3), false);
	emit_bin(pp, OP_SUB, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
	emit_mov(pp, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 1), false);
	emit_mov(pp, PICA_DST_OUTPUT(4), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 1, 0), false);
	Pica_programEnd(pp);
	sh.outputs[0].type = RESULT_POSITION; sh.outputs[0].reg = 0; sh.outputs[0].mask = 0xF;
	sh.outputs[1].type = RESULT_TEXCOORD0; sh.outputs[1].reg = 1; sh.outputs[1].mask = 0xF;
	sh.outputs[2].type = RESULT_TEXCOORD1; sh.outputs[2].reg = 2; sh.outputs[2].mask = 0xF;
	sh.outputs[3].type = RESULT_NORMALQUAT; sh.outputs[3].reg = 3; sh.outputs[3].mask = 0xF;
	sh.outputs[4].type = RESULT_VIEW; sh.outputs[4].reg = 4; sh.outputs[4].mask = 0xF;
	sh.outputCount = 5;
	sh.inputMask = 0x0F;
	BuiltProg bp = build_pica_prog(&sh);
	if (!bp.ok) {
		return false;
	}
	bool ok = run_bump_vsh(&bp);
	free_pica_prog(&bp);
	return ok;
}

/* 16: Full Shepperd TBN->quat with ALL valid src1/src2 (verified emit return!) */
static bool t16_shepperd_full_fixed(void)
{
	PicaShader sh;
	Pica_shaderInit(&sh);
	PicaProgram *pp = &sh.program;
	uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
	bool eok = true;
	for (int r = 0; r < 16; r++) {
		eok &= emit_mov(pp, PICA_DST_TEMP(r), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false);
	}
	eok &= emit_mov(pp, PICA_DST_TEMP(14), 0xE, PICA_SRC_VERTEX_ATTR(0), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(14), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(14), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(13), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), true);
	eok &= emit_mov(pp, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_VERTEX_ATTR(3), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_VERTEX_ATTR(3), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(2), 0xE, PICA_SRC_VERTEX_ATTR(1), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(0), 0xE, PICA_SRC_VERTEX_ATTR(2), idSwz, false);
	eok &= emit_bin(pp, OP_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(2), idSwz, false, PICA_SRC_TEMP(2), idSwz, false);
	eok &= emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_un(pp, OP_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(2), 0xE, PICA_SRC_TEMP(2), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(0), idSwz, false);
	eok &= emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_un(pp, OP_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 2, 0, 3), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 0, 1, 3), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0xE, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 0, 1, 3), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 2, 0, 3), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
	eok &= emit_bin(pp, OP_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(1), idSwz, false);
	eok &= emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_un(pp, OP_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(1), PICA_SWIZZLE(1, 2, 0, 3), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 0, 1, 3), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0xE, PICA_SRC_TEMP(1), PICA_SWIZZLE(2, 0, 1, 3), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 2, 0, 3), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(12), 0x4, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(12), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(12), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(3), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(3), 0x4, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(3), 0x2, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(3), 0x1, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(6), 0x8, PICA_SRC_TEMP(1), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(6), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(6), 0x2, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(7), 0x8, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(7), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(7), 0x2, PICA_SRC_TEMP(1), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(13), 0x8, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x4, PICA_SRC_TEMP(3), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(3), PICA_SWIZZLE(3, 3, 3, 3), false);
	eok &= emit_bin(pp, OP_SGE, PICA_DST_TEMP(4), 0x8, PICA_SRC_TEMP(3), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(12), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(4), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_SGE, PICA_DST_TEMP(4), 0x4, PICA_SRC_TEMP(3), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(4), 0x4, PICA_SRC_TEMP(4), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(4), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_SGE, PICA_DST_TEMP(4), 0x2, PICA_SRC_TEMP(3), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(3), PICA_SWIZZLE(3, 3, 3, 3), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(4), 0x2, PICA_SRC_TEMP(4), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false);
	eok &= emit_bin(pp, OP_SUB, PICA_DST_TEMP(4), 0x1, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(4), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(5), 0xE, PICA_SRC_TEMP(6), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(5), 0x1, PICA_SRC_TEMP(3), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(3), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x6, PICA_SRC_TEMP(7), PICA_SWIZZLE(0, 0, 1, 0), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(6), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(7), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x4, PICA_SRC_TEMP(3), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x2, PICA_SRC_TEMP(7), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(6), PICA_SWIZZLE(1, 1, 1, 1), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(7), PICA_SWIZZLE(1, 2, 0, 0), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x2, PICA_SRC_TEMP(3), PICA_SWIZZLE(3, 3, 3, 3), false);
	eok &= emit_mov(pp, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(6), PICA_SWIZZLE(2, 2, 2, 2), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(3, 3, 3, 3), false);
	eok &= emit_bin(pp, OP_ADD, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
	eok &= emit_bin(pp, OP_DP4, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(5), idSwz, false);
	eok &= emit_bin(pp, OP_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_un(pp, OP_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_bin(pp, OP_MUL, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false);
	eok &= emit_mov(pp, PICA_DST_OUTPUT(4), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 1, 0), false);
	eok &= Pica_programEnd(pp);
	if (!eok) {
		diag_log_str("    ERROR: t16 emit failed!\n");
		return false;
	}
	sh.outputs[0].type = RESULT_POSITION; sh.outputs[0].reg = 0; sh.outputs[0].mask = 0xF;
	sh.outputs[1].type = RESULT_TEXCOORD0; sh.outputs[1].reg = 1; sh.outputs[1].mask = 0xF;
	sh.outputs[2].type = RESULT_TEXCOORD1; sh.outputs[2].reg = 2; sh.outputs[2].mask = 0xF;
	sh.outputs[3].type = RESULT_NORMALQUAT; sh.outputs[3].reg = 3; sh.outputs[3].mask = 0xF;
	sh.outputs[4].type = RESULT_VIEW; sh.outputs[4].reg = 4; sh.outputs[4].mask = 0xF;
	sh.outputCount = 5;
	sh.inputMask = 0x0F;
	BuiltProg bp = build_pica_prog(&sh);
	if (!bp.ok) {
		return false;
	}
	bool ok = run_bump_vsh(&bp);
	free_pica_prog(&bp);
	return ok;
}

/* 17: Official picasso-assembled math shader (RCP/RSQ/LG2/EX2/FLR/SGE/SLT/MOVA) */
static bool t17_picasso_math_ref(void)
{
	for (int f = 0; f < 3; f++) {
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_Flush();
		C3D_FrameBufClear(&gS3d->frameBuf, C3D_CLEAR_ALL, 0xFF102828u, 0x00FFFFFFu);
		setup_s3d_state();
		C3D_BindProgram(&gMathRefProg);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 0, 0.3f, 0.8f, 1.0f, 1.0f);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
		C3D_AttrInfo attr;
		AttrInfo_Init(&attr);
		AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 4);
		C3D_BufInfo buf;
		BufInfo_Init(&buf);
		BufInfo_Add(&buf, gVboPos4, sizeof(VtxPos4), 1, 0x0);
		C3D_SetAttrInfo(&attr);
		C3D_SetBufInfo(&buf);
		for (int st = 0; st < 6; st++) {
			C3D_TexEnvInit(C3D_GetTexEnv(st));
		}
		C3D_TexEnv *e0 = C3D_GetTexEnv(0);
		C3D_TexEnvSrc(e0, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
		C3D_TexEnvFunc(e0, C3D_Both, GPU_REPLACE);
		C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, gIboQuad);
		C3D_FrameSplit(0);
		reset_to_c2d();
		blit_s3d_to_top();
		C3D_FrameEnd(0);
	}
	C3D_FrameSync();
	return true;
}

static const DiagTest gTests[] = {
	{"2-stream diff VBOs (no pad)", t01_2stream_diff_vbos},
	{"2-stream same VBO +36", t02_2stream_same_vbo_off},
	{"1-stream pad 0xF/0xD", t03_1stream_pad_nibbles},
	{"1-stream 4-attr 52B 0x3210", t04_1stream_4attr_52b},
	{"pica.h OP_RCP alone", t05_op_rcp},
	{"pica.h OP_RSQ alone", t06_op_rsq},
	{"pica.h OP_LOG + OP_EXP", t07_op_log_exp},
	{"pica.h OP_FLR alone", t08_op_flr},
	{"pica.h OP_SGE alone", t09_op_sge},
	{"pica.h OP_SLT alone", t10_op_slt},
	{"pica.h OP_DP3 + MAX + SUB", t11_op_dp3_max_sub},
	{"pica.h MOVA + c0[a0.x]", t12_op_mova_rel},
	{"o0=POS + o1=COLOR (no TC0)", t13_pos_color_only},
	{"16 zero-movs + 5 outs Bump", t14_zero16_5outs_bump},
	{"Shepperd half1 (DP3/RSQ)", t15_shepperd_half1},
	{"Shepperd full (valid ops)", t16_shepperd_full_fixed},
	{"picasso math ref (all ops)", t17_picasso_math_ref},
};
#define NUM_TESTS ((int)(sizeof gTests / sizeof gTests[0]))

static int gStatus[NUM_TESTS];
static int gElapsed[NUM_TESTS];

static bool init_resources(void)
{
	gTop = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	if (gTop == NULL) {
		return false;
	}
	C3D_RenderTargetSetOutput(gTop, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

	if (!C3D_TexInitVRAM(&gS3dTex, 512, 256, GPU_RGBA8)) {
		return false;
	}
	C3D_TexSetFilter(&gS3dTex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&gS3dTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	gS3d = C3D_RenderTargetCreateFromTex(&gS3dTex, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH24_STENCIL8);
	if (gS3d == NULL) {
		return false;
	}

	if (!C3D_TexInit(&gTexChecker, 64, 64, GPU_RGBA8) ||
		!C3D_TexInit(&gTexNormal, 64, 64, GPU_RGBA8) ||
		!C3D_TexInit(&gTexDummy, 8, 8, GPU_RGBA8)) {
		return false;
	}
	u32 *cp = (u32 *)gTexChecker.data;
	u32 *np = (u32 *)gTexNormal.data;
	for (int i = 0; i < 64 * 64; i++) {
		cp[i] = ((i / 64 + (i & 63)) & 16) ? 0xFF30A0FFu : 0xFFFF8030u;
		np[i] = 0xFFFF8080u;
	}
	memset(gTexDummy.data, 0xFF, gTexDummy.size);
	GSPGPU_FlushDataCache(gTexChecker.data, gTexChecker.size);
	GSPGPU_FlushDataCache(gTexNormal.data, gTexNormal.size);
	GSPGPU_FlushDataCache(gTexDummy.data, gTexDummy.size);
	C3D_TexSetFilter(&gTexChecker, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&gTexChecker, GPU_REPEAT, GPU_REPEAT);
	C3D_TexSetFilter(&gTexNormal, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&gTexNormal, GPU_REPEAT, GPU_REPEAT);
	C3D_TexSetFilter(&gTexDummy, GPU_NEAREST, GPU_NEAREST);
	C3D_TexSetWrap(&gTexDummy, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

	gVboPos4 = (VtxPos4 *)linearAlloc(sizeof(VtxPos4) * 4);
	gVboUv2 = (VtxUv2 *)linearAlloc(sizeof(VtxUv2) * 4);
	gVboPos3Uv2 = (VtxPos3Uv2 *)linearAlloc(sizeof(VtxPos3Uv2) * 4);
	gVboFloor = (VtxFloor *)linearAlloc(sizeof(VtxFloor) * 4);
	gIboQuad = (u16 *)linearAlloc(sizeof(u16) * 6);
	if (gVboPos4 == NULL || gVboUv2 == NULL || gVboPos3Uv2 == NULL || gVboFloor == NULL || gIboQuad == NULL) {
		return false;
	}

	gVboPos4[0] = (VtxPos4){-0.65f,  0.65f, -0.5f, 1.0f};
	gVboPos4[1] = (VtxPos4){ 0.65f,  0.65f, -0.5f, 1.0f};
	gVboPos4[2] = (VtxPos4){ 0.65f, -0.65f, -0.5f, 1.0f};
	gVboPos4[3] = (VtxPos4){-0.65f, -0.65f, -0.5f, 1.0f};

	gVboUv2[0] = (VtxUv2){0.0f, 0.0f};
	gVboUv2[1] = (VtxUv2){1.0f, 0.0f};
	gVboUv2[2] = (VtxUv2){1.0f, 1.0f};
	gVboUv2[3] = (VtxUv2){0.0f, 1.0f};

	for (int i = 0; i < 4; i++) {
		gVboPos3Uv2[i] = (VtxPos3Uv2){gVboPos4[i].x, gVboPos4[i].y, 0.5f, gVboUv2[i].u, gVboUv2[i].v};
		gVboFloor[i].x = gVboPos4[i].x;
		gVboFloor[i].y = gVboPos4[i].y;
		gVboFloor[i].z = 0.5f;
		gVboFloor[i].nx = 0.0f; gVboFloor[i].ny = 0.0f; gVboFloor[i].nz = 1.0f;
		gVboFloor[i].tx = 1.0f; gVboFloor[i].ty = 0.0f; gVboFloor[i].tz = 0.0f;
		gVboFloor[i].u = gVboUv2[i].u;
		gVboFloor[i].v = gVboUv2[i].v;
		gVboFloor[i].pad0 = 0.0f;
		gVboFloor[i].pad1 = 0.0f;
	}
	gIboQuad[0] = 0; gIboQuad[1] = 1; gIboQuad[2] = 2;
	gIboQuad[3] = 0; gIboQuad[4] = 2; gIboQuad[5] = 3;

	GSPGPU_FlushDataCache(gVboPos4, sizeof(VtxPos4) * 4);
	GSPGPU_FlushDataCache(gVboUv2, sizeof(VtxUv2) * 4);
	GSPGPU_FlushDataCache(gVboPos3Uv2, sizeof(VtxPos3Uv2) * 4);
	GSPGPU_FlushDataCache(gVboFloor, sizeof(VtxFloor) * 4);
	GSPGPU_FlushDataCache(gIboQuad, sizeof(u16) * 6);

	gMathRefDvlb = DVLB_ParseFile((u32 *)math_ref_shbin, math_ref_shbin_size);
	if (gMathRefDvlb == NULL) {
		return false;
	}
	shaderProgramInit(&gMathRefProg);
	shaderProgramSetVsh(&gMathRefProg, &gMathRefDvlb->DVLE[0]);
	gReady = true;
	return true;
}

static void draw_menu(int sel, int lastHung)
{
	printf("\x1b[2J\x1b[H");
	printf("\x1b[36mStage3D Diag v3 (Trailing Pad Fix)\x1b[0m\n");
	printf("A:RunAll Y:FromSel X:One START:Exit\n");
	if (lastHung >= 0 && lastHung < NUM_TESTS) {
		printf("\x1b[31mPREV HANG: #%02d %s\x1b[0m\n", lastHung + 1, gTests[lastHung].name);
	} else {
		printf("Log: /3ds/stage3d_diag/diag_v3.log\n");
	}
	printf("----------------------------------------\n");
	for (int i = 0; i < NUM_TESTS; i++) {
		const char *cur = (i == sel) ? ">" : " ";
		if (gStatus[i] == 1) {
			printf("%s\x1b[32m%02d OK  %3dms\x1b[0m %.25s\n", cur, i + 1, gElapsed[i], gTests[i].name);
		} else if (gStatus[i] == -1) {
			printf("%s\x1b[31m%02d FAIL     \x1b[0m %.25s\n", cur, i + 1, gTests[i].name);
		} else if (gStatus[i] == 2) {
			printf("%s\x1b[33m%02d RUN...   \x1b[0m %.25s\n", cur, i + 1, gTests[i].name);
		} else if (gStatus[i] == -2) {
			printf("%s\x1b[31m%02d HUNG     \x1b[0m %.25s\n", cur, i + 1, gTests[i].name);
		} else {
			printf("%s%02d ---       %.25s\n", cur, i + 1, gTests[i].name);
		}
	}
	gfxFlushBuffers();
}

static void run_one_test(int idx, int sel, int lastHung)
{
	char line[160];
	gStatus[idx] = 2;
	draw_menu(sel, lastHung);
	diag_set_last(idx);
	snprintf(line, sizeof line, "[%02d] RUN  %s\n", idx + 1, gTests[idx].name);
	diag_log_str(line);

	u64 t0 = osGetTime();
	bool ok = gTests[idx].fn();
	u64 dt = osGetTime() - t0;

	diag_set_last(-1);
	gStatus[idx] = ok ? 1 : -1;
	gElapsed[idx] = (int)dt;
	snprintf(line, sizeof line, "[%02d] %s (%d ms) %s\n", idx + 1, ok ? "PASS" : "FAIL", (int)dt, gTests[idx].name);
	diag_log_str(line);
	draw_menu(sel, lastHung);
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	gfxInitDefault();
	gfxSet3D(false);
	gfxSetDoubleBuffering(GFX_BOTTOM, false);
	consoleInit(GFX_BOTTOM, NULL);

	mkdir("sdmc:/3ds", 0777);
	mkdir(DIAG_DIR, 0777);

	int lastHung = diag_read_last();
	if (lastHung >= 0 && lastHung < NUM_TESTS) {
		gStatus[lastHung] = -2;
	}

	{
		char hdr[160];
		snprintf(hdr, sizeof hdr, "\n=== Stage3D Diag v2 (built %s %s, prevHang=%d) ===\n",
			__DATE__, __TIME__, lastHung >= 0 ? lastHung + 1 : 0);
		diag_log_str(hdr);
	}

	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(256);
	C2D_Prepare();

	if (!init_resources()) {
		diag_log_str("ERROR: init_resources failed\n");
		printf("\x1b[31mINIT FAILED! Press START.\x1b[0m\n");
		gfxFlushBuffers();
		while (aptMainLoop()) {
			hidScanInput();
			if (hidKeysDown() & KEY_START) {
				break;
			}
			gspWaitForVBlank();
		}
		C2D_Fini();
		C3D_Fini();
		gfxExit();
		return 1;
	}

	int sel = (lastHung >= 0 && lastHung + 1 < NUM_TESTS) ? (lastHung + 1) : 0;
	draw_menu(sel, lastHung);

	{
		FILE *af = fopen(DIAG_DIR "/autorun.txt", "r");
		if (af != NULL) {
			fclose(af);
			for (int i = 0; i < NUM_TESTS && aptMainLoop(); i++) {
				sel = i;
				run_one_test(i, sel, lastHung);
			}
		}
	}

	while (aptMainLoop()) {
		hidScanInput();
		u32 k = hidKeysDown();
		if (k & KEY_START) {
			break;
		}
		if (k & KEY_UP) {
			sel = (sel + NUM_TESTS - 1) % NUM_TESTS;
			draw_menu(sel, lastHung);
		} else if (k & KEY_DOWN) {
			sel = (sel + 1) % NUM_TESTS;
			draw_menu(sel, lastHung);
		} else if (k & KEY_A) {
			for (int i = 0; i < NUM_TESTS && aptMainLoop(); i++) {
				sel = i;
				run_one_test(i, sel, lastHung);
			}
		} else if (k & KEY_Y) {
			for (int i = sel; i < NUM_TESTS && aptMainLoop(); i++) {
				sel = i;
				run_one_test(i, sel, lastHung);
			}
		} else if (k & KEY_X) {
			run_one_test(sel, sel, lastHung);
		}
		gspWaitForVBlank();
	}

	if (gReady) {
		shaderProgramFree(&gMathRefProg);
		DVLB_Free(gMathRefDvlb);
		linearFree(gVboPos4);
		linearFree(gVboUv2);
		linearFree(gVboPos3Uv2);
		linearFree(gVboFloor);
		linearFree(gIboQuad);
		C3D_TexDelete(&gTexChecker);
		C3D_TexDelete(&gTexNormal);
		C3D_TexDelete(&gTexDummy);
		C3D_RenderTargetDelete(gS3d);
		C3D_TexDelete(&gS3dTex);
		C3D_RenderTargetDelete(gTop);
	}
	C2D_Fini();
	C3D_Fini();
	gfxExit();
	return 0;
}
