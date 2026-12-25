/* Hardware Stage3D renderer for Nintendo 3DS (PICA200 via citro3d).
 * Included at the bottom of platform/3ds/gpu.c so it shares C3D_Tex / scene[] / renderFrame.
 *
 * Architecture (100% game-agnostic):
 *   1. During enterFrame, Stage3D_hwClearHook / Stage3D_hwDrawHook record draws into a lightweight
 *      per-frame command queue (zero CPU rasterization, zero 859 KB CPU->VRAM upload).
 *   2. Inside Gpu3ds_render (before play()), s3d_replay_frame() executes those draws directly on
 *      the PICA200 into a VRAM C3D_RenderTarget with hardware GPU_RB_DEPTH24_STENCIL8.
 *   3. Inside play(), s3d_composite_to_scene() draws that VRAM texture behind the display list.
 *
 * Vertex shaders: AGAL v1/v2 bytecode is compiled once per unique shader to a verified PICA200
 * DVLB binary (pica.h) and cached. Fragment shaders: mapped to PICA200 fixed-function TEV
 * combiners (2D tex, CubeMap, constant/varying modulate, alpha test/kil, flat color, general
 * textured fallback). Renders at top-screen-friendly 512x256 VRAM (1 MB color+depth total).
 */

#define S3D_MAX_CMDS 256
#define S3D_MAX_PROGS 32
#include "flash/etc1_pica.h"
#define S3D_MAX_TEX 64
#define S3D_MAX_BUFS 512
#define S3D_PROCTEX_MARKER 0xFFFF00FFu /* solid 2x2 magenta texture at sampler fs3 requests procedural noise */
#define S3D_MAX_RETIRED 128
#define S3D_MAX_SLOTS 8
#define S3D_MAX_CONST 95 /* c95 = (eyeOffset, -zConv, maxA0, 0); c93/c94 only reserved when shader uses trig/flipV */
#define S3D_MAX_RTT 8
#define S3D_RTT_SIZE 256
#define S3D_VPROG_TEX1 1u
#define S3D_VPROG_FLIPV 2u
#define S3D_VPROG_PROJTEX 4u
#define S3D_VPROG_BLUR_X 8u  /* 3-tap blur along U: o1=TC0, o2=TC1(-d), o3=TC2(+d), o4=TC0W */
#define S3D_VPROG_BLUR_Y 16u /* 3-tap blur along V */
#define S3D_VPROG_TEX2 32u   /* terrain splat: TEXCOORD0/1/2 = same varying, o1..o3, TC0W=o4 */
#define S3D_VPROG_COLOR 128u /* the varying in bits 8..10 goes out as RESULT_COLOR (PRIMARY_COLOR) */
#define S3D_VPROG_ZFADE 64u  /* depth-fade plan: o<color> = v<texVary>.z (RESULT_COLOR -> PRIMARY_COLOR) */
#define S3D_VPROG_SHADOW 2048u /* shadow-mapped lit: vary bits 12..14 = shadow varying; TC0 = shadow coords, TC1 = albedo uv */
#define S3D_VPROG_SHADOW2 0x8000u /* shadow mask pass: TC1 = TC0 + c92 (second PCF tap); bit 15 (free) */
#define S3D_VPROG_LIGHTENV 0x10000u /* hardware fragment lighting: bits 17..19 = AGAL normal varying index */
#define S3D_VPROG_REFLECT 0x100000u /* hardware cubemap reflection: R = 2*dot(N,V)*N - V into TC0/TC0W */
#define S3D_VPROG_VIEWVARY 0x200000u /* bits 22..24 = AGAL view-direction varying index (LightEnv / Reflect) */
#define S3D_VPROG_FLIPY 0x2000000u /* negate clip-space y (renders cube RTT faces in cubemap top-down orientation) */

/* ---- minimal AGAL bytecode decoder (mirrors flash/stage3d_render.c) ---------------------- */

typedef struct {
	uint32_t opcode;
	uint8_t dstType, dstIndex, dstMask;
	uint8_t srcType[2], srcIndex[2], srcSwz[2];
	uint8_t relRegType[2], relComp[2], relOff[2];
	uint32_t sampFlags;
	bool hasDest, rel[3], isSampler;
} S3DAgalIn;

static int s3d_byte(const uint8_t *d, int len, int at)
{
	return at >= 0 && at < len ? d[at] : 0;
}

static uint16_t s3d_u16(const uint8_t *d, int len, int at)
{
	return (uint16_t)(s3d_byte(d, len, at) | (s3d_byte(d, len, at + 1) << 8));
}

static uint32_t s3d_u32(const uint8_t *d, int len, int at)
{
	return (uint32_t)s3d_byte(d, len, at) |
		((uint32_t)s3d_byte(d, len, at + 1) << 8) |
		((uint32_t)s3d_byte(d, len, at + 2) << 16) |
		((uint32_t)s3d_byte(d, len, at + 3) << 24);
}

static int s3d_agal_ops(uint32_t op)
{
	switch (op) {
	case AGAL_ELS:
	case AGAL_EIF:
		return 0;
	case AGAL_KIL:
		return 1;
	case AGAL_MOV:
	case AGAL_RCP:
	case AGAL_FRC:
	case AGAL_SQT:
	case AGAL_RSQ:
	case AGAL_LOG:
	case AGAL_EXP:
	case AGAL_NRM:
	case AGAL_SIN:
	case AGAL_COS:
	case AGAL_ABS:
	case AGAL_NEG:
	case AGAL_SAT:
	case AGAL_DDX:
	case AGAL_DDY:
	case AGAL_IFE:
	case AGAL_INE:
	case AGAL_IFG:
	case AGAL_IFL:
		return 2;
	default:
		return 3;
	}
}

static int s3d_decode_agal(const uint8_t *d, int len, S3DAgalIn *out, int maxOut, bool *isFragOut)
{
	if (d == NULL || len < 7 || d[0] != 0xA0) {
		return -1;
	}
	uint32_t version = s3d_u32(d, len, 1);
	if (d[5] != 0xA1) {
		return -1;
	}
	if (isFragOut != NULL) {
		*isFragOut = (d[6] == 1);
	}
	int stride = version >= 2 ? 32 : 24;
	int at = 7;
	int n = 0;
	while (at + stride <= len && n < maxOut) {
		S3DAgalIn *ins = &out[n];
		memset(ins, 0, sizeof *ins);
		ins->opcode = s3d_u32(d, len, at);
		int p = at + 4;
		int ops = s3d_agal_ops(ins->opcode);
		if (ins->opcode == AGAL_KIL) {
			/* KIL has one source register and no destination: opcode, 4 zero bytes, source */
			uint32_t lo = s3d_u32(d, len, at + 8);
			uint32_t hi = s3d_u32(d, len, at + 12);
			ins->hasDest = false;
			ins->srcIndex[0] = (uint8_t)(lo & 0xFFFFu);
			ins->relOff[0] = (uint8_t)((lo >> 16) & 0xFFu);
			ins->srcSwz[0] = (uint8_t)((lo >> 24) & 0xFFu);
			ins->srcType[0] = (uint8_t)(hi & 0xFu);
			ins->relRegType[0] = (uint8_t)((hi >> 8) & 0xFu);
			ins->relComp[0] = (uint8_t)((hi >> 16) & 3u);
			ins->rel[1] = ((hi >> 31) & 1u) != 0;
			n++;
			at += stride;
			continue;
		}
		if (ops >= 1) {
			ins->hasDest = true;
			ins->dstIndex = (uint8_t)s3d_u16(d, len, p);
			ins->dstMask = (uint8_t)s3d_byte(d, len, p + 2);
			ins->dstType = (uint8_t)s3d_byte(d, len, p + 3);
		}
		p += 4;
		for (int s = 0; s < 2; s++) {
			uint32_t lo = s3d_u32(d, len, p);
			uint32_t hi = s3d_u32(d, len, p + 4);
			if (s == 1 && ins->opcode == AGAL_TEX) {
				ins->isSampler = true;
				ins->srcIndex[1] = (uint8_t)(lo & 0xFFFFu);
				ins->srcType[1] = AGAL_REG_SAMPLER;
				ins->sampFlags = hi;
			} else if (ops >= s + 2) {
				ins->srcIndex[s] = (uint8_t)(lo & 0xFFFFu);
				ins->relOff[s] = (uint8_t)((lo >> 16) & 0xFFu);
				ins->srcSwz[s] = (uint8_t)((lo >> 24) & 0xFFu);
				ins->srcType[s] = (uint8_t)(hi & 0xFu);
				ins->relRegType[s] = (uint8_t)((hi >> 8) & 0xFu);
				ins->relComp[s] = (uint8_t)((hi >> 16) & 3u);
				ins->rel[s + 1] = ((hi >> 31) & 1u) != 0;
			}
			p += 8;
		}
		n++;
		at += stride;
	}
	return n;
}

static uint64_t s3d_hash_bytes(const uint8_t *d, int len)
{
	/* Called for the fragment and vertex program of every recorded draw (s3d_get_fplan /
	 * s3d_get_vprog). The cache still memcmp-verifies the bytes, so the hash only has to
	 * distribute: mix 8 bytes per step instead of one, ~8x fewer loop iterations. */
	uint64_t h = 14695981039346656037ULL;
	int i = 0;
	for (; i + 8 <= len; i += 8) {
		uint64_t v;
		memcpy(&v, d + i, 8);
		h ^= v;
		h *= 1099511628211ULL;
	}
	for (; i < len; i++) {
		h ^= d[i];
		h *= 1099511628211ULL;
	}
	return h;
}

/* ---- AGAL -> PICA200 vertex shader compiler & cache ------------------------------------- */

typedef struct {
	bool used;
	uint64_t hash;
	int byteLen;
	uint8_t *bytes;
	DVLB_s *dvlb;
	shaderProgram_s prog;
	uint8_t attrMask;
	uint8_t varyMask;
	uint8_t maxConst;
	bool valid;
	bool hasTc0w;
	bool hasRel;
	uint8_t maxRelOff;
	bool hasSkin;
	uint8_t skinPosAttr;
	uint8_t skinIdxAttr;
	uint8_t skinWgtAttr;
	uint8_t skinUvAttr;
	uint8_t skinOff0;
	uint8_t skinJoints;
	uint8_t skinMvpBase;
	uint8_t skinModelBase;
	uint8_t texVary;
	uint32_t flags;
	bool zFade; /* RESULT_COLOR output carrying the varying z fade factor */
} S3DVProg;

static S3DVProg s3dVProgs[S3D_MAX_PROGS];

static uint8_t s3d_pica_mask(uint8_t agalMask)
{
	uint8_t m = 0;
	for (int i = 0; i < 4; i++) {
		if ((agalMask & (1u << i)) != 0) {
			m |= (uint8_t)(1u << (3 - i));
		}
	}
	return m;
}

static uint8_t s3d_pica_swz(uint8_t agalSwz)
{
	uint8_t s = 0;
	for (int i = 0; i < 4; i++) {
		s |= (uint8_t)(((agalSwz >> (2 * i)) & 3u) << (6 - 2 * i));
	}
	return s;
}

static uint8_t s3d_pica_src_reg(uint8_t type, uint8_t idx)
{
	switch (type) {
	case AGAL_REG_ATTRIBUTE: return PICA_SRC_VERTEX_ATTR(idx);
	case AGAL_REG_CONSTANT: return PICA_SRC_CONSTANT(idx);
	case AGAL_REG_TEMP: return PICA_SRC_TEMP(idx);
	case AGAL_REG_VARYING: return PICA_SRC_TEMP(8 + (idx & 3)); /* unreachable in vsh normally */
	default: return PICA_SRC_CONSTANT(94);
	}
}

/* shadowVaryNow/normVaryNow/viewVaryNow: extra varyings kept in r10/r11 (0xFF none); set by s3d_compile_vsh */
static uint8_t s3dShadowVaryNow = 0xFF;
static uint8_t s3dNormVaryNow = 0xFF;
static uint8_t s3dViewVaryNow = 0xFF;

static uint8_t s3d_vary_temp(uint8_t idx, uint8_t texVary, uint8_t colVary)
{
	if (s3dShadowVaryNow < 8 && idx == s3dShadowVaryNow) {
		return PICA_DST_TEMP(10);
	}
	if (idx == texVary) {
		return PICA_DST_TEMP(15);
	}
	if (colVary < 8 && idx == colVary) {
		return PICA_DST_TEMP(11);
	}
	if (s3dNormVaryNow < 8 && idx == s3dNormVaryNow) {
		return PICA_DST_TEMP(10);
	}
	if (s3dViewVaryNow < 8 && idx == s3dViewVaryNow) {
		return PICA_DST_TEMP(11);
	}
	return PICA_DST_TEMP(12);
}

/* colVary: the varying kept in r11 for the vertex colour, 0xFF none */
static uint8_t s3d_pica_dst_reg(uint8_t type, uint8_t idx, uint8_t texVary, uint8_t colVary)
{
	switch (type) {
	case AGAL_REG_TEMP: return PICA_DST_TEMP(idx);
	case AGAL_REG_OUTPUT: return PICA_DST_TEMP(14); /* redirected to r14 for z fixup epilogue */
	case AGAL_REG_VARYING:
		return s3d_vary_temp(idx, texVary, colVary);
	default: return PICA_DST_TEMP(12);
	}
}

static bool s3d_emit_mov(PicaProgram *pp, uint8_t dst, uint8_t mask, uint8_t src, uint8_t swz, bool neg)
{
	PicaOp op = {AGAL_MOV, dst, mask, src, swz, neg, 0, PICA_SWIZZLE(0, 1, 2, 3), false};
	return Pica_programAdd(pp, &op);
}

static bool s3d_emit_bin_idx(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask,
	uint8_t s1, uint8_t swz1, bool n1, uint8_t s2, uint8_t swz2, bool n2, uint8_t idx)
{
	if (idx != 0 && s2 >= 0x20) {
		if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, s2, swz2, n2)) {
			return false;
		}
		s2 = PICA_SRC_TEMP(13);
		swz2 = PICA_SWIZZLE(0, 1, 2, 3);
		n2 = false;
	} else if (s2 >= 0x20) {
		bool comm = (agal == AGAL_ADD || agal == AGAL_MUL || agal == AGAL_MIN ||
			agal == AGAL_MAX || agal == AGAL_DP3 || agal == AGAL_DP4);
		if (comm && s1 < 0x20) {
			uint8_t tr = s1, ts = swz1;
			bool tn = n1;
			s1 = s2; swz1 = swz2; n1 = n2;
			s2 = tr; swz2 = ts; n2 = tn;
		} else if (agal == AGAL_SUB && s1 < 0x20) {
			/* a - c == (-c) + a */
			uint8_t tr = s1, ts = swz1;
			bool tn = n1;
			agal = AGAL_ADD;
			s1 = s2; swz1 = swz2; n1 = !n2;
			s2 = tr; swz2 = ts; n2 = tn;
		} else {
			/* Stage s2 into scratch r13. */
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, s2, swz2, n2)) {
				return false;
			}
			s2 = PICA_SRC_TEMP(13);
			swz2 = PICA_SWIZZLE(0, 1, 2, 3);
			n2 = false;
		}
	}
	PicaOp op = {agal, dst, mask, s1, swz1, n1, s2, swz2, n2, idx};
	return Pica_programAdd(pp, &op);
}

static bool s3d_emit_bin(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask,
	uint8_t s1, uint8_t swz1, bool n1, uint8_t s2, uint8_t swz2, bool n2)
{
	return s3d_emit_bin_idx(pp, agal, dst, mask, s1, swz1, n1, s2, swz2, n2, 0);
}

static bool s3d_emit_un(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask,
	uint8_t s1, uint8_t swz1, bool n1)
{
	PicaOp op = {agal, dst, mask, s1, swz1, n1, 0, PICA_SWIZZLE(0, 1, 2, 3), false};
	return Pica_programAdd(pp, &op);
}

/* AGAL's rcp, rsq, log and exp work on each component; the PICA's RCP, RSQ, LG2 and EX2 take SRC1's first component and
   write it to every component of the mask (3dbrew "Shader Instruction Set": DST[i] = 1/SRC1[0] for all i). So
   `div vt0.xy, vt1.xy, vc4.xy` divided both by vc4.x. One instruction for each source component the mask reads (one for
   all of them when they read the same one); a source that is the destination is read from r13 first, when a later
   instruction would read a component an earlier one wrote */
static bool s3d_emit_scalar(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask, uint8_t src, uint8_t swz, bool neg, uint8_t idx)
{
	uint8_t sel[4], groups = 0, seen = 0;
	bool clash = false;
	for (int i = 0; i < 4; i++) {
		sel[i] = (uint8_t)((swz >> (6 - 2 * i)) & 3u);
		if ((mask & (1u << (3 - i))) == 0) {
			continue;
		}
		if ((seen & (1u << sel[i])) == 0) {
			groups++;
			seen |= (uint8_t)(1u << sel[i]);
		}
	}
	for (int i = 0; i < 4 && groups > 1; i++) /* component i is written: does another group read it? */
		if ((mask & (1u << (3 - i))) != 0 && (seen & (1u << i)) != 0 && sel[i] != i) {
			clash = true;
		}
	if (clash && src >= 0x10 && src < 0x20 && dst == src) {
		if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, src, PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		src = PICA_SRC_TEMP(13);
	}
	uint8_t done = 0;
	for (int i = 0; i < 4; i++) {
		if ((mask & (1u << (3 - i))) == 0 || (done & (1u << sel[i])) != 0) {
			continue;
		}
		uint8_t part = 0;
		for (int j = i; j < 4; j++)
			if ((mask & (1u << (3 - j))) != 0 && sel[j] == sel[i]) {
				part |= (uint8_t)(1u << (3 - j));
			}
		done |= (uint8_t)(1u << sel[i]);
		PicaOp op = {agal, dst, part, src, PICA_SWIZZLE(sel[i], sel[i], sel[i], sel[i]), neg, 0, PICA_SWIZZLE(0, 1, 2, 3), false, idx};
		if (!Pica_programAdd(pp, &op)) {
			return false;
		}
	}
	return true;
}

static bool s3d_compile_vsh(const uint8_t *bytes, int len, uint8_t texVary, uint32_t flags, S3DVProg *out)
{
	S3DAgalIn ins[160];
	bool isFrag = false;
	int n = s3d_decode_agal(bytes, len, ins, 160, &isFrag);
	if (n <= 0 || isFrag) {
		return false;
	}
	PicaShader sh;
	Pica_shaderInit(&sh);
	PicaProgram *pp = &sh.program;
	uint8_t attrMask = 0, varyMask = 0, maxConst = 0;
	int curA0Type = -1, curA0Idx = -1, curA0Comp = -1;
	bool hasRel = false;
	const uint8_t colVary = (flags & S3D_VPROG_COLOR) != 0 ? (uint8_t)((flags >> 8) & 7u) : 0xFF;
	const uint8_t shadowVary = (flags & S3D_VPROG_SHADOW) != 0 ? (uint8_t)((flags >> 12) & 7u) : 0xFF;
	const uint8_t wantNormVary = (flags & (S3D_VPROG_LIGHTENV | S3D_VPROG_REFLECT)) != 0 ? (uint8_t)((flags >> 17) & 7u) : 0xFF;
	const uint8_t wantViewVary = (flags & S3D_VPROG_VIEWVARY) != 0 ? (uint8_t)((flags >> 22) & 7u) : 0xFF;
	uint8_t maxTemp = 0;
	for (int i = 0; i < n; i++) {
		if (ins[i].hasDest && ins[i].dstType == AGAL_REG_TEMP && ins[i].dstIndex > maxTemp) {
			maxTemp = ins[i].dstIndex;
		}
	}
	s3dShadowVaryNow = shadowVary;
	s3dNormVaryNow = (shadowVary == 0xFF && wantNormVary < 8 && maxTemp < 10) ? wantNormVary : 0xFF;
	s3dViewVaryNow = (colVary == 0xFF && wantViewVary < 8 && maxTemp < 11) ? wantViewVary : 0xFF;
	bool usesC93 = false, usesC94 = ((flags & (S3D_VPROG_FLIPV | S3D_VPROG_PROJTEX | S3D_VPROG_LIGHTENV)) != 0);
	uint8_t maxRelOff = 0;
	bool hasSkin = false;
	uint8_t skinPosAttr = 0, skinIdxAttr = 0, skinWgtAttr = 0, skinUvAttr = 0xFF;
	uint8_t skinOff0 = 0, skinJoints = 0, skinMvpBase = 0, skinModelBase = 0xFF;
	uint8_t tmpM44Base[16], tmpM44Prev[16];
	memset(tmpM44Base, 0xFF, sizeof tmpM44Base);
	memset(tmpM44Prev, 0xFF, sizeof tmpM44Prev);

	/* First pass: detect trig (c93), flipV/seq/sne (c94), max relative offset,
	 * MVP/model constant bases, UV attribute, and Away3D/Stage3D skeletal skinning blocks. */
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *in = &ins[i];
		if (in->opcode == AGAL_M44 && in->srcType[1] == AGAL_REG_CONSTANT) {
			if (in->dstType == AGAL_REG_TEMP && in->dstIndex < 16) {
				tmpM44Prev[in->dstIndex] = (in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16) ?
					tmpM44Base[in->srcIndex[0]] : 0xFF;
				tmpM44Base[in->dstIndex] = in->srcIndex[1];
			} else if (in->dstType == AGAL_REG_OUTPUT) {
				skinMvpBase = in->srcIndex[1];
				if (in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16 &&
					tmpM44Base[in->srcIndex[0]] != 0xFF) {
					skinModelBase = tmpM44Base[in->srcIndex[0]];
				}
			}
		} else if (in->opcode == AGAL_MOV && in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16) {
			if (in->dstType == AGAL_REG_TEMP && in->dstIndex < 16) {
				tmpM44Base[in->dstIndex] = tmpM44Base[in->srcIndex[0]];
				tmpM44Prev[in->dstIndex] = tmpM44Prev[in->srcIndex[0]];
			} else if (in->dstType == AGAL_REG_OUTPUT && tmpM44Base[in->srcIndex[0]] != 0xFF) {
				skinMvpBase = tmpM44Base[in->srcIndex[0]];
				if (tmpM44Prev[in->srcIndex[0]] != 0xFF) {
					skinModelBase = tmpM44Prev[in->srcIndex[0]];
				}
			}
		}
		if (in->opcode == AGAL_MOV && in->dstType == AGAL_REG_VARYING && in->dstIndex == texVary &&
			in->srcType[0] == AGAL_REG_ATTRIBUTE && skinUvAttr == 0xFF) {
			skinUvAttr = in->srcIndex[0];
		}
		if (!hasSkin && i + 4 < n &&
			ins[i].opcode == AGAL_DP4 && ins[i].dstMask == 0x1 &&
			ins[i].srcType[0] == AGAL_REG_ATTRIBUTE &&
			ins[i].srcType[1] == AGAL_REG_CONSTANT && ins[i].rel[2] &&
			ins[i + 1].opcode == AGAL_DP4 && ins[i + 1].dstMask == 0x2 &&
			ins[i + 1].rel[2] && ins[i + 1].relOff[1] == ins[i].relOff[1] + 1 &&
			ins[i + 2].opcode == AGAL_DP4 && ins[i + 2].dstMask == 0x4 &&
			ins[i + 2].rel[2] && ins[i + 2].relOff[1] == ins[i].relOff[1] + 2) {
			int wAt = (ins[i + 3].opcode == AGAL_MUL) ? i + 3 :
				(i + 4 < n && ins[i + 4].opcode == AGAL_MUL) ? i + 4 : -1;
			if (wAt >= 0 && ins[wAt].srcType[1] == AGAL_REG_ATTRIBUTE) {
				hasSkin = true;
				skinPosAttr = ins[i].srcIndex[0];
				skinIdxAttr = ins[i].srcIndex[1];
				skinWgtAttr = ins[wAt].srcIndex[1];
				skinOff0 = ins[i].relOff[1];
				skinJoints = 1;
				for (int j = wAt + 1; j + 4 < n && skinJoints < 4; j++) {
					if (ins[j].opcode == AGAL_DP4 && ins[j].dstMask == 0x1 &&
						ins[j].srcType[0] == AGAL_REG_ATTRIBUTE && ins[j].srcIndex[0] == skinPosAttr &&
						ins[j].srcType[1] == AGAL_REG_CONSTANT && ins[j].rel[2] &&
						ins[j].srcIndex[1] == skinIdxAttr && ins[j].relOff[1] == skinOff0) {
						skinJoints++;
					}
				}
			}
		}
		if (in->opcode == AGAL_SIN || in->opcode == AGAL_COS) {
			usesC93 = true;
		} else if (in->opcode == AGAL_SEQ || in->opcode == AGAL_SNE) {
			usesC94 = true;
		}
		int ops = s3d_agal_ops(in->opcode);
		for (int s = 0; s < 2; s++) {
			if (ops >= s + 2 && !in->isSampler && in->rel[s + 1]) {
				hasRel = true;
				if (in->relOff[s] > maxRelOff) {
					maxRelOff = in->relOff[s];
				}
			}
		}
	}
	uint8_t constLimit = usesC93 ? 93 : (usesC94 ? 94 : 95);

	/* Track varying outputs: AGAL v0..v7 -> o1..o8 (mapped to texcoord0..2 / color). */
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *in = &ins[i];
		if (in->rel[0]) {
			pica_note("S3D vsh fail: rel dst at %d op=%lu", i, (unsigned long)in->opcode);
			return false;
		}
		int ops = s3d_agal_ops(in->opcode);
		bool hasRel0 = (ops >= 2 && !in->isSampler && in->rel[1]);
		bool hasRel1 = (ops >= 3 && !in->isSampler && in->rel[2]);
		if (hasRel0 && hasRel1) {
			pica_note("S3D vsh fail: dual rel at %d", i);
			return false;
		}
		uint8_t relIdxMode = 0;
		int relS = hasRel0 ? 0 : (hasRel1 ? 1 : -1);
		if (relS >= 0) {
			if (in->srcType[relS] != AGAL_REG_CONSTANT || in->relRegType[relS] == AGAL_REG_CONSTANT) {
				pica_note("S3D vsh fail: rel type at %d", i);
				return false;
			}
			if (in->relRegType[relS] == AGAL_REG_ATTRIBUTE && in->srcIndex[relS] < 8) {
				attrMask |= (uint8_t)(1u << in->srcIndex[relS]);
			}
			if (maxConst < constLimit) {
				maxConst = constLimit;
			}
			uint8_t rt = in->relRegType[relS];
			uint8_t ri = in->srcIndex[relS];
			uint8_t rc = in->relComp[relS] & 3u;
			if (curA0Type != (int)rt || curA0Idx != (int)ri || curA0Comp != (int)rc) {
				uint8_t aSrc = s3d_pica_src_reg(rt, ri);
				uint8_t aSwz = PICA_SWIZZLE(rc, rc, rc, rc);
				/* Clamp index register into [0, constLimit - 1 - maxRelOff] so out-of-range joints
				 * never wrap into c95 (stereo) or reserved shader constants. */
				if (!s3d_emit_bin(pp, AGAL_MIN, PICA_DST_TEMP(13), 0x8, aSrc, aSwz, false,
						PICA_SRC_CONSTANT(95), PICA_SWIZZLE(2, 2, 2, 2), false)) {
					return false;
				}
				PicaOp mova = {PICA_AGAL_MOVA, 0, 0x8, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 0, 0, 0), false, 0, PICA_SWIZZLE(0, 1, 2, 3), false, 0};
				if (!Pica_programAdd(pp, &mova)) {
					return false;
				}
				curA0Type = (int)rt;
				curA0Idx = (int)ri;
				curA0Comp = (int)rc;
			}
			relIdxMode = 1; /* a0.x */
		}
		if (in->hasDest) {
			if (in->dstType == AGAL_REG_VARYING && in->dstIndex < 8) {
				varyMask |= (uint8_t)(1u << in->dstIndex);
			}
			if (in->dstType == AGAL_REG_TEMP && in->dstIndex >= 12) {
				pica_note("S3D vsh fail: tmp%d at %d", in->dstIndex, i);
				return false;
			}
			if ((int)in->dstType == curA0Type && (int)in->dstIndex == curA0Idx) {
				curA0Type = -1;
			}
		}
		for (int s = 0; s < 2; s++) {
			if (ops < s + 2 || in->isSampler || s == relS) {
				continue;
			}
			if (in->srcType[s] == AGAL_REG_ATTRIBUTE && in->srcIndex[s] < 8) {
				attrMask |= (uint8_t)(1u << in->srcIndex[s]);
			}
			if (in->srcType[s] == AGAL_REG_CONSTANT) {
				int span = (s == 1) ? (in->opcode == AGAL_M44 ? 4 : (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) ? 3 : 1) : 1;
				int endC = in->srcIndex[s] + span;
				if (endC > S3D_MAX_CONST) {
					pica_note("S3D vsh fail: const %d at %d", endC, i);
					return false;
				}
				if (endC > maxConst) {
					maxConst = (uint8_t)endC;
				}
			}
		}
		uint8_t d = s3d_pica_dst_reg(in->dstType, in->dstIndex, texVary, colVary);
		uint8_t dm = s3d_pica_mask(in->dstMask);
		uint8_t s1 = (relS == 0) ? PICA_SRC_CONSTANT(in->relOff[0]) : s3d_pica_src_reg(in->srcType[0], in->srcIndex[0]);
		uint8_t sw1 = s3d_pica_swz(in->srcSwz[0]);
		uint8_t s2 = (relS == 1) ? PICA_SRC_CONSTANT(in->relOff[1]) : s3d_pica_src_reg(in->srcType[1], in->srcIndex[1]);
		uint8_t sw2 = s3d_pica_swz(in->srcSwz[1]);
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		bool ok = true;
		switch (in->opcode) {
		case AGAL_MOV:
		case AGAL_NEG: {
			PicaOp op = {in->opcode, d, dm, s1, sw1, false, 0, idSwz, false, relS == 0 ? relIdxMode : 0};
			ok = Pica_programAdd(pp, &op);
			break;
		}
		case AGAL_RCP:
		case AGAL_RSQ:
		case AGAL_LOG:
		case AGAL_EXP:
			ok = s3d_emit_scalar(pp, in->opcode, d, dm, s1, sw1, false, relS == 0 ? relIdxMode : 0);
			break;
		case AGAL_ADD:
		case AGAL_SUB:
		case AGAL_MUL:
		case AGAL_MIN:
		case AGAL_MAX:
		case AGAL_DP3:
		case AGAL_DP4:
		case AGAL_SGE:
		case AGAL_SLT:
			if (relS == 1) {
				bool comm = (in->opcode == AGAL_ADD || in->opcode == AGAL_MUL || in->opcode == AGAL_MIN ||
					in->opcode == AGAL_MAX || in->opcode == AGAL_DP3 || in->opcode == AGAL_DP4);
				if (comm) {
					ok = s3d_emit_bin_idx(pp, in->opcode, d, dm, s2, sw2, false, s1, sw1, false, relIdxMode);
				} else if (in->opcode == AGAL_SUB) {
					ok = s3d_emit_bin_idx(pp, AGAL_ADD, d, dm, s2, sw2, true, s1, sw1, false, relIdxMode);
				} else {
					PicaOp loadC = {AGAL_MOV, PICA_DST_TEMP(12), 0xF, s2, sw2, false, 0, idSwz, false, relIdxMode};
					ok = Pica_programAdd(pp, &loadC) &&
						s3d_emit_bin(pp, in->opcode, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
				}
			} else {
				ok = s3d_emit_bin_idx(pp, in->opcode, d, dm, s1, sw1, false, s2, sw2, false, relS == 0 ? relIdxMode : 0);
			}
			break;
		case AGAL_DIV:
			ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s2, sw2, false) &&
				s3d_emit_scalar(pp, AGAL_RCP, PICA_DST_TEMP(12), dm, PICA_SRC_TEMP(12), idSwz, false, 0);
			if (ok) {
				ok = s3d_emit_bin(pp, AGAL_MUL, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
			}
			break;
		case AGAL_SQT:
			ok = s3d_emit_scalar(pp, AGAL_RSQ, PICA_DST_TEMP(12), dm, s1, sw1, false, 0) &&
				s3d_emit_bin(pp, AGAL_MUL, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
			break;
		case AGAL_FRC: {
			PicaOp flr = {46, PICA_DST_TEMP(12), 0xF, s1, sw1, false, 0, idSwz, false};
			ok = Pica_programAdd(pp, &flr) &&
				s3d_emit_bin(pp, AGAL_SUB, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
			break;
		}
		case AGAL_ABS:
			ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
				s3d_emit_bin(pp, AGAL_MAX, d, dm, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(12), idSwz, true);
			break;
		case AGAL_SEQ:
		case AGAL_SNE:
			/* seq(a, b) == (0 >= |a - b|), sne(a, b) == (0 < |a - b|); c94.x = 0 */
			ok = s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0xF, s1, sw1, false, s2, sw2, false) &&
				s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(12), idSwz, true) &&
				s3d_emit_bin(pp, in->opcode == AGAL_SEQ ? AGAL_SGE : AGAL_SLT, d, dm,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(12), idSwz, false);
			break;
		case AGAL_SAT:
			/* c94 = (0, 1, 0.5, -1) */
			ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
				s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(12), idSwz, false) &&
				s3d_emit_bin(pp, AGAL_MIN, d, dm, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(12), idSwz, false);
			break;
		case AGAL_SIN:
		case AGAL_COS: {
			/* Parabolic sine/cosine (max error ~0.0011) using c93 = (1/(2pi), 2, 4, 0.225), c94 = (0, 1, 0.5, -1). */
			ok = s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(93), PICA_SWIZZLE(0, 0, 0, 0), false, s1, sw1, false) &&
				s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), idSwz, false);
			if (ok && in->opcode == AGAL_COS) {
				/* +0.25 = 0.5 * 0.5 */
				ok = s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(13), idSwz, false);
			}
			if (ok) {
				PicaOp flr = {46, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), idSwz, false, 0, idSwz, false};
				ok = Pica_programAdd(pp, &flr);
			}
			if (ok) {
				ok = s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(93), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(12), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(12), idSwz, true) &&
					s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(93), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(12), idSwz, true) &&
					s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(93), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_MUL, d, dm, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(13), idSwz, false);
			}
			break;
		}
		case AGAL_NRM: {
			ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
				s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(13), 0x8, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
			if (ok) {
				PicaOp rsq = {AGAL_RSQ, PICA_DST_TEMP(13), 0x8, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 0, 0, 0), false, 0, idSwz, false};
				ok = Pica_programAdd(pp, &rsq);
			}
			if (ok) {
				ok = s3d_emit_bin(pp, AGAL_MUL, d, dm, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 0, 0, 0), false);
			}
			break;
		}
		case AGAL_POW:
			ok = s3d_emit_scalar(pp, AGAL_LOG, PICA_DST_TEMP(12), dm, s1, sw1, false, 0) &&
				s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, s2, sw2, false) &&
				s3d_emit_scalar(pp, AGAL_EXP, d, dm, PICA_SRC_TEMP(12), idSwz, false, 0);
			break;
		case AGAL_M44:
		case AGAL_M34:
		case AGAL_M33: {
			int rows = in->opcode == AGAL_M44 ? 4 : 3;
			uint32_t dotOp = in->opcode == AGAL_M33 ? AGAL_DP3 : AGAL_DP4;
			uint8_t srcVec = s1;
			uint8_t srcVecSwz = sw1;
			/* Stage source vector when it is a constant/attr or aliases dst (e.g. m44 vt1, vt1, vc8). */
			bool srcAliasesDst = (in->srcType[0] == in->dstType && in->srcIndex[0] == in->dstIndex);
			if (srcVec >= 0x20 || srcAliasesDst) {
				ok = s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, srcVec, srcVecSwz, false);
				srcVec = PICA_SRC_TEMP(13);
				srcVecSwz = idSwz;
			}
			for (int r = 0; r < rows && ok; r++) {
				uint8_t cReg = PICA_SRC_CONSTANT(in->srcIndex[1] + r);
				uint8_t bit = (uint8_t)(1u << (3 - r));
				if ((dm & bit) != 0) {
					ok = s3d_emit_bin(pp, dotOp, d, bit, cReg, idSwz, false, srcVec, srcVecSwz, false);
				}
			}
			break;
		}
		case AGAL_CRS: {
			ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
				s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, s2, sw2, false) &&
				s3d_emit_bin(pp, AGAL_MUL, d, dm, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 2, 0, 3), false, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 0, 1, 3), false);
			if (ok) {
				PicaOp m2 = {AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 0, 1, 3), false, PICA_SRC_TEMP(13), PICA_SWIZZLE(1, 2, 0, 3), false};
				ok = Pica_programAdd(pp, &m2) &&
					s3d_emit_bin(pp, AGAL_SUB, d, dm, d, idSwz, false, PICA_SRC_TEMP(12), idSwz, false);
			}
			break;
		}
		default:
			pica_note("S3D vsh fail: op=%lu at %d", (unsigned long)in->opcode, i);
			return false;
		}
		if (!ok) {
			pica_note("S3D vsh fail: emit op=%lu at %d", (unsigned long)in->opcode, i);
			return false;
		}
	}

	/* ADAPTATION: off-axis stereoscopic 3D clip-space offset using c95 = (eyeOffset, -zConv, 0, 0).
	 * When eyeOffset == 0 (mono / 3D slider off), r14.x is unchanged. */
	if (!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(95), PICA_SWIZZLE(1, 1, 1, 1), false,
			PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false) ||
		!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(95), PICA_SWIZZLE(0, 0, 0, 0), false,
			PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
		!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(14), 0x8, PICA_SRC_TEMP(14), PICA_SWIZZLE(0, 1, 2, 3), false,
			PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false)) {
		return false;
	}
	/* c95.w: the same for y (the lower screen's part of the stage, s3d_replay_lower); a blur keeps its step there */
	if ((flags & (S3D_VPROG_BLUR_X | S3D_VPROG_BLUR_Y)) == 0 &&
		(!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0x4, PICA_SRC_CONSTANT(95), PICA_SWIZZLE(3, 3, 3, 3), false,
			PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false) ||
		!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(14), 0x4, PICA_SRC_TEMP(14), PICA_SWIZZLE(0, 1, 2, 3), false,
			PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false))) {
		return false;
	}
	/* Epilogue: AGAL NDC z is [0, 1], PICA200 NDC z is [-1, 0] -> o0.z = -r14.z.
	 * PICA write mask bits: bit 3 = x (0x8), bit 2 = y (0x4), bit 1 = z (0x2), bit 0 = w (0x1).
	 * Build the whole vector in temp r13 first and write o0 ONCE with mask 0xF: hardware notes
	 * (3dbrew; community PICA200 notes, 6.1) warn that writing the same output register/component twice can
	 * hang or destabilise the PICA vertex pipeline. */
	if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(14), PICA_SWIZZLE(0, 1, 2, 3), false) ||
		!s3d_emit_mov(pp, PICA_DST_TEMP(13), (flags & S3D_VPROG_FLIPY) != 0 ? 0x6 : 0x2, PICA_SRC_TEMP(14),
			(flags & S3D_VPROG_FLIPY) != 0 ? PICA_SWIZZLE(0, 1, 2, 3) : PICA_SWIZZLE(2, 2, 2, 2), true) ||
		!s3d_emit_mov(pp, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3), false)) {
		return false;
	}
	bool projTex = (flags & S3D_VPROG_PROJTEX) != 0;
	bool needTex1 = (flags & S3D_VPROG_TEX1) != 0;
	bool needTex2 = (flags & S3D_VPROG_TEX2) != 0;
	bool flipV = (flags & S3D_VPROG_FLIPV) != 0;
	bool blurX = (flags & S3D_VPROG_BLUR_X) != 0;
	bool blurY = (flags & S3D_VPROG_BLUR_Y) != 0;
	const bool shadowOut = (flags & S3D_VPROG_SHADOW) != 0 && shadowVary != 0xFF && (varyMask & (1u << texVary)) != 0;
	bool reflectOut = (flags & S3D_VPROG_REFLECT) != 0 && !projTex && !shadowOut && !needTex1 && !needTex2 &&
		!(blurX || blurY) && s3dNormVaryNow < 8 && s3dViewVaryNow < 8 && s3dNormVaryNow != s3dViewVaryNow &&
		(varyMask & (1u << s3dNormVaryNow)) != 0 && (varyMask & (1u << s3dViewVaryNow)) != 0;
	bool hasTc0w = projTex || reflectOut || (varyMask & (1u << texVary)) != 0;
	bool blurOut = (blurX || blurY) && !projTex && !reflectOut && !needTex1 && hasTc0w;
	bool triOut = needTex2 && !projTex && !reflectOut && !needTex1 && !flipV && !(blurX || blurY) && hasTc0w;
	/* Output registers must be contiguous from o0: the PICA outmap packs enabled output
	 * registers in order, so sparse o1/o3/o4/o5 would shift TC1/TC2/TC0W on the separable path. */
	uint8_t tc0wReg = triOut ? 4u : (needTex1 ? 3u : 2u);
	bool wantZFade = (flags & S3D_VPROG_ZFADE) != 0;
	bool zFade = wantZFade && (varyMask & (1u << texVary)) != 0 && !hasRel;
	uint8_t zColorReg = hasTc0w ? (uint8_t)(((blurOut || triOut) ? 4u : tc0wReg) + 1u) : 1u;
	bool litEnvOut = (flags & S3D_VPROG_LIGHTENV) != 0 && !hasRel && !shadowOut && !reflectOut && !zFade && hasTc0w &&
		!needTex1 && !blurOut && !triOut && s3dNormVaryNow < 8 && (varyMask & (1u << s3dNormVaryNow)) != 0;
	uint8_t litEnvLqReg = 0, litEnvViewReg = 0;
	if (litEnvOut) {
		litEnvLqReg = (uint8_t)(zColorReg + (colVary != 0xFF ? 1u : 0u));
		litEnvViewReg = (uint8_t)(litEnvLqReg + 1u);
		if (litEnvViewReg > 5u) {
			litEnvOut = false;
		}
	}
	if (shadowOut) {
		/* Shadow-mapped lit material: TC0 (unit 0) = light-space coords of the shadow varying (v2 in
		 * Away3D's shader) for GPU_TEX_SHADOW_2D, TC0W = its z (depth compare); TC1 (unit 1) = albedo uv. */
		if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		if ((flags & S3D_VPROG_SHADOW2) != 0) {
			/* mask pass: TC1 = TC0 + c92 (second shadow tap, half texel) */
			if (!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		} else if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		zColorReg = 3; /* RESULT_COLOR = receiver light z (PRIMARY_COLOR for the TEV compare) */
	} else if (projTex) {
		/* Compute screen-space UV from clip-space position r14 (c94 = (0, 1, 0.5, -1)).
		 * Divide by r14.w in the vertex shader so regular GPU_TEX_2D works uniformly on
		 * real 3DS hardware and Azahar without mutating C3D_Tex.param. */
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		PicaOp rcpW = {AGAL_RCP, PICA_DST_TEMP(13), 0x8, PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false, 0, idSwz, false};
		if (!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false,
				PICA_SRC_TEMP(14), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x4,
				PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false,
				PICA_SRC_TEMP(14), PICA_SWIZZLE(1, 1, 1, 1), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xC, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false,
				PICA_SRC_TEMP(12), idSwz, false) ||
			!Pica_programAdd(pp, &rcpW) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_OUTPUT(1), 0xC, PICA_SRC_TEMP(12), idSwz, false,
				PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0x3, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 1, 0, 1), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false)) {
			return false;
		}
		/* every declared output is written: a real PICA200 can hang on one that is not (Azahar does not show it) */
		if (needTex1 && !s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), idSwz, false)) {
			return false;
		}
	} else if (reflectOut) {
		/* Hardware cubemap reflection: R = 2 * dot(N, V) * N - V written to TC0 (xy) + TC0W (z). */
		uint8_t nSrc = s3d_vary_temp(s3dNormVaryNow, texVary, colVary);
		uint8_t vSrc = s3d_vary_temp(s3dViewVaryNow, texVary, colVary);
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, nSrc, idSwz, false, nSrc, idSwz, false) ||
			!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0xE, nSrc, idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, vSrc, idSwz, false, vSrc, idSwz, false) ||
			!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(2), 0xE, vSrc, idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(2), idSwz, false) ||
			!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xE, PICA_SRC_TEMP(1), idSwz, false,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(13), 0xE, PICA_SRC_TEMP(13), idSwz, false,
				PICA_SRC_TEMP(2), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0x1, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 2, 2, 2), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(13), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
	} else if (hasTc0w && triOut) {
		/* Terrain splat: TEXCOORD0/1/2 all sample the same varying, TC0W = v.z. */
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(4), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
	} else if (hasTc0w && blurOut) {
		/* 3-tap blur: TEXCOORD0 = base, TEXCOORD1 = base - d, TEXCOORD2 = base + d (d = c95.w). */
		uint8_t axisDstMask = blurX ? 0x8 : 0x4;
		bool okBase;
		if (flipV) {
			okBase = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) &&
				s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x4,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false);
		} else {
			okBase = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false);
		}
		if (!okBase ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false) ||
			!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(13), axisDstMask,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false,
				PICA_SRC_CONSTANT(95), PICA_SWIZZLE(3, 3, 3, 3), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3), false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false) ||
			!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), axisDstMask,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false,
				PICA_SRC_CONSTANT(95), PICA_SWIZZLE(3, 3, 3, 3), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(4), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
	} else if (hasTc0w) {
		/* Mirror the fragment shader's diffuse varying (r15) to o1 (texcoord0) and r15.z to o5 (texcoord0w).
		 * libctru's DVLE_GenerateOutmap stores count in outmapData[0] and registers at
		 * outmapData[reg + 1], so only o0..o5 map into outmapData[1..6]! */
		if (flipV) {
			/* Flash render-to-texture has v=0 at top; PICA200 render targets have v=0 at bottom. */
			if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xB, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_OUTPUT(1), 0x4,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		} else {
			if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		}
		if (needTex1) {
			if (flipV) {
				if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xB, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_OUTPUT(2), 0x4,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
						PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			} else {
				if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			}
		}
		if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
	}
	if (zFade) {
		/* o<color> = v<texVary>.z as RESULT_COLOR; the fragment TEV reads it as
		 * GPU_PRIMARY_COLOR. Only the raw varying is passed (the per-draw range remap
		 * fc4.x/fc4.y of abd0cf61 is ignored; documented approximation). */
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(zColorReg), 0xF, PICA_SRC_TEMP(13), idSwz, false)) {
			return false;
		}
	}
	if (shadowOut && !s3d_emit_mov(pp, PICA_DST_OUTPUT(zColorReg), 0xF, PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2), false)) {
		return false;
	}
	if (!shadowOut && colVary != 0xFF && ((varyMask & (1u << colVary)) == 0 || zFade ||
		!s3d_emit_mov(pp, PICA_DST_OUTPUT(zColorReg), 0xF, PICA_SRC_TEMP(colVary == texVary ? 15 : 11), PICA_SWIZZLE(0, 1, 2, 3), false))) {
		return false;
	}
	if (litEnvOut) {
		/* Hardware fragment lighting (C3D_LightEnv): negate N, L, V together so dot(-N, -L) == dot(N, L)
		 * and dot(-N, -H) == dot(N, H), while moving the short-arc quaternion singularity (n.z == -1)
		 * from front-facing geometry (Away3D -Z) onto back-facing geometry (+Z). */
		uint8_t nSrc = s3d_vary_temp(s3dNormVaryNow, texVary, colVary);
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, nSrc, idSwz, false, nSrc, idSwz, false) ||
			!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(2), 0xE, nSrc, idSwz, true, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x8, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 1, 1, 1), true) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(1), 0x1, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 2, 2, 2), false,
				PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false) ||
			!s3d_emit_bin(pp, AGAL_DP4, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(1), idSwz, false) ||
			!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_OUTPUT(litEnvLqReg), 0xF, PICA_SRC_TEMP(1), idSwz, false,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false)) {
			return false;
		}
		if (s3dViewVaryNow < 8 && (varyMask & (1u << s3dViewVaryNow)) != 0) {
			uint8_t vSrc = s3d_vary_temp(s3dViewVaryNow, texVary, colVary);
			if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, vSrc, idSwz, false, vSrc, idSwz, false) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(2), 0xE, vSrc, idSwz, true, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
				return false;
			}
		} else if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 1, 0), false)) {
			return false;
		}
	}
	if (!Pica_programEnd(pp)) {
		return false;
	}

	sh.outputs[sh.outputCount].type = RESULT_POSITION;
	sh.outputs[sh.outputCount].reg = 0;
	sh.outputs[sh.outputCount].mask = 0xF;
	sh.outputCount++;

	if (shadowOut && sh.outputCount + 4 <= PICA_MAX_OUTPUTS) {
		sh.outputs[sh.outputCount].type = RESULT_TEXCOORD0;
		sh.outputs[sh.outputCount].reg = 1;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
		sh.outputs[sh.outputCount].type = RESULT_TEXCOORD1;
		sh.outputs[sh.outputCount].reg = 2;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
		sh.outputs[sh.outputCount].type = RESULT_COLOR;
		sh.outputs[sh.outputCount].reg = 3;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
	} else if (hasTc0w && sh.outputCount + ((blurOut || triOut) ? 4 : (needTex1 ? 3 : 2)) <= PICA_MAX_OUTPUTS) {
		sh.outputs[sh.outputCount].type = RESULT_TEXCOORD0;
		sh.outputs[sh.outputCount].reg = 1;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
		if (blurOut || triOut) {
			sh.outputs[sh.outputCount].type = RESULT_TEXCOORD1;
			sh.outputs[sh.outputCount].reg = 2;
			sh.outputs[sh.outputCount].mask = 0xF;
			sh.outputCount++;
			sh.outputs[sh.outputCount].type = RESULT_TEXCOORD2;
			sh.outputs[sh.outputCount].reg = 3;
			sh.outputs[sh.outputCount].mask = 0xF;
			sh.outputCount++;
		} else if (needTex1) {
			sh.outputs[sh.outputCount].type = RESULT_TEXCOORD1;
			sh.outputs[sh.outputCount].reg = 2;
			sh.outputs[sh.outputCount].mask = 0xF;
			sh.outputCount++;
		}
		sh.outputs[sh.outputCount].type = RESULT_TEXCOORD0W;
		sh.outputs[sh.outputCount].reg = (blurOut || triOut) ? 4 : tc0wReg;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
	}
	if ((zFade || colVary != 0xFF || shadowOut) && sh.outputCount < PICA_MAX_OUTPUTS) {
		/* shadowOut: colour table entry was already added above; guard below */
		if (shadowOut) {
			goto shadow_out_done;
		}
		sh.outputs[sh.outputCount].type = RESULT_COLOR;
		sh.outputs[sh.outputCount].reg = zColorReg;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
	}

	if (litEnvOut && sh.outputCount + 2 <= PICA_MAX_OUTPUTS) {
		sh.outputs[sh.outputCount].type = RESULT_NORMALQUAT;
		sh.outputs[sh.outputCount].reg = litEnvLqReg;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
		sh.outputs[sh.outputCount].type = RESULT_VIEW;
		sh.outputs[sh.outputCount].reg = litEnvViewReg;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
	}

shadow_out_done:
	uint32_t bin[1024];
	uint32_t sz = Pica_writeShader(&sh, bin, sizeof bin);
	if (sz == 0) {
		return false;
	}
	u32 *heapBin = malloc(sz);
	if (heapBin == NULL) {
		return false;
	}
	memcpy(heapBin, bin, sz);
	DVLB_s *dvlb = DVLB_ParseFile(heapBin, sz);
	if (dvlb == NULL) {
		free(heapBin);
		return false;
	}
	shaderProgramInit(&out->prog);
	shaderProgramSetVsh(&out->prog, &dvlb->DVLE[0]);
	out->dvlb = dvlb;
	out->attrMask = attrMask;
	out->varyMask = varyMask;
	out->maxConst = maxConst;
	out->hasTc0w = hasTc0w;
	out->hasRel = hasRel;
	out->maxRelOff = maxRelOff;
	out->hasSkin = hasSkin;
	out->skinPosAttr = skinPosAttr;
	out->skinIdxAttr = skinIdxAttr;
	out->skinWgtAttr = skinWgtAttr;
	out->skinUvAttr = skinUvAttr;
	out->skinOff0 = skinOff0;
	out->skinJoints = skinJoints;
	out->skinMvpBase = skinMvpBase;
	out->skinModelBase = skinModelBase;
	out->texVary = texVary;
	out->flags = flags;
	out->zFade = zFade;
	out->valid = true;
	return true;
}

static S3DVProg *s3d_get_vprog(As3Bytes *bytes, uint8_t texVary, uint32_t flags)
{
	if (bytes == NULL || bytes->data == NULL || bytes->length < 7) {
		return NULL;
	}
	uint64_t h = s3d_hash_bytes((const uint8_t *)bytes->data, (int)bytes->length);
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		S3DVProg *p = &s3dVProgs[i];
		if (p->used && p->hash == h && p->byteLen == (int)bytes->length &&
			p->texVary == texVary && p->flags == flags &&
			memcmp(p->bytes, bytes->data, (size_t)p->byteLen) == 0) {
			return p->valid ? p : NULL;
		}
	}
	int slot = -1;
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		if (!s3dVProgs[i].used) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		slot = 0;
		if (s3dVProgs[slot].valid) {
			shaderProgramFree(&s3dVProgs[slot].prog);
			DVLB_Free(s3dVProgs[slot].dvlb);
		}
		free(s3dVProgs[slot].bytes);
	}
	S3DVProg *p = &s3dVProgs[slot];
	memset(p, 0, sizeof *p);
	p->used = true;
	p->hash = h;
	p->byteLen = (int)bytes->length;
	p->bytes = malloc((size_t)p->byteLen);
	if (p->bytes != NULL) {
		memcpy(p->bytes, bytes->data, (size_t)p->byteLen);
		p->texVary = texVary;
		p->flags = flags;
		if (!s3d_compile_vsh(p->bytes, p->byteLen, texVary, flags, p)) {
			p->valid = false;
			pica_note("Stage3D PICA: vertex shader fallback (%d bytes)", p->byteLen);
		}
	}
	return p->valid ? p : NULL;
}

/* ---- Fragment AGAL -> PICA200 TEV plan --------------------------------------------------- */

typedef struct {
	bool hasTex;
	bool hasTex2;
	bool tex2Screen;
	bool tex2Mul; /* two textures multiplied: tex0 * tex1 */
	bool tex2DotBlend; /* tex0 * (fc.w - dot(tex1.rgb, fc.rgb)) + tex1 via split GPU_DOT3_RGB */
	bool projTex;
	bool isCube;
	bool envReflect; /* EnvMapMethod / FresnelEnvMapMethod: cube lookup by R = 2*dot(N,V)*N - V */
	uint8_t envNormVary;
	uint8_t envViewVary;
	bool hasKil;
	bool hasKilConst; /* alpha cutout: sub.w ft, alpha, fcK.x ; kil ft */
	uint8_t kilConstReg;
	uint8_t kilConstComp;
	bool tevChain; /* general straight-line TEV chain (textures + constants via MOV/ADD/SUB/MUL/SAT) */
	uint8_t tevStageCount;
	uint8_t tevFunc[6];    /* 0 replace, 1 mul, 2 add, 3 sub leaf-prev, 4 sub prev-leaf, 5 add leaf * prev.a (the alpha stays) */
	uint8_t tevLeaf[6];    /* 0 constant, 1 texture0, 2 texture1, 3 the vertex colour */
	uint8_t tevScale[6];   /* the stage's result times 1, 2 or 4 (GPU_TEVSCALE) */
	bool vcolor;           /* a leaf is the varying vcolorVary (S3D_VPROG_COLOR) */
	uint8_t vcolorVary;
	bool colorMatrix;      /* Starling's ColorMatrixFilter: s3d_color_matrix writes the chain for each draw */
	uint8_t matrixReg, offsetReg;
	uint8_t tevLeafReg[6]; /* fc register for constant leaves */
	bool unpremul; /* particle unpremultiply: sat(rgb / (a + k)), alpha kept */
	uint8_t unpremulKReg;
	uint8_t unpremulKComp;
	bool zfade; /* depth-fade colour: lerp(sat(fc2.rgb/(fc2.a+k)), fc3, sat((v.z - fc4.x)*fc4.y)) */
	uint8_t zfadeBaseReg;
	uint8_t zfadeFloorReg;
	uint8_t zfadeFloorComp;
	uint8_t zfadeTargetReg;
	uint8_t zfadeRangeReg;
	uint8_t zfadeVaryComp;
	bool procTex; /* sample fs3 without a bound texture: procedural noise (C3D_ProcTex) */
	bool depthPack; /* RGBA depth-encode pass: fract(fc0*z) - fract().yzww*fc1 */
	bool depthProj; /* z = v.z / v.w (DepthMapPass) instead of v.z (SingleObjectDepthPass) */
	uint8_t depthScaleReg;
	uint8_t depthBiasReg;
	bool brightPass; /* Filter3DBrightPass: length(rgb) threshold -> rgb * sat((L - t) * s) */
	bool terrainSplat; /* Away3D multi-layer terrain: layer0 + mask + layer1 blended, lit */
	bool blurApprox; /* multi-tap same-sampler sum * const (post-process blur) -> 3-tap TEV */
	uint8_t blurTaps;
	uint8_t blurAxis; /* 0 = U, 1 = V */
	uint8_t blurStepReg;
	uint8_t blurStepComp;
	uint8_t blurScaleReg;
	uint8_t blurScaleComp;
	bool litApprox; /* Away3D SuperShader: albedo * (ambient+0.5*diffuse) + 0.1*specular */
	bool litShadowMap; /* shadow-mapped lit material: PCF taps/depth unpack are skipped */
	uint8_t shadowVary;  /* shadow-mapped lit: varying holding the light-space coords (v<N>.xyz) */
	uint8_t shadowSampler; /* shadow-mapped lit: texture unit/sampler of the shadow map (fs<N>) */
	bool litAdd;    /* additive specular constant in TEV stage 1 */
	uint8_t litAmbientReg;
	uint8_t litDiffuseReg[4];
	uint8_t litDiffuseCount;
	uint8_t litDirReg[4]; /* fc register of each directional light's direction (dp3 <dir>, <normal>) */
	uint8_t litNormalVary; /* AGAL varying index holding the view-space normal (0xFF none) */
	uint8_t litViewVary;   /* AGAL varying index holding the view direction (0xFF none) */
	uint8_t litEnvLights; /* >0: directional lights captured for the hardware LightEnv path */
	uint8_t litSpecReg[4];
	uint8_t litSpecCount;
	uint8_t litSpecGlossReg;  /* fc register holding the specular Phong shininess (0xFF none) */
	uint8_t litSpecGlossComp; /* component (0..3) of litSpecGlossReg */
	uint8_t litSpecMatReg;    /* fc register holding material specular colour*strength rgb (0xFF none) */
	bool hasConstMul;
	bool hasFog; /* Away3D FogMethod tail: sub/mul/sat(v.z) then lerp(colour, fogColor, ratio) */
	uint8_t fogColorReg; /* fc register: fog colour (rgb) */
	uint8_t fogDataReg;  /* fc register: x = minDistance, y = 1/(maxDistance-minDistance) */
	uint8_t sampler;
	uint8_t sampler2;
	uint8_t sampler3;
	uint8_t texVary;
	uint32_t sampFlags;
	uint32_t sampFlags2;
	uint32_t sampFlags3;
	uint8_t constReg;
	uint8_t constReg2;
} S3DFragPlan;

static S3DAgalIn s3dFragIns[256];

/* Recognises a separable post-process blur:
 *   mov  coord, v0
 *   sub  coord.x, v0.x, fc0.x          (initial offset along x or y)
 *   tex  acc, coord, fs0               (first tap)
 *   add  coord.x, coord.x, fc0.y       (next tap offset)
 *   tex  tap, coord, fs0
 *   add  acc, acc, tap
 *   ... repeated for every tap ...
 *   mul  oc, acc, fc0.z                (scale)
 * The PICA200 fixed-function path can sample at most three texture units, so the plan
 * keeps three taps (center and +-radius*step) and scales each tap by scale*taps/3
 * before adding, preserving the average brightness of the original box filter. */
static bool s3d_detect_blur(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 12) {
		return false;
	}
	int texCount = 0, firstTex = -1, sampler = -1;
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_TEX) {
			continue;
		}
		if (op->srcType[1] != AGAL_REG_SAMPLER) {
			return false;
		}
		if (firstTex < 0) {
			firstTex = i;
			sampler = op->srcIndex[1];
		} else if (op->srcIndex[1] != sampler) {
			return false;
		}
		texCount++;
	}
	if (texCount < 5 || firstTex < 1) {
		return false;
	}
	const S3DAgalIn *first = &ins[firstTex];
	if (first->srcType[0] != AGAL_REG_TEMP || first->dstType != AGAL_REG_TEMP) {
		return false;
	}
	uint8_t coordType = first->srcType[0];
	int coordIdx = first->srcIndex[0];
	uint8_t accType = first->dstType;
	int accIdx = first->dstIndex;
	int subAt = -1;
	for (int k = firstTex - 1; k >= 0 && k >= firstTex - 3; k--) {
		if (ins[k].opcode == AGAL_SUB && ins[k].dstType == coordType && ins[k].dstIndex == coordIdx) {
			subAt = k;
			break;
		}
	}
	if (subAt < 0) {
		return false;
	}
	const S3DAgalIn *sub = &ins[subAt];
	if (sub->dstMask != 0x1 && sub->dstMask != 0x2) {
		return false;
	}
	uint8_t axis = (sub->dstMask == 0x1) ? 0u : 1u;
	int varyIdx = -1;
	bool subHasConst = false;
	for (int s = 0; s < 2; s++) {
		if (sub->srcType[s] == AGAL_REG_VARYING) {
			varyIdx = sub->srcIndex[s];
		}
		if (sub->srcType[s] == AGAL_REG_CONSTANT) {
			subHasConst = true;
		}
	}
	if (varyIdx < 0 || !subHasConst) {
		return false;
	}
	const S3DAgalIn *last = &ins[n - 1];
	int scaleReg = -1;
	uint8_t scaleComp = 0;
	if (last->opcode == AGAL_MUL && last->dstType == AGAL_REG_OUTPUT && last->dstIndex == 0) {
		bool a0 = last->srcType[0] == accType && last->srcIndex[0] == accIdx;
		bool a1 = last->srcType[1] == accType && last->srcIndex[1] == accIdx;
		bool c0 = last->srcType[0] == AGAL_REG_CONSTANT;
		bool c1 = last->srcType[1] == AGAL_REG_CONSTANT;
		if ((a0 && c1) || (a1 && c0)) {
			scaleReg = c0 ? last->srcIndex[0] : last->srcIndex[1];
			scaleComp = (uint8_t)((c0 ? last->srcSwz[0] : last->srcSwz[1]) & 3u);
		}
	}
	if (scaleReg < 0) {
		return false;
	}
	int taps = 0, accAdds = 0, stepAdds = 0, stepReg = -1;
	uint8_t stepComp = 0;
	uint8_t axisMask = axis == 0 ? 0x1u : 0x2u;
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_TEX) {
			if (op->srcType[0] != coordType || op->srcIndex[0] != coordIdx ||
				op->srcType[1] != AGAL_REG_SAMPLER || op->srcIndex[1] != sampler) {
				return false;
			}
			taps++;
			if (i != firstTex) {
				if (i + 1 >= n) {
					return false;
				}
				const S3DAgalIn *ad = &ins[i + 1];
				bool acc0 = ad->srcType[0] == accType && ad->srcIndex[0] == accIdx;
				bool acc1 = ad->srcType[1] == accType && ad->srcIndex[1] == accIdx;
				bool tap0 = ad->srcType[0] == op->dstType && ad->srcIndex[0] == op->dstIndex;
				bool tap1 = ad->srcType[1] == op->dstType && ad->srcIndex[1] == op->dstIndex;
				if (ad->opcode != AGAL_ADD || ad->dstType != accType || ad->dstIndex != accIdx ||
					!((acc0 && tap1) || (acc1 && tap0))) {
					return false;
				}
				accAdds++;
			}
		} else if (op->opcode == AGAL_ADD && op->dstType == coordType && op->dstIndex == coordIdx &&
			op->dstMask == axisMask) {
			int reg = -1;
			uint8_t comp = 0;
			int coordRefs = 0;
			for (int s = 0; s < 2; s++) {
				if (op->srcType[s] == AGAL_REG_CONSTANT) {
					reg = op->srcIndex[s];
					comp = (uint8_t)(op->srcSwz[s] & 3u);
				} else if (op->srcType[s] == coordType && op->srcIndex[s] == coordIdx) {
					coordRefs++;
				}
			}
			if (reg < 0 || coordRefs < 1) {
				return false;
			}
			if (stepReg < 0) {
				stepReg = reg;
				stepComp = comp;
			} else if (stepReg != reg || stepComp != comp) {
				return false;
			}
			stepAdds++;
		}
	}
	if (taps < 5 || accAdds != taps - 1 || stepAdds != taps - 1 || stepReg < 0) {
		return false;
	}
	fp->hasTex = true;
	fp->blurApprox = true;
	fp->blurTaps = (uint8_t)taps;
	fp->blurAxis = axis;
	fp->blurStepReg = (uint8_t)stepReg;
	fp->blurStepComp = stepComp;
	fp->blurScaleReg = (uint8_t)scaleReg;
	fp->blurScaleComp = scaleComp;
	fp->sampler = (uint8_t)sampler;
	fp->texVary = (uint8_t)(varyIdx < 8 ? varyIdx : 0);
	fp->sampFlags = first->sampFlags;
	fp->hasConstMul = true;
	fp->constReg = (uint8_t)scaleReg;
	return true;
}

/* Recognises the Away3D SuperShader lighting structure:
 *   mov acc, fcAmbient
 *   dp3 tmp.x, fcDir, normal ; ... ; mul tmp, tmp, fcDiffuse
 *   add acc.xyz, tmp, acc ; mul acc.xyz, albedoTex, acc
 *   pow sp.w, ... ; mul sp.xyz, fcSpecular, sp ; add ...
 * and records the constant registers used by the ambient/diffuse/specular terms.
 * The PICA plan approximates it in fixed-function TEV (no per-pixel light vector math). */
/* Follows the nearest writer of a temporary feeding the diffuse accumulator and collects every
 * light-colour constant multiply in the chain (multi-light point materials):
 *   mul light, ..., fcDiffuse1 ; add sum, ..., light ; mul light, ..., fcDiffuse2 ; add sum, sum, light ...
 * Constants equal to the ambient register are skipped. */
static void s3d_lit_trace_diff(uint8_t reg, const S3DAgalIn *ins, int before, int depth,
	int *diff, int *nd, int ambReg)
{
	if (depth > 8 || *nd >= 4) {
		return;
	}
	int w = -1;
	for (int i = before - 1; i >= 0; i--) {
		const S3DAgalIn *op = &ins[i];
		if (op->hasDest && op->dstType == AGAL_REG_TEMP && op->dstIndex == reg) {
			w = i;
			break;
		}
	}
	if (w < 0) {
		return;
	}
	const S3DAgalIn *op = &ins[w];
	if (op->opcode == AGAL_MUL) {
		int regc = -1;
		if (op->srcType[0] == AGAL_REG_CONSTANT && op->srcIndex[0] != ambReg) {
			regc = op->srcIndex[0];
		} else if (op->srcType[1] == AGAL_REG_CONSTANT && op->srcIndex[1] != ambReg) {
			regc = op->srcIndex[1];
		}
		if (regc >= 0) {
			bool dup = false;
			for (int k = 0; k < *nd; k++) {
				if (diff[k] == regc) {
					dup = true;
					break;
				}
			}
			if (!dup) {
				diff[(*nd)++] = regc;
			}
			return;
		}
		/* Self-multiplied diffuse chain (e.g. mul r, r, shadowOrLightFactor): keep tracing r. */
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == reg) {
				s3d_lit_trace_diff(reg, ins, w, depth + 1, diff, nd, ambReg);
				break;
			}
		}
		return;
	}
	if (op->opcode == AGAL_SAT || op->opcode == AGAL_MOV) {
		bool traced = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] != reg) {
				s3d_lit_trace_diff(op->srcIndex[s], ins, w, depth + 1, diff, nd, ambReg);
				traced = true;
			}
		}
		if (!traced) {
			for (int s = 0; s < 2; s++) {
				if (op->srcType[s] == AGAL_REG_TEMP) {
					s3d_lit_trace_diff(op->srcIndex[s], ins, w, depth + 1, diff, nd, ambReg);
					break;
				}
			}
		}
		return;
	}
	if (op->opcode == AGAL_ADD) {
		for (int s = 0; s < 2 && *nd < 4; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP) {
				s3d_lit_trace_diff(op->srcIndex[s], ins, w, depth + 1, diff, nd, ambReg);
			}
		}
	}
}

static int s3d_lit_find_vary(const S3DAgalIn *ins, int upto, uint8_t type, uint8_t idx, int depth)
{
	if (type == AGAL_REG_VARYING) {
		return idx < 8 ? (int)idx : -1;
	}
	if (type != AGAL_REG_TEMP || depth <= 0) {
		return -1;
	}
	for (int k = upto - 1; k >= 0; k--) {
		const S3DAgalIn *op = &ins[k];
		if (op->dstType == AGAL_REG_TEMP && op->dstIndex == idx && (op->dstMask & 0x7u) != 0) {
			if (op->opcode != AGAL_MOV && op->opcode != AGAL_NRM) {
				return -1;
			}
			return s3d_lit_find_vary(ins, k, op->srcType[0], op->srcIndex[0], depth - 1);
		}
	}
	return -1;
}

static void s3d_detect_lit(S3DFragPlan *fp, const S3DAgalIn *ins, int n, int albedoIns)
{
	if (fp->projTex || fp->isCube || albedoIns < 0 || n < 8) {
		return;
	}
	const S3DAgalIn *alb = &ins[albedoIns];
	int accIdx = -1, mulAt = -1;
	uint8_t accType = 0;
	/* Only a multiply AFTER the albedo texture consumes the sampled colour: temp registers
	 * before that point may hold unrelated lighting values with the same index. */
	for (int i = albedoIns + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_MUL) {
			continue;
		}
		bool s0 = op->srcType[0] == alb->dstType && op->srcIndex[0] == alb->dstIndex;
		bool s1 = op->srcType[1] == alb->dstType && op->srcIndex[1] == alb->dstIndex;
		if (!(s0 ^ s1)) {
			continue;
		}
		uint8_t ot = op->srcType[s0 ? 1 : 0];
		if (ot == AGAL_REG_TEMP) {
			accType = ot;
			accIdx = op->srcIndex[s0 ? 1 : 0];
			mulAt = i;
			break;
		}
	}
	if (accIdx < 0 || mulAt < 0) {
		return;
	}
	int ambReg = -1;
	for (int i = mulAt - 1; i >= 0; i--) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_MOV && op->dstType == accType && op->dstIndex == accIdx &&
			op->srcType[0] == AGAL_REG_CONSTANT) {
			ambReg = op->srcIndex[0];
			break;
		}
	}
	if (ambReg < 0) {
		return;
	}
	int diff[4], nd = 0;
	int dir[4];
	for (int k = 0; k < 4; k++) {
		dir[k] = -1;
	}
	int normVary = -1;
	for (int i = 0; i < n && nd < 4; i++) {
		const S3DAgalIn *dp = &ins[i];
		if (dp->opcode != AGAL_DP3) {
			continue;
		}
		bool c0 = dp->srcType[0] == AGAL_REG_CONSTANT;
		bool c1 = dp->srcType[1] == AGAL_REG_CONSTANT;
		if (!(c0 ^ c1)) {
			continue;
		}
		int dpDir = c0 ? (int)dp->srcIndex[0] : (int)dp->srcIndex[1];
		int dpVary = -1;
		if (c0) {
			dpVary = s3d_lit_find_vary(ins, i, dp->srcType[1], dp->srcIndex[1], 2);
		} else {
			dpVary = s3d_lit_find_vary(ins, i, dp->srcType[0], dp->srcIndex[0], 2);
		}
		if (normVary < 0 && dpVary >= 0 && dpVary < 8) {
			normVary = dpVary;
		}
		for (int j = i + 1; j < n && j <= i + 8; j++) {
			const S3DAgalIn *op = &ins[j];
			if (op->opcode != AGAL_MUL || op->dstType != dp->dstType || op->dstIndex != dp->dstIndex ||
				(op->dstMask & 0x7u) == 0) {
				continue;
			}
			int reg = -1;
			if (op->srcType[0] == AGAL_REG_CONSTANT && op->srcIndex[0] != ambReg) {
				reg = op->srcIndex[0];
			} else if (op->srcType[1] == AGAL_REG_CONSTANT && op->srcIndex[1] != ambReg) {
				reg = op->srcIndex[1];
			}
			if (reg >= 0) {
				bool dup = false;
				for (int k = 0; k < nd; k++) {
					if (diff[k] == reg) {
						dup = true;
						break;
					}
				}
				if (!dup) {
					dir[nd] = dpDir;
					diff[nd++] = reg;
				}
			}
			break;
		}
	}
	if (nd == 0) {
		/* Directional/point-light materials (e.g. Away3D head shading and multi-light passes)
		 * compute each light's contribution in a temp, saturate it and add it to the ambient
		 * accumulator before multiplying the albedo. Trace that accumulator chain backwards to
		 * collect every light colour constant. */
		for (int a = mulAt - 1; a >= 0 && nd == 0; a--) {
			const S3DAgalIn *ad = &ins[a];
			if (ad->opcode != AGAL_ADD || ad->dstType != accType || ad->dstIndex != accIdx ||
				(ad->dstMask & 0x7u) != 0x7u) {
				continue;
			}
			int tIdx = -1;
			bool a0 = ad->srcType[0] == accType && ad->srcIndex[0] == accIdx;
			bool a1 = ad->srcType[1] == accType && ad->srcIndex[1] == accIdx;
			if (a0 && ad->srcType[1] == AGAL_REG_TEMP && ad->srcIndex[1] != accIdx) {
				tIdx = ad->srcIndex[1];
			} else if (a1 && ad->srcType[0] == AGAL_REG_TEMP && ad->srcIndex[0] != accIdx) {
				tIdx = ad->srcIndex[0];
			}
			if (tIdx >= 0) {
				s3d_lit_trace_diff((uint8_t)tIdx, ins, a, 0, diff, &nd, ambReg);
			}
		}
	}
	if (nd == 0) {
		return;
	}
	int spec[4], ns = 0;
	int glossReg = -1, glossComp = 0;
	int viewVary = -1;
	for (int i = 0; i < n && ns < 4; i++) {
		if (ins[i].opcode != AGAL_POW) {
			continue;
		}
		int expReg = -1, expComp = 0;
		if (ins[i].srcType[1] == AGAL_REG_CONSTANT) {
			expReg = ins[i].srcIndex[1]; /* pow(base, fcExponent) is a rim/Fresnel or gloss term, not specular colour */
			expComp = (int)(ins[i].srcSwz[1] & 3u);
		}
		for (int j = i + 1; j < n && j <= i + 9; j++) {
			const S3DAgalIn *op = &ins[j];
			if (op->opcode != AGAL_MUL || (op->dstMask & 0x7u) != 0x7u) {
				continue;
			}
			int reg = -1;
			if (op->srcType[0] == AGAL_REG_CONSTANT) {
				reg = op->srcIndex[0];
			} else if (op->srcType[1] == AGAL_REG_CONSTANT) {
				reg = op->srcIndex[1];
			}
			if (reg < 0) {
				continue;
			}
			if (reg != ambReg && reg != expReg) {
				bool dup = false;
				for (int k = 0; k < ns; k++) {
					if (spec[k] == reg) {
						dup = true;
						break;
					}
				}
				if (!dup) {
					spec[ns++] = reg;
				}
				if (glossReg < 0 && expReg >= 0) {
					glossReg = expReg;
					glossComp = expComp;
				}
				if (viewVary < 0) {
					for (int k = i - 1; k >= 0 && k >= i - 6; k--) {
						const S3DAgalIn *ad = &ins[k];
						if (ad->opcode == AGAL_ADD) {
							for (int s = 0; s < 2; s++) {
								int vv = s3d_lit_find_vary(ins, k, ad->srcType[s], ad->srcIndex[s], 3);
								if (vv >= 0 && vv < 8 && vv != normVary) {
									viewVary = vv;
									break;
								}
							}
							if (viewVary >= 0) {
								break;
							}
						}
					}
				}
			}
			break;
		}
	}
	if (ns == 0) {
		return;
	}
	fp->litApprox = true;
	fp->litAdd = true;
	int texCount = 0, dp4Count = 0, sltCount = 0;
	for (int i = 0; i < n; i++) {
		if (ins[i].opcode == AGAL_TEX) {
			texCount++;
		} else if (ins[i].opcode == AGAL_DP4) {
			dp4Count++;
		} else if (ins[i].opcode == AGAL_SLT) {
			sltCount++;
		}
	}
	if (texCount >= 4 && dp4Count >= 2 && sltCount >= 2) {
		fp->litShadowMap = true;
		int albSampler = (int)ins[albedoIns].srcIndex[1];
		/* The first SLT comparing a varying against the unpacked depth names the shadow varying;
		 * the sampler of the taps is the shadow map unit. */
		for (int i = 0; i < n; i++) {
			if (ins[i].opcode == AGAL_SLT && fp->shadowVary == 0) {
				if (ins[i].srcType[0] == AGAL_REG_VARYING) {
					fp->shadowVary = (uint8_t)(ins[i].srcIndex[0] + 1);
				} else if (ins[i].srcType[1] == AGAL_REG_VARYING) {
					fp->shadowVary = (uint8_t)(ins[i].srcIndex[1] + 1);
				}
			}
			if (ins[i].opcode == AGAL_TEX && ins[i].srcType[1] == AGAL_REG_SAMPLER && (int)ins[i].srcIndex[1] != albSampler && fp->shadowSampler == 0) {
				fp->shadowSampler = (uint8_t)(ins[i].srcIndex[1] + 1);
			}
		}
		int scount[8] = {0};
		for (int i = 0; i < n; i++) {
			if (ins[i].opcode == AGAL_TEX && ins[i].srcType[1] == AGAL_REG_SAMPLER && ins[i].srcIndex[1] < 8) {
				scount[ins[i].srcIndex[1]]++;
			}
		}
		int bestS = -1;
		for (int k = 0; k < 8; k++) {
			if (scount[k] > 0 && (bestS < 0 || scount[k] > scount[bestS])) {
				bestS = k;
			}
		}
		if (bestS >= 0) {
			fp->shadowSampler = (uint8_t)(bestS + 1); /* the PCF tap sampler is the majority TEX unit */
		}
	}
	fp->litAmbientReg = (uint8_t)ambReg;
	fp->litDiffuseCount = (uint8_t)nd;
	for (int i = 0; i < nd; i++) {
		fp->litDiffuseReg[i] = (uint8_t)diff[i];
	}
	fp->litSpecCount = (uint8_t)ns;
	for (int i = 0; i < ns; i++) {
		fp->litSpecReg[i] = (uint8_t)spec[i];
	}
	fp->litSpecGlossReg = glossReg >= 0 ? (uint8_t)glossReg : 0xFFu;
	fp->litSpecGlossComp = (uint8_t)(glossComp & 3);
	fp->litSpecMatReg = 0xFFu;
	if (glossReg >= 0) {
		for (int i = 0; i < n; i++) {
			const S3DAgalIn *op = &ins[i];
			if (op->opcode == AGAL_MUL && (op->dstMask & 0x7u) == 0x7u &&
				((op->srcType[0] == AGAL_REG_CONSTANT && (int)op->srcIndex[0] == glossReg) ||
				 (op->srcType[1] == AGAL_REG_CONSTANT && (int)op->srcIndex[1] == glossReg))) {
				fp->litSpecMatReg = (uint8_t)glossReg;
				break;
			}
		}
	}
	fp->litViewVary = (viewVary >= 0 && viewVary < 8) ? (uint8_t)viewVary : 0xFFu;
	if (normVary >= 0 && normVary < 8 && nd > 0) {
		bool dirsOk = true;
		for (int i = 0; i < nd; i++) {
			if (dir[i] < 0 || dir[i] > 63) {
				dirsOk = false;
			}
		}
		if (dirsOk) {
			fp->litNormalVary = (uint8_t)normVary;
			fp->litEnvLights = (uint8_t)nd;
			for (int i = 0; i < nd; i++) {
				fp->litDirReg[i] = (uint8_t)dir[i];
			}
		}
	}
	fp->hasConstMul = true;
}

/* Recognises the BloomFilter3D composite (two textures):
 *   tex t0, v0, fs0 ; tex t1, v0, fs1
 *   dp3 d.x, t1, fcK ; sub d.x, fcK.w, d.x ; mul t0, t0, d.xxxx ; add oc, t0, t1
 * PICA TEV's DOT3 is the OpenGL biased form 4*(A-0.5).(B-0.5), so the plain AGAL dot is
 * reconstructed from two biased DOT3 stages (const +- B/4):
 *   Dm = clamp(0.5*sum(B) - dot, 0, 1)   (stored in the combiner buffer)
 *   Dp = clamp(dot - 0.5*sum(B), 0, 1)
 *   dot = 0.5*sum(B) + Dp - Dm ; weight = fc.w - dot = K - Dp + Dm
 * with K precomputed on the CPU. Six TEV stages: Dm, Dp, K-Dp, +Dm, *tex0, +tex1. */
static bool s3d_detect_tex2_dot(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 6 || n > 12) {
		return false;
	}
	int tex[2] = {-1, -1};
	int nt = 0;
	for (int i = 0; i < n && nt < 2; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_TEX) {
			continue;
		}
		if (op->srcType[0] != AGAL_REG_VARYING) {
			return false;
		}
		if (nt > 0 && op->srcIndex[0] != ins[tex[0]].srcIndex[0]) {
			return false;
		}
		tex[nt++] = i;
	}
	if (nt < 2) {
		return false;
	}
	const S3DAgalIn *t0 = &ins[tex[0]];
	const S3DAgalIn *t1 = &ins[tex[1]];
	int dotIdx = -1, dotReg = -1, fcReg = -1;
	for (int i = tex[1] + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_DP3 || op->dstType != AGAL_REG_TEMP || op->dstMask != 0x1) {
			continue;
		}
		bool tmp = false, con = false;
		int c = -1;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == t1->dstIndex) {
				tmp = true;
			} else if (op->srcType[s] == AGAL_REG_CONSTANT) {
				con = true;
				c = op->srcIndex[s];
			}
		}
		if (tmp && con) {
			dotIdx = i;
			dotReg = op->dstIndex;
			fcReg = c;
			break;
		}
	}
	if (dotIdx < 0) {
		return false;
	}
	int subIdx = -1;
	for (int i = dotIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_SUB || op->dstType != AGAL_REG_TEMP || op->dstIndex != dotReg ||
			op->dstMask != 0x1) {
			continue;
		}
		bool con = false, tmp = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_CONSTANT && op->srcIndex[s] == fcReg) {
				con = true;
			} else if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == dotReg) {
				tmp = true;
			}
		}
		if (con && tmp) {
			subIdx = i;
			break;
		}
	}
	if (subIdx < 0) {
		return false;
	}
	int mulIdx = -1, prodReg = -1;
	for (int i = subIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_MUL || op->dstType != AGAL_REG_TEMP || (op->dstMask & 0x7u) != 0x7u) {
			continue;
		}
		bool a = false, b = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == t0->dstIndex) {
				a = true;
			} else if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == dotReg) {
				b = true;
			}
		}
		if (a && b) {
			mulIdx = i;
			prodReg = op->dstIndex;
			break;
		}
	}
	if (mulIdx < 0) {
		return false;
	}
	bool addOk = false;
	for (int i = mulIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_ADD || op->dstType != AGAL_REG_OUTPUT || op->dstIndex != 0) {
			continue;
		}
		bool a = false, b = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == prodReg) {
				a = true;
			} else if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == t1->dstIndex) {
				b = true;
			}
		}
		if (a && b) {
			addOk = true;
			break;
		}
	}
	if (!addOk) {
		return false;
	}
	fp->hasTex = true;
	fp->hasTex2 = true;
	fp->tex2DotBlend = true;
	fp->sampler = (uint8_t)t0->srcIndex[1];
	fp->sampler2 = (uint8_t)t1->srcIndex[1];
	fp->texVary = (uint8_t)(t0->srcIndex[0] < 8 ? t0->srcIndex[0] : 0);
	fp->sampFlags = t0->sampFlags;
	fp->sampFlags2 = t1->sampFlags;
	fp->hasConstMul = true;
	fp->constReg = (uint8_t)fcReg;
	return true;
}

/* A product of one texture sample, the vertex colour and constants: Starling's quads (`mov oc, v0`), its tinted images
 * (`tex ft1, v1, fs0; mul oc, ft1, v0`) and the like. The colour was left out before: what darkens a scene (black at alpha
 * 0.9) was drawn as a white area, and nothing tinted or faded by its vertices was (Samorost 1, 2026-12-22) */
static bool s3d_detect_tint(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	int tex = -1, colour = -1, acc = -1, stages = 0;
	uint8_t leafs[6], regs[6];
	if (n < 1 || n > 7) {
		return false;
	}
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		bool out = op->dstType == AGAL_REG_OUTPUT && op->dstIndex == 0;
		if (op->dstMask != 0xF || (!out && op->dstType != AGAL_REG_TEMP) || out != (i == n - 1)) {
			return false;
		}
		if (op->opcode == AGAL_TEX) {
			if (stages != 0 || op->srcType[0] != AGAL_REG_VARYING || (((op->sampFlags >> 12) & 0xFu) == 1u)) {
				return false;
			}
			tex = i;
			regs[0] = 0;
			leafs[stages++] = 1;
		} else if (op->opcode == AGAL_MOV && stages != 0) {
			if (op->srcType[0] != AGAL_REG_TEMP || op->srcIndex[0] != acc || op->srcSwz[0] != 0xE4u) {
				return false;
			}
		} else if (op->opcode == AGAL_MOV || op->opcode == AGAL_MUL) {
			int leaf = 0;
			if (stages != 0) {
				leaf = op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == acc ? 1 : 0;
				if (op->srcType[1 - leaf] != AGAL_REG_TEMP || op->srcIndex[1 - leaf] != acc || op->srcSwz[1 - leaf] != 0xE4u) {
					return false;
				}
			} else if (op->opcode == AGAL_MUL) {
				return false; /* a product that does not begin with the texture: the other plans */
			}
			if (stages >= 6 || op->srcSwz[leaf] != 0xE4u) {
				return false;
			}
			if (op->srcType[leaf] == AGAL_REG_VARYING && (colour < 0 || colour == op->srcIndex[leaf])) {
				colour = op->srcIndex[leaf];
				leafs[stages] = 3;
				regs[stages++] = 0;
			} else if (op->srcType[leaf] == AGAL_REG_CONSTANT) {
				leafs[stages] = 0;
				regs[stages++] = op->srcIndex[leaf];
			} else {
				return false;
			}
		} else {
			return false;
		}
		acc = out ? -1 : op->dstIndex;
	}
	if (colour < 0 || colour > 7) {
		return false; /* no vertex colour: the other plans know it */
	}
	fp->tevChain = true;
	fp->vcolor = true;
	fp->vcolorVary = (uint8_t)colour;
	fp->tevStageCount = (uint8_t)stages;
	for (int i = 0; i < stages; i++) {
		fp->tevFunc[i] = i == 0 ? 0u : 1u;
		fp->tevLeaf[i] = leafs[i];
		fp->tevLeafReg[i] = regs[i];
	}
	if (tex >= 0) {
		fp->hasTex = true;
		fp->sampler = ins[tex].srcIndex[1];
		fp->sampFlags = ins[tex].sampFlags;
		fp->texVary = ins[tex].srcIndex[0] & 7u;
	} else {
		fp->texVary = (uint8_t)colour;
	}
	return true;
}

/* Starling's ColorMatrixFilter: tex t; max t, t, fc; div t.xyz, t, t.w; m44 t, t, fcM; add t, t, fcO; mul t.xyz, t, t.w;
 * mov oc, t */
static bool s3d_detect_color_matrix(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	static const uint32_t ops[7] = {AGAL_TEX, AGAL_MAX, AGAL_DIV, AGAL_M44, AGAL_ADD, AGAL_MUL, AGAL_MOV};
	if (n != 7) {
		return false;
	}
	for (int i = 0; i < 7; i++) {
		if (ins[i].opcode != ops[i] || (i > 0 && (ins[i].srcType[0] != AGAL_REG_TEMP || ins[i].srcIndex[0] != ins[0].dstIndex))) {
			return false;
		}
	}
	if (ins[0].srcType[0] != AGAL_REG_VARYING || ins[3].srcType[1] != AGAL_REG_CONSTANT || ins[4].srcType[1] != AGAL_REG_CONSTANT ||
		ins[2].srcType[1] != AGAL_REG_TEMP || ins[2].srcSwz[1] != 0xFFu || ins[5].srcType[1] != AGAL_REG_TEMP || ins[5].srcSwz[1] != 0xFFu) {
		return false;
	}
	fp->hasTex = true;
	fp->tevChain = true;
	fp->colorMatrix = true;
	fp->matrixReg = ins[3].srcIndex[1];
	fp->offsetReg = ins[4].srcIndex[1];
	fp->sampler = ins[0].srcIndex[1];
	fp->sampFlags = ins[0].sampFlags;
	fp->texVary = ins[0].srcIndex[0] & 7u;
	return true;
}

/* The chain of a colour matrix, whose texture has its alpha multiplied in: rgb * scale + offset * alpha.
 * ADAPTATION: a combiner has no matrix. What a row takes from the other channels is added to its own share: right for a grey
 * picture and for brightness, contrast and tint, near for a changed saturation, wrong for a turned hue */
static void s3d_color_matrix(S3DFragPlan *fp, float colour[6][4], const float m[16], const float offset[4])
{
	float most = 0.0f;
	bool up = false, down = false;
	for (int k = 0; k < 4; k++) {
		float v = k < 3 ? m[k * 4] + m[k * 4 + 1] + m[k * 4 + 2] : m[15];
		colour[1][k] = v < 0.0f ? 0.0f : v;
		most = colour[1][k] > most ? colour[1][k] : most;
		colour[2][k] = k < 3 && offset[k] > 0.0f ? offset[k] : 0.0f;
		colour[3][k] = k < 3 && offset[k] < 0.0f ? -offset[k] : 0.0f;
		up = up || colour[2][k] > 0.002f;
		down = down || colour[3][k] > 0.002f;
	}
	int scale = most <= 1.0f ? 0 : most <= 2.0f ? 1 : 2, at = 2;
	for (int k = 0; k < 4; k++) {
		colour[1][k] /= (float)(1 << scale);
	}
	fp->tevFunc[0] = 0;
	fp->tevLeaf[0] = 1;
	fp->tevFunc[1] = 1;
	fp->tevLeaf[1] = 0;
	fp->tevScale[1] = (uint8_t)scale;
	if (up) {
		fp->tevFunc[at] = 5;
		fp->tevLeaf[at++] = 0;
	}
	if (down) {
		if (at == 2) {
			memcpy(colour[2], colour[3], sizeof colour[2]);
		}
		fp->tevFunc[at] = 4;
		fp->tevLeaf[at++] = 0;
	}
	fp->tevStageCount = (uint8_t)at;
}

/* General straight-line TEV chain compiler (first stage): recognises shaders whose body is a
 * single accumulator fed by texture samples and constants through full-RGB MOV/ADD/SUB/MUL/SAT
 * (e.g. tex0 * fc0 + fc1, tex0 + tex1, (tex0 + tex1) * fc0 + fc1). Each ACC op becomes one TEV
 * stage combining PREVIOUS with a texture unit or a per-stage constant colour. Specialized
 * plans (blur, terrain, bloom DOT3, bright pass, lit, dual-texture) are tried before this. */
static bool s3d_detect_tev_chain(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 3 || n > 16) {
		return false;
	}
	const S3DAgalIn *last = &ins[n - 1];
	if (last->opcode != AGAL_MOV || last->dstType != AGAL_REG_OUTPUT || last->dstIndex != 0 ||
		last->srcType[0] != AGAL_REG_TEMP) {
		return false;
	}
	int acc = last->srcIndex[0];
	int leafTex[32];
	for (int i = 0; i < 32; i++) {
		leafTex[i] = -1;
	}
	int texCount = 0, varying = -1;
	int texSampler[2] = {0, 0};
	uint32_t texFlags[2] = {0, 0};
	uint8_t funcs[6], leafs[6], regs[6];
	int stages = 0;
	bool accInit = false;
	for (int i = 0; i < n - 1; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_TEX) {
			if (op->dstType != AGAL_REG_TEMP || op->dstIndex >= 32 || op->srcType[0] != AGAL_REG_VARYING) {
				return false;
			}
			if (op->dstIndex == acc) {
				if (accInit || texCount >= 2) {
					return false;
				}
				if (varying < 0) {
					varying = op->srcIndex[0];
				} else if (varying != op->srcIndex[0]) {
					return false;
				}
				leafTex[op->dstIndex] = texCount;
				texSampler[texCount] = op->srcIndex[1];
				texFlags[texCount] = op->sampFlags;
				funcs[0] = 0;
				leafs[0] = (uint8_t)(1 + texCount);
				regs[0] = 0;
				stages = 1;
				texCount++;
				accInit = true;
			} else {
				if (leafTex[op->dstIndex] >= 0 || texCount >= 2) {
					return false;
				}
				if (varying < 0) {
					varying = op->srcIndex[0];
				} else if (varying != op->srcIndex[0]) {
					return false;
				}
				leafTex[op->dstIndex] = texCount;
				texSampler[texCount] = op->srcIndex[1];
				texFlags[texCount] = op->sampFlags;
				texCount++;
			}
			continue;
		}
		if (!accInit) {
			if (op->opcode == AGAL_MOV && op->dstType == AGAL_REG_TEMP && op->dstIndex == acc &&
				op->srcType[0] == AGAL_REG_CONSTANT) {
				funcs[0] = 0;
				leafs[0] = 0;
				regs[0] = op->srcIndex[0];
				stages = 1;
				accInit = true;
				continue;
			}
			return false;
		}
		if (op->dstType != AGAL_REG_TEMP || op->dstIndex != acc) {
			return false;
		}
		if (op->opcode == AGAL_SAT) {
			if (op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == acc) {
				continue;
			}
			return false;
		}
		if (op->opcode != AGAL_MUL && op->opcode != AGAL_ADD && op->opcode != AGAL_SUB) {
			return false;
		}
		if ((op->dstMask & 0x7u) != 0x7u || stages >= 6) {
			return false;
		}
		int accSlot = -1;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == acc) {
				accSlot = s;
			}
		}
		if (accSlot < 0) {
			return false;
		}
		int leafSlot = 1 - accSlot;
		uint8_t fn = op->opcode == AGAL_MUL ? 1u : op->opcode == AGAL_ADD ? 2u : (accSlot == 0 ? 4u : 3u);
		if (op->srcType[leafSlot] == AGAL_REG_CONSTANT) {
			funcs[stages] = fn;
			leafs[stages] = 0;
			regs[stages] = op->srcIndex[leafSlot];
			stages++;
		} else if (op->srcType[leafSlot] == AGAL_REG_TEMP && op->srcIndex[leafSlot] < 32 &&
			leafTex[op->srcIndex[leafSlot]] >= 0) {
			funcs[stages] = fn;
			leafs[stages] = (uint8_t)(1 + leafTex[op->srcIndex[leafSlot]]);
			regs[stages] = 0;
			stages++;
		} else {
			return false;
		}
	}
	if (!accInit || stages < 2 || stages > 6 || texCount < 1) {
		return false;
	}
	fp->hasTex = true;
	fp->tevChain = true;
	fp->tevStageCount = (uint8_t)stages;
	for (int i = 0; i < stages; i++) {
		fp->tevFunc[i] = funcs[i];
		fp->tevLeaf[i] = leafs[i];
		fp->tevLeafReg[i] = regs[i];
	}
	fp->sampler = (uint8_t)texSampler[0];
	fp->sampFlags = texFlags[0];
	fp->sampler2 = (uint8_t)texSampler[1];
	fp->sampFlags2 = texFlags[1];
	fp->hasTex2 = texCount >= 2;
	fp->texVary = (uint8_t)(varying >= 0 && varying < 8 ? varying : 0);
	return true;
}

/* Recognises Filter3DBrightPassTask:
 *   tex t, v0, fs0 ; dp3 l.x, t, t ; sqt l.x, l.x ; sub l.y, l.x, fcT.x ;
 *   mul l.y, l.y, fcT.y ; sat l.y, l.y ; mul t.xyz, t.xyz, l.y ; mov oc, t
 * PICA TEV has no sqrt; it approximates length(rgb) with luminance via one biased
 * GPU_DOT3_RGB (constant 0.5 + luma/4) scaled 2x, giving max(2*luma - 1, 0). */
static bool s3d_detect_bright_pass(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 8 || n > 12) {
		return false;
	}
	int texIdx = -1;
	for (int i = 0; i < n; i++) {
		if (ins[i].opcode == AGAL_TEX && ins[i].srcType[0] == AGAL_REG_VARYING) {
			if (texIdx >= 0) {
				return false;
			}
			texIdx = i;
		}
	}
	if (texIdx < 0) {
		return false;
	}
	uint8_t tIdx = ins[texIdx].dstIndex;
	int dotIdx = -1, dotReg = -1;
	for (int i = texIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_DP3 || op->dstType != AGAL_REG_TEMP || (op->dstMask & 0x7u) == 0) {
			continue;
		}
		bool a = op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == tIdx;
		bool b = op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == tIdx;
		if (a && b) {
			dotIdx = i;
			dotReg = op->dstIndex;
			break;
		}
	}
	if (dotIdx < 0) {
		return false;
	}
	int sqtIdx = -1;
	for (int i = dotIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_SQT && op->dstType == AGAL_REG_TEMP && op->dstIndex == dotReg &&
			(op->dstMask & 0x7u) != 0 && op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == dotReg) {
			sqtIdx = i;
			break;
		}
	}
	if (sqtIdx < 0) {
		return false;
	}
	int subIdx = -1;
	for (int i = sqtIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_SUB || op->dstType != AGAL_REG_TEMP || op->dstIndex != dotReg) {
			continue;
		}
		bool tmp = false, con = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == dotReg) {
				tmp = true;
			} else if (op->srcType[s] == AGAL_REG_CONSTANT) {
				con = true;
			}
		}
		if (tmp && con) {
			subIdx = i;
			break;
		}
	}
	if (subIdx < 0) {
		return false;
	}
	int mulIdx = -1;
	for (int i = subIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_MUL || op->dstType != AGAL_REG_TEMP || op->dstIndex != dotReg) {
			continue;
		}
		bool tmp = false, con = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == dotReg) {
				tmp = true;
			} else if (op->srcType[s] == AGAL_REG_CONSTANT) {
				con = true;
			}
		}
		if (tmp && con) {
			mulIdx = i;
			break;
		}
	}
	if (mulIdx < 0) {
		return false;
	}
	int satIdx = -1;
	for (int i = mulIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_SAT && op->dstType == AGAL_REG_TEMP && op->dstIndex == dotReg &&
			op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == dotReg) {
			satIdx = i;
			break;
		}
	}
	if (satIdx < 0) {
		return false;
	}
	bool texMul = false;
	for (int i = satIdx + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_MUL || op->dstType != AGAL_REG_TEMP || op->dstIndex != tIdx ||
			(op->dstMask & 0x7u) == 0) {
			continue;
		}
		bool a = (op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == tIdx &&
			op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == dotReg) ||
			(op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == tIdx &&
			op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == dotReg);
		if (a) {
			texMul = true;
			break;
		}
	}
	if (!texMul) {
		return false;
	}
	fp->hasTex = true;
	fp->brightPass = true;
	fp->sampler = (uint8_t)ins[texIdx].srcIndex[1];
	fp->texVary = (uint8_t)(ins[texIdx].srcIndex[0] < 8 ? ins[texIdx].srcIndex[0] : 0);
	fp->sampFlags = ins[texIdx].sampFlags;
	return true;
}

/* Recognises an Away3D multi-layer terrain splat pass:
 *   tex acc, scaledVary, fsLayer0
 *   tex mask, vary, fsMask
 *   tex delta, scaledVary, fsLayer1
 *   sub delta, delta, acc ; mul delta, delta, mask.x ; add acc, acc, delta
 *   ... another blend with mask.y ...
 *   mul lightAcc, acc, litColor
 * The PICA200 path has three texture units, so it keeps layer0, the mask and layer1 and blends
 * two layers in TEV (later layers are dropped); the directional light/specular constants are
 * picked up by the normal lit detector. */
static bool s3d_detect_terrain(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 10) {
		return false;
	}
	int blendAt = -1, accIdx = -1, deltaIdx = -1, maskIdx = -1;
	for (int i = 2; i < n && blendAt < 0; i++) {
		const S3DAgalIn *ad = &ins[i];
		if (ad->opcode != AGAL_ADD || ad->dstType != AGAL_REG_TEMP || (ad->dstMask & 0x7u) != 0x7u) {
			continue;
		}
		int acc = ad->dstIndex;
		bool a0 = ad->srcType[0] == AGAL_REG_TEMP && ad->srcIndex[0] == acc;
		bool a1 = ad->srcType[1] == AGAL_REG_TEMP && ad->srcIndex[1] == acc;
		int delta = -1;
		if (a0 && ad->srcType[1] == AGAL_REG_TEMP && ad->srcIndex[1] != acc) {
			delta = ad->srcIndex[1];
		} else if (a1 && ad->srcType[0] == AGAL_REG_TEMP && ad->srcIndex[0] != acc) {
			delta = ad->srcIndex[0];
		}
		if (delta < 0) {
			continue;
		}
		const S3DAgalIn *mu = &ins[i - 1];
		if (mu->opcode != AGAL_MUL || mu->dstType != AGAL_REG_TEMP || mu->dstIndex != delta ||
			(mu->dstMask & 0x7u) == 0) {
			continue;
		}
		int mask = -1;
		for (int s = 0; s < 2; s++) {
			if (mu->srcType[s] == AGAL_REG_TEMP && mu->srcIndex[s] == delta) {
				int o = 1 - s;
				if (mu->srcType[o] == AGAL_REG_TEMP && mu->srcIndex[o] != delta &&
					(mu->srcSwz[o] & 3u) == 0u) { /* mask.x */
					mask = mu->srcIndex[o];
				}
			}
		}
		if (mask < 0) {
			continue;
		}
		const S3DAgalIn *sb = &ins[i - 2];
		if (sb->opcode != AGAL_SUB || sb->dstType != AGAL_REG_TEMP || sb->dstIndex != delta) {
			continue;
		}
		bool subAcc = (sb->srcType[0] == AGAL_REG_TEMP && sb->srcIndex[0] == acc) ||
			(sb->srcType[1] == AGAL_REG_TEMP && sb->srcIndex[1] == acc);
		if (!subAcc) {
			continue;
		}
		blendAt = i;
		accIdx = acc;
		deltaIdx = delta;
		maskIdx = mask;
	}
	if (blendAt < 0) {
		return false;
	}
	/* Require a second layer blend using mask.y: a two-texture decal is not this pattern. */
	bool second = false;
	for (int i = blendAt + 1; i < n && !second; i++) {
		const S3DAgalIn *ad = &ins[i];
		if (ad->opcode != AGAL_ADD || ad->dstType != AGAL_REG_TEMP || ad->dstIndex != accIdx) {
			continue;
		}
		const S3DAgalIn *mu = &ins[i - 1];
		if (mu->opcode != AGAL_MUL) {
			continue;
		}
		for (int s = 0; s < 2; s++) {
			if (mu->srcType[s] == AGAL_REG_TEMP && mu->srcIndex[s] == maskIdx &&
				(mu->srcSwz[s] & 3u) == 1u) { /* mask.y */
				second = true;
			}
		}
	}
	if (!second) {
		return false;
	}
	int layer0Ins = -1, layer1Ins = -1, maskTexIns = -1;
	for (int i = blendAt - 2; i >= 0; i--) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_TEX || op->dstType != AGAL_REG_TEMP) {
			continue;
		}
		if (layer1Ins < 0 && op->dstIndex == deltaIdx) {
			layer1Ins = i;
		}
		if (layer0Ins < 0 && op->dstIndex == accIdx) {
			layer0Ins = i;
		}
	}
	for (int i = blendAt; i >= 0; i--) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_TEX && op->dstType == AGAL_REG_TEMP && op->dstIndex == maskIdx) {
			maskTexIns = i;
			break;
		}
	}
	if (layer0Ins < 0 || layer1Ins < 0 || maskTexIns < 0) {
		return false;
	}
	const S3DAgalIn *mt = &ins[maskTexIns];
	if (mt->srcType[0] != AGAL_REG_VARYING) {
		return false;
	}
	fp->hasTex = true;
	fp->terrainSplat = true;
	fp->sampler = (uint8_t)ins[layer0Ins].srcIndex[1];
	fp->sampFlags = ins[layer0Ins].sampFlags;
	fp->sampler2 = (uint8_t)mt->srcIndex[1];
	fp->sampFlags2 = mt->sampFlags;
	fp->sampler3 = (uint8_t)ins[layer1Ins].srcIndex[1];
	fp->sampFlags3 = ins[layer1Ins].sampFlags;
	fp->texVary = (uint8_t)(mt->srcIndex[0] < 8 ? mt->srcIndex[0] : 0);
	fp->isCube = false;
	fp->projTex = false;
	s3d_detect_lit(fp, ins, n, layer0Ins);
	return true;
}

/* Recognises the particle / PMA unpremultiply pass:
 *   tex ft, v, fs0 ; add ft.w, ft, fcK.z ; div ft.xyz, ft, ft.w ; sub ft.w, ft, fcK.z ;
 *   sat ft.xyz, ft ; mov oc, ft
 * i.e. rgb_out = sat(tex.rgb / (tex.a + k)), a_out = tex.a. PICA200 TEV has no reciprocal, so the
 * plan approximates 1/a with a degree-4 geometric series in d = 1 - a evaluated by four chained
 * MULTIPLY_ADD stages ((1+d+d^2+d^3+d^4)/4), multiplies by tex.rgb and scales by 4. The alpha floor
 * k is ignored (logged). Exact for a -> 1; under-brightens low-alpha edges (e.g. a=0.5 -> 124/128). */
static bool s3d_detect_unpremul(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 6 || n > 14) {
		return false;
	}
	int texAt = -1;
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_TEX && op->dstType == AGAL_REG_TEMP &&
			op->srcType[0] == AGAL_REG_VARYING) {
			texAt = i;
			break;
		}
	}
	if (texAt < 0) {
		return false;
	}
	int t = ins[texAt].dstIndex;
	int addAt = -1, kReg = -1, kComp = 0;
	for (int i = texAt + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_ADD || op->dstType != AGAL_REG_TEMP || op->dstIndex != t ||
			op->dstMask != 0x8) {
			continue;
		}
		bool tmp = false, con = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == t) {
				tmp = true;
			}
			if (op->srcType[s] == AGAL_REG_CONSTANT) {
				con = true;
				kReg = op->srcIndex[s];
				kComp = op->srcSwz[s] & 3u;
			}
		}
		if (tmp && con) {
			addAt = i;
			break;
		}
	}
	if (addAt < 0) {
		return false;
	}
	int divAt = -1;
	for (int i = addAt + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_DIV && op->dstType == AGAL_REG_TEMP && op->dstIndex == t &&
			op->dstMask == 0x7 && op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == t &&
			op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == t && (op->srcSwz[1] & 3u) == 3u) {
			divAt = i;
			break;
		}
	}
	if (divAt < 0) {
		return false;
	}
	int subAt = -1;
	for (int i = divAt + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode != AGAL_SUB || op->dstType != AGAL_REG_TEMP || op->dstIndex != t ||
			op->dstMask != 0x8) {
			continue;
		}
		bool tmp = false, con = false;
		for (int s = 0; s < 2; s++) {
			if (op->srcType[s] == AGAL_REG_TEMP && op->srcIndex[s] == t) {
				tmp = true;
			}
			if (op->srcType[s] == AGAL_REG_CONSTANT && op->srcIndex[s] == kReg) {
				con = true;
			}
		}
		if (tmp && con) {
			subAt = i;
			break;
		}
	}
	if (subAt < 0) {
		return false;
	}
	bool satSeen = false, outSeen = false;
	for (int i = subAt + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_SAT && op->dstMask == 0x7 && op->dstType == AGAL_REG_TEMP &&
			op->dstIndex == t && op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == t) {
			satSeen = true;
		}
		if (op->opcode == AGAL_MOV && op->dstType == AGAL_REG_OUTPUT && op->dstIndex == 0 &&
			op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == t) {
			outSeen = true;
		}
	}
	if (!satSeen || !outSeen) {
		return false;
	}
	fp->hasTex = true;
	fp->unpremul = true;
	fp->sampler = (uint8_t)ins[texAt].srcIndex[1];
	fp->sampFlags = ins[texAt].sampFlags;
	fp->texVary = (uint8_t)(ins[texAt].srcIndex[0] < 8 ? ins[texAt].srcIndex[0] : 0);
	fp->unpremulKReg = (uint8_t)kReg;
	fp->unpremulKComp = (uint8_t)kComp;
	return true;
}

/* Recognises the depth-fade solid-colour pass (e.g. abd0cf61, 13 ops):
 *   mov ft, fcBase ; [add ft.w, ft, fcK.z ; div ft.xyz, ft, ft.w ; sub ft.w, ft, fcK.z ; sat ft.xyz, ft]
 *   sub ftF.w, vZ.zzzz, fcR.x ; mul ftF.w, ftF.wwww, fcR.yyyy ; sat ftF.w, ftF.wwww
 *   sub ftL, fcT, ft ; mul ftL, ftL, ftF.wwww ; add ft, ft, ftL ; mov oc, ft
 * The base colour is evaluated on the CPU from fcBase / fcK; the depth fade factor is computed per
 * vertex in the PICA vertex shader epilogue (S3D_VPROG_ZFADE) and interpolated as RESULT_COLOR,
 * because the fixed-function TEV cannot read a varying directly; TEV then INTERPOLATEs. */
static bool s3d_detect_zfade(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n < 12 || n > 18) {
		return false;
	}
	const S3DAgalIn *last = &ins[n - 1];
	if (last->opcode != AGAL_MOV || last->dstType != AGAL_REG_OUTPUT || last->dstIndex != 0 ||
		last->srcType[0] != AGAL_REG_TEMP) {
		return false;
	}
	int acc = last->srcIndex[0];
	const S3DAgalIn *base = NULL;
	for (int i = n - 12; i >= 0; i--) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_MOV && op->dstType == AGAL_REG_TEMP && op->dstIndex == acc &&
			op->dstMask == 0xF && op->srcType[0] == AGAL_REG_CONSTANT) {
			base = op;
			break;
		}
	}
	if (base == NULL) {
		return false;
	}
	const S3DAgalIn *addW = &ins[n - 11];
	const S3DAgalIn *divW = &ins[n - 10];
	const S3DAgalIn *subW = &ins[n - 9];
	const S3DAgalIn *satA = &ins[n - 8];
	const S3DAgalIn *zSub = &ins[n - 7];
	const S3DAgalIn *zMul = &ins[n - 6];
	const S3DAgalIn *zSat = &ins[n - 5];
	const S3DAgalIn *lSub = &ins[n - 4];
	const S3DAgalIn *lMul = &ins[n - 3];
	const S3DAgalIn *lAdd = &ins[n - 2];
	/* unpremultiply block on the base constant */
	if (addW->opcode != AGAL_ADD || addW->dstType != AGAL_REG_TEMP || addW->dstIndex != acc ||
		addW->dstMask != 0x8 || addW->srcType[0] != AGAL_REG_TEMP || addW->srcIndex[0] != acc ||
		((addW->srcSwz[0] >> 6) & 3u) != 3u || addW->srcType[1] != AGAL_REG_CONSTANT) {
		return false;
	}
	int floorReg = addW->srcIndex[1];
	int floorComp = (addW->srcSwz[1] >> 6) & 3u;
	if (divW->opcode != AGAL_DIV || divW->dstType != AGAL_REG_TEMP || divW->dstIndex != acc ||
		divW->dstMask != 0x7 || divW->srcType[0] != AGAL_REG_TEMP || divW->srcIndex[0] != acc ||
		divW->srcType[1] != AGAL_REG_TEMP || divW->srcIndex[1] != acc || (divW->srcSwz[1] & 3u) != 3u) {
		return false;
	}
	if (subW->opcode != AGAL_SUB || subW->dstType != AGAL_REG_TEMP || subW->dstIndex != acc ||
		subW->dstMask != 0x8 || subW->srcType[0] != AGAL_REG_TEMP || subW->srcIndex[0] != acc ||
		((subW->srcSwz[0] >> 6) & 3u) != 3u || subW->srcType[1] != AGAL_REG_CONSTANT ||
		subW->srcIndex[1] != floorReg || ((subW->srcSwz[1] >> 6) & 3u) != (uint32_t)floorComp) {
		return false;
	}
	if (satA->opcode != AGAL_SAT || satA->dstType != AGAL_REG_TEMP || satA->dstIndex != acc ||
		satA->dstMask != 0x7 || satA->srcType[0] != AGAL_REG_TEMP || satA->srcIndex[0] != acc) {
		return false;
	}
	/* fade factor = sat((vZ.z - fcR.x) * fcR.y) */
	if (zSub->opcode != AGAL_SUB || zSub->dstType != AGAL_REG_TEMP || zSub->dstMask != 0x8 ||
		zSub->srcType[0] != AGAL_REG_VARYING || ((zSub->srcSwz[0] >> 6) & 3u) != 2u ||
		zSub->srcType[1] != AGAL_REG_CONSTANT) {
		return false;
	}
	int fReg = zSub->dstIndex;
	int rangeReg = zSub->srcIndex[1];
	if (((zSub->srcSwz[1] >> 6) & 3u) != 0u) {
		return false;
	}
	if (zMul->opcode != AGAL_MUL || zMul->dstType != AGAL_REG_TEMP || zMul->dstIndex != fReg ||
		zMul->dstMask != 0x8 || zMul->srcType[0] != AGAL_REG_TEMP || zMul->srcIndex[0] != fReg ||
		((zMul->srcSwz[0] >> 6) & 3u) != 3u || zMul->srcType[1] != AGAL_REG_CONSTANT ||
		zMul->srcIndex[1] != rangeReg || ((zMul->srcSwz[1] >> 6) & 3u) != 1u) {
		return false;
	}
	if (zSat->opcode != AGAL_SAT || zSat->dstType != AGAL_REG_TEMP || zSat->dstIndex != fReg ||
		zSat->dstMask != 0x8 || zSat->srcType[0] != AGAL_REG_TEMP || zSat->srcIndex[0] != fReg ||
		((zSat->srcSwz[0] >> 6) & 3u) != 3u) {
		return false;
	}
	/* lerp: acc += (fcTarget - acc) * fade.w */
	if (lSub->opcode != AGAL_SUB || lSub->dstType != AGAL_REG_TEMP || lSub->dstMask != 0xF ||
		lSub->srcType[0] != AGAL_REG_CONSTANT || lSub->srcType[1] != AGAL_REG_TEMP ||
		lSub->srcIndex[1] != acc) {
		return false;
	}
	int targetReg = lSub->srcIndex[0];
	int lReg = lSub->dstIndex;
	if (lMul->opcode != AGAL_MUL || lMul->dstType != AGAL_REG_TEMP || lMul->dstIndex != lReg ||
		lMul->dstMask != 0xF || lMul->srcType[0] != AGAL_REG_TEMP || lMul->srcIndex[0] != lReg ||
		lMul->srcType[1] != AGAL_REG_TEMP || lMul->srcIndex[1] != fReg) {
		return false;
	}
	for (int k = 0; k < 4; k++) {
		if (((lMul->srcSwz[1] >> (2 * k)) & 3u) != 3u) {
			return false;
		}
	}
	if (lAdd->opcode != AGAL_ADD || lAdd->dstType != AGAL_REG_TEMP || lAdd->dstIndex != acc ||
		lAdd->dstMask != 0xF) {
		return false;
	}
	bool addAcc = false, addL = false;
	for (int s = 0; s < 2; s++) {
		if (lAdd->srcType[s] == AGAL_REG_TEMP && lAdd->srcIndex[s] == acc) {
			addAcc = true;
		}
		if (lAdd->srcType[s] == AGAL_REG_TEMP && lAdd->srcIndex[s] == lReg) {
			addL = true;
		}
	}
	if (!addAcc || !addL) {
		return false;
	}
	fp->hasTex = false;
	fp->zfade = true;
	fp->zfadeBaseReg = (uint8_t)base->srcIndex[0];
	fp->zfadeFloorReg = (uint8_t)floorReg;
	fp->zfadeFloorComp = (uint8_t)floorComp;
	fp->zfadeTargetReg = (uint8_t)targetReg;
	fp->zfadeRangeReg = (uint8_t)rangeReg;
	fp->zfadeVaryComp = 2;
	fp->texVary = (uint8_t)(zSub->srcIndex[0] < 8 ? zSub->srcIndex[0] : 0);
	return true;
}

/* Recognises the two shadow depth-encode passes that pack a float depth into RGBA:
 *   SingleObjectDepthPass (af0479ec):  mul ft, fc0, v.z ; frc ft ; mul d, ft.yzww, fc1 ; sub ft, ft, d ; mov oc, ft
 *   DepthMapPass          (2f3db418):  div ft2, v, v.w ; mul ft, fc0, ft2.z ; frc ft ; mul d, ft.yzww, fc1 ; sub oc, ft, d
 * PICA TEV has no FRAC and cannot read the varying, so the vertex epilogue (S3D_VPROG_DEPTHPACK/PROJ)
 * evaluates the pack per vertex and TEV REPLACEs PRIMARY_COLOR (approximation: boundary triangles
 * interpolate the packed channels instead of taking fract per fragment). */
static bool s3d_detect_depthpack(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	if (n != 5) {
		return false;
	}
	int acc = -1, dreg = -1, m = -1;
	bool proj = false;
	const S3DAgalIn *last = &ins[4];
	if (last->opcode == AGAL_MOV && last->dstType == AGAL_REG_OUTPUT && last->dstIndex == 0 &&
		last->dstMask == 0xF && last->srcType[0] == AGAL_REG_TEMP) {
		acc = last->srcIndex[0];
		m = 1; /* scale mul at 0, frc at 1, yzww mul at 2, sub at 3 */
	} else if (last->opcode == AGAL_SUB && last->dstType == AGAL_REG_OUTPUT && last->dstIndex == 0 &&
		last->dstMask == 0xF && last->srcType[0] == AGAL_REG_TEMP && last->srcType[1] == AGAL_REG_TEMP) {
		acc = last->srcIndex[0];
		m = 2;
		proj = true;
	} else {
		return false;
	}
	const S3DAgalIn *scale = &ins[m - 1];
	const S3DAgalIn *frc = &ins[m];
	const S3DAgalIn *yzm = &ins[m + 1];
	const S3DAgalIn *sub = &ins[m + 2];
	if (frc->opcode != AGAL_FRC || frc->dstType != AGAL_REG_TEMP || frc->dstIndex != acc ||
		frc->dstMask != 0xF || frc->srcType[0] != AGAL_REG_TEMP || frc->srcIndex[0] != acc) {
		return false;
	}
	if (sub->opcode != AGAL_SUB || sub->dstMask != 0xF || sub->srcType[0] != AGAL_REG_TEMP ||
		sub->srcIndex[0] != acc || sub->srcType[1] != AGAL_REG_TEMP) {
		return false;
	}
	if (proj) {
		if (sub->dstType != AGAL_REG_OUTPUT || sub->dstIndex != 0) {
			return false;
		}
	} else if (sub->dstType != AGAL_REG_TEMP || sub->dstIndex != acc) {
		return false;
	}
	if (yzm->opcode != AGAL_MUL || yzm->dstType != AGAL_REG_TEMP || yzm->dstIndex != sub->srcIndex[1] ||
		yzm->dstIndex == acc || yzm->dstMask != 0xF || yzm->srcType[1] != AGAL_REG_CONSTANT) {
		return false;
	}
	int biasReg = yzm->srcIndex[1];
	if (yzm->srcType[0] != AGAL_REG_TEMP || yzm->srcIndex[0] != acc) {
		return false;
	}
	uint8_t ysw = yzm->srcSwz[0];
	if ((ysw & 3u) != 1u || ((ysw >> 2) & 3u) != 2u || ((ysw >> 4) & 3u) != 3u || ((ysw >> 6) & 3u) != 3u) {
		return false;
	}
	/* scale mul: acc = fcScale(comp z) * z */
	if (scale->opcode != AGAL_MUL || scale->dstType != AGAL_REG_TEMP || scale->dstIndex != acc ||
		scale->dstMask != 0xF) {
		return false;
	}
	int scaleReg = -1, zSrc = 1;
	if (scale->srcType[1] == AGAL_REG_CONSTANT) {
		scaleReg = scale->srcIndex[1];
		zSrc = 0;
	} else if (scale->srcType[0] == AGAL_REG_CONSTANT) {
		scaleReg = scale->srcIndex[0];
		zSrc = 1;
	} else {
		return false;
	}
	uint8_t zsw = scale->srcSwz[zSrc];
	if ((zsw & 3u) != 2u || ((zsw >> 2) & 3u) != 2u || ((zsw >> 4) & 3u) != 2u || ((zsw >> 6) & 3u) != 2u) {
		return false;
	}
	int vary = -1;
	if (proj) {
		/* ins[0]: div d, v, v.wwww */
		const S3DAgalIn *dv = &ins[0];
		dreg = scale->srcType[zSrc] == AGAL_REG_TEMP ? scale->srcIndex[zSrc] : -1;
		if (scale->srcType[zSrc] != AGAL_REG_TEMP || dreg == acc) {
			return false;
		}
		if (dv->opcode != AGAL_DIV || dv->dstType != AGAL_REG_TEMP || dv->dstIndex != dreg ||
			dv->dstMask != 0xF || dv->srcType[0] != AGAL_REG_VARYING ||
			dv->srcType[1] != AGAL_REG_VARYING || dv->srcIndex[1] != dv->srcIndex[0] ||
			((dv->srcSwz[1] & 3u) != 3u || ((dv->srcSwz[1] >> 2) & 3u) != 3u ||
			 ((dv->srcSwz[1] >> 4) & 3u) != 3u || ((dv->srcSwz[1] >> 6) & 3u) != 3u)) {
			return false;
		}
		vary = dv->srcIndex[0];
	} else {
		if (scale->srcType[zSrc] != AGAL_REG_VARYING) {
			return false;
		}
		vary = scale->srcIndex[zSrc];
	}
	fp->hasTex = false;
	fp->depthPack = true;
	fp->depthProj = proj;
	fp->depthScaleReg = (uint8_t)scaleReg;
	fp->depthBiasReg = (uint8_t)biasReg;
	fp->texVary = (uint8_t)(vary < 8 ? vary : 0);
	return true;
}

/* Away3D FogMethod appends this tail to the material's fragment shader:
 *   sub  ftT.w, vFog.z, fcD.x      ; clip z - minDistance
 *   mul  ftT.w, ftT.w, fcD.y       ; * 1/(maxDistance - minDistance)
 *   sat  ftT.w, ftT.w
 *   sub  ftU, fcC, ftCol           ; fogColor - colour
 *   mul  ftU, ftU, ftT.w
 *   add  ftCol, ftCol, ftU         ; colour + (fogColor - colour) * ratio
 * The hardware fog unit replaces the last four instructions (it blends the TEV output towards
 * FOG_COLOR with the LUT visibility), so only the two constants and the varying are kept. */
static void s3d_detect_fog(S3DFragPlan *fp, const S3DAgalIn *ins, int n)
{
	for (int k = 2; k + 4 < n; k++) {
		const S3DAgalIn *sat = &ins[k];
		if (sat->opcode != AGAL_SAT || sat->dstType != AGAL_REG_TEMP || sat->dstMask != 0x8) {
			continue;
		}
		const S3DAgalIn *m = &ins[k - 1];
		const S3DAgalIn *s = &ins[k - 2];
		if (s->opcode != AGAL_SUB || m->opcode != AGAL_MUL ||
			s->dstType != AGAL_REG_TEMP || s->dstIndex != sat->dstIndex || s->dstMask != 0x8 ||
			m->dstType != AGAL_REG_TEMP || m->dstIndex != sat->dstIndex || m->dstMask != 0x8) {
			continue;
		}
		int dReg = -1;
		if (s->srcType[0] == AGAL_REG_VARYING && s->srcType[1] == AGAL_REG_CONSTANT) {
			dReg = s->srcIndex[1];
		}
		if (dReg < 0) {
			continue;
		}
		bool mulOk = (m->srcType[1] == AGAL_REG_CONSTANT && m->srcIndex[1] == dReg &&
			m->srcType[0] == AGAL_REG_TEMP && m->srcIndex[0] == sat->dstIndex) ||
			(m->srcType[0] == AGAL_REG_CONSTANT && m->srcIndex[0] == dReg &&
			m->srcType[1] == AGAL_REG_TEMP && m->srcIndex[1] == sat->dstIndex);
		if (!mulOk) {
			continue;
		}
		/* sub ftU, fcC, ftCol */
		const S3DAgalIn *sub = &ins[k + 1];
		if (sub->opcode != AGAL_SUB || sub->dstType != AGAL_REG_TEMP || (sub->dstMask & 0xEu) != 0xEu) {
			continue;
		}
		int cReg = -1, colReg = -1;
		if (sub->srcType[0] == AGAL_REG_CONSTANT && sub->srcType[1] == AGAL_REG_TEMP) {
			cReg = sub->srcIndex[0];
			colReg = sub->srcIndex[1];
		} else if (sub->srcType[1] == AGAL_REG_CONSTANT && sub->srcType[0] == AGAL_REG_TEMP) {
			cReg = sub->srcIndex[1];
			colReg = sub->srcIndex[0];
		}
		if (cReg < 0 || cReg == dReg) {
			continue;
		}
		/* mul ftU, ftU, ftT.w */
		const S3DAgalIn *mul = &ins[k + 2];
		if (mul->opcode != AGAL_MUL || mul->dstType != AGAL_REG_TEMP || mul->dstIndex != sub->dstIndex ||
			(mul->dstMask & 0xEu) != 0xEu || mul->srcType[0] != AGAL_REG_TEMP || mul->srcType[1] != AGAL_REG_TEMP) {
			continue;
		}
		bool mulSrc = (mul->srcIndex[0] == sub->dstIndex && mul->srcIndex[1] == sat->dstIndex) ||
			(mul->srcIndex[1] == sub->dstIndex && mul->srcIndex[0] == sat->dstIndex);
		if (!mulSrc) {
			continue;
		}
		/* add ftCol, ftCol, ftU */
		const S3DAgalIn *add = &ins[k + 3];
		if (add->opcode != AGAL_ADD || add->dstType != AGAL_REG_TEMP || add->dstIndex != colReg ||
			(add->dstMask & 0xEu) != 0xEu || add->srcType[0] != AGAL_REG_TEMP || add->srcType[1] != AGAL_REG_TEMP) {
			continue;
		}
		bool addSrc = (add->srcIndex[0] == colReg && add->srcIndex[1] == sub->dstIndex) ||
			(add->srcIndex[1] == colReg && add->srcIndex[0] == sub->dstIndex);
		if (!addSrc) {
			continue;
		}
		fp->hasFog = true;
		fp->fogColorReg = (uint8_t)cReg;
		fp->fogDataReg = (uint8_t)dReg;
		return;
	}
}

static void s3d_analyze_fsh(As3Bytes *bytes, S3DFragPlan *fp)
{
	memset(fp, 0, sizeof *fp);
	fp->litNormalVary = 0xFFu;
	fp->litViewVary = 0xFFu;
	fp->litSpecGlossReg = 0xFFu;
	fp->litSpecMatReg = 0xFFu;
	fp->envNormVary = 0xFFu;
	fp->envViewVary = 0xFFu;
	if (bytes == NULL || bytes->data == NULL || bytes->length < 7) {
		return;
	}
	bool isFrag = false;
	int n = s3d_decode_agal((const uint8_t *)bytes->data, (int)bytes->length, s3dFragIns, 256, &isFrag);
	if (n <= 0 || !isFrag) {
		return;
	}
	const S3DAgalIn *ins = s3dFragIns;
	if (s3d_detect_tint(fp, ins, n) || s3d_detect_color_matrix(fp, ins, n)) {
		return;
	}
	if (s3d_detect_terrain(fp, ins, n)) {
		return;
	}
	if (s3d_detect_blur(fp, ins, n)) {
		return;
	}
	if (s3d_detect_tex2_dot(fp, ins, n)) {
		return;
	}
	if (s3d_detect_bright_pass(fp, ins, n)) {
		return;
	}
	if (s3d_detect_unpremul(fp, ins, n)) {
		return;
	}
	if (s3d_detect_zfade(fp, ins, n)) {
		return;
	}
	if (s3d_detect_depthpack(fp, ins, n)) {
		return;
	}
	int bestTex = -1;
	int flatMovConst = -1;
	int validIdx[4];
	int validCount = 0;
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *in = &ins[i];
		if (in->opcode == AGAL_TEX) {
			/* Skip normal maps (unpacked via sub.xyz dst, dst, fc, or nrm; follow add for dual-layer
			 * water normal maps), depth unpack (dp4 + fc), and specular/gloss maps (pow or mul->.w).
			 * Ignore alpha-cutout sub.w (mask == 0x8) so cutout diffuse textures stay selected. */
			bool isHelper = false;
			uint8_t curT = in->dstType, curI = in->dstIndex;
			for (int j = i + 1; j < n && j <= i + 8; j++) {
				const S3DAgalIn *nx = &ins[j];
				if (nx->hasDest && nx->dstType == curT && nx->dstIndex == curI &&
					nx->opcode == AGAL_TEX) {
					break; /* register overwritten by another tex */
				}
				bool readsDst = (nx->srcType[0] == curT && nx->srcIndex[0] == curI) ||
					(nx->srcType[1] == curT && nx->srcIndex[1] == curI);
				if (readsDst) {
					if ((nx->opcode == AGAL_ADD || (nx->opcode == AGAL_MUL &&
						nx->dstType == curT && nx->dstIndex == curI && nx->dstMask != 0x8)) &&
						nx->hasDest && nx->dstType == AGAL_REG_TEMP) {
						curT = nx->dstType;
						curI = nx->dstIndex;
						continue;
					}
					if (nx->opcode == AGAL_NRM ||
						(nx->opcode == AGAL_DP4 && (nx->srcType[0] == AGAL_REG_CONSTANT || nx->srcType[1] == AGAL_REG_CONSTANT)) ||
						(nx->opcode == AGAL_SUB && nx->dstMask == 0x7u &&
						nx->srcType[0] == curT && nx->srcIndex[0] == curI &&
						nx->srcType[1] == AGAL_REG_CONSTANT)) {
						isHelper = true;
						break;
					}
				}
			}
			for (int j = i + 1; !isHelper && j < n; j++) {
				const S3DAgalIn *nx = &ins[j];
				if (nx->hasDest && nx->dstType == in->dstType && nx->dstIndex == in->dstIndex &&
					nx->opcode == AGAL_TEX) {
					break;
				}
				bool readsDst = (nx->srcType[0] == in->dstType && nx->srcIndex[0] == in->dstIndex) ||
					(nx->srcType[1] == in->dstType && nx->srcIndex[1] == in->dstIndex);
				if (readsDst && (nx->opcode == AGAL_POW ||
					(nx->opcode == AGAL_MUL && (nx->srcType[0] == AGAL_REG_CONSTANT || nx->srcType[1] == AGAL_REG_CONSTANT) &&
					nx->dstType == in->dstType && nx->dstIndex == in->dstIndex && nx->dstMask == 0x8))) {
					isHelper = true;
					break;
				}
			}
			if (!isHelper) {
				/* Prefer direct varying-UV samples (real albedo/diffuse textures) over temp-indexed
				 * lookup tables (GradientDiffuseMethod, CelDiffuseMethod, shadow maps, etc.). */
				if (bestTex < 0 ||
					(ins[bestTex].srcType[0] != AGAL_REG_VARYING && in->srcType[0] == AGAL_REG_VARYING)) {
					bestTex = i;
				}
				if (validCount < 4) {
					validIdx[validCount++] = i;
				}
			}
		} else if (in->opcode == AGAL_KIL) {
			fp->hasKil = true;
			/* Away3D cutout: sub ftX.w, ftX, fcK.x ; kil ftX -> keep fcK.x as threshold */
			if (i > 0 && !fp->hasKilConst) {
				const S3DAgalIn *pv = &ins[i - 1];
				int kilReg = in->srcIndex[0];
				uint8_t kilType = in->srcType[0];
				if (pv->opcode == AGAL_SUB && pv->dstType == kilType && pv->dstIndex == kilReg) {
					for (int s = 0; s < 2; s++) {
						if (pv->srcType[s] == AGAL_REG_CONSTANT) {
							fp->hasKilConst = true;
							fp->kilConstReg = pv->srcIndex[s];
							fp->kilConstComp = (uint8_t)(pv->srcSwz[s] & 3u);
							break;
						}
					}
				}
			}
		} else if (!fp->hasTex && in->opcode == AGAL_MOV && in->dstMask == 0x8 &&
			in->srcType[0] == AGAL_REG_CONSTANT && i > 0) {
			/* Away3D BasicDiffuseMethod untextured lit material:
			 *   mul target.xyz, fcD, target
			 *   mov target.w, fcD.w
			 * Works regardless of shader length (n > 4). */
			const S3DAgalIn *prev = &ins[i - 1];
			bool prevIsMul = (prev->opcode == AGAL_MUL && prev->dstMask == 0x7 &&
				prev->dstType == in->dstType && prev->dstIndex == in->dstIndex);
			if (prevIsMul &&
				((prev->srcType[0] == AGAL_REG_CONSTANT && prev->srcIndex[0] == in->srcIndex[0] &&
				  prev->srcType[1] == in->dstType && prev->srcIndex[1] == in->dstIndex) ||
				 (prev->srcType[1] == AGAL_REG_CONSTANT && prev->srcIndex[1] == in->srcIndex[0] &&
				  prev->srcType[0] == in->dstType && prev->srcIndex[0] == in->dstIndex))) {
				fp->hasConstMul = true;
				fp->constReg = in->srcIndex[0];
			}
		} else if (n <= 4 && in->opcode == AGAL_MOV &&
			in->srcType[0] == AGAL_REG_CONSTANT) {
			/* Flat ColorMaterial: defer until after the loop so a texture op later in the shader
			 * does not get modulated by an ambient constant (e.g. mov ft0, fc0; tex ft1, v0, fs0). */
			flatMovConst = (int)in->srcIndex[0];
		} else if (n <= 4 && in->opcode == AGAL_MUL && (in->dstMask & 0x7u) != 0 && !fp->hasConstMul) {
			/* Only treat constant multiply as albedo tint in simple fragment shaders (<= 4 ops);
			 * multi-stage lighting shaders (SuperShaderPass) use fc0 for unpack/specular scalars. */
			if (in->srcType[1] == AGAL_REG_CONSTANT) {
				fp->hasConstMul = true;
				fp->constReg = in->srcIndex[1];
			} else if (in->srcType[0] == AGAL_REG_CONSTANT) {
				fp->hasConstMul = true;
				fp->constReg = in->srcIndex[0];
			}
		}
	}
	/* Compact dual-texture channel combine (e.g. anaglyph screen blend: mul ft0,fcA; mul ft1,fcB;
	 * 1 - (1-ft0)*(1-ft1) -> oc, or additive ft0*fcA + ft1*fcB -> oc). */
	if (validCount == 2 && n <= 12) {
		const S3DAgalIn *t0 = &ins[validIdx[0]];
		const S3DAgalIn *t1 = &ins[validIdx[1]];
		bool cube0 = (((t0->sampFlags >> 12) & 0xFu) == 1u);
		bool cube1 = (((t1->sampFlags >> 12) & 0xFu) == 1u);
		if (!cube0 && !cube1 && t0->srcType[0] == AGAL_REG_VARYING && t1->srcType[0] == AGAL_REG_VARYING &&
			t0->srcIndex[0] == t1->srcIndex[0]) {
			bool hasMul0 = false, hasMul1 = false, hasSubConst = false, hasAdd = false, directMul = false;
			uint8_t c0 = 0, c1 = 0;
			for (int i = 0; i < n; i++) {
				const S3DAgalIn *op = &ins[i];
				if (op->opcode == AGAL_MUL) {
					bool r0 = (op->srcType[0] == t0->dstType && op->srcIndex[0] == t0->dstIndex) ||
						(op->srcType[1] == t0->dstType && op->srcIndex[1] == t0->dstIndex);
					bool r1 = (op->srcType[0] == t1->dstType && op->srcIndex[0] == t1->dstIndex) ||
						(op->srcType[1] == t1->dstType && op->srcIndex[1] == t1->dstIndex);
					if (r0 && r1) {
						directMul = true;
					} else if (r0 && ((op->srcType[0] == AGAL_REG_CONSTANT && op->srcType[0] != t0->dstType) ||
						(op->srcType[1] == AGAL_REG_CONSTANT))) {
						if (!hasMul0 && (op->srcType[0] == AGAL_REG_CONSTANT || op->srcType[1] == AGAL_REG_CONSTANT)) {
							hasMul0 = true;
							c0 = op->srcType[0] == AGAL_REG_CONSTANT ? op->srcIndex[0] : op->srcIndex[1];
						}
					} else if (r1 && (op->srcType[0] == AGAL_REG_CONSTANT || op->srcType[1] == AGAL_REG_CONSTANT)) {
						if (!hasMul1) {
							hasMul1 = true;
							c1 = op->srcType[0] == AGAL_REG_CONSTANT ? op->srcIndex[0] : op->srcIndex[1];
						}
					}
				} else if (op->opcode == AGAL_SUB && op->srcType[0] == AGAL_REG_CONSTANT) {
					hasSubConst = true;
				} else if (op->opcode == AGAL_ADD) {
					hasAdd = true;
				}
			}
			if (directMul && !hasAdd && !hasSubConst) {
				fp->hasTex = true;
				fp->hasTex2 = true;
				fp->tex2Mul = true;
				fp->sampler = t0->srcIndex[1];
				fp->sampler2 = t1->srcIndex[1];
				fp->texVary = t0->srcIndex[0];
				fp->sampFlags = t0->sampFlags;
				fp->sampFlags2 = t1->sampFlags;
				return;
			}
			if (hasMul0 && hasMul1 && (hasSubConst || hasAdd)) {
				fp->hasTex = true;
				fp->hasTex2 = true;
				fp->tex2Screen = hasSubConst;
				fp->hasConstMul = true;
				fp->sampler = t0->srcIndex[1];
				fp->sampler2 = t1->srcIndex[1];
				fp->texVary = t0->srcIndex[0];
				fp->sampFlags = t0->sampFlags;
				fp->sampFlags2 = t1->sampFlags;
				fp->constReg = c0;
				fp->constReg2 = c1;
				return;
			}
		}
	}
	if (s3d_detect_tev_chain(fp, ins, n)) {
		return;
	}
	int pick = bestTex;
	if (pick >= 0) {
		const S3DAgalIn *in = &ins[pick];
		fp->hasTex = true;
		fp->sampler = in->srcIndex[1];
		fp->texVary = (in->srcType[0] == AGAL_REG_VARYING && in->srcIndex[0] < 8) ? in->srcIndex[0] : 0;
		fp->sampFlags = in->sampFlags;
		fp->isCube = (((in->sampFlags >> 12) & 0xFu) == 1u);
		if (fp->isCube && in->srcType[0] == AGAL_REG_TEMP) {
			/* Detect Away3D EnvMapMethod / FresnelEnvMapMethod reflection vector:
			 *   dp3 t.w, viewDir, normal ; add t.w, t.w, t.w ; mul t.xyz, normal, t.w
			 *   sub t.xyz, t, viewDir (or sub t, viewDir, t ; neg t) ; tex t, t, fs <cube>
			 * When both varyings trace cleanly, compute R = 2*dot(N,V)*N - V in the vertex shader
			 * and sample the hardware cubemap (S3DRttCube / GPU_TEX_CUBE_MAP) directly. */
			uint8_t tIdx = in->srcIndex[0];
			int k = pick - 1;
			if (k >= 0 && ins[k].opcode == AGAL_NEG && ins[k].dstType == AGAL_REG_TEMP && ins[k].dstIndex == tIdx) {
				k--;
			}
			bool foundRefl = false;
			if (k >= 3 && ins[k].opcode == AGAL_SUB && ins[k].dstType == AGAL_REG_TEMP && ins[k].dstIndex == tIdx &&
				ins[k - 1].opcode == AGAL_MUL && ins[k - 1].dstType == AGAL_REG_TEMP && ins[k - 1].dstIndex == tIdx) {
				const S3DAgalIn *subOp = &ins[k];
				const S3DAgalIn *mulOp = &ins[k - 1];
				int vSlot = (subOp->srcType[0] == AGAL_REG_TEMP && subOp->srcIndex[0] == tIdx) ? 1 :
					(subOp->srcType[1] == AGAL_REG_TEMP && subOp->srcIndex[1] == tIdx) ? 0 : -1;
				int nSlot = (mulOp->srcType[0] == AGAL_REG_TEMP && mulOp->srcIndex[0] == tIdx) ? 1 :
					(mulOp->srcType[1] == AGAL_REG_TEMP && mulOp->srcIndex[1] == tIdx) ? 0 : -1;
				if (vSlot >= 0 && nSlot >= 0) {
					int nVary = s3d_lit_find_vary(ins, k - 1, mulOp->srcType[nSlot], mulOp->srcIndex[nSlot], 4);
					int vVary = s3d_lit_find_vary(ins, k, subOp->srcType[vSlot], subOp->srcIndex[vSlot], 4);
					if (nVary >= 0 && nVary < 8 && vVary >= 0 && vVary < 8 && nVary != vVary) {
						fp->envReflect = true;
						fp->envNormVary = (uint8_t)nVary;
						fp->envViewVary = (uint8_t)vVary;
						fp->hasConstMul = false;
						foundRefl = true;
					}
				}
			}
			if (!foundRefl) {
				/* ADAPTATION: non-skybox cubemap lookup whose normal/view cannot be traced to varyings
				 * (e.g. tangent-space normal-mapped reflection) falls back to projective 2D reflection UV. */
				fp->projTex = true;
			}
		} else if (!fp->isCube && in->srcType[0] == AGAL_REG_TEMP) {
			/* Detect projective screen-space texture lookup (e.g. PlanarReflectionMethod):
			 *   div ft, vProj, vProj.w ; mul ; add ; tex ft, ft, fs */
			for (int k = pick - 1; k >= 0 && k >= pick - 10; k--) {
				const S3DAgalIn *dv = &ins[k];
				if (dv->opcode == AGAL_DIV &&
					dv->srcType[0] == AGAL_REG_VARYING &&
					dv->srcType[1] == AGAL_REG_VARYING &&
					dv->srcIndex[0] == dv->srcIndex[1] &&
					dv->srcSwz[1] == 0xFFu) {
					fp->projTex = true;
					break;
				}
			}
		}
	} else if (!fp->hasConstMul && flatMovConst >= 0) {
		fp->hasConstMul = true;
		fp->constReg = (uint8_t)flatMovConst;
	}
	if (pick >= 0 && !fp->hasTex2) {
		s3d_detect_lit(fp, ins, n, pick);
	}
	s3d_detect_fog(fp, ins, n);
}

/* ---- Stage3D linear texture cache (straight RGBA8, Morton swizzled) ---------------------- */

typedef struct {
	bool used;
	bool isCube;
	uintptr_t key;
	uint32_t gen;
	uint32_t serial; /* BitmapData serial: a new BitmapData can reuse a freed address with gen 0 */
	int w, h;
	uint32_t lastFrame;
	C3D_Tex tex;
	C3D_TexCube cube;
	bool linear;
	uint8_t wrapMode; /* sampler flags bits 20..21: 0 clamp, 1 repeat both, 2 clamp U/repeat V, 3 repeat U/clamp V */
	uint8_t gpuFmt;   /* GPU_TEXCOLOR of the stored texture (RGBA8, RGB565, RGBA4) */
	bool mip;         /* texture owns a generated mip chain */
	uint8_t mipFilter; /* sampler flags bits 24..27: 0 none, 1 nearest, 2 linear */
	bool solid;
} S3DTex;

static S3DTex s3dTexCache[S3D_MAX_TEX];

static inline bool s3d_wrap_u(uint32_t mode) { return mode == 1u || mode == 3u; }
static inline bool s3d_wrap_v(uint32_t mode) { return mode == 1u || mode == 2u; }

static inline uint32_t s3d_morton_xy(uint32_t x, uint32_t y)
{
	return ((x & 1u) << 0) | ((y & 1u) << 1) |
		((x & 2u) << 1) | ((y & 2u) << 2) |
		((x & 4u) << 2) | ((y & 4u) << 3);
}

static inline uint16_t s3d_pack16(uint32_t r, uint32_t g, uint32_t b, uint32_t a, GPU_TEXCOLOR fmt)
{
	if (fmt == GPU_RGB565) {
		return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
	}
	return (uint16_t)(((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4));
}

static GPU_TEXCOLOR s3d_gpu_format(const BitmapData *bd)
{
	if (bd != NULL && bd->stage3dFormat == 1) {
		return GPU_RGB565;
	}
	if (bd != NULL && bd->stage3dFormat == 2) {
		return GPU_RGBA4;
	}
	return GPU_RGBA8;
}

static void s3d_upload_face_rect(u8 *dst, int tw, int th, const BitmapData *bd, GPU_TEXCOLOR fmt,
	int tx0, int tx1, int ty0, int ty1)
{
	bool wide = fmt == GPU_RGBA8;
	int sw = bd->width, sh = bd->height;
	int stride = sw;
	const uint32_t *src = bd->pixels;
	if (src == NULL && bd->viewPixels != NULL && !bd->viewPacked) {
		stride = bd->viewStride;
		src = bd->viewPixels + bd->viewY * stride + bd->viewX;
	}
	if (src == NULL || sw < 1 || sh < 1) {
		return;
	}
	if (tx0 < 0) { tx0 = 0; }
	if (ty0 < 0) { ty0 = 0; }
	if (tx1 > tw) { tx1 = tw; }
	if (ty1 > th) { ty1 = th; }
	int tilesX = tw >> 3;
	uint32_t *d32 = (uint32_t *)dst;
	uint16_t *d16 = (uint16_t *)dst;
	for (int ty = ty0; ty < ty1; ty++) {
		int sy = (int)((int64_t)(th - 1 - ty) * sh / th);
		const uint32_t *srow = src + sy * stride;
		int tileY = (ty >> 3) * tilesX;
		int ly = ty & 7;
		for (int tx = tx0; tx < tx1; tx++) {
			int sx = (int)((int64_t)tx * sw / tw);
			uint32_t c = srow[sx];
			uint32_t r = (c >> 16) & 255u, g = (c >> 8) & 255u, b = c & 255u, a = (c >> 24) & 255u;
			uint32_t idx = (uint32_t)((tileY + (tx >> 3)) << 6) | s3d_morton_xy((uint32_t)(tx & 7), (uint32_t)ly);
			if (wide) {
				d32[idx] = (r << 24) | (g << 16) | (b << 8) | a;
			} else {
				d16[idx] = s3d_pack16(r, g, b, a, fmt);
			}
		}
	}
}

static void s3d_upload_face(u8 *dst, int tw, int th, const BitmapData *bd, GPU_TEXCOLOR fmt)
{
	if (bd->solid && bd->pixels == NULL) {
		bool wide = fmt == GPU_RGBA8;
		uint32_t c = bd->transparent ? bd->solidColor : (bd->solidColor | 0xFF000000u);
		uint32_t r = (c >> 16) & 255u, g = (c >> 8) & 255u, b = c & 255u, a = (c >> 24) & 255u;
		int count = tw * th;
		if (wide) {
			uint32_t px = (r << 24) | (g << 16) | (b << 8) | a;
			uint32_t *d32 = (uint32_t *)dst;
			for (int i = 0; i < count; i++) {
				d32[i] = px;
			}
		} else {
			uint16_t px = s3d_pack16(r, g, b, a, fmt);
			uint16_t *d16 = (uint16_t *)dst;
			for (int i = 0; i < count; i++) {
				d16[i] = px;
			}
		}
		return;
	}
	s3d_upload_face_rect(dst, tw, th, bd, fmt, 0, tw, 0, th);
}

/* Only the 8x8 tiles whose sampled source pixels intersect the recorded dirty rectangle. */
static void s3d_upload_dirty_rect(u8 *dst, int tw, int th, BitmapData *bd, GPU_TEXCOLOR fmt)
{
	if (!bd->texDirtyValid || bd->texDirtyW <= 0 || bd->texDirtyH <= 0 ||
		(bd->solid && bd->pixels == NULL)) {
		s3d_upload_face(dst, tw, th, bd, fmt);
		return;
	}
	static bool dirtyNoted;
	if (!dirtyNoted) {
		dirtyNoted = true;
		pica_note("Stage3D PICA: partial dirty-rect texture upload");
	}
	int sw = bd->width, sh = bd->height;
	int dx0 = bd->texDirtyX, dy0 = bd->texDirtyY;
	int dx1 = dx0 + bd->texDirtyW, dy1 = dy0 + bd->texDirtyH;
	int tx0 = tw, tx1 = 0, ty0 = th, ty1 = 0;
	for (int tx = 0; tx < tw; tx++) {
		int sx = (int)((int64_t)tx * sw / tw);
		if (sx >= dx0 && sx < dx1) {
			if (tx < tx0) { tx0 = tx; }
			if (tx + 1 > tx1) { tx1 = tx + 1; }
		}
	}
	for (int ty = 0; ty < th; ty++) {
		int sy = (int)((int64_t)(th - 1 - ty) * sh / th);
		if (sy >= dy0 && sy < dy1) {
			if (ty < ty0) { ty0 = ty; }
			if (ty + 1 > ty1) { ty1 = ty + 1; }
		}
	}
	if (tx1 <= tx0 || ty1 <= ty0) {
		return;
	}
	tx0 &= ~7;
	ty0 &= ~7;
	tx1 = (tx1 + 7) & ~7;
	ty1 = (ty1 + 7) & ~7;
	if (tx1 > tw) { tx1 = tw; }
	if (ty1 > th) { ty1 = th; }
	s3d_upload_face_rect(dst, tw, th, bd, fmt, tx0, tx1, ty0, ty1);
}

/* Build-time pre-swizzled RGBA8 texture companion (<embed>.swz, written by tools/port.py when
 * port.json 3ds.swizzle_textures is on): its tiled words are copied straight into the texture
 * allocation, skipping the per-frame CPU swizzle and the unpacked RGBA8 upload. */
static bool s3d_load_swz(C3D_Tex *tex, const BitmapData *bd, int tw, int th, bool wantMip)
{
	if (bd->embedName == NULL || bd->gen != bd->embedGen) {
		return false;
	}
	char path[512];
	as3_embed_path(path, sizeof path, bd->embedName, ".swz");
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return false;
	}
	uint8_t hdr[16];
	if (fread(hdr, 1, 16, f) != 16 || memcmp(hdr, "S3T1", 4) != 0) {
		fclose(f);
		return false;
	}
	int fw = (int)hdr[4] | ((int)hdr[5] << 8);
	int fh = (int)hdr[6] | ((int)hdr[7] << 8);
	int fileLevels = (int)hdr[9]; /* hdr[8] is the format tag (0 = RGBA8) */
	if (fw != tw || fh != th || hdr[8] != 0) {
		fclose(f);
		return false;
	}
	size_t n = (size_t)tw * (size_t)th * 4u;
	if (tex->size < n) {
		fclose(f);
		return false;
	}
	if (wantMip) {
		if (tex->maxLevel <= 0 || fileLevels != (int)tex->maxLevel + 1) {
			fclose(f);
			return false;
		}
		n = C3D_TexCalcTotalSize(tex->size, tex->maxLevel);
	}
	size_t got = fread(tex->data, 1, n, f);
	fclose(f);
	if (got != n) {
		return false;
	}
	static bool noted, notedMip;
	if (wantMip) {
		if (!notedMip) {
			notedMip = true;
			pica_note("Stage3D PICA: build-time pre-swizzled texture + mip chain loaded from romfs");
		}
	} else if (!noted) {
		noted = true;
		pica_note("Stage3D PICA: build-time pre-swizzled texture loaded from romfs");
	}
	return true;
}

/* Room in linear memory: of the textures nobody drew for `idle` frames (2 or more: the GPU may still read the last one's) the
   longest unused goes. false: there is none. It comes back from its BitmapData when it is drawn again. Nothing took them out
   before, dispose() included: the first two scenes of Samorost 1 filled the 12 MB of a 64 MB console, and the fifth was out
   of memory (2026-12-22) */
static bool s3d_tex_drop(uint32_t idle)
{
	int old = -1;
	for (int i = 0; i < S3D_MAX_TEX; i++) {
		const S3DTex *e = &s3dTexCache[i];
		if (e->used && renderFrame - e->lastFrame >= idle && (old < 0 || renderFrame - e->lastFrame > renderFrame - s3dTexCache[old].lastFrame)) {
			old = i;
		}
	}
	if (old < 0) {
		return false;
	}
	C3D_TexDelete(&s3dTexCache[old].tex);
	memset(&s3dTexCache[old], 0, sizeof s3dTexCache[old]);
	return true;
}

static void s3d_tex_room(size_t bytes, uint32_t idle)
{
	while (linearSpaceFree() < bytes && s3d_tex_drop(idle)) {
	}
}

/* A picture kept as ETC1 blocks (BitmapData.etc): the GPU's own format, with the mip levels its file has. ADAPTATION: they
   are used whatever filter the program names: its picture is made for a larger screen, and without them every pixel here
   picks a few of the many it stands for (Samorost 1: 950 pixels of stage on 304). NULL: not one of these, or no room */
static C3D_Tex *s3d_get_tex_etc(BitmapData *bd, bool linear, uint32_t wrapMode)
{
	int w = bd->width, h = bd->height, first = 0;
	if (bd->etc == NULL || w < 8 || h < 8 || (w & (w - 1)) != 0 || (h & (h - 1)) != 0) {
		return NULL;
	}
	int slot = -1;
	uint32_t oldest = 0xFFFFFFFFu;
	for (int i = 0; i < S3D_MAX_TEX; i++) {
		S3DTex *e = &s3dTexCache[i];
		if (e->used && !e->isCube && e->key == (uintptr_t)bd) {
			if (e->serial == bd->serial && e->gen == bd->gen && e->w == w && e->h == h) {
				if (e->linear != linear || e->wrapMode != (uint8_t)wrapMode) {
					slot = i;
					break;
				}
				e->lastFrame = renderFrame;
				return &e->tex;
			}
			C3D_TexDelete(&e->tex);
			memset(e, 0, sizeof *e);
		}
	}
	S3DTex *e;
	if (slot < 0) {
		for (int i = 0; i < S3D_MAX_TEX; i++) {
			if (!s3dTexCache[i].used) {
				slot = i;
				break;
			}
			if (s3dTexCache[i].lastFrame < oldest) {
				oldest = s3dTexCache[i].lastFrame;
				slot = i;
			}
		}
		e = &s3dTexCache[slot];
		if (e->used) {
			C3D_TexDelete(&e->tex);
		}
		memset(e, 0, sizeof *e);
		int planes = bd->etcAlpha ? 2 : 1;
		GPU_TEXCOLOR fmt = bd->etcAlpha ? GPU_ETC1A4 : GPU_ETC1;
		size_t skipped = 0;
		bool made = false;
		for (; first < bd->etcLevels && !made; first++) {
			int lw = w >> first, lh = h >> first, levels = bd->etcLevels - first;
			size_t bytes = (size_t)lw * (size_t)lh / 2u * (size_t)planes;
			/* the largest that leaves 1 MB for the frame's vertices and the sounds; the smallest ones may take of that: the
			   way below makes 4 bytes a pixel of the whole picture in the heap */
			size_t spare = levels > 2 ? 1024u * 1024u : 64u * 1024u;
			if (lw <= 1024 && lh <= 1024) {
				s3d_tex_room(bytes + bytes / 3u + spare, 2);
				do {
					made = linearSpaceFree() > bytes + bytes / 3u + spare &&
						C3D_TexInitWithParams(&e->tex, NULL, (C3D_TexInitParams){(u16)lw, (u16)lh, (u8)(levels - 1), fmt, GPU_TEX_2D, false});
				} while (!made && s3d_tex_drop(2)); /* (no hole is large enough) */
			}
			if (!made) {
				skipped += bytes;
				continue;
			}
			const uint8_t *from = bd->etc + skipped;
			for (int l = 0; l < levels && l <= (int)e->tex.maxLevel; l++) {
				size_t plane = (size_t)(lw >> l) * (size_t)(lh >> l) / 2u;
				u32 size;
				Etc1_toPica(C3D_Tex2DGetImagePtr(&e->tex, l, &size), from, planes == 2 ? from + plane : NULL, lw >> l, lh >> l);
				from += plane * (size_t)planes;
			}
		}
		if (!made) {
			return NULL;
		}
		static bool noted;
		if (!noted) {
			noted = true;
			pica_note("Stage3D PICA: ETC1 textures go to the GPU compressed");
		}
		C3D_TexFlush(&e->tex);
	}
	e = &s3dTexCache[slot];
	C3D_TexSetFilter(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
	if (e->tex.maxLevel > 0) {
		C3D_TexSetFilterMipmap(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST);
	}
	C3D_TexSetWrap(&e->tex, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
		s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
	e->used = true;
	e->key = (uintptr_t)bd;
	e->serial = bd->serial;
	e->gen = bd->gen;
	e->w = w;
	e->h = h;
	e->linear = linear;
	e->wrapMode = (uint8_t)wrapMode;
	e->gpuFmt = (uint8_t)(bd->etcAlpha ? GPU_ETC1A4 : GPU_ETC1);
	e->lastFrame = renderFrame;
	return &e->tex;
}

static C3D_Tex *s3d_get_tex2d_lim(BitmapData *bd, bool linear, uint32_t wrapMode, uint32_t mipFilter, int maxSide)
{
	if (bd == NULL || bd->width < 1 || bd->height < 1) {
		return NULL;
	}
	if (bd->etc != NULL) {
		C3D_Tex *kept = s3d_get_tex_etc(bd, linear, wrapMode);
		if (kept != NULL) {
			return kept;
		}
	}
	/* Hot-path lookup for repeated draws sharing an unchanged BitmapData (e.g. 400 instanced
	 * knights): skip BITMAP_READ/SETTLE, pixel materialisation, linearSpaceFree and the two
	 * cache scans when the exact texture/parameters are already in the cache. */
	if (bd->pixels != NULL || bd->viewPixels != NULL || bd->solid) {
		uintptr_t fkey = (uintptr_t)bd;
		GPU_TEXCOLOR fFmt = s3d_gpu_format(bd);
		for (int i = 0; i < S3D_MAX_TEX; i++) {
			S3DTex *fe = &s3dTexCache[i];
			if (fe->used && !fe->isCube && fe->key == fkey && fe->serial == bd->serial && fe->gen == bd->gen &&
				fe->gpuFmt == (uint8_t)fFmt && fe->w == bd->width && fe->h == bd->height &&
				fe->linear == (bool)linear && fe->wrapMode == (uint8_t)wrapMode && fe->mipFilter == (uint8_t)mipFilter) {
				fe->lastFrame = renderFrame;
				return &fe->tex;
			}
		}
	}
	bool isSolidLazy = bd->solid && bd->pixels == NULL;
	bool isUnpackedView = bd->pixels == NULL && bd->viewPixels != NULL && !bd->viewPacked;
	if (!isSolidLazy && !isUnpackedView) {
		BITMAP_READ(bd);
		BITMAP_SETTLE(bd);
		BitmapData_pixelsNow(bd);
		if (bd->pixels == NULL) {
			return NULL;
		}
	}
	bool have = false;
	for (int i = 0; i < S3D_MAX_TEX && !have; i++) {
		have = s3dTexCache[i].used && !s3dTexCache[i].isCube && s3dTexCache[i].key == (uintptr_t)bd;
	}
	if (!have) {
		s3d_tex_room(6u * 1024u * 1024u, 120); /* (with less its picture is made smaller, below) */
	}
	size_t linFree = linearSpaceFree();
	GPU_TEXCOLOR wantFmt = s3d_gpu_format(bd);
	bool wantMip = bd->stage3dMipmap;
	if (wantMip && wantFmt != GPU_RGBA8) {
		wantFmt = GPU_RGBA8; /* citro3d generates the mip chain for RGBA8 only */
	}
	if (wantMip && linFree < 6u * 1024u * 1024u) {
		wantMip = false; /* budget: keep the level-0 texture instead of the +33 % mip chain */
		static bool mipBudgetNoted;
		if (!mipBudgetNoted) {
			mipBudgetNoted = true;
			pica_note("Stage3D PICA: texture mipmap skipped (linear heap below 6 MB)");
		}
	}
	uintptr_t key = (uintptr_t)bd;
	int slot = -1;
	for (int i = 0; i < S3D_MAX_TEX; i++) {
		S3DTex *e = &s3dTexCache[i];
		if (e->used && !e->isCube && e->key == key && e->w == bd->width && e->h == bd->height) {
			if (e->serial != bd->serial) {
				/* The pointer was reused by a new BitmapData: the cached pixels belong to the old one. */
				C3D_TexDelete(&e->tex);
				memset(e, 0, sizeof *e);
				slot = i;
				break;
			}
			if (e->gpuFmt != (uint8_t)wantFmt || e->mip != wantMip) {
				C3D_TexDelete(&e->tex);
				memset(e, 0, sizeof *e);
				slot = i;
				break;
			}
			if (e->gen != bd->gen) {
				if (bd->texDirtyValid && bd->stage3dFormat == (uint8_t)(wantFmt == GPU_RGB565 ? 1 : wantFmt == GPU_RGBA4 ? 2 : 0)) {
					s3d_upload_dirty_rect((u8 *)e->tex.data, e->tex.width, e->tex.height, bd, wantFmt);
					bd->texDirtyValid = false;
				} else {
					s3d_upload_face((u8 *)e->tex.data, e->tex.width, e->tex.height, bd, wantFmt);
					bd->texDirtyValid = false;
				}
				if (wantMip) {
					C3D_TexGenerateMipmap(&e->tex, GPU_TEXFACE_2D);
				}
				C3D_TexFlush(&e->tex);
				e->gen = bd->gen;
			}
			if (e->linear != linear || e->wrapMode != (uint8_t)wrapMode || e->mipFilter != (uint8_t)mipFilter) {
				C3D_TexSetFilter(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(&e->tex, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
					s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
				if (wantMip) {
					C3D_TexSetFilterMipmap(&e->tex, mipFilter >= 2u ? GPU_LINEAR : GPU_NEAREST);
				}
				e->linear = linear;
				e->wrapMode = (uint8_t)wrapMode;
				e->mipFilter = (uint8_t)mipFilter;
			}
			e->lastFrame = renderFrame;
			return &e->tex;
		}
	}
	if (slot < 0) {
		uint32_t oldest = 0xFFFFFFFFu;
		for (int i = 0; i < S3D_MAX_TEX; i++) {
			if (!s3dTexCache[i].used) {
				slot = i;
				break;
			}
			if (s3dTexCache[i].lastFrame < oldest) {
				oldest = s3dTexCache[i].lastFrame;
				slot = i;
			}
		}
		S3DTex *ev = &s3dTexCache[slot];
		if (ev->used) {
			C3D_TexDelete(&ev->tex);
		}
		memset(ev, 0, sizeof *ev);
	}
	S3DTex *e = &s3dTexCache[slot];
	if (linFree < 3u * 1024u * 1024u && maxSide > 128) {
		maxSide = 128;
	} else if (linFree < 6u * 1024u * 1024u && maxSide > 256) {
		maxSide = 256;
	}
	int tw = isSolidLazy ? 8 : pow2(bd->width > maxSide ? maxSide : bd->width, 8);
	int th = isSolidLazy ? 8 : pow2(bd->height > maxSide ? maxSide : bd->height, 8);
	bool inited = false;
	while (!inited) {
		inited = wantMip ? C3D_TexInitMipmap(&e->tex, (u16)tw, (u16)th, wantFmt)
			: C3D_TexInit(&e->tex, (u16)tw, (u16)th, wantFmt);
		if (inited) {
			break;
		}
		if (tw <= 64 && th <= 64) {
			return NULL;
		}
		if (tw > 64) {
			tw >>= 1;
		}
		if (th > 64) {
			th >>= 1;
		}
	}
	bool preSwz = wantFmt == GPU_RGBA8 && !isSolidLazy &&
		s3d_load_swz(&e->tex, bd, tw, th, wantMip);
	if (!preSwz) {
		s3d_upload_face((u8 *)e->tex.data, tw, th, bd, wantFmt);
		if (wantMip) {
			C3D_TexGenerateMipmap(&e->tex, GPU_TEXFACE_2D);
		}
	}
	C3D_TexFlush(&e->tex);
	if (bd->texDirtyValid) {
		bd->texDirtyValid = false;
	}
	C3D_TexSetFilter(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
	if (wantMip) {
		C3D_TexSetFilterMipmap(&e->tex, mipFilter >= 2u ? GPU_LINEAR : GPU_NEAREST);
	}
	C3D_TexSetWrap(&e->tex, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
		s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
	e->used = true;
	e->isCube = false;
	e->key = key;
	e->serial = bd->serial;
	e->gen = bd->gen;
	e->w = bd->width;
	e->h = bd->height;
	e->linear = linear;
	e->wrapMode = (uint8_t)wrapMode;
	e->gpuFmt = (uint8_t)wantFmt;
	e->mip = wantMip;
	e->mipFilter = (uint8_t)mipFilter;
	e->solid = isSolidLazy;
	e->lastFrame = renderFrame;
	return &e->tex;
}

static C3D_Tex *s3d_get_tex2d(BitmapData *bd, bool linear, uint32_t wrapMode, uint32_t mipFilter)
{
	return s3d_get_tex2d_lim(bd, linear, wrapMode, mipFilter, 512);
}

static C3D_Tex *s3d_get_tex_cube(BitmapData *faces[6], bool linear)
{
	if (faces[0] == NULL) {
		return NULL;
	}
	int side = pow2(faces[0]->width > 256 ? 256 : faces[0]->width, 8);
	GPU_TEXCOLOR cubeFmt = s3d_gpu_format(faces[0]);
	uintptr_t key = (uintptr_t)faces[0] ^ 0xCAFEBABEu;
	uint32_t genSum = 0;
	for (int f = 0; f < 6; f++) {
		if (faces[f] != NULL) {
			genSum = genSum * 131u + faces[f]->gen + 1u;
			genSum = genSum * 131u + faces[f]->serial + 1u;
		}
	}
	for (int i = 0; i < S3D_MAX_TEX; i++) {
		S3DTex *e = &s3dTexCache[i];
		if (e->used && e->isCube && e->key == key && e->w == side && e->gpuFmt == (uint8_t)cubeFmt) {
			if (e->gen != genSum) {
				for (int f = 0; f < 6; f++) {
					if (faces[f] != NULL) {
						BITMAP_READ(faces[f]);
						BITMAP_SETTLE(faces[f]);
						BitmapData_pixelsNow(faces[f]);
						if (e->cube.data[f] != NULL) {
							s3d_upload_face((u8 *)e->cube.data[f], side, side, faces[f], cubeFmt);
							GSPGPU_FlushDataCache(e->cube.data[f], (size_t)side * (size_t)side * (cubeFmt == GPU_RGBA8 ? 4u : 2u));
						}
					}
				}
				e->gen = genSum;
			}
			e->lastFrame = renderFrame;
			return &e->tex;
		}
	}
	int slot = -1;
	uint32_t oldest = 0xFFFFFFFFu;
	for (int i = 0; i < S3D_MAX_TEX; i++) {
		if (!s3dTexCache[i].used) {
			slot = i;
			break;
		}
		if (s3dTexCache[i].lastFrame < oldest) {
			oldest = s3dTexCache[i].lastFrame;
			slot = i;
		}
	}
	S3DTex *e = &s3dTexCache[slot];
	if (e->used) {
		C3D_TexDelete(&e->tex);
	}
	memset(e, 0, sizeof *e);
	if (!C3D_TexInitWithParams(&e->tex, &e->cube, (C3D_TexInitParams){(u16)side, (u16)side, 0, cubeFmt, GPU_TEX_CUBE_MAP, false})) {
		return NULL;
	}
	for (int f = 0; f < 6; f++) {
		if (faces[f] != NULL) {
			BITMAP_READ(faces[f]);
			BITMAP_SETTLE(faces[f]);
			BitmapData_pixelsNow(faces[f]);
			if (e->cube.data[f] != NULL) {
				s3d_upload_face((u8 *)e->cube.data[f], side, side, faces[f], cubeFmt);
				GSPGPU_FlushDataCache(e->cube.data[f], (size_t)side * (size_t)side * (cubeFmt == GPU_RGBA8 ? 4u : 2u));
			}
		}
	}
	C3D_TexFlush(&e->tex);
	C3D_TexSetFilter(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
	C3D_TexSetWrap(&e->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	e->used = true;
	e->isCube = true;
	e->key = key;
	e->gen = genSum;
	e->w = e->h = side;
	e->linear = linear;
	e->wrapMode = 0;
	e->gpuFmt = (uint8_t)cubeFmt;
	e->mip = false;
	e->lastFrame = renderFrame;
	return &e->tex;
}

/* ---- Linear-memory vertex/index buffer cache --------------------------------------------- */

extern uint32_t Stage3D_bufferGen; /* bumped by every Stage3D vertex/index upload (stage3d_render.c) */

typedef struct {
	bool used;
	bool isIndex;
	uintptr_t key;
	uint32_t len;
	uint32_t hash;
	uint32_t contentHash; /* ibo: hash without firstIndex/count */
	uint32_t hashGen;     /* Stage3D_bufferGen when hash/contentHash were computed */
	void *data;
	void *alt; /* double-buffer for in-place dynamic VBO updates */
	size_t bytes;
	uint32_t lastFrame;
	uint32_t curBuf;
	uint32_t usedAt[2]; /* renderFrame in which data and alt were last drawn */
} S3DBuf;

static S3DBuf s3dBufs[S3D_MAX_BUFS];
/* Direct-mapped pointer index into s3dBufs: the 512-entry linear scan per attribute slot / index
 * buffer was 7 x 512 x hundreds of draws a frame on 400-mesh demos. A stale entry is verified
 * against used/key/len/hash and simply falls back to the scan. */
#define S3D_BUF_MAP 1024
static uint16_t s3dBufMap[S3D_BUF_MAP]; /* slot + 1; 0 = empty */
static inline uint32_t s3d_buf_map_slot(const void *p)
{
	uintptr_t k = (uintptr_t)p;
	return (uint32_t)(((k >> 4) ^ (k >> 14) ^ (k >> 24)) & (S3D_BUF_MAP - 1u));
}
static void *s3dRetired[S3D_MAX_RETIRED];
static uint32_t s3dRetiredAt[S3D_MAX_RETIRED];

static void s3d_retire(void *ptr)
{
	if (ptr == NULL) {
		return;
	}
	for (int i = 0; i < S3D_MAX_RETIRED; i++) {
		if (s3dRetired[i] == NULL) {
			s3dRetired[i] = ptr;
			s3dRetiredAt[i] = renderFrame;
			return;
		}
	}
	linearFree(ptr);
}

static void s3d_free_retired(void)
{
	for (int i = 0; i < S3D_MAX_RETIRED; i++) {
		if (s3dRetired[i] != NULL && renderFrame - s3dRetiredAt[i] >= 2) {
			linearFree(s3dRetired[i]);
			s3dRetired[i] = NULL;
		}
	}
}

static inline float s3d_list_f(const As3List *l, uint32_t i)
{
	if (l == NULL || i >= l->length) {
		return 0.0f;
	}
	if (l->compact == 2) {
		return (float)((const double *)(const void *)l->items)[i];
	}
	if (l->compact == 5) {
		return ((const float *)(const void *)l->items)[i];
	}
	if (!l->compact) {
		uint64_t v = l->items[i].v;
		if (v >> 51) {
			uint64_t bits = v ^ ANYBOX_FLIP;
			Number n;
			memcpy(&n, &bits, sizeof bits);
			return (float)n;
		}
	}
	return (float)any_to_num(list_item(l, i));
}

static uint32_t s3d_list_hash(const As3List *l)
{
	uint32_t len = l->length;
	uint32_t h = len * 2654435761u;
	uint32_t step = len > 32 ? len / 32 : 1;
	/* hot VBO/IBO cache keys are Vector.<Number> of floats (compact 5) or doubled (2): read the
	 * sampled items straight from the item array instead of a branchy s3d_list_f per sample. */
	if (l->compact == 5 && l->items != NULL) {
		const float *f = (const float *)(const void *)l->items;
		for (uint32_t i = 0; i < len; i += step) {
			uint32_t bits;
			memcpy(&bits, &f[i], 4);
			h = (h ^ bits) * 16777619u;
		}
		return h;
	}
	if (l->compact == 2 && l->items != NULL) {
		const double *d = (const double *)(const void *)l->items;
		for (uint32_t i = 0; i < len; i += step) {
			float f = (float)d[i];
			uint32_t bits;
			memcpy(&bits, &f, 4);
			h = (h ^ bits) * 16777619u;
		}
		return h;
	}
	for (uint32_t i = 0; i < len; i += step) {
		float f = s3d_list_f(l, i);
		uint32_t bits;
		memcpy(&bits, &f, 4);
		h = (h ^ bits) * 16777619u;
	}
	return h;
}

static inline void s3d_copy_floats(float *dst, const As3List *l)
{
	uint32_t len = l->length;
	if (l->compact == 5) {
		memcpy(dst, l->items, (size_t)len * sizeof(float));
		return;
	}
	if (l->compact == 2) {
		const double *src = (const double *)(const void *)l->items;
		for (uint32_t i = 0; i < len; i++) {
			dst[i] = (float)src[i];
		}
		return;
	}
	if (!l->compact) {
		const AnyBox *items = l->items;
		for (uint32_t i = 0; i < len; i++) {
			uint64_t v = items[i].v;
			if (v >> 51) {
				uint64_t bits = v ^ ANYBOX_FLIP;
				Number n;
				memcpy(&n, &bits, sizeof bits);
				dst[i] = (float)n;
			} else {
				dst[i] = (float)any_to_num(list_item(l, i));
			}
		}
	} else {
		for (uint32_t i = 0; i < len; i++) {
			dst[i] = (float)any_to_num(list_item(l, i));
		}
	}
}

static inline bool s3d_buf_is_bytes(const void *p)
{
	return p != NULL && ((const As3Object *)p)->klass == &As3Bytes_class;
}

static uint32_t s3d_bytes_hash(const As3Bytes *b)
{
	uint32_t len = b->length;
	uint32_t h = len * 2654435761u;
	uint32_t nwords = len / 4u;
	/* Flat ByteArray (vertex/index buffers of translated Away3D geometry): read words straight
	 * from b->data instead of one As3Bytes_copyOut call per word. */
	if (b->pages != NULL) {
		/* Paged large ByteArray (as3/bytes.c: pages of 64 KiB - 64 bytes, word aligned): sample words
		 * straight from the pages instead of As3Bytes_copyOut per word. */
		const uint32_t PB = 64u * 1024u - 64u;
		uint32_t step = nwords > 4096u ? nwords / 256u : 1u;
		for (uint32_t i = 0; i < nwords; i += step) {
			uint32_t off = i * 4u;
			uint32_t pg = off / PB, po = off - pg * PB;
			uint32_t val = 0;
			if (b->pages[pg] != NULL) {
				memcpy(&val, b->pages[pg] + po, 4u);
			}
			h = (h ^ val) * 16777619u;
		}
		return h;
	}
	if (b->pages == NULL && b->data != NULL) {
		const uint32_t *w = (const uint32_t *)(const void *)b->data;
		if (nwords <= 4096u) {
			/* 4 independent FNV chains: index buffers up to 16 KB hashed every draw were a serial
			 * multiply chain (~34 us in the perelith ibo section); ILP hides the latency. */
			uint32_t h0 = h, h1 = h ^ 0x9e3779b9u, h2 = h ^ 0x85ebca6bu, h3 = h ^ 0xc2b2ae35u;
			uint32_t i = 0;
			for (; i + 3u < nwords; i += 4u) {
				h0 = (h0 ^ w[i]) * 16777619u;
				h1 = (h1 ^ w[i + 1u]) * 16777619u;
				h2 = (h2 ^ w[i + 2u]) * 16777619u;
				h3 = (h3 ^ w[i + 3u]) * 16777619u;
			}
			for (; i < nwords; i++) {
				h0 = (h0 ^ w[i]) * 16777619u;
			}
			return h0 ^ h1 ^ h2 ^ h3;
		}
		uint32_t step = nwords / 256u;
		for (uint32_t i = 0; i < nwords; i += step) {
			h = (h ^ w[i]) * 16777619u;
		}
		return h;
	}
	/* a batch of quads (Starling) all of it: one quad moved in it is a change. A mesh of thousands: 256 places */
	if (nwords <= 4096u) {
		uint32_t part[128];
		for (uint32_t i = 0; i < nwords; i += 128u) {
			uint32_t n = nwords - i < 128u ? nwords - i : 128u;
			As3Bytes_copyOut((As3Bytes *)b, i * 4u, part, n * 4u);
			for (uint32_t k = 0; k < n; k++) {
				h = (h ^ part[k]) * 16777619u;
			}
		}
		return h;
	}
	uint32_t step = nwords / 256u;
	for (uint32_t i = 0; i < nwords; i += step) {
		uint32_t bits = 0;
		As3Bytes_copyOut((As3Bytes *)b, i * 4u, &bits, 4u);
		h = (h ^ bits) * 16777619u;
	}
	return h;
}

static inline float s3d_buf_f(const void *p, uint32_t i)
{
	if (s3d_buf_is_bytes(p)) {
		float f = 0.0f;
		As3Bytes_copyOut((As3Bytes *)p, i * 4u, &f, 4u);
		return f;
	}
	return s3d_list_f((const As3List *)p, i);
}

static inline uint16_t s3d_idx_u16(const void *p, uint32_t i)
{
	if (s3d_buf_is_bytes(p)) {
		uint16_t v = 0;
		As3Bytes_copyOut((As3Bytes *)p, i * 2u, &v, 2u);
		return v;
	}
	int idx = (int)s3d_list_f((const As3List *)p, i);
	return (idx >= 0 && idx < 65536) ? (uint16_t)idx : 0u;
}

static inline uint32_t s3d_buf_hash(const void *p)
{
	return s3d_buf_is_bytes(p) ? s3d_bytes_hash((const As3Bytes *)p) : s3d_list_hash((const As3List *)p);
}

static inline uint32_t s3d_buf_float_len(const void *p)
{
	return s3d_buf_is_bytes(p) ? (((const As3Bytes *)p)->length / 4u) : ((const As3List *)p)->length;
}

static inline uint32_t s3d_idx_len(const void *p)
{
	return s3d_buf_is_bytes(p) ? (((const As3Bytes *)p)->length / 2u) : ((const As3List *)p)->length;
}

static inline void s3d_copy_buf_floats(float *dst, const void *p, uint32_t len)
{
	if (s3d_buf_is_bytes(p)) {
		As3Bytes_copyOut((As3Bytes *)p, 0, dst, len * 4u);
		return;
	}
	s3d_copy_floats(dst, (const As3List *)p);
}

static void *s3d_get_vbo(void *p, size_t *outBytes)
{
	if (p == NULL) {
		return NULL;
	}
	uint32_t len = s3d_buf_float_len(p);
	if (len == 0) {
		return NULL;
	}
	uintptr_t key = (uintptr_t)p;
	uint32_t mapAt = s3d_buf_map_slot(p);
	/* No uploads since the cached hash: the buffer content is unchanged, skip hashing + compare. */
	if (s3dBufMap[mapAt] != 0) {
		int mi = (int)s3dBufMap[mapAt] - 1;
		if (mi >= 0 && mi < S3D_MAX_BUFS) {
			S3DBuf *mb = &s3dBufs[mi];
			if (mb->used && !mb->isIndex && mb->key == key && mb->len == len && mb->hashGen == Stage3D_bufferGen) {
				mb->lastFrame = renderFrame;
				mb->usedAt[mb->curBuf & 1u] = renderFrame;
				*outBytes = mb->bytes;
				return mb->curBuf ? mb->alt : mb->data;
			}
		}
	}
	uint32_t h = s3d_buf_hash(p);
	if (s3dBufMap[mapAt] != 0) {
		int mi = (int)s3dBufMap[mapAt] - 1;
		if (mi >= 0 && mi < S3D_MAX_BUFS) {
			S3DBuf *mb = &s3dBufs[mi];
			if (mb->used && !mb->isIndex && mb->key == key && mb->len == len && mb->hash == h) {
				mb->lastFrame = renderFrame;
				mb->usedAt[mb->curBuf & 1u] = renderFrame;
				*outBytes = mb->bytes;
				return mb->curBuf ? mb->alt : mb->data;
			}
		}
	}
	/* The picture is drawn at the frame's end, and the GPU may still read what the last frame drew: a buffer is written again
	   only when neither needs it. One vertex buffer can be filled several times in a frame (a filter's passes in Starling use
	   the batches of the scene): the third filling went over the first, not drawn yet, and Samorost's fifth scene had no
	   background (2026-12-22). Each filling gets a slot of its own then */
	int reuseSlot = -1;
	for (int i = 0; i < S3D_MAX_BUFS; i++) {
		S3DBuf *b = &s3dBufs[i];
		if (b->used && !b->isIndex && b->key == key && b->len == len) {
			if (b->hash == h) {
				s3dBufMap[mapAt] = (uint16_t)(i + 1);
				b->hashGen = Stage3D_bufferGen;
				b->lastFrame = renderFrame;
				b->usedAt[b->curBuf & 1u] = renderFrame;
				*outBytes = b->bytes;
				return b->curBuf ? b->alt : b->data;
			}
			if (reuseSlot < 0 && (b->alt == NULL || renderFrame - b->usedAt[(b->curBuf ^ 1u) & 1u] >= 2u)) {
				reuseSlot = i;
			}
		}
	}
	/* Reuse linear allocation in-place via double-buffering when a dynamic VBO changes contents. */
	if (reuseSlot >= 0) {
		S3DBuf *b = &s3dBufs[reuseSlot];
		if (b->alt == NULL) {
			b->alt = linearAlloc(b->bytes);
		}
		if (b->alt != NULL) {
			b->curBuf ^= 1u;
			float *mem = (float *)(b->curBuf ? b->alt : b->data);
			s3d_copy_buf_floats(mem, p, len);
			GSPGPU_FlushDataCache(mem, b->bytes);
			b->hash = h;
			b->hashGen = Stage3D_bufferGen;
			s3dBufMap[mapAt] = (uint16_t)(reuseSlot + 1);
			b->lastFrame = renderFrame;
			b->usedAt[b->curBuf & 1u] = renderFrame;
			*outBytes = b->bytes;
			return mem;
		}
	}
	int slot = -1;
	uint32_t oldest = 0xFFFFFFFFu;
	for (int i = 0; i < S3D_MAX_BUFS; i++) {
		if (!s3dBufs[i].used) {
			slot = i;
			break;
		}
		if (s3dBufs[i].lastFrame < oldest) {
			oldest = s3dBufs[i].lastFrame;
			slot = i;
		}
	}
	S3DBuf *b = &s3dBufs[slot];
	if (b->used) {
		s3d_retire(b->data);
		if (b->alt != NULL) {
			s3d_retire(b->alt);
			b->alt = NULL;
		}
	}
	size_t bytes = (size_t)len * sizeof(float);
	float *mem = linearAlloc(bytes);
	if (mem == NULL) {
		b->used = false;
		b->alt = NULL;
		return NULL;
	}
	s3d_copy_buf_floats(mem, p, len);
	GSPGPU_FlushDataCache(mem, bytes);
	b->used = true;
	b->isIndex = false;
	b->key = key;
	b->len = len;
	b->hash = h;
	b->hashGen = Stage3D_bufferGen;
	b->data = mem;
	b->alt = NULL;
	b->curBuf = 0;
	b->bytes = bytes;
	b->lastFrame = renderFrame;
	b->usedAt[0] = b->usedAt[1] = renderFrame;
	s3dBufMap[mapAt] = (uint16_t)(slot + 1);
	*outBytes = bytes;
	return mem;
}

static uint16_t *s3d_get_ibo(void *p, int firstIndex, int count)
{
	if (p == NULL || count <= 0 || firstIndex < 0) {
		return NULL;
	}
	uint32_t ilen = s3d_idx_len(p);
	if ((uint32_t)(firstIndex + count) > ilen) {
		return NULL;
	}
	uintptr_t key = (uintptr_t)p;
	uint32_t mapAt = s3d_buf_map_slot(p);
	uint32_t ch = 0;
	bool haveCh = false;
	if (s3dBufMap[mapAt] != 0) {
		int mi = (int)s3dBufMap[mapAt] - 1;
		if (mi >= 0 && mi < S3D_MAX_BUFS) {
			S3DBuf *mb = &s3dBufs[mi];
			if (mb->used && mb->isIndex && mb->key == key && mb->len == (uint32_t)count && mb->hashGen == Stage3D_bufferGen) {
				ch = mb->contentHash;
				haveCh = true;
			}
		}
	}
	uint32_t h;
	if (haveCh) {
		h = ch ^ (uint32_t)firstIndex ^ ((uint32_t)count << 16);
	} else {
		ch = s3d_buf_hash(p);
		h = ch ^ (uint32_t)firstIndex ^ ((uint32_t)count << 16);
	}
	if (s3dBufMap[mapAt] != 0) {
		int mi = (int)s3dBufMap[mapAt] - 1;
		if (mi >= 0 && mi < S3D_MAX_BUFS) {
			S3DBuf *mb = &s3dBufs[mi];
			if (mb->used && mb->isIndex && mb->key == key && mb->len == (uint32_t)count && mb->hash == h) {
				mb->hashGen = Stage3D_bufferGen;
				mb->contentHash = ch;
				mb->lastFrame = renderFrame;
				return (uint16_t *)mb->data;
			}
		}
	}
	for (int i = 0; i < S3D_MAX_BUFS; i++) {
		S3DBuf *b = &s3dBufs[i];
		if (b->used && b->isIndex && b->key == key && b->len == (uint32_t)count && b->hash == h) {
			s3dBufMap[mapAt] = (uint16_t)(i + 1);
			b->hashGen = Stage3D_bufferGen;
			b->contentHash = ch;
			b->lastFrame = renderFrame;
			return (uint16_t *)b->data;
		}
	}
	int slot = -1;
	uint32_t oldest = 0xFFFFFFFFu;
	for (int i = 0; i < S3D_MAX_BUFS; i++) {
		if (!s3dBufs[i].used) {
			slot = i;
			break;
		}
		if (s3dBufs[i].lastFrame < oldest) {
			oldest = s3dBufs[i].lastFrame;
			slot = i;
		}
	}
	S3DBuf *b = &s3dBufs[slot];
	if (b->used) {
		s3d_retire(b->data);
		if (b->alt != NULL) {
			s3d_retire(b->alt);
			b->alt = NULL;
		}
	}
	size_t bytes = (size_t)count * sizeof(uint16_t);
	uint16_t *mem = linearAlloc(bytes);
	if (mem == NULL) {
		b->used = false;
		return NULL;
	}
	if (s3d_buf_is_bytes(p)) {
		As3Bytes_copyOut((As3Bytes *)p, (uint32_t)firstIndex * 2u, mem, (uint32_t)bytes);
	} else {
		const As3List *l = (const As3List *)p;
		for (int i = 0; i < count; i++) {
			int idx = (int)s3d_list_f(l, (uint32_t)(firstIndex + i));
			mem[i] = idx >= 0 && idx < 65536 ? (uint16_t)idx : 0;
		}
	}
	GSPGPU_FlushDataCache(mem, bytes);
	b->used = true;
	b->isIndex = true;
	b->key = key;
	b->len = (uint32_t)count;
	b->hash = h;
	b->hashGen = Stage3D_bufferGen;
	b->contentHash = ch;
	b->data = mem;
	b->bytes = bytes;
	b->lastFrame = renderFrame;
	s3dBufMap[mapAt] = (uint16_t)(slot + 1);
	return mem;
}

/* ---- Per-frame recorded Stage3D command queue -------------------------------------------- */

typedef struct {
	bool isClear;
	int8_t rtIdx;      /* -1 = backbuffer, 0..S3D_MAX_RTT-1 = render-to-texture slot */
	int8_t rttTex[2];  /* -1 = regular texture, 0..S3D_MAX_RTT-1 = sampled RTT slot */
	/* clear */
	uint32_t clearColor;
	uint32_t clearDepth;
	uint32_t clearMask;
	int32_t clearStencil;
	/* draw */
	S3DVProg *vprog;
	S3DFragPlan fplan;
	C3D_Tex *tex;
	C3D_Tex *tex2;
	C3D_Tex *tex3;
	void *vbo[S3D_MAX_SLOTS];
	uint8_t attrOff[S3D_MAX_SLOTS];
	uint8_t attrFmt[S3D_MAX_SLOTS];
	uint8_t attrStride[S3D_MAX_SLOTS];
	uint16_t *ibo;
	int idxCount;
	float vconst[S3D_MAX_CONST * 4];
	int vconstCount;
	float fconst0[4];
	float fconst1[4];
	int32_t blendSrc, blendDst, cullFace, depthCompare, colorMask;
	int32_t scissorX, scissorY, scissorWidth, scissorHeight;
	int32_t stencilFrontCompare, stencilFrontPass, stencilFrontDepthFail, stencilFrontStencilFail;
	int32_t stencilBackCompare, stencilBackPass, stencilBackDepthFail, stencilBackStencilFail;
	int32_t stencilRef, stencilReadMask, stencilWriteMask;
	float kilThreshold;
	float blurStep; /* per-draw VPROG c95.w offset (per-tap step * tap radius) */
	float unpremulFloor; /* fc0.z-like alpha floor added by the shader before the divide */
	float zfadeBase[4];  /* CPU-evaluated sat(base.rgb/(base.a+k)), base.a */
	float zfadeTarget[4];
	float zfadeRange[2]; /* fcR.x (start), fcR.y (scale) */
	float tevColor[6][4]; /* constant leaves of a general TEV chain */
	bool depthMask;
	int8_t shadowRtt;   /* litShadowMap: RTT slot holding the shadow map (-1 none) */
	S3DVProg *vprogShadow2; /* shadow mask pass (second PCF tap) */
	bool litEnv;        /* hardware fragment lighting path active for this draw */
	uint8_t litEnvLights;
	float litEnvDir[4][4]; /* directional light direction (xyz, w=0) captured from fragment constants */
	float litEnvCol[4][4]; /* directional light diffuse colour */
	float litEnvSpec[4][4]; /* directional light specular colour */
	float litEnvGloss;     /* Phong shininess captured from AGAL pow exponent */
	bool procTex;       /* untextured fs3 draw: sample the procedural noise texture (C3D_ProcTex) */
	bool procTex2;      /* dual-texture multiply albedo * untextured fs3 noise (C3D_ProcTex) */
	int8_t cubeRtt;     /* >=0: cube-map draw sampling S3DRttCube */
	bool cubeFlipY;     /* drawn into S3DRttCube face with S3D_VPROG_FLIPY */
	bool fog;           /* this draw's shader had the FogMethod tail */
	float fogColor[4];  /* fc fog colour (rgb used) */
	float fogMin, fogInvRange;
} S3DCmd;

typedef struct {
	bool used;
	bool sampled;
	bool allocFailed;
	bool depth;       /* has a depth buffer: made when something drawn into it first asks for one */
	bool depthStencil;
	uint8_t unsampledStreak;
	uintptr_t key;
	int w, h;         /* logical Stage3D target size */
	int texW, texH;   /* allocated power-of-two VRAM texture side */
	bool shadow;      /* a shadow depth-encode pass draws into this slot: GPU_TEX_SHADOW_2D */
	uint32_t lastFrame;
	C3D_Tex tex;
	C3D_RenderTarget *rt;
} S3DRtt;

/* The command queue starts with one static block and grows in fixed blocks from the linear heap
 * when a frame needs more than S3D_MAX_CMDS draws (raises the cap to S3D_MAX_CMD_BLOCKS blocks).
 * An explicit warning is logged once if even that cap is reached. */
#define S3D_MAX_CMD_BLOCKS 8
static S3DCmd s3dCmdBlock0[S3D_MAX_CMDS];
static S3DCmd *s3dCmdBlocks[S3D_MAX_CMD_BLOCKS] = {s3dCmdBlock0};
static int s3dCmdBlockCount = 1;
static int s3dCmdCap = S3D_MAX_CMDS;
static int s3dCmdCount;
static bool s3dCmdFullWarned;

static S3DCmd *s3d_cmd_at(int i)
{
	return &s3dCmdBlocks[i / S3D_MAX_CMDS][i % S3D_MAX_CMDS];
}

/* room for `extra` more commands. A back buffer command asks for 1, an RTT one for 32 (RTT commands leave the last places to
   the back buffer). The back buffer asked for 0: with the queue exactly full that passed, and the command was written one
   past the end, into a block that was not there (s3dCmdBlocks[1] is NULL until a block is added; past 2048, past the array) */
static bool s3d_cmd_reserve(int extra)
{
	while (s3dCmdCount + extra > s3dCmdCap && s3dCmdBlockCount < S3D_MAX_CMD_BLOCKS) {
		S3DCmd *block = (S3DCmd *)linearAlloc((size_t)S3D_MAX_CMDS * sizeof(S3DCmd));
		if (block == NULL) {
			break;
		}
		s3dCmdBlocks[s3dCmdBlockCount++] = block;
		s3dCmdCap += S3D_MAX_CMDS;
	}
	if (s3dCmdCount + extra > s3dCmdCap) {
		if (!s3dCmdFullWarned) {
			s3dCmdFullWarned = true;
			Port_note("Stage3D PICA: command queue full (2048 commands); extra draws in this frame were skipped");
		}
		return false;
	}
	return true;
}
static float s3dLastVConst[S3D_MAX_CONST * 4];
static uint8_t s3dLastVValid[S3D_MAX_CONST];
static S3DRtt s3dRtts[S3D_MAX_RTT];
static bool s3dTargetFailed[2];

/* Direct cube RTT: six RTT slot passes rendered into the six faces of one C3D_Tex cube through
 * C3D_RenderTargetCreateFromTex (each face gets its own depth target). */
#define S3D_MAX_CUBE_RTT 2
typedef struct {
	bool used;
	int reqSide;
	int side;
	int8_t slot[6];
	uint8_t initedMask;
	uint8_t rrCursor;
	uint32_t rrFrame;
	uint32_t lastFrame;
	C3D_Tex tex;
	C3D_TexCube cube;
	void *depthBuf;
	C3D_FrameBuf faceFb[6];
} S3DRttCube;
static S3DRttCube s3dCubeRtts[S3D_MAX_CUBE_RTT];
static int8_t s3dSlotCube[S3D_MAX_RTT] = {-1, -1, -1, -1, -1, -1, -1, -1};
static int8_t s3dSlotFace[S3D_MAX_RTT] = {-1, -1, -1, -1, -1, -1, -1, -1};
static uint32_t s3dCubeFrame;

static int8_t s3d_cube_rtt_for(const int8_t slots[6], int side)
{
	for (int g = 0; g < S3D_MAX_CUBE_RTT; g++) {
		S3DRttCube *cq = &s3dCubeRtts[g];
		if (cq->used && cq->reqSide == side && memcmp(cq->slot, slots, 6) == 0) {
			cq->lastFrame = ++s3dCubeFrame;
			return (int8_t)g;
		}
	}
	int pick = -1;
	for (int g = 0; g < S3D_MAX_CUBE_RTT; g++) {
		if (!s3dCubeRtts[g].used) {
			pick = g;
			break;
		}
		if (pick < 0 || s3dCubeRtts[g].lastFrame < s3dCubeRtts[pick].lastFrame) {
			pick = g;
		}
	}
	S3DRttCube *cq = &s3dCubeRtts[pick];
	if (cq->used) {
		for (int r = 0; r < S3D_MAX_RTT; r++) {
			if (s3dSlotCube[r] == pick) {
				s3dSlotCube[r] = -1;
				s3dSlotFace[r] = -1;
			}
		}
		if (cq->depthBuf != NULL) {
			vramFree(cq->depthBuf);
			cq->depthBuf = NULL;
		}
		C3D_TexDelete(&cq->tex);
		memset(cq, 0, sizeof *cq);
	}
	/* Release the 6 individual 2D RTT targets before allocating the unified VRAM cubemap so
	 * VRAM is not double-allocated (reclaims ~2.3 MB for 256x256 cubes, keeping stereo eye 1 alive). */
	for (int f = 0; f < 6; f++) {
		int r = slots[f];
		if (r >= 0 && r < S3D_MAX_RTT && s3dRtts[r].rt != NULL) {
			C3D_RenderTargetDelete(s3dRtts[r].rt);
			s3dRtts[r].rt = NULL;
			C3D_TexDelete(&s3dRtts[r].tex);
			memset(&s3dRtts[r].tex, 0, sizeof s3dRtts[r].tex);
			s3dRtts[r].texW = 0;
			s3dRtts[r].texH = 0;
			s3dRtts[r].depth = false;
			s3dRtts[r].depthStencil = false;
		}
	}
	/* Re-allow stereo right-eye allocation now that the 6 individual 2D RTT targets were freed. */
	s3dTargetFailed[1] = false;
	int allocSide = side;
	/* Reserve headroom for the second stereo target (512 KB) when choosing cube face resolution. */
	size_t needBytes = (size_t)allocSide * (size_t)allocSide * 26u + 512u * 1024u;
	if (allocSide > 128 && !Gpu3ds_vramRoom(needBytes)) {
		allocSide = 128;
	}
	C3D_TexInitParams prm = {(u16)allocSide, (u16)allocSide, 0, GPU_RGBA8, GPU_TEX_CUBE_MAP, true}; /* VRAM: C3D_FrameBufTex requires it */
	if (!C3D_TexInitWithParams(&cq->tex, &cq->cube, prm)) {
		return -1;
	}
	/* One shared depth buffer: faces are rendered one after another, never at the same time.
	 * (C3D_RenderTargetCreateFromTex rejects cube C3D_Tex because tex->data is NULL for cubes.) */
	cq->depthBuf = vramAlloc(C3D_CalcDepthBufSize((u32)allocSide, (u32)allocSide, GPU_RB_DEPTH16));
	if (cq->depthBuf == NULL) {
		C3D_TexDelete(&cq->tex);
		memset(cq, 0, sizeof *cq);
		return -1;
	}
	for (int f = 0; f < 6; f++) {
		memset(&cq->faceFb[f], 0, sizeof cq->faceFb[f]);
		C3D_FrameBufTex(&cq->faceFb[f], &cq->tex, (GPU_TEXFACE)f, 0);
		C3D_FrameBufDepth(&cq->faceFb[f], cq->depthBuf, GPU_RB_DEPTH16);
	}
	cq->used = true;
	cq->reqSide = side;
	cq->side = allocSide;
	cq->initedMask = 0;
	cq->rrCursor = 0;
	cq->rrFrame = 0;
	memcpy(cq->slot, slots, 6);
	cq->lastFrame = ++s3dCubeFrame;
	for (int f = 0; f < 6; f++) {
		s3dSlotCube[slots[f]] = (int8_t)pick;
		s3dSlotFace[slots[f]] = (int8_t)f;
	}
	return (int8_t)pick;
}
static uintptr_t s3dBackKey;
static int s3dBackW, s3dBackH;
static C3D_Tex s3dTargetTex[2];
static C3D_RenderTarget *s3dTarget[2];
static int s3dVpW, s3dVpH;
static float s3dPresentX, s3dPresentY;
static int s3dPresentW, s3dPresentH;
static bool s3dPresentVisible = true;

static int s3d_find_rtt(uintptr_t key)
{
	if (key == 0) {
		return -1;
	}
	for (int i = 0; i < S3D_MAX_RTT; i++) {
		if (s3dRtts[i].used && s3dRtts[i].key == key) {
			return i;
		}
	}
	return -1;
}

static int s3d_rtt_side(int w, int h)
{
	/* Old generated games use 1x1 placeholders: keep the historical 256x256 target for them. */
	if (w <= 1 && h <= 1) {
		return S3D_RTT_SIZE;
	}
	int m = w > h ? w : h;
	int side = 8;
	while (side < m && side < S3D_RTT_SIZE) {
		side <<= 1;
	}
	return side;
}

static int s3d_get_rtt_slot(BitmapData *target)
{
	uintptr_t key = (uintptr_t)target;
	int r = s3d_find_rtt(key);
	if (r >= 0) {
		s3dRtts[r].w = target->width;
		s3dRtts[r].h = target->height;
		s3dRtts[r].lastFrame = renderFrame;
		return r;
	}
	int slot = -1;
	uint32_t oldest = 0xFFFFFFFFu;
	for (int i = 0; i < S3D_MAX_RTT; i++) {
		if (!s3dRtts[i].used) {
			slot = i;
			break;
		}
		if (s3dRtts[i].lastFrame != renderFrame && s3dRtts[i].lastFrame < oldest) {
			oldest = s3dRtts[i].lastFrame;
			slot = i;
		}
	}
	if (slot < 0) {
		return -1;
	}
	S3DRtt *e = &s3dRtts[slot];
	/* Reuse the VRAM texture/RT across evicted RTT keys when the requested size still matches. */
	int side = s3d_rtt_side(target->width, target->height);
	if (e->rt != NULL && (e->texW != side || e->texH != side)) {
		C3D_RenderTargetDelete(e->rt);
		e->rt = NULL;
		C3D_TexDelete(&e->tex);
		memset(&e->tex, 0, sizeof e->tex);
		e->texW = 0;
		e->texH = 0;
		e->depth = false;
		e->depthStencil = false;
	}
	e->allocFailed = false; /* another texture: there may be room now */
	e->used = true;
	e->shadow = false;
	e->sampled = false;
	e->unsampledStreak = 0;
	e->key = key;
	e->w = target->width;
	e->h = target->height;
	e->lastFrame = renderFrame;
	return slot;
}

static bool s3d_ensure_rtt_vram(int r)
{
	S3DRtt *e = &s3dRtts[r];
	if (e->rt != NULL) {
		return true;
	}
	if (e->allocFailed) {
		return false;
	}
	int side = s3d_rtt_side(e->w, e->h);
	/* side x side RGBA8 (256x256 -> 256 KB). A depth buffer is half as much again and few need one: Samorost 1's filters
	   draw without, and with one for each the video memory ended at the sixth (2026-12-22) */
	if (!Gpu3ds_vramRoom((size_t)side * (size_t)side * 4u)) {
		e->allocFailed = true;
		pica_note("Stage3D PICA: not enough VRAM for RTT slot %d (%dx%d)", r, side, side);
		return false;
	}
	bool texOk = C3D_TexInitVRAM(&e->tex, (u16)side, (u16)side, GPU_RGBA8); /* depth map as plain colour: light z in rgb */
	if (!texOk) {
		e->allocFailed = true;
		pica_note("Stage3D PICA: failed to allocate %dx%d RTT VRAM texture", side, side);
		return false;
	}
	e->texW = side;
	e->texH = side;
	C3D_TexSetFilter(&e->tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&e->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, -1);
	if (e->rt == NULL) {
		C3D_TexDelete(&e->tex);
		e->allocFailed = true;
		pica_note("Stage3D PICA: failed to make the RTT render target");
		return false;
	}
	if (e->shadow) {
		pica_note("Stage3D PICA: shadow RTT slot %d active (%dx%d VRAM, RGBA8 depth map)", r, side, side);
	} else {
		pica_note("Stage3D PICA: hardware RTT slot %d active (%dx%d VRAM)", r, side, side);
	}
	return true;
}

/* a draw or a clear that uses the depth goes into slot r */
static bool s3d_rtt_enable_depth(int r)
{
	S3DRtt *e = &s3dRtts[r];
	if (!s3d_ensure_rtt_vram(r)) {
		return false;
	}
	if (e->depth) {
		return true;
	}
	if (!Gpu3ds_vramRoom((size_t)e->texW * (size_t)e->texH * 2u)) {
		static bool noted;
		if (!noted) {
			noted = true;
			pica_note("Stage3D PICA: not enough VRAM for the depth of RTT slot %d; drawn without", r);
		}
		return false;
	}
	C3D_RenderTargetDelete(e->rt);
	e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH16);
	e->depth = e->rt != NULL;
	if (e->rt == NULL) {
		e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, -1);
	}
	pica_note("Stage3D PICA: RTT slot %d: DEPTH16 %s", r, e->depth ? "added" : "failed");
	return e->depth;
}

/* An RTT only gets the DEPTH24_STENCIL8 buffer once a stencil clear or stencil test
 * actually targets it. */
static bool s3d_rtt_enable_stencil(int r)
{
	S3DRtt *e = &s3dRtts[r];
	if (!s3d_ensure_rtt_vram(r)) {
		return false;
	}
	if (e->depthStencil) {
		return true;
	}
	if (!Gpu3ds_vramRoom((size_t)e->texW * (size_t)e->texH * (e->depth ? 2u : 4u))) {
		pica_note("Stage3D PICA: not enough VRAM for RTT slot %d DEPTH24_STENCIL8; stencil ignored", r);
		return false;
	}
	C3D_RenderTargetDelete(e->rt);
	e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH24_STENCIL8);
	if (e->rt == NULL) {
		e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH16);
		e->depth = e->rt != NULL;
		if (e->rt == NULL) {
			e->allocFailed = true;
		}
		pica_note("Stage3D PICA: RTT slot %d DEPTH24_STENCIL8 failed; stencil ignored", r);
		return false;
	}
	e->depth = true;
	e->depthStencil = true;
	pica_note("Stage3D PICA: RTT slot %d upgraded to DEPTH24_STENCIL8", r);
	return true;
}

static void s3d_discard_cmds_for(int8_t rtIdx)
{
	int out = 0;
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *src = s3d_cmd_at(i);
		if (src->rtIdx != rtIdx) {
			if (out != i) {
				memcpy(s3d_cmd_at(out), src, sizeof(S3DCmd));
			}
			out++;
		}
	}
	s3dCmdCount = out;
}

/* Back buffer logical size -> hardware viewport fitted inside the 512x256 VRAM target with the
 * same aspect ratio (at most 1:1). The composite maps that viewport back onto the back buffer's
 * rectangle on the stage, so configureBackBuffer(400x240) keeps 400x240 and e.g. 640x480 uses 320x240.
 * shown: how large a stage pixel is on the screen. The picture is drawn at the size it is shown at: 950x750 as
 * 324x256 and then shown at 304x240 made every line soft, and drew 14 % more pixels (Samorost 1, 2026-12-22) */
static void s3d_update_backbuffer(int w, int h, float shown)
{
	if (w <= 0 || h <= 0) {
		return;
	}
	int vw = w, vh = h;
	if (shown > 0.0f && shown < 1.0f) {
		vw = (int)((float)w * shown + 0.5f);
		vh = (int)((float)h * shown + 0.5f);
	}
	if (vw > 512 || vh > 256) {
		if ((int64_t)vw * 256 > (int64_t)vh * 512) {
			vh = vh * 512 / vw;
			vw = 512;
		} else {
			vw = vw * 256 / vh;
			vh = 256;
		}
	}
	s3dVpW = vw < 1 ? 1 : vw;
	s3dVpH = vh < 1 ? 1 : vh;
}

static bool s3dRightDrawn; /* the right eye has a picture of its own in this frame */

static bool s3d_ensure_target_eye(int eye, int w, int h)
{
	if (s3dTarget[eye] != NULL) {
		return true;
	}
	if (s3dTargetFailed[eye]) {
		return false;
	}
	if (eye == 1 && !Gpu3ds_vramRoom(512 * 1024)) {
		s3dTargetFailed[1] = true;
		Port_note("Stage3D PICA: not enough VRAM for second stereo target; sharing eye 0");
		return false;
	}
	/* 512x256 VRAM = 512 KB color, and 512 KB depth for both eyes: they are drawn one after the other, and a Stage3D frame
	   begins with a clear (eye 1 allocated only when stereo is on). */
	if (!C3D_TexInitVRAM(&s3dTargetTex[eye], 512, 256, GPU_RGBA8)) {
		s3dTargetFailed[eye] = true;
		Port_note("Stage3D PICA: failed to allocate 512x256 VRAM texture");
		return false;
	}
	C3D_TexSetFilter(&s3dTargetTex[eye], GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&s3dTargetTex[eye], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	if (eye == 0) {
		s3dTarget[0] = C3D_RenderTargetCreateFromTex(&s3dTargetTex[0], GPU_TEXFACE_2D, 0, GPU_RB_DEPTH24_STENCIL8);
	} else {
		s3dTarget[1] = C3D_RenderTargetCreateFromTex(&s3dTargetTex[1], GPU_TEXFACE_2D, 0, -1);
		if (s3dTarget[1] != NULL) {
			C3D_FrameBufDepth(&s3dTarget[1]->frameBuf, s3dTarget[0]->frameBuf.depthBuf, GPU_RB_DEPTH24_STENCIL8);
		}
	}
	if (s3dTarget[eye] == NULL) {
		C3D_TexDelete(&s3dTargetTex[eye]);
		s3dTargetFailed[eye] = true;
		Port_note("Stage3D PICA: failed to allocate VRAM depth render target");
		return false;
	}
	if (eye == 0) {
		s3d_update_backbuffer(w, h, Port_sceneScale);
		Stereo_wanted = true;
		Port_note("Stage3D PICA: hardware 3D target active (512x256 VRAM + DEPTH24_STENCIL8, stereo ready)");
	} else {
		Port_note("Stage3D PICA: right-eye stereo VRAM target active (512x256)");
	}
	return true;
}

static bool s3d_ensure_target(int w, int h)
{
	return s3d_ensure_target_eye(0, w, h);
}

static GPU_TESTFUNC s3d_cmp(int32_t m)
{
	switch (m) {
	case AGAL_CMP_ALWAYS: return GPU_ALWAYS;
	case AGAL_CMP_NEVER: return GPU_NEVER;
	case AGAL_CMP_LESS: return GPU_LESS;
	case AGAL_CMP_LESS_EQUAL: return GPU_LEQUAL;
	case AGAL_CMP_EQUAL: return GPU_EQUAL;
	case AGAL_CMP_GREATER_EQUAL: return GPU_GEQUAL;
	case AGAL_CMP_GREATER: return GPU_GREATER;
	case AGAL_CMP_NOT_EQUAL: return GPU_NOTEQUAL;
	default: return GPU_LESS;
	}
}

static GPU_BLENDFACTOR s3d_blend_fac(int32_t f)
{
	switch (f) {
	case 0: return GPU_ZERO;
	case 1: return GPU_ONE;
	case 2: return GPU_SRC_COLOR;
	case 3: return GPU_ONE_MINUS_SRC_COLOR;
	case 4: return GPU_SRC_ALPHA;
	case 5: return GPU_ONE_MINUS_SRC_ALPHA;
	case 6: return GPU_DST_ALPHA;
	case 7: return GPU_ONE_MINUS_DST_ALPHA;
	case 8: return GPU_DST_COLOR;
	case 9: return GPU_ONE_MINUS_DST_COLOR;
	default: return GPU_ONE;
	}
}

static bool s3d_is_rtt(const BitmapData *target)
{
	if (target->transparent) {
		return true;
	}
	if (s3dBackKey != 0 && (uintptr_t)target != s3dBackKey) {
		return true;
	}
	if (s3dBackKey == 0 && Gpu_screen != NULL &&
		(target->width != Gpu_screen->width || target->height != Gpu_screen->height)) {
		return true;
	}
	return false;
}

static bool s3d_hw_clear(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask)
{
	(void)depthTarget;
	(void)stencilTarget;
	if (target == NULL) {
		return false;
	}
	int8_t rtIdx = -1;
	if (s3d_is_rtt(target)) {
		int r = s3d_get_rtt_slot(target);
		if (r < 0) {
			static int rttSlotFail = 0;
			if (rttSlotFail < 3) {
				rttSlotFail++;
				pica_note("S3D hw_draw fail: no RTT slot (%dx%d)", target->width, target->height);
			}
			return false;
		}
		rtIdx = (int8_t)r;
		if (s3dSlotCube[r] < 0) {
			if ((mask & AGAL_CLEAR_STENCIL) != 0 && !s3d_rtt_enable_stencil(r)) {
				return true; /* no stencil-capable target: skip this clear cleanly */
			}
			if ((mask & AGAL_CLEAR_DEPTH) != 0) {
				s3d_rtt_enable_depth(r);
			}
		}
	} else {
		if (!s3d_ensure_target(target->width, target->height)) {
			static int tgtFail = 0;
			if (tgtFail < 3) {
				tgtFail++;
				pica_note("S3D hw_draw fail: no target (%dx%d)", target->width, target->height);
			}
			return false;
		}
	}
	if ((mask & (AGAL_CLEAR_COLOR | AGAL_CLEAR_DEPTH)) == (AGAL_CLEAR_COLOR | AGAL_CLEAR_DEPTH)) {
		/* A full color+depth clear discards prior queued draws only for the same render target,
		 * preserving queued RTT draws when the backbuffer clears (and vice versa). */
		s3d_discard_cmds_for(rtIdx);
	}
	if (!s3d_cmd_reserve(rtIdx >= 0 ? 32 : 1)) {
		return true;
	}
	if (rtIdx < 0) {
		s3dBackKey = (uintptr_t)target;
		s3d_update_backbuffer(target->width, target->height, Port_sceneScale);
	}
	S3DCmd *c = s3d_cmd_at(s3dCmdCount++);
	memset(c, 0, sizeof *c);
	c->isClear = true;
	c->rtIdx = rtIdx;
	c->rttTex[0] = -1;
	c->rttTex[1] = -1;
	c->shadowRtt = -1;
	c->cubeRtt = -1;
	uint32_t r = (uint32_t)(red < 0 ? 0 : red > 1 ? 255 : red * 255.0 + 0.5);
	uint32_t g = (uint32_t)(green < 0 ? 0 : green > 1 ? 255 : green * 255.0 + 0.5);
	uint32_t b = (uint32_t)(blue < 0 ? 0 : blue > 1 ? 255 : blue * 255.0 + 0.5);
	uint32_t a = (uint32_t)(alpha < 0 ? 0 : alpha > 1 ? 255 : alpha * 255.0 + 0.5);
	/* C3D_RenderTargetClear expects RGBA8: (r<<24)|(g<<16)|(b<<8)|a */
	c->clearColor = (r << 24) | (g << 16) | (b << 8) | a;
	float df = (float)(depth < 0 ? 0 : depth > 1 ? 1 : depth);
	c->clearDepth = (uint32_t)(df * 16777215.0f);
	c->clearStencil = stencil < 0 ? 0 : stencil > 255 ? 255 : (int32_t)stencil;
	c->clearMask = mask;
	if (rtIdx < 0) {
		s3dHasFrame = true;
	}
	return true;
}

/* Stencil state of the draw currently being recorded (copied into every S3DCmd it creates). */
static int32_t s3dRecStencilFrontCompare, s3dRecStencilFrontPass, s3dRecStencilFrontDepthFail, s3dRecStencilFrontStencilFail;
static int32_t s3dRecStencilBackCompare, s3dRecStencilBackPass, s3dRecStencilBackDepthFail, s3dRecStencilBackStencilFail;
static int32_t s3dRecStencilRef, s3dRecStencilReadMask, s3dRecStencilWriteMask;

static void s3d_cmd_fill_stencil(S3DCmd *c)
{
	c->stencilFrontCompare = s3dRecStencilFrontCompare;
	c->stencilFrontPass = s3dRecStencilFrontPass;
	c->stencilFrontDepthFail = s3dRecStencilFrontDepthFail;
	c->stencilFrontStencilFail = s3dRecStencilFrontStencilFail;
	c->stencilBackCompare = s3dRecStencilBackCompare;
	c->stencilBackPass = s3dRecStencilBackPass;
	c->stencilBackDepthFail = s3dRecStencilBackDepthFail;
	c->stencilBackStencilFail = s3dRecStencilBackStencilFail;
	c->stencilRef = s3dRecStencilRef;
	c->stencilReadMask = s3dRecStencilReadMask;
	c->stencilWriteMask = s3dRecStencilWriteMask;
}

static bool s3d_rec_stencil_active(void)
{
	return s3dRecStencilFrontCompare != AGAL_CMP_ALWAYS || s3dRecStencilFrontPass != AGAL_STENCIL_KEEP ||
		s3dRecStencilFrontDepthFail != AGAL_STENCIL_KEEP || s3dRecStencilFrontStencilFail != AGAL_STENCIL_KEEP ||
		s3dRecStencilBackCompare != AGAL_CMP_ALWAYS || s3dRecStencilBackPass != AGAL_STENCIL_KEEP ||
		s3dRecStencilBackDepthFail != AGAL_STENCIL_KEEP || s3dRecStencilBackStencilFail != AGAL_STENCIL_KEEP;
}

/* ADAPTATION: Azahar 2126.2 always sampled face +Z (data[4]) on GPU_TEX_CUBE_MAP even for
 * rays crossing +/-X and +/-Y. For any single-attribute axis-aligned 6-face skybox cube
 * (12 triangles / 36 indices), split it into 6 GPU_TEX_2D draws using agal_sample_cube UVs
 * so all 6 faces render seamlessly with zero seams at 60 FPS. */
static S3DVProg *s3d_get_skybox_2d_vprog(const S3DVProg *src)
{
	static S3DVProg skyProg;
	static uint64_t skySrcHash;
	if (skyProg.used && skySrcHash == src->hash) {
		return skyProg.valid ? &skyProg : NULL;
	}
	uint8_t *patched = malloc((size_t)src->byteLen);
	if (patched == NULL) {
		return NULL;
	}
	memcpy(patched, src->bytes, (size_t)src->byteLen);
	uint32_t version = s3d_u32(patched, src->byteLen, 1);
	int stride = version >= 2 ? 32 : 24;
	int at = 7;
	int rewrote = 0;
	while (at + stride <= src->byteLen) {
		uint32_t op = s3d_u32(patched, src->byteLen, at);
		uint8_t dstType = (uint8_t)s3d_byte(patched, src->byteLen, at + 7);
		uint32_t lo = s3d_u32(patched, src->byteLen, at + 8);
		uint32_t hi = s3d_u32(patched, src->byteLen, at + 12);
		uint8_t srcType = (uint8_t)(hi & 0xFu);
		uint16_t srcIdx = (uint16_t)(lo & 0xFFFFu);
		if (op == AGAL_MOV && dstType == AGAL_REG_VARYING && srcType == AGAL_REG_ATTRIBUTE && srcIdx == 0) {
			patched[at + 8] = 1; /* va0 -> va1 (exact 2D face UV) */
			patched[at + 9] = 0;
			rewrote++;
		}
		at += stride;
	}
	if (rewrote == 0) {
		free(patched);
		return NULL;
	}
	if (skyProg.used) {
		if (skyProg.valid) {
			shaderProgramFree(&skyProg.prog);
			DVLB_Free(skyProg.dvlb);
		}
		free(skyProg.bytes);
	}
	memset(&skyProg, 0, sizeof skyProg);
	skyProg.used = true;
	skyProg.bytes = patched;
	skyProg.byteLen = src->byteLen;
	skyProg.hash = src->hash ^ 0x51A0B02Du;
	skySrcHash = src->hash;
	if (!s3d_compile_vsh(patched, src->byteLen, 0, 0, &skyProg)) {
		skyProg.valid = false;
		return NULL;
	}
	return &skyProg;
}

static bool s3d_try_queue_skybox_2d(BitmapData *target, S3DVProg *vp,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeStrides,
	As3List *vertexConstants, As3List *cubeFaces, int sampler,
	void *indices, int32_t firstIndex,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight)
{
	static float *skyVbo;
	static uint16_t *skyIbo;
	static uintptr_t skyVboKey, skyIboKey;
	static uint32_t skyVboHash, skyIboHash;
	static int skyFaceOff[6], skyFaceCnt[6];

	if (attributeBuffers == NULL || indices == NULL || cubeFaces == NULL) {
		return false;
	}
	S3DVProg *vp2d = s3d_get_skybox_2d_vprog(vp);
	if (vp2d == NULL) {
		return false;
	}
	void *posList = any_to_obj(List_get(attributeBuffers, 0));
	if (posList == NULL || s3d_buf_float_len(posList) < 24) {
		return false;
	}
	int posOff = (int)any_to_num(List_get(attributeOffsets, 0));
	int posStride = (int)any_to_num(List_get(attributeStrides, 0));
	if (posStride < 3) {
		return false;
	}
	uint32_t vh = s3d_buf_hash(posList);
	uint32_t ih = s3d_buf_hash(indices) ^ (uint32_t)firstIndex;
	if (skyVbo == NULL || skyIbo == NULL || skyVboKey != (uintptr_t)posList ||
		skyIboKey != (uintptr_t)indices || skyVboHash != vh || skyIboHash != ih) {
		/* Classify each of the 12 triangles into one of the 6 axis-aligned cube faces. */
		float faceVerts[6][6 * 5];
		int cnt[6] = {0};
		for (int t = 0; t < 12; t++) {
			float p[3][3];
			for (int k = 0; k < 3; k++) {
				int vi = (int)s3d_idx_u16(indices, (uint32_t)(firstIndex + t * 3 + k));
				int base = posOff + vi * posStride;
				p[k][0] = s3d_buf_f(posList, (uint32_t)(base + 0));
				p[k][1] = s3d_buf_f(posList, (uint32_t)(base + 1));
				p[k][2] = s3d_buf_f(posList, (uint32_t)(base + 2));
			}
			float cx = (p[0][0] + p[1][0] + p[2][0]) / 3.0f;
			float cy = (p[0][1] + p[1][1] + p[2][1]) / 3.0f;
			float cz = (p[0][2] + p[1][2] + p[2][2]) / 3.0f;
			float ax = fabsf(cx), ay = fabsf(cy), az = fabsf(cz);
			int face;
			float ma;
			if (ax >= ay && ax >= az) {
				face = cx >= 0.0f ? 0 : 1;
				ma = ax;
			} else if (ay >= ax && ay >= az) {
				face = cy >= 0.0f ? 2 : 3;
				ma = ay;
			} else {
				face = cz >= 0.0f ? 4 : 5;
				ma = az;
			}
			if (ma < 1e-4f || cnt[face] + 3 > 6) {
				return false; /* not a standard 6-face axis-aligned cube */
			}
			for (int k = 0; k < 3; k++) {
				float x = p[k][0], y = p[k][1], z = p[k][2];
				float sc = 0.0f, tc = 0.0f;
				switch (face) {
				case 0: sc = -z; tc = -y; break; /* +X */
				case 1: sc =  z; tc = -y; break; /* -X */
				case 2: sc =  x; tc =  z; break; /* +Y */
				case 3: sc =  x; tc = -z; break; /* -Y */
				case 4: sc =  x; tc = -y; break; /* +Z */
				case 5: sc = -x; tc = -y; break; /* -Z */
				}
				float invMa = 0.5f / ma;
				float u = sc * invMa + 0.5f;
				/* s3d_upload_face already stores row 0 (top) at v=0 in PICA texture space for skybox UVs. */
				float v = 0.5f + tc * invMa;
				float *dst = &faceVerts[face][(cnt[face] + k) * 5];
				dst[0] = x; dst[1] = y; dst[2] = z; dst[3] = u; dst[4] = v;
			}
			cnt[face] += 3;
		}
		if (skyVbo == NULL) {
			skyVbo = linearAlloc(36 * 5 * sizeof(float));
			skyIbo = linearAlloc(36 * sizeof(uint16_t));
			if (skyVbo == NULL || skyIbo == NULL) {
				return false;
			}
			for (int i = 0; i < 36; i++) {
				skyIbo[i] = (uint16_t)i;
			}
			GSPGPU_FlushDataCache(skyIbo, 36 * sizeof(uint16_t));
		}
		int at = 0;
		for (int f = 0; f < 6; f++) {
			skyFaceOff[f] = at;
			skyFaceCnt[f] = cnt[f];
			if (cnt[f] > 0) {
				memcpy(&skyVbo[at * 5], faceVerts[f], (size_t)cnt[f] * 5 * sizeof(float));
				at += cnt[f];
			}
		}
		GSPGPU_FlushDataCache(skyVbo, 36 * 5 * sizeof(float));
		skyVboKey = (uintptr_t)posList;
		skyIboKey = (uintptr_t)indices;
		skyVboHash = vh;
		skyIboHash = ih;
	}

	float vcLocal[S3D_MAX_CONST * 4];
	if (vertexConstants != NULL) {
		for (int i = 0; i < vp2d->maxConst * 4; i++) {
			vcLocal[i] = s3d_list_f(vertexConstants, (uint32_t)i);
		}
	}
	for (int f = 0; f < 6; f++) {
		if (skyFaceCnt[f] <= 0 || !s3d_cmd_reserve(1)) {
			continue;
		}
		int idx = sampler * 6 + f;
		if (idx >= (int)cubeFaces->length) {
			continue;
		}
		BitmapData *bd = any_to_obj(List_get(cubeFaces, idx));
		C3D_Tex *tex = s3d_get_tex2d_lim(bd, true, 0, 0, 256);
		if (tex == NULL) {
			continue;
		}
		S3DCmd *c = s3d_cmd_at(s3dCmdCount++);
		memset(c, 0, sizeof *c);
		c->isClear = false;
		c->rtIdx = -1;
		c->rttTex[0] = -1;
		c->rttTex[1] = -1;
		c->shadowRtt = -1;
		c->cubeRtt = -1;
		c->vprog = vp2d;
		s3d_cmd_fill_stencil(c);
		c->tex = tex;
		c->fplan.hasTex = true;
		c->vbo[0] = skyVbo;
		c->attrOff[0] = 0;
		c->attrFmt[0] = 3;
		c->attrStride[0] = 5;
		c->vbo[1] = skyVbo;
		c->attrOff[1] = 3;
		c->attrFmt[1] = 2;
		c->attrStride[1] = 5;
		c->ibo = &skyIbo[skyFaceOff[f]];
		c->idxCount = skyFaceCnt[f];
		c->vconstCount = vp2d->maxConst;
		memcpy(c->vconst, vcLocal, (size_t)vp2d->maxConst * 4 * sizeof(float));
		c->fconst0[0] = c->fconst0[1] = c->fconst0[2] = c->fconst0[3] = 1.0f;
		c->blendSrc = blendSource;
		c->blendDst = blendDestination;
		c->cullFace = cullFace;
		c->depthMask = depthMask;
		c->depthCompare = depthCompare;
		c->colorMask = colorMask;
		c->scissorX = scissorX;
		c->scissorY = scissorY;
		c->scissorWidth = scissorWidth;
		c->scissorHeight = scissorHeight;
	}
	s3dBackKey = (uintptr_t)target;
	s3dBackW = target->width;
	s3dBackH = target->height;
	s3dHasFrame = true;
	return true;
}

typedef struct {
	bool used;
	uint64_t hash;
	int byteLen;
	uint8_t *bytes;
	S3DFragPlan plan;
} S3DFPlanCache;

static S3DFPlanCache s3dFPlanCache[32];

static void s3d_get_fplan(As3Bytes *bytes, S3DFragPlan *out)
{
	if (bytes == NULL || bytes->data == NULL || bytes->length < 7) {
		memset(out, 0, sizeof *out);
		return;
	}
	uint64_t h = s3d_hash_bytes((const uint8_t *)bytes->data, (int)bytes->length);
	int slot = (int)(h & 31u);
	S3DFPlanCache *ce = &s3dFPlanCache[slot];
	if (ce->used && ce->hash == h && ce->byteLen == (int)bytes->length &&
		memcmp(ce->bytes, bytes->data, (size_t)ce->byteLen) == 0) {
		*out = ce->plan;
		return;
	}
	s3d_analyze_fsh(bytes, out);
	free(ce->bytes);
	ce->bytes = malloc((size_t)bytes->length);
	if (ce->bytes != NULL) {
		memcpy(ce->bytes, bytes->data, (size_t)bytes->length);
		ce->byteLen = (int)bytes->length;
		ce->hash = h;
		ce->plan = *out;
		ce->used = true;
	} else {
		ce->used = false;
	}
}

static S3DVProg *s3d_get_skin_vprog(void)
{
	static S3DVProg skinProg;
	if (skinProg.used) {
		return skinProg.valid ? &skinProg : NULL;
	}
	/* AGAL v1: m44 op, va0, vc0 ; mov v0, va1 */
	static const uint8_t bc[55] = {
		0xA0, 0x01, 0x00, 0x00, 0x00, 0xA1, 0x00,
		0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x03,
		0x00, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0xE4, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x04,
		0x01, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	memset(&skinProg, 0, sizeof skinProg);
	skinProg.used = true;
	skinProg.valid = s3d_compile_vsh(bc, (int)sizeof bc, 0, 0, &skinProg);
	return skinProg.valid ? &skinProg : NULL;
}

static bool s3d_try_skin_draw(S3DVProg *vp, int8_t rtIdx, const S3DFragPlan *prePlan,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures,
	uint16_t *ibo, int idxCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight)
{
	static float *skinBuf[8];
	static int skinCap[8];
	static int skinSlot;
	if (!vp->hasSkin || attributeBuffers == NULL || vertexConstants == NULL || ibo == NULL || idxCount <= 0) {
		return false;
	}
	int vcLen = (int)vertexConstants->length;
	int vcRegs = vcLen / 4;
	if (vcRegs <= S3D_MAX_CONST) {
		return false;
	}
	void *posList = any_to_obj(List_get(attributeBuffers, vp->skinPosAttr));
	void *idxList = any_to_obj(List_get(attributeBuffers, vp->skinIdxAttr));
	void *wgtList = any_to_obj(List_get(attributeBuffers, vp->skinWgtAttr));
	if (posList == NULL || idxList == NULL || wgtList == NULL) {
		return false;
	}
	int posOff = (int)any_to_num(List_get(attributeOffsets, vp->skinPosAttr));
	int idxOff = (int)any_to_num(List_get(attributeOffsets, vp->skinIdxAttr));
	int wgtOff = (int)any_to_num(List_get(attributeOffsets, vp->skinWgtAttr));
	int posStride = (int)any_to_num(List_get(attributeStrides, vp->skinPosAttr));
	int idxStride = (int)any_to_num(List_get(attributeStrides, vp->skinIdxAttr));
	int wgtStride = (int)any_to_num(List_get(attributeStrides, vp->skinWgtAttr));
	if (posStride < 3 || idxStride < 1 || wgtStride < 1) {
		return false;
	}
	void *uvList = (vp->skinUvAttr != 0xFF) ? any_to_obj(List_get(attributeBuffers, vp->skinUvAttr)) : NULL;
	int uvOff = (uvList != NULL) ? (int)any_to_num(List_get(attributeOffsets, vp->skinUvAttr)) : 0;
	int uvStride = (uvList != NULL) ? (int)any_to_num(List_get(attributeStrides, vp->skinUvAttr)) : 0;
	int maxV = 0;
	for (int i = 0; i < idxCount; i++) {
		if (ibo[i] > maxV) {
			maxV = ibo[i];
		}
	}
	int numVerts = maxV + 1;
	if (numVerts <= 0 || numVerts > 16384) {
		return false;
	}
	/* Cache overflow detection across up to 8 meshes/passes (shadow + main pass don't thrash). */
	typedef struct {
		uintptr_t idxKey, wgtKey;
		uint32_t idxLen, wgtLen;
		int off0, nj, nv;
		bool result;
	} S3DSkinOv;
	static S3DSkinOv ovCache[8];
	static int ovNext;
	bool overflows = false;
	bool ovHit = false;
	int nj = vp->skinJoints;
	int off0 = vp->skinOff0;
	uint32_t idxLen = s3d_buf_float_len(idxList);
	uint32_t wgtLen = s3d_buf_float_len(wgtList);
	const float *posF = (s3d_buf_is_bytes(posList) && ((As3Bytes *)posList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)posList)->data : NULL;
	const float *idxF = (s3d_buf_is_bytes(idxList) && ((As3Bytes *)idxList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)idxList)->data : NULL;
	const float *wgtF = (s3d_buf_is_bytes(wgtList) && ((As3Bytes *)wgtList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)wgtList)->data : NULL;
	const float *uvF = (uvList != NULL && s3d_buf_is_bytes(uvList) && ((As3Bytes *)uvList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)uvList)->data : NULL;
	const double *idxD = (!s3d_buf_is_bytes(idxList) && ((As3List *)idxList)->compact == 2) ? (const double *)(const void *)((As3List *)idxList)->items : NULL;
	const double *wgtD = (!s3d_buf_is_bytes(wgtList) && ((As3List *)wgtList)->compact == 2) ? (const double *)(const void *)((As3List *)wgtList)->items : NULL;
	const double *posD = (!s3d_buf_is_bytes(posList) && ((As3List *)posList)->compact == 2) ? (const double *)(const void *)((As3List *)posList)->items : NULL;
	const double *uvD = (uvList != NULL && !s3d_buf_is_bytes(uvList) && ((As3List *)uvList)->compact == 2) ? (const double *)(const void *)((As3List *)uvList)->items : NULL;
	for (int k = 0; k < 8; k++) {
		S3DSkinOv *ov = &ovCache[k];
		if (ov->idxKey == (uintptr_t)idxList && ov->wgtKey == (uintptr_t)wgtList &&
			ov->idxLen == idxLen && ov->wgtLen == wgtLen &&
			ov->off0 == off0 && ov->nj == nj && ov->nv == numVerts) {
			overflows = ov->result;
			ovHit = true;
			break;
		}
	}
	if (!ovHit) {
		for (int v = 0; v < numVerts && !overflows; v++) {
			int ib = idxOff + v * idxStride;
			int wb = wgtOff + v * wgtStride;
			for (int j = 0; j < nj; j++) {
				float w = wgtF != NULL ? wgtF[wb + j] : (wgtD != NULL ? (float)wgtD[wb + j] : s3d_buf_f(wgtList, (uint32_t)(wb + j)));
				if (w == 0.0f) {
					continue;
				}
				int ji = idxF != NULL ? (int)idxF[ib + j] : (idxD != NULL ? (int)idxD[ib + j] : (int)s3d_buf_f(idxList, (uint32_t)(ib + j)));
				if (ji + off0 + 3 > S3D_MAX_CONST) {
					overflows = true;
					break;
				}
			}
		}
		S3DSkinOv *ov = &ovCache[ovNext & 7];
		ovNext++;
		ov->idxKey = (uintptr_t)idxList;
		ov->wgtKey = (uintptr_t)wgtList;
		ov->idxLen = idxLen;
		ov->wgtLen = wgtLen;
		ov->off0 = off0;
		ov->nj = nj;
		ov->nv = numVerts;
		ov->result = overflows;
	}
	if (!overflows) {
		return false;
	}
	S3DVProg *vpSkin = s3d_get_skin_vprog();
	if (vpSkin == NULL || !s3d_cmd_reserve(rtIdx >= 0 ? 32 : 1)) {
		return false;
	}
	int slot = skinSlot & 7;
	skinSlot++;
	int need = numVerts * 5;
	if (skinCap[slot] < need) {
		if (skinBuf[slot] != NULL) {
			linearFree(skinBuf[slot]);
		}
		int newCap = need < 8192 ? 8192 : need;
		skinBuf[slot] = linearAlloc((size_t)newCap * sizeof(float));
		skinCap[slot] = skinBuf[slot] != NULL ? newCap : 0;
		if (skinBuf[slot] == NULL) {
			return false;
		}
	}
	float vcAll[128 * 4];
	int copyN = vcLen > 128 * 4 ? 128 * 4 : vcLen;
	if (vertexConstants->compact == 2) {
		const double *vcd = (const double *)(const void *)vertexConstants->items;
		for (int k = 0; k < copyN; k++) {
			vcAll[k] = (float)vcd[k];
		}
	} else {
		for (int k = 0; k < copyN; k++) {
			vcAll[k] = s3d_list_f(vertexConstants, (uint32_t)k);
		}
	}
	float *out = skinBuf[slot];
	int maxReg = copyN / 4;
	if (posF != NULL && idxF != NULL && wgtF != NULL) {
		const float *pPtr = posF + posOff;
		const float *iPtr = idxF + idxOff;
		const float *wPtr = wgtF + wgtOff;
		const float *uPtr = (uvF != NULL && uvStride >= 2) ? (uvF + uvOff) : NULL;
		float *dst = out;
		for (int v = 0; v < numVerts; v++) {
			float px = pPtr[0], py = pPtr[1], pz = pPtr[2];
			float sx = 0.0f, sy = 0.0f, sz = 0.0f;
			for (int j = 0; j < nj; j++) {
				float w = wPtr[j];
				if (w == 0.0f) {
					continue;
				}
				int r0 = (int)iPtr[j] + off0;
				if ((unsigned)r0 + 3u > (unsigned)maxReg) {
					continue;
				}
				const float *m0 = &vcAll[r0 * 4];
				sx += w * (m0[0] * px + m0[1] * py + m0[2] * pz + m0[3]);
				sy += w * (m0[4] * px + m0[5] * py + m0[6] * pz + m0[7]);
				sz += w * (m0[8] * px + m0[9] * py + m0[10] * pz + m0[11]);
			}
			dst[0] = sx;
			dst[1] = sy;
			dst[2] = sz;
			if (uPtr != NULL) {
				dst[3] = uPtr[0];
				dst[4] = uPtr[1];
				uPtr += uvStride;
			} else {
				dst[3] = 0.0f;
				dst[4] = 0.0f;
			}
			pPtr += posStride;
			iPtr += idxStride;
			wPtr += wgtStride;
			dst += 5;
		}
	} else if (posD != NULL && idxD != NULL && wgtD != NULL) {
		const double *pPtr = posD + posOff;
		const double *iPtr = idxD + idxOff;
		const double *wPtr = wgtD + wgtOff;
		const double *uPtr = (uvD != NULL && uvStride >= 2) ? (uvD + uvOff) : NULL;
		float *dst = out;
		for (int v = 0; v < numVerts; v++) {
			float px = (float)pPtr[0], py = (float)pPtr[1], pz = (float)pPtr[2];
			float sx = 0.0f, sy = 0.0f, sz = 0.0f;
			for (int j = 0; j < nj; j++) {
				float w = (float)wPtr[j];
				if (w == 0.0f) {
					continue;
				}
				int r0 = (int)iPtr[j] + off0;
				if ((unsigned)r0 + 3u > (unsigned)maxReg) {
					continue;
				}
				const float *m0 = &vcAll[r0 * 4];
				sx += w * (m0[0] * px + m0[1] * py + m0[2] * pz + m0[3]);
				sy += w * (m0[4] * px + m0[5] * py + m0[6] * pz + m0[7]);
				sz += w * (m0[8] * px + m0[9] * py + m0[10] * pz + m0[11]);
			}
			dst[0] = sx;
			dst[1] = sy;
			dst[2] = sz;
			if (uPtr != NULL) {
				dst[3] = (float)uPtr[0];
				dst[4] = (float)uPtr[1];
				uPtr += uvStride;
			} else {
				dst[3] = 0.0f;
				dst[4] = 0.0f;
			}
			pPtr += posStride;
			iPtr += idxStride;
			wPtr += wgtStride;
			dst += 5;
		}
	} else {
		for (int v = 0; v < numVerts; v++) {
			int pb = posOff + v * posStride;
			int ib = idxOff + v * idxStride;
			int wb = wgtOff + v * wgtStride;
			float px = s3d_buf_f(posList, (uint32_t)(pb + 0));
			float py = s3d_buf_f(posList, (uint32_t)(pb + 1));
			float pz = s3d_buf_f(posList, (uint32_t)(pb + 2));
			float sx = 0.0f, sy = 0.0f, sz = 0.0f;
			for (int j = 0; j < nj; j++) {
				float w = s3d_buf_f(wgtList, (uint32_t)(wb + j));
				if (w == 0.0f) {
					continue;
				}
				int r0 = (int)s3d_buf_f(idxList, (uint32_t)(ib + j)) + off0;
				if ((unsigned)r0 + 3u > (unsigned)maxReg) {
					continue;
				}
				const float *m0 = &vcAll[r0 * 4];
				sx += w * (m0[0] * px + m0[1] * py + m0[2] * pz + m0[3]);
				sy += w * (m0[4] * px + m0[5] * py + m0[6] * pz + m0[7]);
				sz += w * (m0[8] * px + m0[9] * py + m0[10] * pz + m0[11]);
			}
			int ob = v * 5;
			out[ob + 0] = sx;
			out[ob + 1] = sy;
			out[ob + 2] = sz;
			if (uvList != NULL && uvStride >= 2) {
				int ub = uvOff + v * uvStride;
				out[ob + 3] = s3d_buf_f(uvList, (uint32_t)(ub + 0));
				out[ob + 4] = s3d_buf_f(uvList, (uint32_t)(ub + 1));
			} else {
				out[ob + 3] = 0.0f;
				out[ob + 4] = 0.0f;
			}
		}
	}
	GSPGPU_FlushDataCache(out, (u32)((size_t)need * sizeof(float)));
	S3DCmd *c = s3d_cmd_at(s3dCmdCount++);
	memset(c, 0, sizeof *c);
	c->isClear = false;
	c->rtIdx = rtIdx;
	c->rttTex[0] = -1;
	c->rttTex[1] = -1;
	c->shadowRtt = -1;
	c->cubeRtt = -1;
	s3d_cmd_fill_stencil(c);
	c->vprog = vpSkin;
	c->ibo = ibo;
	c->idxCount = idxCount;
	c->blendSrc = blendSource;
	c->blendDst = blendDestination;
	c->cullFace = cullFace; /* The skin vertex program does not use S3D_VPROG_FLIPY. */
	c->depthMask = depthMask;
	c->depthCompare = depthCompare;
	c->colorMask = colorMask;
	c->scissorX = scissorX;
	c->scissorY = scissorY;
	c->scissorWidth = scissorWidth;
	c->scissorHeight = scissorHeight;
	c->vbo[0] = out;
	c->attrOff[0] = 0;
	c->attrFmt[0] = 3;
	c->attrStride[0] = 5;
	c->vbo[1] = out;
	c->attrOff[1] = 3;
	c->attrFmt[1] = 2;
	c->attrStride[1] = 5;
	c->vconstCount = 4;
	int mvpOff = (int)vp->skinMvpBase * 4;
	if (mvpOff + 16 <= copyN) {
		if (vp->skinModelBase != 0xFF && (int)vp->skinModelBase * 4 + 16 <= copyN) {
			const float *P = &vcAll[mvpOff];
			const float *M = &vcAll[(int)vp->skinModelBase * 4];
			for (int r = 0; r < 4; r++) {
				for (int col = 0; col < 4; col++) {
					c->vconst[r * 4 + col] =
						P[r * 4 + 0] * M[0 * 4 + col] +
						P[r * 4 + 1] * M[1 * 4 + col] +
						P[r * 4 + 2] * M[2 * 4 + col] +
						P[r * 4 + 3] * M[3 * 4 + col];
				}
			}
		} else {
			memcpy(c->vconst, &vcAll[mvpOff], 16 * sizeof(float));
		}
	}
	c->fplan = *prePlan;
	if (c->fplan.hasTex && !c->fplan.isCube && textures != NULL && c->fplan.sampler < (int)textures->length) {
		bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
		uint32_t wrapMode = (c->fplan.sampFlags >> 20) & 3u;
		BitmapData *bd = any_to_obj(List_get(textures, c->fplan.sampler));
		uint32_t mipF = (c->fplan.sampFlags >> 24) & 0xFu;
		c->tex = s3d_get_tex2d(bd, lin, wrapMode, mipF);
	}
	if (c->fplan.hasConstMul && fragmentConstants != NULL) {
		int base = c->fplan.constReg * 4;
		for (int k = 0; k < 4; k++) {
			c->fconst0[k] = s3d_list_f(fragmentConstants, (uint32_t)(base + k));
		}
	} else {
		c->fconst0[0] = c->fconst0[1] = c->fconst0[2] = c->fconst0[3] = 1.0f;
	}
	return true;
}

static bool s3d_hw_draw(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures, As3List *cubeFaces,
	void *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight,
	int32_t stencilFrontCompare, int32_t stencilFrontPass, int32_t stencilFrontDepthFail, int32_t stencilFrontStencilFail,
	int32_t stencilBackCompare, int32_t stencilBackPass, int32_t stencilBackDepthFail, int32_t stencilBackStencilFail,
	int32_t stencilRef, int32_t stencilReadMask, int32_t stencilWriteMask)
{
	(void)depthTarget;
	(void)stencilTarget;
	s3dRecStencilFrontCompare = stencilFrontCompare;
	s3dRecStencilFrontPass = stencilFrontPass;
	s3dRecStencilFrontDepthFail = stencilFrontDepthFail;
	s3dRecStencilFrontStencilFail = stencilFrontStencilFail;
	s3dRecStencilBackCompare = stencilBackCompare;
	s3dRecStencilBackPass = stencilBackPass;
	s3dRecStencilBackDepthFail = stencilBackDepthFail;
	s3dRecStencilBackStencilFail = stencilBackStencilFail;
	s3dRecStencilRef = stencilRef & 255;
	s3dRecStencilReadMask = stencilReadMask & 255;
	s3dRecStencilWriteMask = stencilWriteMask & 255;
	if (target == NULL) {
		return false;
	}
	int8_t rtIdx = -1;
	if (s3d_is_rtt(target)) {
		int r = s3d_get_rtt_slot(target);
		if (r < 0) {
			static int rttSlotFail = 0;
			if (rttSlotFail < 3) {
				rttSlotFail++;
				pica_note("S3D hw_draw fail: no RTT slot (%dx%d)", target->width, target->height);
			}
			return false;
		}
		rtIdx = (int8_t)r;
		if (s3dSlotCube[r] < 0) {
			if (s3d_rec_stencil_active() && !s3d_rtt_enable_stencil(r)) {
				return true; /* no stencil-capable target: skip this draw cleanly */
			}
			if (depthMask || depthCompare != AGAL_CMP_ALWAYS) {
				s3d_rtt_enable_depth(r);
			}
		}
	} else {
		if (!s3d_ensure_target(target->width, target->height)) {
			static int tgtFail = 0;
			if (tgtFail < 3) {
				tgtFail++;
				pica_note("S3D hw_draw fail: no target (%dx%d)", target->width, target->height);
			}
			return false;
		}
	}
	S3DFragPlan prePlan;
	s3d_get_fplan(fragmentProgram, &prePlan);
	if (prePlan.litShadowMap) {
		static bool shNote;
		if (!shNote) {
			shNote = true;
				pica_note("Stage3D PICA: shadow-mapped lit shader: shadow vary v%d, shadow sampler fs%d (TEV depth-map receiver)",
				(int)prePlan.shadowVary - 1, (int)prePlan.shadowSampler - 1);
		}
	}
	if (prePlan.depthPack && rtIdx >= 0) {
		S3DRtt *se = &s3dRtts[rtIdx];
		if (!se->shadow) {
			se->shadow = true;
			if (se->rt != NULL) { /* a reused slot held a colour table: make it the shadow map */
				C3D_RenderTargetDelete(se->rt);
				se->rt = NULL;
				C3D_TexDelete(&se->tex);
				memset(&se->tex, 0, sizeof se->tex);
				se->texW = 0;
				se->texH = 0;
				se->depth = false;
				se->depthStencil = false;
			}
		}
	}
	int8_t rttTex0 = -1, rttTex1 = -1;
	if (prePlan.hasTex && !prePlan.isCube && textures != NULL) {
		if (prePlan.sampler < (int)textures->length) {
			BitmapData *bd0 = any_to_obj(List_get(textures, prePlan.sampler));
			rttTex0 = (int8_t)s3d_find_rtt((uintptr_t)bd0);
		}
		if (prePlan.hasTex2 && prePlan.sampler2 < (int)textures->length) {
			BitmapData *bd1 = any_to_obj(List_get(textures, prePlan.sampler2));
			rttTex1 = (int8_t)s3d_find_rtt((uintptr_t)bd1);
		}
	} else if (prePlan.hasTex && prePlan.isCube && prePlan.projTex && cubeFaces != NULL) {
		/* Real-time CubeReflectionTexture: prefer front/back faces if they belong to the RTT pool. */
		static const int cubeOrder[6] = {5, 4, 0, 1, 2, 3};
		for (int k = 0; k < 6; k++) {
			int idx = prePlan.sampler * 6 + cubeOrder[k];
			if (idx < (int)cubeFaces->length) {
				BitmapData *face = any_to_obj(List_get(cubeFaces, idx));
				int found = s3d_find_rtt((uintptr_t)face);
				if (found >= 0) {
					rttTex0 = (int8_t)found;
					break;
				}
			}
		}
	}
	bool cubeFlipY = (rtIdx >= 0 && s3dSlotCube[rtIdx] >= 0);
	bool litEnvOk = prePlan.litApprox && !prePlan.litShadowMap && prePlan.hasTex && !prePlan.hasTex2 &&
		!prePlan.projTex && !prePlan.isCube && !prePlan.blurApprox && !prePlan.terrainSplat &&
		prePlan.litEnvLights >= 1 && prePlan.litEnvLights <= 4;
	uint32_t vpFlags = (uint32_t)((prePlan.hasTex2 ? S3D_VPROG_TEX1 : 0) |
		((rttTex0 >= 0 || rttTex1 >= 0) ? S3D_VPROG_FLIPV : 0) |
		(prePlan.projTex ? S3D_VPROG_PROJTEX : 0) |
		(prePlan.blurApprox ? (prePlan.blurAxis ? S3D_VPROG_BLUR_Y : S3D_VPROG_BLUR_X) : 0) |
		(prePlan.terrainSplat ? S3D_VPROG_TEX2 : 0) |
		(prePlan.vcolor ? S3D_VPROG_COLOR | (uint32_t)prePlan.vcolorVary << 8 : 0) |
		((prePlan.zfade || prePlan.depthPack) ? S3D_VPROG_ZFADE : 0) |
		((prePlan.litShadowMap && prePlan.shadowVary > 0) ? (S3D_VPROG_SHADOW | ((uint32_t)(prePlan.shadowVary - 1) << 12)) : 0) |
		(litEnvOk ? (S3D_VPROG_LIGHTENV | ((uint32_t)(prePlan.litNormalVary & 7u) << 17) |
			(prePlan.litViewVary < 8 ? (S3D_VPROG_VIEWVARY | ((uint32_t)(prePlan.litViewVary & 7u) << 22)) : 0u)) : 0u) |
		(prePlan.envReflect ? (S3D_VPROG_REFLECT | ((uint32_t)(prePlan.envNormVary & 7u) << 17) |
			S3D_VPROG_VIEWVARY | ((uint32_t)(prePlan.envViewVary & 7u) << 22)) : 0u) |
		(cubeFlipY ? S3D_VPROG_FLIPY : 0u));
	S3DVProg *vp = s3d_get_vprog(vertexProgram, prePlan.texVary, vpFlags);
	if (vp == NULL) {
		if (rtIdx >= 0) {
			static int rttFailLogged = 0;
			if (rttFailLogged < 3) {
				rttFailLogged++;
				pica_note("S3D RTT%d vprog NULL!", rtIdx);
			}
		}
		return false;
	}
	if (litEnvOk && (vp->hasRel || !vp->hasTc0w)) {
		litEnvOk = false;
	}
	int count = triangleCount < 0 ? ((int)s3d_idx_len(indices) - firstIndex) / 3 : triangleCount;
	if (count <= 0) {
		return true;
	}
	int idxCount = count * 3;
	if (rtIdx < 0 && prePlan.isCube && idxCount == 36 && vp->attrMask == 0x1 && cubeFaces != NULL) {
		if (s3d_try_queue_skybox_2d(target, vp, attributeBuffers, attributeOffsets, attributeStrides,
			vertexConstants, cubeFaces, prePlan.sampler, indices, firstIndex,
			blendSource, blendDestination, cullFace, depthMask, depthCompare, colorMask,
			scissorX, scissorY, scissorWidth, scissorHeight)) {
			return true;
		}
	}
	uint16_t *ibo = s3d_get_ibo(indices, firstIndex, idxCount);
	if (ibo == NULL) {
		static int iboFail = 0;
		if (iboFail < 3) {
			iboFail++;
			pica_note("S3D hw_draw fail: ibo NULL (count=%d)", idxCount);
		}
		return false;
	}
	if (vp->hasSkin && s3d_try_skin_draw(vp, rtIdx, &prePlan, attributeBuffers, attributeOffsets, attributeStrides,
		vertexConstants, fragmentConstants, textures, ibo, idxCount,
		blendSource, blendDestination, cullFace, depthMask, depthCompare, colorMask,
		scissorX, scissorY, scissorWidth, scissorHeight)) {
		if (rtIdx < 0) {
			s3dBackKey = (uintptr_t)target;
			s3dBackW = target->width;
			s3dBackH = target->height;
			s3dHasFrame = true;
		}
		return true;
	}
	if (!s3d_cmd_reserve(rtIdx >= 0 ? 32 : 1)) {
		return true;
	}
	S3DCmd *c = s3d_cmd_at(s3dCmdCount++);
	memset(c, 0, sizeof *c);
	c->isClear = false;
	c->rtIdx = rtIdx;
	c->rttTex[0] = rttTex0;
	c->rttTex[1] = rttTex1;
	s3d_cmd_fill_stencil(c);
	c->vprog = vp;
	c->vprogShadow2 = prePlan.litShadowMap ? s3d_get_vprog(vertexProgram, prePlan.texVary, (uint32_t)(vpFlags | S3D_VPROG_SHADOW2)) : NULL;
	c->ibo = ibo;
	c->idxCount = idxCount;
	c->blendSrc = blendSource;
	c->blendDst = blendDestination;
	c->cullFace = (cubeFlipY && cullFace != 0) ? (cullFace == 1 ? 2 : 1) : cullFace;
	c->cubeFlipY = cubeFlipY;
	c->depthMask = depthMask;
	c->depthCompare = depthCompare;
	c->colorMask = colorMask;
	c->scissorX = scissorX;
	c->scissorY = scissorY;
	c->scissorWidth = scissorWidth;
	c->scissorHeight = scissorHeight;

	void *lastBuf = NULL;
	void *lastVbo = NULL;
	for (int i = 0; i < S3D_MAX_SLOTS; i++) {
		if ((vp->attrMask & (1u << i)) == 0 || attributeBuffers == NULL) {
			continue;
		}
		void *buf = any_to_obj(List_get(attributeBuffers, i));
		void *vbo = (buf != NULL && buf == lastBuf) ? lastVbo : NULL;
		if (vbo == NULL) {
			size_t bytes = 0;
			vbo = s3d_get_vbo(buf, &bytes);
			lastBuf = buf;
			lastVbo = vbo;
		}
		if (vbo == NULL) {
			static int vboFail = 0;
			if (vboFail < 3) {
				vboFail++;
				pica_note("S3D hw_draw fail: vbo NULL (slot=%d)", i);
			}
			s3dCmdCount--;
			return false;
		}
		c->vbo[i] = vbo;
		c->attrOff[i] = (uint8_t)any_to_num(List_get(attributeOffsets, i));
		int fmt = (int)any_to_num(List_get(attributeFormats, i));
		c->attrFmt[i] = (uint8_t)(fmt < 1 ? 1 : fmt > 5 ? 5 : fmt);
		c->attrStride[i] = (uint8_t)any_to_num(List_get(attributeStrides, i));
	}

	c->vconstCount = vp->maxConst;
	if (vertexConstants != NULL) {
		int nFloats = vp->maxConst * 4;
		if ((uint32_t)nFloats > vertexConstants->length) {
			int len = (int)vertexConstants->length;
			if (vertexConstants->compact == 5) {
				memcpy(c->vconst, vertexConstants->items, (size_t)len * sizeof(float));
			} else if (vertexConstants->compact == 2) {
				const double *vcd = (const double *)(const void *)vertexConstants->items;
				for (int i = 0; i < len; i++) {
					c->vconst[i] = (float)vcd[i];
				}
			} else {
				for (int i = 0; i < len; i++) {
					c->vconst[i] = s3d_list_f(vertexConstants, (uint32_t)i);
				}
			}
			for (int i = len; i < nFloats; i++) {
				c->vconst[i] = 0.0f;
			}
		} else if (vertexConstants->compact == 5) {
			memcpy(c->vconst, vertexConstants->items, (size_t)nFloats * sizeof(float));
		} else if (vertexConstants->compact == 2) {
			const double *vcd = (const double *)(const void *)vertexConstants->items;
			for (int i = 0; i < nFloats; i++) {
				c->vconst[i] = (float)vcd[i];
			}
		} else {
			for (int i = 0; i < nFloats; i++) {
				c->vconst[i] = s3d_list_f(vertexConstants, (uint32_t)i);
			}
		}
	}

	c->shadowRtt = -1;
	c->litEnv = false;
	c->litEnvLights = 0;
	c->procTex = false;
	c->procTex2 = false;
	c->cubeRtt = -1;
	if (prePlan.litShadowMap && textures != NULL) {
		for (int si = 0; si < (int)textures->length && si < 16; si++) {
			BitmapData *bds = any_to_obj(List_get(textures, si));
			int rs = s3d_find_rtt((uintptr_t)bds);
			if (rs >= 0 && s3dRtts[rs].shadow) {
				c->shadowRtt = (int8_t)rs;
				break;
			}
		}
	}
	c->fplan = prePlan;
	if (c->fplan.hasKil && c->fplan.hasKilConst && fragmentConstants != NULL) {
		int at = (int)c->fplan.kilConstReg * 4 + (int)c->fplan.kilConstComp;
		if (at >= 0 && at < 64 * 4) {
			c->kilThreshold = s3d_list_f(fragmentConstants, (uint32_t)at);
		}
	}
	if (c->fplan.hasConstMul && fragmentConstants != NULL) {
		int base = c->fplan.constReg * 4;
		for (int k = 0; k < 4; k++) {
			c->fconst0[k] = s3d_list_f(fragmentConstants, (uint32_t)(base + k));
		}
		if (c->fplan.hasTex2) {
			int base2 = c->fplan.constReg2 * 4;
			for (int k = 0; k < 4; k++) {
				c->fconst1[k] = s3d_list_f(fragmentConstants, (uint32_t)(base2 + k));
			}
		}
	} else if (!c->fplan.hasTex && c->blendDst == 1) {
		/* ADAPTATION: untextured additive pass without a simple albedo constant (e.g. atmospheric glow
		 * shader) would otherwise add solid (1,1,1,1) white over the scene; suppress white blowout. */
		c->fconst0[0] = 0.0f; c->fconst0[1] = 0.0f; c->fconst0[2] = 0.0f; c->fconst0[3] = 0.0f;
	} else {
		c->fconst0[0] = c->fconst0[1] = c->fconst0[2] = c->fconst0[3] = 1.0f;
		c->fconst1[0] = c->fconst1[1] = c->fconst1[2] = c->fconst1[3] = 1.0f;
	}
	if (c->fplan.unpremul && fragmentConstants != NULL) {
		int at = (int)c->fplan.unpremulKReg * 4 + (int)c->fplan.unpremulKComp;
		if (at >= 0 && at < 64 * 4) {
			c->unpremulFloor = s3d_list_f(fragmentConstants, (uint32_t)at);
		}
	}
	if (c->fplan.hasFog && fragmentConstants != NULL) {
		int cAt = (int)c->fplan.fogColorReg * 4;
		int dAt = (int)c->fplan.fogDataReg * 4;
		if (cAt >= 0 && cAt + 2 < 64 * 4 && dAt >= 0 && dAt + 1 < 64 * 4 &&
			cAt + 2 < (int)fragmentConstants->length && dAt + 1 < (int)fragmentConstants->length) {
			c->fog = true;
			for (int k = 0; k < 3; k++) {
				c->fogColor[k] = s3d_list_f(fragmentConstants, (uint32_t)(cAt + k));
			}
			c->fogColor[3] = 1.0f;
			c->fogMin = s3d_list_f(fragmentConstants, (uint32_t)dAt);
			c->fogInvRange = s3d_list_f(fragmentConstants, (uint32_t)(dAt + 1));
		}
	}
	if (c->fplan.zfade && fragmentConstants != NULL) {
		int bAt = (int)c->fplan.zfadeBaseReg * 4;
		int kAt = (int)c->fplan.zfadeFloorReg * 4 + (int)c->fplan.zfadeFloorComp;
		int tAt = (int)c->fplan.zfadeTargetReg * 4;
		int rAt = (int)c->fplan.zfadeRangeReg * 4;
		if (bAt >= 0 && bAt + 3 < 64 * 4 && kAt >= 0 && kAt < 64 * 4 && tAt >= 0 && tAt + 3 < 64 * 4 && rAt >= 0 && rAt + 1 < 64 * 4) {
			for (int k = 0; k < 4; k++) {
				float bv = s3d_list_f(fragmentConstants, (uint32_t)(bAt + k));
				float tv = s3d_list_f(fragmentConstants, (uint32_t)(tAt + k));
				c->zfadeBase[k] = bv < 0.0f ? 0.0f : bv > 1.0f ? 1.0f : bv;
				c->zfadeTarget[k] = tv < 0.0f ? 0.0f : tv > 1.0f ? 1.0f : tv;
			}
			float denom = c->zfadeBase[3] + s3d_list_f(fragmentConstants, (uint32_t)kAt);
			if (denom < 1e-4f) {
				denom = 1e-4f;
			}
			for (int k = 0; k < 3; k++) {
				float u = c->zfadeBase[k] / denom;
				c->zfadeBase[k] = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
			}
			c->zfadeRange[0] = s3d_list_f(fragmentConstants, (uint32_t)rAt);
			c->zfadeRange[1] = s3d_list_f(fragmentConstants, (uint32_t)(rAt + 1));
		}
	}
	if (c->fplan.colorMatrix) {
		float m[16], offset[4];
		for (int k = 0; k < 16; k++) {
			m[k] = s3d_list_f(fragmentConstants, (uint32_t)((int)c->fplan.matrixReg * 4 + k));
		}
		for (int k = 0; k < 4; k++) {
			offset[k] = s3d_list_f(fragmentConstants, (uint32_t)((int)c->fplan.offsetReg * 4 + k));
		}
		s3d_color_matrix(&c->fplan, c->tevColor, m, offset);
	} else if (c->fplan.tevChain) {
		for (int i = 0; i < (int)c->fplan.tevStageCount; i++) {
			if (c->fplan.tevLeaf[i] == 0 && fragmentConstants != NULL) {
				int at = (int)c->fplan.tevLeafReg[i] * 4;
				for (int k = 0; k < 4; k++) {
					c->tevColor[i][k] = s3d_list_f(fragmentConstants, (uint32_t)(at + k));
				}
			}
		}
		static bool chainNoted;
		if (!chainNoted) {
			chainNoted = true;
			pica_note("Stage3D PICA: general TEV chain plan (%d stages)", (int)c->fplan.tevStageCount);
		}
	}
	if (c->fplan.litApprox && fragmentConstants != NULL) {
		float light[3] = {0.0f, 0.0f, 0.0f};
		float spec[3] = {0.0f, 0.0f, 0.0f};
		bool hwLit = litEnvOk && c->vprog != NULL && (c->vprog->flags & S3D_VPROG_LIGHTENV) != 0 &&
			!c->vprog->hasRel && c->vprog->hasTc0w;
		if (hwLit) {
			int nlit = (int)c->fplan.litEnvLights;
			bool anyDir = false;
			for (int i = 0; i < nlit && hwLit; i++) {
				int da = (int)c->fplan.litDirReg[i] * 4;
				int ca = (int)c->fplan.litDiffuseReg[i] * 4;
				if (da < 0 || ca < 0 || da + 2 >= 64 * 4 || ca + 2 >= 64 * 4 ||
					da + 2 >= (int)fragmentConstants->length || ca + 2 >= (int)fragmentConstants->length) {
					hwLit = false;
					break;
				}
				for (int k = 0; k < 3; k++) {
					c->litEnvDir[i][k] = s3d_list_f(fragmentConstants, (uint32_t)(da + k));
					c->litEnvCol[i][k] = s3d_list_f(fragmentConstants, (uint32_t)(ca + k));
				}
				c->litEnvDir[i][3] = 0.0f;
				c->litEnvCol[i][3] = 1.0f;
				float dx = c->litEnvDir[i][0], dy = c->litEnvDir[i][1], dz = c->litEnvDir[i][2];
				if (dx * dx + dy * dy + dz * dz > 1e-8f) {
					anyDir = true;
				}
			}
			if (!anyDir) {
				hwLit = false;
			}
			if (hwLit) {
				c->litEnv = true;
				c->litEnvLights = (uint8_t)nlit;
				float matSpec[3] = {1.0f, 1.0f, 1.0f};
				if (c->fplan.litSpecMatReg != 0xFFu) {
					int ma = (int)c->fplan.litSpecMatReg * 4;
					if (ma >= 0 && ma + 2 < 64 * 4 && ma + 2 < (int)fragmentConstants->length) {
						for (int k = 0; k < 3; k++) {
							float mv = s3d_list_f(fragmentConstants, (uint32_t)(ma + k));
							matSpec[k] = mv < 0.0f ? 0.0f : mv > 1.0f ? 1.0f : mv;
						}
					}
				}
				for (int i = 0; i < nlit; i++) {
					int sIdx = i < (int)c->fplan.litSpecCount ? i : ((int)c->fplan.litSpecCount > 0 ? 0 : -1);
					int sa = sIdx >= 0 ? (int)c->fplan.litSpecReg[sIdx] * 4 : -1;
					if (sa >= 0 && sa + 2 < 64 * 4 && sa + 2 < (int)fragmentConstants->length) {
						for (int k = 0; k < 3; k++) {
							float sv = s3d_list_f(fragmentConstants, (uint32_t)(sa + k)) * matSpec[k];
							c->litEnvSpec[i][k] = sv < 0.0f ? 0.0f : sv > 1.0f ? 1.0f : sv;
						}
					} else {
						c->litEnvSpec[i][0] = c->litEnvSpec[i][1] = c->litEnvSpec[i][2] = 0.0f;
					}
					c->litEnvSpec[i][3] = 1.0f;
				}
				float gl = 32.0f;
				if (c->fplan.litSpecGlossReg != 0xFFu) {
					int ga = (int)c->fplan.litSpecGlossReg * 4 + (int)c->fplan.litSpecGlossComp;
					if (ga >= 0 && ga < 64 * 4 && ga < (int)fragmentConstants->length) {
						float gv = s3d_list_f(fragmentConstants, (uint32_t)ga);
						if (gv >= 1.0f && gv <= 256.0f) {
							gl = gv;
						}
					}
				}
				c->litEnvGloss = gl;
			}
		}
		int ambAt = (int)c->fplan.litAmbientReg * 4;
		if (ambAt >= 0 && ambAt + 2 < 64 * 4) {
			for (int k = 0; k < 3; k++) {
				light[k] = s3d_list_f(fragmentConstants, (uint32_t)(ambAt + k));
			}
		}
		if (!c->litEnv) {
			for (int i = 0; i < (int)c->fplan.litDiffuseCount; i++) {
				int at = (int)c->fplan.litDiffuseReg[i] * 4;
				if (at >= 0 && at + 2 < 64 * 4) {
					for (int k = 0; k < 3; k++) {
						light[k] += 0.5f * s3d_list_f(fragmentConstants, (uint32_t)(at + k));
					}
				}
			}
		}
		for (int i = 0; i < (int)c->fplan.litSpecCount; i++) {
			int at = (int)c->fplan.litSpecReg[i] * 4;
			if (at >= 0 && at + 2 < 64 * 4) {
				for (int k = 0; k < 3; k++) {
					spec[k] += 0.1f * s3d_list_f(fragmentConstants, (uint32_t)(at + k));
				}
			}
		}
		for (int k = 0; k < 3; k++) {
			c->fconst0[k] = light[k] < 0.0f ? 0.0f : light[k] > 1.0f ? 1.0f : light[k];
			c->fconst1[k] = spec[k] < 0.0f ? 0.0f : spec[k] > 1.0f ? 1.0f : spec[k];
		}
		static bool litEnvDbg;
		if (!litEnvDbg && !c->litEnv) {
			litEnvDbg = true;
			pica_note("Stage3D PICA: lit shader uses the constant approximation (LightEnv plan: %d light(s), normal vary v%d)",
				(int)c->fplan.litEnvLights, (int)c->fplan.litNormalVary);
		}
		c->fconst0[3] = 1.0f;
		c->fconst1[3] = 0.0f;
		if (c->fplan.litDiffuseCount > 1 || c->fplan.litSpecCount > 1) {
			static bool multiNoted;
			if (!multiNoted) {
				multiNoted = true;
				pica_note("Stage3D PICA: multi-light lit plan (%d diffuse, %d specular)",
					(int)c->fplan.litDiffuseCount, (int)c->fplan.litSpecCount);
			}
		}
		if (c->litEnv) {
			static bool envNoted;
			if (!envNoted) {
				envNoted = true;
				pica_note("Stage3D PICA: hardware fragment lighting active (%d directional light(s), C3D_LightEnv)", (int)c->litEnvLights);
				pica_note("Stage3D PICA: LightEnv light0 dir=(%.3f,%.3f,%.3f) col=(%.3f,%.3f,%.3f) amb=(%.3f,%.3f,%.3f) spec=(%.3f,%.3f,%.3f)",
					c->litEnvDir[0][0], c->litEnvDir[0][1], c->litEnvDir[0][2], c->litEnvCol[0][0], c->litEnvCol[0][1], c->litEnvCol[0][2],
					c->fconst0[0], c->fconst0[1], c->fconst0[2], c->fconst1[0], c->fconst1[1], c->fconst1[2]);
			}
		}
		if (c->fplan.litShadowMap) {
			static bool shadowNoted;
			if (!shadowNoted) {
				shadowNoted = true;
				pica_note("Stage3D PICA: shadow-mapped lit approximation (albedo*light pass; 2-tap PCF mask pass)");
			}
		}
	}
	if (c->fplan.terrainSplat) {
		static bool terrainNoted;
		if (!terrainNoted) {
			terrainNoted = true;
			pica_note("Stage3D PICA: terrain splat approximation (2 layers + mask + lit)");
		}
	}
	if (c->fplan.blurApprox) {
		float step = 0.0f, scale = 0.0f;
		if (fragmentConstants != NULL) {
			int stAt = (int)c->fplan.blurStepReg * 4 + (int)c->fplan.blurStepComp;
			int scAt = (int)c->fplan.blurScaleReg * 4 + (int)c->fplan.blurScaleComp;
			if (stAt >= 0 && stAt < 64 * 4) {
				step = s3d_list_f(fragmentConstants, (uint32_t)stAt);
			}
			if (scAt >= 0 && scAt < 64 * 4) {
				scale = s3d_list_f(fragmentConstants, (uint32_t)scAt);
			}
		}
		int taps = (int)c->fplan.blurTaps;
		int radius = (int)((float)taps * 0.354f + 0.5f);
		if (radius < 1) {
			radius = 1;
		}
		c->blurStep = step * (float)radius;
		float mult = scale * (float)taps / 3.0f;
		if (!(mult > 0.0f)) {
			mult = 0.0f;
		}
		if (mult > 1.0f) {
			mult = 1.0f;
		}
		for (int k = 0; k < 4; k++) {
			c->fconst0[k] = mult;
		}
		static bool blurNoted;
		if (!blurNoted) {
			blurNoted = true;
			pica_note("Stage3D PICA: multi-tap blur plan (3 TEV taps, taps %d, step %.4f, weight %.3f)", taps, c->blurStep, mult);
		}
	}
	if (c->fplan.hasTex) {
		bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
		uint32_t wrapMode = (c->fplan.sampFlags >> 20) & 3u;
		if (rttTex0 >= 0) {
			if (rtIdx < 0) {
				s3dRtts[rttTex0].sampled = true;
			}
		} else if (c->fplan.isCube && c->fplan.projTex && cubeFaces != NULL) {
			/* Static cubemap used for reflection (EnvMapMethod): sample a 2D face so projective UVs
			 * map cleanly instead of collapsing onto a cubemap seam. */
			BitmapData *face = NULL;
			static const int cubeOrder[6] = {4, 5, 0, 1, 2, 3};
			for (int k = 0; k < 6; k++) {
				int idx = c->fplan.sampler * 6 + cubeOrder[k];
				if (idx < (int)cubeFaces->length) {
					face = any_to_obj(List_get(cubeFaces, idx));
					if (face != NULL) {
						break;
					}
				}
			}
			c->tex = s3d_get_tex2d(face, lin, 0, 0);
		} else if (c->fplan.isCube && cubeFaces != NULL) {
			BitmapData *faces[6] = {NULL};
			int8_t cs[6] = {-1, -1, -1, -1, -1, -1};
			bool allRtt = true;
			for (int f = 0; f < 6; f++) {
				int idx = c->fplan.sampler * 6 + f;
				if (idx < (int)cubeFaces->length) {
					faces[f] = any_to_obj(List_get(cubeFaces, idx));
				}
				cs[f] = faces[f] != NULL ? (int8_t)s3d_find_rtt((uintptr_t)faces[f]) : -1;
				if (cs[f] < 0) {
					allRtt = false;
				}
			}
			if (allRtt && !c->fplan.projTex) {
				int side = s3d_rtt_side(s3dRtts[cs[0]].w, s3dRtts[cs[0]].h);
				int8_t g = s3d_cube_rtt_for(cs, side);
				if (g >= 0) {
					c->cubeRtt = g;
					c->tex = &s3dCubeRtts[g].tex;
					if (rtIdx < 0) {
						for (int f = 0; f < 6; f++) {
							s3dRtts[cs[f]].sampled = true;
						}
					}
				}
			}
			if (c->cubeRtt < 0) {
				c->tex = s3d_get_tex_cube(faces, lin);
			}
		} else if (textures != NULL && c->fplan.sampler < (int)textures->length) {
			BitmapData *bd = any_to_obj(List_get(textures, c->fplan.sampler));
			if (bd != NULL && !(c->fplan.sampler == 3 && bd->solid && bd->solidColor == S3D_PROCTEX_MARKER)) {
				uint32_t mip1 = (c->fplan.sampFlags >> 24) & 0xFu;
				c->tex = s3d_get_tex2d(bd, lin, wrapMode, mip1);
			}
		}
		if (c->fplan.hasTex2) {
			if (rttTex1 >= 0) {
				if (rtIdx < 0) {
					s3dRtts[rttTex1].sampled = true;
				}
			} else if (textures != NULL && c->fplan.sampler2 < (int)textures->length) {
				bool lin2 = ((c->fplan.sampFlags2 >> 28) & 0xFu) != 0;
				uint32_t wrapMode2 = (c->fplan.sampFlags2 >> 20) & 3u;
				BitmapData *bd2 = any_to_obj(List_get(textures, c->fplan.sampler2));
				uint32_t mip2 = (c->fplan.sampFlags2 >> 24) & 0xFu;
				if (bd2 != NULL && !(c->fplan.sampler2 == 3 && bd2->solid && bd2->solidColor == S3D_PROCTEX_MARKER)) {
					c->tex2 = s3d_get_tex2d(bd2, lin2, wrapMode2, mip2);
				}
			}
		}
		if (c->fplan.terrainSplat && textures != NULL) {
			if (c->fplan.sampler2 < (int)textures->length) {
				bool linm = ((c->fplan.sampFlags2 >> 28) & 0xFu) != 0;
				uint32_t wrapm = (c->fplan.sampFlags2 >> 20) & 3u;
				uint32_t mipm = (c->fplan.sampFlags2 >> 24) & 0xFu;
				BitmapData *bdm = any_to_obj(List_get(textures, c->fplan.sampler2));
				c->tex2 = s3d_get_tex2d(bdm, linm, wrapm, mipm);
			}
			if (c->fplan.sampler3 < (int)textures->length) {
				bool lin3 = ((c->fplan.sampFlags3 >> 28) & 0xFu) != 0;
				uint32_t wrap3 = (c->fplan.sampFlags3 >> 20) & 3u;
				uint32_t mip3 = (c->fplan.sampFlags3 >> 24) & 0xFu;
				BitmapData *bd3 = any_to_obj(List_get(textures, c->fplan.sampler3));
				c->tex3 = s3d_get_tex2d(bd3, lin3, wrap3, mip3);
			}
		}
	}

	/* fs3 sampled with no texture bound: the PICA procedural noise unit feeds TEV GPU_TEXTURE3. */
	if (c->fplan.hasTex && !c->fplan.isCube && !c->fplan.projTex && !c->fplan.hasTex2 &&
		c->fplan.sampler == 3 && c->tex == NULL) {
		c->procTex = true;
		c->fplan.procTex = true;
	}
	/* Real material: albedo texture (fs0) multiplied by procedural noise from an unbound fs3. */
	if (c->fplan.hasTex2 && c->fplan.tex2Mul && !c->fplan.isCube && !c->fplan.projTex &&
		c->fplan.sampler2 == 3 && c->tex2 == NULL && c->tex != NULL) {
		c->procTex2 = true;
	}

	if (rtIdx < 0) {
		s3dBackKey = (uintptr_t)target;
		s3d_update_backbuffer(target->width, target->height, Port_sceneScale);
		s3dHasFrame = true;
	}
	return true;
}

static bool s3d_hw_has_backbuffer(const BitmapData *backBuffer)
{
	return s3dHasFrame && s3dTarget[0] != NULL && (uintptr_t)backBuffer == s3dBackKey;
}

/* ---- PICA200 replay (inside Gpu3ds_render, before play()) -------------------------------- */

static u32 s3d_pack_rgba(const float f[4])
{
	uint32_t cr = (uint32_t)(f[0] < 0 ? 0 : f[0] > 1 ? 255 : f[0] * 255.0f + 0.5f);
	uint32_t cg = (uint32_t)(f[1] < 0 ? 0 : f[1] > 1 ? 255 : f[1] * 255.0f + 0.5f);
	uint32_t cb = (uint32_t)(f[2] < 0 ? 0 : f[2] > 1 ? 255 : f[2] * 255.0f + 0.5f);
	uint32_t ca = (uint32_t)(f[3] < 0 ? 0 : f[3] > 1 ? 255 : f[3] * 255.0f + 0.5f);
	return (ca << 24) | (cb << 16) | (cg << 8) | cr;
}

static GPU_STENCILOP s3d_stencil_op(int32_t action)
{
	switch (action) {
	case AGAL_STENCIL_ZERO: return GPU_STENCIL_ZERO;
	case AGAL_STENCIL_SET: return GPU_STENCIL_REPLACE;
	case AGAL_STENCIL_INVERT: return GPU_STENCIL_INVERT;
	case AGAL_STENCIL_INCREMENT_SATURATE: return GPU_STENCIL_INCR;
	case AGAL_STENCIL_DECREMENT_SATURATE: return GPU_STENCIL_DECR;
	case AGAL_STENCIL_INCREMENT_WRAP: return GPU_STENCIL_INCR_WRAP;
	case AGAL_STENCIL_DECREMENT_WRAP: return GPU_STENCIL_DECR_WRAP;
	default: return GPU_STENCIL_KEEP;
	}
}

static bool s3d_cmd_stencil_active(const S3DCmd *c)
{
	return c->stencilFrontCompare != AGAL_CMP_ALWAYS || c->stencilFrontPass != AGAL_STENCIL_KEEP ||
		c->stencilFrontDepthFail != AGAL_STENCIL_KEEP || c->stencilFrontStencilFail != AGAL_STENCIL_KEEP ||
		c->stencilBackCompare != AGAL_CMP_ALWAYS || c->stencilBackPass != AGAL_STENCIL_KEEP ||
		c->stencilBackDepthFail != AGAL_STENCIL_KEEP || c->stencilBackStencilFail != AGAL_STENCIL_KEEP;
}

static void s3d_stencil_apply_face(const S3DCmd *c, bool back)
{
	int32_t cmp = back ? c->stencilBackCompare : c->stencilFrontCompare;
	int32_t pass = back ? c->stencilBackPass : c->stencilFrontPass;
	int32_t dfail = back ? c->stencilBackDepthFail : c->stencilFrontDepthFail;
	int32_t sfail = back ? c->stencilBackStencilFail : c->stencilFrontStencilFail;
	C3D_StencilTest(true, s3d_cmp(cmp), c->stencilRef, c->stencilReadMask, c->stencilWriteMask);
	C3D_StencilOp(s3d_stencil_op(sfail), s3d_stencil_op(dfail), s3d_stencil_op(pass));
}

/* Emits the indexed draw with its stencil test. The PICA200 has one stencil state per draw, so
 * when front and back faces differ and neither is culled, the triangle list is drawn twice: front
 * faces with back-face culling, then back faces with front-face culling (disjoint pixels). */
static void s3d_fog_apply(const S3DCmd *c); /* defined below */

static void s3d_lit_env_apply(const S3DCmd *c);

static void s3d_emit_draw(const S3DCmd *c)
{
	s3d_fog_apply(c);
	s3d_lit_env_apply(c);
	bool stActive = s3d_cmd_stencil_active(c);
	bool faceDiff = c->stencilFrontCompare != c->stencilBackCompare ||
		c->stencilFrontPass != c->stencilBackPass || c->stencilFrontDepthFail != c->stencilBackDepthFail ||
		c->stencilFrontStencilFail != c->stencilBackStencilFail;
	if (stActive && faceDiff && c->cullFace == 0) {
		C3D_CullFace(GPU_CULL_FRONT_CCW); /* keep front (clockwise) faces */
		s3d_stencil_apply_face(c, false);
		C3D_DrawElements(GPU_TRIANGLES, c->idxCount, C3D_UNSIGNED_SHORT, c->ibo);
		C3D_CullFace(GPU_CULL_BACK_CCW); /* keep back faces */
		s3d_stencil_apply_face(c, true);
		C3D_DrawElements(GPU_TRIANGLES, c->idxCount, C3D_UNSIGNED_SHORT, c->ibo);
		return;
	}
	if (stActive) {
		s3d_stencil_apply_face(c, faceDiff && c->cullFace == 1);
	} else {
		C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
	}
	C3D_DrawElements(GPU_TRIANGLES, c->idxCount, C3D_UNSIGNED_SHORT, c->ibo);
}

/* what a picture shows when it is not the whole back buffer: the shift of it in clip space, its box in the target (from the
   lower left corner) and where the back buffer's own left lower corner is in the target (for the scissors) */
typedef struct {
	float x, y;
	int boxL, boxB, boxR, boxT;
	float left, bottom;
	int viewX, viewY; /* the viewport's corner: nothing is drawn outside the viewport, so it lies where the picture begins */
} S3DPart;

/* scissor of the target itself: none, or the part's box */
static void s3d_scissor_none(const S3DPart *part)
{
	if (part != NULL) {
		C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)part->boxL, (u32)part->boxB, (u32)part->boxR, (u32)part->boxT);
	} else {
		C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	}
}

/* Hardware fog unit (PICA "fog/gas" stage, run after the TEV stages). A GPU_FOG <-> GPU_NO_FOG switch in
 * the middle of a frame loses the following draws on real hardware (emulators hide it), so the mode is
 * set once (GPU_FOG, plain density) and "no fog" is the 128-entry identity table: visibility 1, slope 0
 * at every depth. The LUT is bound once here; a scene that wants fog rebinds its own table instead of
 * touching the mode. */
static C3D_FogLut s3dFogIdent;
static bool s3dFogInited;

static void s3d_fog_init(void)
{
	if (s3dFogInited) {
		return;
	}
	float d[256];
	for (int i = 0; i < 128; i++) {
		d[i] = 1.0f;      /* fog visibility: 1 = no fog at this depth */
		d[i + 128] = 0.0f; /* per-step slope of the visibility curve */
	}
	FogLut_FromArray(&s3dFogIdent, d);
	C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
	C3D_FogColor(0u);
	C3D_FogLutBind(&s3dFogIdent);
	s3dFogInited = true;
	pica_note("Stage3D PICA: fog unit on (GPU_FOG, plain density), LUT[0]=%08lx LUT[1]=%08lx",
		(unsigned long)s3dFogIdent.data[0], (unsigned long)s3dFogIdent.data[1]);
}

static C3D_FogLut s3dFogScene;
static bool s3dFogActive;

/* Visibility table for one fogged draw (Away3D FogMethod), from the constants captured at record
 * time and the draw's mvp rows in its vertex constants (vconst[8..11] = clip-z row r2,
 * vconst[12..15] = clip-w row r3):
 *   fog index i <-> z_agal = i/128       (measured: fog_index = 128*z_agal for m44 vt5; mov op, vt5)
 *   Away3D's fog coordinate is the interpolated clip z, and the projection rows satisfy
 *   r2.xyz ~ a * r3.xyz with r2.w = a*r3.w + b  ->  w_clip = b/(z_agal - a)
 *   clipZ = a*w_clip + b                (covers tilted/rotated cameras whose w is not along z)
 *   visibility = 1 - sat((clipZ - minDistance) * 1/(maxDistance - minDistance))
 * Draws whose rows are not proportional (no perspective clip pair) keep the identity table. */
static bool s3d_fog_build(const S3DCmd *c, C3D_FogLut *lut)
{
	if (!c->fog || c->fogInvRange <= 0.0f || c->vconstCount < 4) {
		return false;
	}
	float r2x = c->vconst[8], r2y = c->vconst[9], r2z = c->vconst[10], r2w = c->vconst[11];
	float r3x = c->vconst[12], r3y = c->vconst[13], r3z = c->vconst[14], r3w = c->vconst[15];
	float n3 = r3x * r3x + r3y * r3y + r3z * r3z;
	float n2 = r2x * r2x + r2y * r2y + r2z * r2z;
	if (n3 < 1e-8f || n2 < 1e-8f) {
		return false;
	}
	float a = (r2x * r3x + r2y * r3y + r2z * r3z) / n3;
	float b = r2w - a * r3w;
	if (fabsf(b) < 1e-6f) {
		return false;
	}
	/* r2.xyz must be parallel to r3.xyz (perspective pair) */
	float px = r2x - a * r3x, py = r2y - a * r3y, pz = r2z - a * r3z;
	if (px * px + py * py + pz * pz > 1e-4f * n2) {
		return false;
	}
	float vals[128], data[256];
	for (int i = 0; i < 128; i++) {
		float z = (float)i / 128.0f; /* measured on real game shaders: fog_index = 128 * z_agal */
		float ratio = 0.0f;
		if (z < 1.0f && fabsf(z - a) > 1e-5f) {
			float w = b / (z - a);
			float clipZ = a * w + b;
			ratio = (clipZ - c->fogMin) * c->fogInvRange;
			if (ratio < 0.0f) {
				ratio = 0.0f;
			} else if (ratio > 1.0f) {
				ratio = 1.0f;
			}
		}
		vals[i] = 1.0f - ratio;
	}
	vals[127] = 1.0f; /* the 2D layer draws at z_agal = 1 (index 128 -> 127): keep it unfogged */
	for (int i = 0; i < 128; i++) {
		data[i] = vals[i];
		data[i + 128] = i < 127 ? vals[i + 1] - vals[i] : 0.0f;
	}
	FogLut_FromArray(lut, data);
	return true;
}

static void s3d_fog_apply(const S3DCmd *c)
{
	if (!s3d_fog_build(c, &s3dFogScene)) {
		return;
	}
	uint32_t ch[3];
	for (int k = 0; k < 3; k++) {
		float v = c->fogColor[k];
		ch[k] = (uint32_t)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f);
	}
	uint32_t abgr = ch[0] | (ch[1] << 8) | (ch[2] << 16) | 0xFF000000u;
	/* The mode stays GPU_FOG (never NO_FOG: a switch loses draws on hardware); asserting it here
	 * also repairs a mode the 2D layer may have reset between frames. */
	C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
	C3D_FogColor(abgr); /* ABGR8888 */
	C3D_FogLutBind(&s3dFogScene);
	s3dFogActive = true;
}

static C3D_LightEnv s3dLitEnv;
static C3D_Light s3dLitLights[4];
static C3D_LightLut s3dLitSpecLuts[4];
static int s3dLitSpecBucket = -1;
static bool s3dLitEnvInit;

static void s3d_lit_env_apply(const S3DCmd *c)
{
	if (!c->litEnv) {
		C3D_LightEnvBind(NULL);
		return;
	}
	if (!s3dLitEnvInit) {
		static const float glossBuckets[4] = {5.0f, 16.0f, 32.0f, 64.0f};
		C3D_LightEnvInit(&s3dLitEnv);
		for (int i = 0; i < 4; i++) {
			C3D_LightInit(&s3dLitLights[i], &s3dLitEnv);
			C3D_LightEnable(&s3dLitLights[i], false);
			LightLut_Phong(&s3dLitSpecLuts[i], glossBuckets[i]);
		}
		C3D_LightEnvAmbient(&s3dLitEnv, 0.0f, 0.0f, 0.0f);
		C3D_LightEnvClampHighlights(&s3dLitEnv, true);
		static const C3D_Material mtl = {
			{0.0f, 0.0f, 0.0f}, /* ambient (added by TEV as the fc0 constant) */
			{1.0f, 1.0f, 1.0f}, /* diffuse */
			{1.0f, 1.0f, 1.0f}, /* specular0 (modulated per light by C3D_LightSpecular0 + GPU_LUT_D0) */
			{0.0f, 0.0f, 0.0f}, /* specular1 */
			{0.0f, 0.0f, 0.0f}, /* emission */
		};
		C3D_LightEnvMaterial(&s3dLitEnv, &mtl);
		s3dLitEnvInit = true;
	}
	int bucket = c->litEnvGloss < 12.0f ? 0 : c->litEnvGloss < 24.0f ? 1 : c->litEnvGloss < 48.0f ? 2 : 3;
	if (bucket != s3dLitSpecBucket) {
		C3D_LightEnvLut(&s3dLitEnv, GPU_LUT_D0, GPU_LUTINPUT_NH, false, &s3dLitSpecLuts[bucket]);
		s3dLitSpecBucket = bucket;
	}
	/* Re-assert bump mode before bind so citro3d marks the shared LightEnv registers dirty. */
	C3D_LightEnvBumpMode(&s3dLitEnv, GPU_BUMP_NOT_USED);
	C3D_LightEnvBind(&s3dLitEnv);
	int nl = (int)c->litEnvLights;
	if (nl < 1) {
		nl = 1;
	}
	if (nl > 4) {
		nl = 4;
	}
	for (int i = 0; i < 4; i++) {
		C3D_Light *l = &s3dLitLights[i];
		if (i < nl) {
			C3D_LightEnable(l, true);
			C3D_FVec dir = FVec4_New(-c->litEnvDir[i][0], -c->litEnvDir[i][1], -c->litEnvDir[i][2], 0.0f);
			C3D_LightPosition(l, &dir);
			C3D_LightDiffuse(l, c->litEnvCol[i][0], c->litEnvCol[i][1], c->litEnvCol[i][2]);
			C3D_LightSpecular0(l, c->litEnvSpec[i][0], c->litEnvSpec[i][1], c->litEnvSpec[i][2]);
			C3D_LightSpecular1(l, 0.0f, 0.0f, 0.0f);
			C3D_LightAmbient(l, 0.0f, 0.0f, 0.0f);
		} else {
			C3D_LightEnable(l, false);
		}
	}
}

static C3D_ProcTex s3dProcTex;
static C3D_ProcTexLut s3dProcNoiseLut, s3dProcMapLut;
static C3D_ProcTexColorLut s3dProcColorLut;
static bool s3dProcReady;

static void s3d_proctex_prepare(void)
{
	if (s3dProcReady) {
		return;
	}
	s3dProcReady = true;
	float ramp[129];
	u32 cols[256];
	for (int i = 0; i < 129; i++) {
		ramp[i] = i < 128 ? (float)i / 127.0f : 1.0f;
	}
	for (int i = 0; i < 256; i++) {
		cols[i] = 0xFF000000u | ((u32)i << 16) | ((u32)i << 8) | (u32)i;
	}
	C3D_ProcTexInit(&s3dProcTex, 0, 255);
	C3D_ProcTexClamp(&s3dProcTex, GPU_PT_REPEAT, GPU_PT_REPEAT);
	C3D_ProcTexCombiner(&s3dProcTex, false, GPU_PT_U, GPU_PT_U);
	C3D_ProcTexShift(&s3dProcTex, GPU_PT_NONE, GPU_PT_NONE);
	C3D_ProcTexNoiseCoefs(&s3dProcTex, C3D_ProcTex_UV, 0.35f, 16.0f, 0.1f);
	C3D_ProcTexLodBias(&s3dProcTex, 0.0f);
	ProcTexLut_FromArray(&s3dProcNoiseLut, ramp);
	ProcTexLut_FromArray(&s3dProcMapLut, ramp);
	ProcTexColorLut_Write(&s3dProcColorLut, cols, 0, 256);
	C3D_ProcTexLutBind(GPU_LUT_NOISE, &s3dProcNoiseLut);
	C3D_ProcTexLutBind(GPU_LUT_RGBMAP, &s3dProcMapLut);
	C3D_ProcTexColorLutBind(&s3dProcColorLut);
}

static void s3d_replay_target(C3D_FrameBuf *fb, int vpW, int vpH, int8_t matchRt, float eyeOffset, float zConv, const S3DPart *part)
{
	if (fb == NULL) {
		return;
	}
	const bool hasDepth = matchRt < 0 || s3dRtts[matchRt].depth;
	C3D_SetFrameBuf(fb);
	C3D_SetViewport(part != NULL ? (u32)part->viewX : 0, part != NULL ? (u32)part->viewY : 0, (u32)vpW, (u32)vpH);
	s3d_scissor_none(part);
	C3D_DepthMap(true, -1.0f, 0.0f);
	C3D_FragOpMode(GPU_FRAGOPMODE_GL);
	C3D_ColorLogicOp(GPU_LOGICOP_COPY);
	C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
	C3D_LightEnvBind(NULL);

	S3DVProg *lastProg = NULL;
	float lastEye = 0.0f, lastConv = 0.0f, lastBlur = 0.0f;
	bool scOn = false;
	int scL = 0, scT = 0, scR = 0, scB = 0;
	C3D_AttrInfo attr;
	C3D_BufInfo buf;
	bool lastAttrValid = false;
	uint32_t lastAttrMask = 0;
	void *lastVbo[S3D_MAX_SLOTS];
	uint8_t lastAttrOff[S3D_MAX_SLOTS];
	uint8_t lastAttrFmt[S3D_MAX_SLOTS];
	uint8_t lastAttrStride[S3D_MAX_SLOTS];
	memset(s3dLastVValid, 0, sizeof s3dLastVValid);
	int rttDraws = 0, rttClears = 0;
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->rtIdx != matchRt) {
			continue;
		}
		if (gpuCmdBufOffset + 0x1000u >= gpuCmdBufSize) {
			restart_queue();
			C3D_SetFrameBuf(fb);
			C3D_SetViewport(part != NULL ? (u32)part->viewX : 0, part != NULL ? (u32)part->viewY : 0, (u32)vpW, (u32)vpH);
			s3d_scissor_none(part);
			C3D_DepthMap(true, -1.0f, 0.0f);
			C3D_FragOpMode(GPU_FRAGOPMODE_GL);
			C3D_ColorLogicOp(GPU_LOGICOP_COPY);
			C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
			scOn = false;
			lastProg = NULL;
			lastAttrValid = false;
			memset(s3dLastVValid, 0, sizeof s3dLastVValid);
		}
		if (c->isClear) {
			rttClears++;
			C3D_ClearBits bits = 0;
			if ((c->clearMask & AGAL_CLEAR_COLOR) != 0) {
				bits |= C3D_CLEAR_COLOR;
			}
			if ((c->clearMask & (AGAL_CLEAR_DEPTH | AGAL_CLEAR_STENCIL)) != 0 && hasDepth) {
				/* PICA's D24S8 buffer is cleared by a memory fill of the whole 32-bit word
				 * (24-bit depth | 8-bit stencil in the high byte); depth and stencil clear together. */
				bits |= C3D_CLEAR_DEPTH;
			}
			if (bits != 0) {
				uint32_t clearDepth = (c->clearDepth & 0xFFFFFFu) | (((uint32_t)c->clearStencil & 0xFFu) << 24);
				C3D_FrameBufClear(fb, bits, c->clearColor, clearDepth);
			}
			continue;
		}
		if (c->cullFace == 3) {
			continue;
		}
		if ((c->rttTex[0] >= 0 && s3dRtts[c->rttTex[0]].rt == NULL) || (c->rttTex[1] >= 0 && s3dRtts[c->rttTex[1]].rt == NULL)) {
			continue; /* its picture found no room: without one it would be a white area */
		}
		if (!c->fplan.hasTex && !c->fplan.zfade && !c->fplan.tevChain && !c->depthMask && c->blendSrc == 1 && c->blendDst == 3) {
			/* ADAPTATION: untextured screen-blend fog passes (ONE, ONE_MINUS_SRC_COLOR) compute
			 * per-pixel fog alpha from distance/varying; TEV has no fog factor and falls back to
			 * fc0=(1,1,1,1), which blends solid white over the entire scene. */
			continue;
		}
		if (c->fplan.hasTex && c->blendDst == 1 && (c->blendSrc == 1 || c->blendSrc == 4)) {
			/* ADAPTATION: MultiPassMaterial secondary light passes (ADD) re-draw the exact same
			 * opaque mesh; TEV does not compute per-light attenuation so adding full albedo blows
			 * lit surfaces out to solid white. */
			bool dupOpaque = false;
			for (int p = 0; p < i; p++) {
				const S3DCmd *prev = s3d_cmd_at(p);
				if (!prev->isClear && prev->rtIdx == matchRt && prev->blendDst == 0 &&
					prev->vbo[0] == c->vbo[0] && prev->ibo == c->ibo) {
					dupOpaque = true;
					break;
				}
			}
			if (dupOpaque) {
				continue;
			}
		}
		float drawEye = (c->rttTex[0] >= 0 || c->rttTex[1] >= 0) ? 0.0f : eyeOffset;
		float drawConv = (c->rttTex[0] >= 0 || c->rttTex[1] >= 0) ? 0.0f : zConv;
		float fourth = c->blurStep;
		if (part != NULL) {
			drawEye = part->x;
			drawConv = 0.0f;
			if ((c->vprog->flags & (S3D_VPROG_BLUR_X | S3D_VPROG_BLUR_Y)) == 0) {
				fourth = part->y;
			}
		}
		if (c->vprog != lastProg || drawEye != lastEye || drawConv != lastConv || fourth != lastBlur) {
			if (c->vprog != lastProg) {
				memset(s3dLastVValid, 0, sizeof s3dLastVValid);
				lastAttrValid = false;
			}
			C3D_BindProgram(&c->vprog->prog);
			if (c->vprog->maxConst <= 92) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 92, 0.001953125f, 0.001953125f, 0.0f, 0.0f);
			}
			if (c->vprog->maxConst <= 93) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 93, 0.15915494f, 2.0f, 4.0f, 0.225f);
			}
			if (c->vprog->maxConst <= 94) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
			}
			int maxA0 = c->vprog->hasRel ? ((int)c->vprog->maxConst - 1 - (int)c->vprog->maxRelOff) : 0;
			if (maxA0 < 0) {
				maxA0 = 0;
			}
			C3D_FVUnifSet(GPU_VERTEX_SHADER, 95, drawEye, -drawConv, (float)maxA0, fourth);
			lastProg = c->vprog;
			lastEye = drawEye;
			lastConv = drawConv;
			lastBlur = fourth;
		}
		for (int r = 0; r < c->vconstCount; r++) {
			const float *fc = &c->vconst[r * 4];
			if (!s3dLastVValid[r] || memcmp(&s3dLastVConst[r * 4], fc, 16) != 0) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, r, fc[0], fc[1], fc[2], fc[3]);
				memcpy(&s3dLastVConst[r * 4], fc, 16);
				s3dLastVValid[r] = 1;
			}
		}

		if (!lastAttrValid || lastAttrMask != c->vprog->attrMask ||
			memcmp(lastVbo, c->vbo, sizeof lastVbo) != 0 ||
			memcmp(lastAttrOff, c->attrOff, sizeof lastAttrOff) != 0 ||
			memcmp(lastAttrFmt, c->attrFmt, sizeof lastAttrFmt) != 0 ||
			memcmp(lastAttrStride, c->attrStride, sizeof lastAttrStride) != 0) {
			AttrInfo_Init(&attr);
			BufInfo_Init(&buf);
			int added = 0;
			for (int s = 0; s < S3D_MAX_SLOTS; s++) {
				if ((c->vprog->attrMask & (1u << s)) == 0 || c->vbo[s] == NULL) {
					continue;
				}
				int fmt = c->attrFmt[s];
				int loader = fmt == 5 ? AttrInfo_AddLoader(&attr, s, GPU_UNSIGNED_BYTE, 4)
					: AttrInfo_AddLoader(&attr, s, GPU_FLOAT, fmt);
				const void *ptr = (const char *)c->vbo[s] + (size_t)c->attrOff[s] * 4u;
				BufInfo_Add(&buf, ptr, (ptrdiff_t)c->attrStride[s] * 4, 1, (u64)(loader >= 0 ? loader : s));
				added++;
			}
			(void)added;
			C3D_SetAttrInfo(&attr);
			C3D_SetBufInfo(&buf);
			lastAttrValid = true;
			lastAttrMask = c->vprog->attrMask;
			memcpy(lastVbo, c->vbo, sizeof lastVbo);
			memcpy(lastAttrOff, c->attrOff, sizeof lastAttrOff);
			memcpy(lastAttrFmt, c->attrFmt, sizeof lastAttrFmt);
			memcpy(lastAttrStride, c->attrStride, sizeof lastAttrStride);
		}

		if (c->scissorWidth >= 0) {
			/* in the back buffer's pixels, which the target shows smaller or larger */
			float kx = matchRt < 0 && s3dBackW > 0 ? (float)vpW / (float)s3dBackW : 1.0f;
			float ky = matchRt < 0 && s3dBackH > 0 ? (float)vpH / (float)s3dBackH : 1.0f;
			float left = part != NULL ? part->left : 0.0f, bottom = part != NULL ? part->bottom : 0.0f;
			int nl = (int)floorf(left + (float)c->scissorX * kx + 0.5f);
			int nr = (int)floorf(left + ((float)c->scissorX + (float)c->scissorWidth) * kx + 0.5f);
			int nb = (int)floorf(bottom + (float)vpH - (float)c->scissorY * ky + 0.5f);
			int nt = (int)floorf(bottom + (float)vpH - ((float)c->scissorY + (float)c->scissorHeight) * ky + 0.5f);
			int minX = part != NULL ? part->boxL : 0, maxX = part != NULL ? part->boxR : vpW;
			int minY = part != NULL ? part->boxB : 0, maxY = part != NULL ? part->boxT : vpH;
			nl = nl < minX ? minX : nl, nr = nr > maxX ? maxX : nr;
			nt = nt < minY ? minY : nt, nb = nb > maxY ? maxY : nb;
			if (nr <= nl || nb <= nt) {
				continue; /* empty scissor: no colour or depth writes (the software path skips it too) */
			}
			if (!scOn || nl != scL || nt != scT || nr != scR || nb != scB) {
				C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)nl, (u32)nt, (u32)nr, (u32)nb);
				scOn = true;
				scL = nl; scT = nt; scR = nr; scB = nb;
			}
		} else if (scOn) {
			s3d_scissor_none(part);
			scOn = false;
		}
		bool wantKil = c->fplan.hasKil && !c->fplan.projTex;
		int kilRef = 0;
		if (wantKil && c->fplan.hasKilConst) {
			float kt = c->kilThreshold;
			if (!(kt > 0.0f)) { kt = 0.0f; }
			if (kt > 1.0f) { kt = 1.0f; }
			kilRef = (int)(kt * 255.0f);
			static bool kilNoted;
			if (!kilNoted) {
				kilNoted = true;
				pica_note("Stage3D PICA: alpha cutout threshold from shader constant");
			}
		}
		GPU_WRITEMASK writeMask = (GPU_WRITEMASK)((c->colorMask & 0x0F) | (c->depthMask ? GPU_WRITE_DEPTH : 0));
		if (hasDepth) {
			C3D_DepthTest(true, s3d_cmp(c->depthCompare), writeMask);
		} else {
			C3D_DepthTest(false, GPU_ALWAYS, (GPU_WRITEMASK)(writeMask & GPU_WRITE_COLOR));
		}
		/* Match stage3d_render.c:3172 (y-down CW = area > 0 kept for cull=2/BACK -> GPU_CULL_FRONT_CCW keeps CW). */
		C3D_CullFace(c->cullFace == 1 ? GPU_CULL_BACK_CCW : c->cullFace == 2 ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE);
		C3D_AlphaTest(wantKil, GPU_GREATER, kilRef);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
			s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst),
			s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst));

		C3D_Tex *t0 = c->rttTex[0] >= 0 ? (s3dRtts[c->rttTex[0]].rt != NULL ? &s3dRtts[c->rttTex[0]].tex : NULL) : c->tex;
		C3D_Tex *t1 = c->rttTex[1] >= 0 ? (s3dRtts[c->rttTex[1]].rt != NULL ? &s3dRtts[c->rttTex[1]].tex : NULL) : c->tex2;

		if (c->procTex) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *eP = C3D_GetTexEnv(0);
			C3D_TexEnvSrc(eP, C3D_Both, GPU_TEXTURE3, 0, 0);
			C3D_TexEnvFunc(eP, C3D_Both, GPU_REPLACE);
			/* replicate the red channel (gray ramp from the color LUT) to G/B as well: the PICA procTex
			 * output seen in Azahar carries the mapped scalar in G while R/B come from the color table. */
			C3D_TexEnvOpRgb(eP, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_R);
			s3d_proctex_prepare();
			C3D_ProcTexBind(0, &s3dProcTex);
			s3d_emit_draw(c);
			C3D_ProcTexBind(0, NULL); /* mandatory after the draw */
			static int procNoted;
			if (procNoted < 2) {
				procNoted++;
				pica_note("Stage3D PICA: procedural noise texture bound for untextured fs3 draw (C3D_ProcTex, TEV GPU_TEXTURE3)");
			}
			rttDraws++;
			continue;
		}

		if (c->fplan.tevChain && (t0 != NULL || !c->fplan.hasTex) && (!c->fplan.hasTex2 || t1 != NULL)) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			if (c->rttTex[0] < 0 && t0 != NULL) {
				bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
				uint32_t wm = (c->fplan.sampFlags >> 20) & 3u;
				C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(t0, s3d_wrap_u(wm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
					s3d_wrap_v(wm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
			}
			if (t0 != NULL) {
				C3D_TexBind(0, t0);
			}
			if (c->fplan.hasTex2) {
				if (c->rttTex[1] < 0) {
					bool lin2 = ((c->fplan.sampFlags2 >> 28) & 0xFu) != 0;
					uint32_t wm2 = (c->fplan.sampFlags2 >> 20) & 3u;
					C3D_TexSetFilter(t1, lin2 ? GPU_LINEAR : GPU_NEAREST, lin2 ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(t1, s3d_wrap_u(wm2) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(wm2) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
				}
				C3D_TexBind(1, t1);
			}
			for (int st = 0; st < (int)c->fplan.tevStageCount; st++) {
				C3D_TexEnv *env = C3D_GetTexEnv(st);
				uint8_t leaf = c->fplan.tevLeaf[st];
				GPU_TEVSRC lsrc = leaf == 1 ? GPU_TEXTURE0 : leaf == 2 ? GPU_TEXTURE1 : leaf == 3 ? GPU_PRIMARY_COLOR : GPU_CONSTANT;
				if (leaf == 0) {
					C3D_TexEnvColor(env, s3d_pack_rgba(c->tevColor[st]));
				}
				if (st == 0) {
					C3D_TexEnvSrc(env, C3D_Both, lsrc, 0, 0);
					C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
				} else {
					uint8_t fn = c->fplan.tevFunc[st];
					if (c->fplan.tevScale[st] != 0) {
						C3D_TexEnvScale(env, C3D_Both, c->fplan.tevScale[st] == 1 ? GPU_TEVSCALE_2 : GPU_TEVSCALE_4);
					}
					if (fn == 5) {
						C3D_TexEnvSrc(env, C3D_RGB, lsrc, GPU_PREVIOUS, GPU_PREVIOUS);
						C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR);
						C3D_TexEnvFunc(env, C3D_RGB, GPU_MULTIPLY_ADD);
						C3D_TexEnvSrc(env, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
					} else if (fn == 3) {
						C3D_TexEnvSrc(env, C3D_Both, lsrc, GPU_PREVIOUS, 0);
						C3D_TexEnvFunc(env, C3D_Both, GPU_SUBTRACT);
					} else if (fn == 2) {
						C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, lsrc, 0);
						C3D_TexEnvFunc(env, C3D_Both, GPU_ADD);
					} else if (fn == 4) {
						C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, lsrc, 0);
						C3D_TexEnvFunc(env, C3D_Both, GPU_SUBTRACT);
					} else {
						C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, lsrc, 0);
						C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
					}
				}
			}
			s3d_emit_draw(c);
			rttDraws++;
			continue;
		}
		if (c->fplan.terrainSplat && t0 != NULL && t1 != NULL && c->tex3 != NULL) {
			C3D_TexBind(0, t0);
			C3D_TexBind(1, t1);
			C3D_TexBind(2, c->tex3);
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *e0 = C3D_GetTexEnv(0);
			C3D_TexEnvSrc(e0, C3D_Both, GPU_TEXTURE0, 0, 0);
			C3D_TexEnvFunc(e0, C3D_Both, GPU_REPLACE);
			/* stage 1: layer0 * (1 - mask.r) */
			C3D_TexEnv *e1 = C3D_GetTexEnv(1);
			C3D_TexEnvSrc(e1, C3D_Both, GPU_PREVIOUS, GPU_TEXTURE1, 0);
			C3D_TexEnvOpRgb(e1, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_R, GPU_TEVOP_RGB_SRC_COLOR);
			C3D_TexEnvFunc(e1, C3D_RGB, GPU_MODULATE);
			C3D_TexEnvFunc(e1, C3D_Alpha, GPU_REPLACE);
			/* stage 2: layer1 * mask.r + previous */
			C3D_TexEnv *e2 = C3D_GetTexEnv(2);
			C3D_TexEnvSrc(e2, C3D_RGB, GPU_TEXTURE2, GPU_TEXTURE1, GPU_PREVIOUS);
			C3D_TexEnvOpRgb(e2, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_COLOR);
			C3D_TexEnvFunc(e2, C3D_RGB, GPU_MULTIPLY_ADD);
			C3D_TexEnvSrc(e2, C3D_Alpha, GPU_PREVIOUS, 0, 0);
			C3D_TexEnvFunc(e2, C3D_Alpha, GPU_REPLACE);
			int ts = 3;
			if (c->fplan.litApprox) {
				C3D_TexEnv *e3 = C3D_GetTexEnv(ts++);
				C3D_TexEnvColor(e3, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(e3, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(e3, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(e3, C3D_Alpha, GPU_PREVIOUS, 0, 0);
				C3D_TexEnvFunc(e3, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *e4 = C3D_GetTexEnv(ts++);
				C3D_TexEnvColor(e4, s3d_pack_rgba(c->fconst1));
				C3D_TexEnvSrc(e4, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(e4, C3D_RGB, GPU_ADD);
				C3D_TexEnvSrc(e4, C3D_Alpha, GPU_PREVIOUS, 0, 0);
				C3D_TexEnvFunc(e4, C3D_Alpha, GPU_REPLACE);
			}
			C3D_TexEnv *ef = C3D_GetTexEnv(ts);
			C3D_TexEnvColor(ef, 0xFFFFFFFFu);
			C3D_TexEnvSrc(ef, C3D_RGB, GPU_PREVIOUS, 0, 0);
			C3D_TexEnvFunc(ef, C3D_RGB, GPU_REPLACE);
			C3D_TexEnvSrc(ef, C3D_Alpha, GPU_CONSTANT, 0, 0);
			C3D_TexEnvFunc(ef, C3D_Alpha, GPU_REPLACE);
			s3d_emit_draw(c);
			rttDraws++;
			continue;
		}
		if (c->fplan.depthPack) {
			/* Shadow depth pass: the PICA shadow writer stores the fragment's depth into the
			 * GPU_TEX_SHADOW_2D target (the light-space mvp is already this pass's vprog). */
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			/* light z arrives as PRIMARY_COLOR (vertex epilogue) and is stored in RGB */
			C3D_TexEnv *dp0 = C3D_GetTexEnv(0);
			C3D_TexEnvSrc(dp0, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
			C3D_TexEnvFunc(dp0, C3D_Both, GPU_REPLACE);
			s3d_emit_draw(c);
			static bool dpNoted;
			if (!dpNoted) {
				dpNoted = true;
				pica_note("Stage3D PICA: shadow depth pass rendered (RGBA8 depth map, target %d)", (int)matchRt);
			}
			continue;
		}
		if (c->fplan.zfade) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			bool canFade = c->vprog != NULL && c->vprog->zFade;
			static bool zNoted;
			if (!zNoted) {
				zNoted = true;
				if (canFade) {
					pica_note("Stage3D PICA: depth-fade colour plan (fade = varying z -> PRIMARY_COLOR INTERPOLATE; fc4 range ignored)");
				} else {
					pica_note("Stage3D PICA: depth-fade colour plan (fade unavailable, base colour)");
				}
			}
			C3D_TexEnv *z0 = C3D_GetTexEnv(0);
			C3D_TexEnvColor(z0, s3d_pack_rgba(c->zfadeBase));
			C3D_TexEnvSrc(z0, C3D_Both, GPU_CONSTANT, 0, 0);
			C3D_TexEnvFunc(z0, C3D_Both, GPU_REPLACE);
			if (canFade) {
				C3D_TexEnv *z1 = C3D_GetTexEnv(1);
				C3D_TexEnvColor(z1, s3d_pack_rgba(c->zfadeTarget));
				C3D_TexEnvSrc(z1, C3D_Both, GPU_CONSTANT, GPU_PREVIOUS, GPU_PRIMARY_COLOR);
				C3D_TexEnvFunc(z1, C3D_Both, GPU_INTERPOLATE);
			}
			s3d_emit_draw(c);
			rttDraws++;
			continue;
		}
		if (c->procTex2) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_Tex *ta = c->rttTex[0] >= 0 ? &s3dRtts[c->rttTex[0]].tex : c->tex;
			C3D_TexBind(0, ta);
			C3D_TexEnv *e0 = C3D_GetTexEnv(0);
			C3D_TexEnvColor(e0, s3d_pack_rgba(c->fconst0));
			C3D_TexEnvSrc(e0, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, 0);
			C3D_TexEnvFunc(e0, C3D_RGB, GPU_MODULATE);
			C3D_TexEnvSrc(e0, C3D_Alpha, GPU_TEXTURE0, 0, 0);
			C3D_TexEnvFunc(e0, C3D_Alpha, GPU_REPLACE);
			C3D_TexEnvBufUpdate(C3D_Both, GPU_TEV_BUFFER_WRITE_CONFIG(1, 0, 0, 0));
			C3D_TexEnv *e1 = C3D_GetTexEnv(1);
			C3D_TexEnvColor(e1, s3d_pack_rgba(c->fconst1));
			C3D_TexEnvSrc(e1, C3D_RGB, GPU_TEXTURE3, GPU_CONSTANT, 0);
			C3D_TexEnvFunc(e1, C3D_RGB, GPU_MODULATE);
			C3D_TexEnvSrc(e1, C3D_Alpha, GPU_CONSTANT, 0, 0);
			C3D_TexEnvFunc(e1, C3D_Alpha, GPU_REPLACE);
			C3D_TexEnv *e2 = C3D_GetTexEnv(2);
			C3D_TexEnvSrc(e2, C3D_RGB, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, 0);
			C3D_TexEnvFunc(e2, C3D_RGB, GPU_MODULATE);
			C3D_TexEnvSrc(e2, C3D_Alpha, GPU_PREVIOUS_BUFFER, 0, 0);
			C3D_TexEnvFunc(e2, C3D_Alpha, GPU_REPLACE);
			s3d_proctex_prepare();
			C3D_ProcTexBind(0, &s3dProcTex);
			s3d_emit_draw(c);
			C3D_ProcTexBind(0, NULL);
			static bool p2Noted;
			if (!p2Noted) {
				p2Noted = true;
				pica_note("Stage3D PICA: dual-texture multiply material: albedo * procedural fs3 noise (C3D_ProcTex)");
			}
			rttDraws++;
			continue;
		}

		if (c->fplan.hasTex2 && t0 != NULL && t1 != NULL) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *env0 = C3D_GetTexEnv(0);
			if (c->rttTex[0] < 0) {
				bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
				uint32_t wrapMode = (c->fplan.sampFlags >> 20) & 3u;
				C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(t0, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
					s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
			}
			if (c->rttTex[1] < 0) {
				bool lin2 = ((c->fplan.sampFlags2 >> 28) & 0xFu) != 0;
				uint32_t wrapMode2 = (c->fplan.sampFlags2 >> 20) & 3u;
				C3D_TexSetFilter(t1, lin2 ? GPU_LINEAR : GPU_NEAREST, lin2 ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(t1, s3d_wrap_u(wrapMode2) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
					s3d_wrap_v(wrapMode2) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
			}
			C3D_TexBind(0, t0);
			C3D_TexBind(1, t1);
			if (c->fplan.tex2DotBlend) {
				static bool dotNoted;
				if (!dotNoted) {
					dotNoted = true;
					pica_note("Stage3D PICA: dual-texture DOT3 bloom TEV plan");
				}
				float lum[4], cm[4], cp[4], kv[4];
				float sb = 0.0f;
				for (int k = 0; k < 3; k++) {
					lum[k] = c->fconst0[k] < 0.0f ? 0.0f : c->fconst0[k] > 1.0f ? 1.0f : c->fconst0[k];
					sb += lum[k];
				}
				for (int k = 0; k < 3; k++) {
					cm[k] = 0.5f - 0.25f * lum[k];
					cp[k] = 0.5f + 0.25f * lum[k];
				}
				cm[3] = 1.0f;
				cp[3] = 1.0f;
				float kvf = c->fconst0[3] - 0.5f * sb;
				kvf = kvf < 0.0f ? 0.0f : kvf > 1.0f ? 1.0f : kvf;
				kv[0] = kv[1] = kv[2] = kvf;
				kv[3] = 1.0f;
				C3D_TexEnvBufUpdate(C3D_Both, 0);
				C3D_TexEnv *d0 = C3D_GetTexEnv(0);
				C3D_TexEnvColor(d0, s3d_pack_rgba(cm));
				C3D_TexEnvSrc(d0, C3D_RGB, GPU_TEXTURE1, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(d0, C3D_RGB, GPU_DOT3_RGB);
				C3D_TexEnvSrc(d0, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(d0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnvBufUpdate(C3D_Both, GPU_TEV_BUFFER_WRITE_CONFIG(1, 0, 0, 0));
				C3D_TexEnv *d1 = C3D_GetTexEnv(1);
				C3D_TexEnvColor(d1, s3d_pack_rgba(cp));
				C3D_TexEnvSrc(d1, C3D_RGB, GPU_TEXTURE1, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(d1, C3D_RGB, GPU_DOT3_RGB);
				C3D_TexEnvSrc(d1, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(d1, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d2 = C3D_GetTexEnv(2);
				C3D_TexEnvColor(d2, s3d_pack_rgba(kv));
				C3D_TexEnvSrc(d2, C3D_RGB, GPU_CONSTANT, GPU_PREVIOUS, 0);
				C3D_TexEnvFunc(d2, C3D_RGB, GPU_SUBTRACT);
				C3D_TexEnvSrc(d2, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(d2, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d3 = C3D_GetTexEnv(3);
				C3D_TexEnvSrc(d3, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
				C3D_TexEnvFunc(d3, C3D_RGB, GPU_ADD);
				C3D_TexEnvSrc(d3, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(d3, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d4 = C3D_GetTexEnv(4);
				C3D_TexEnvSrc(d4, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
				C3D_TexEnvFunc(d4, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(d4, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(d4, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d5 = C3D_GetTexEnv(5);
				C3D_TexEnvColor(d5, 0xFFFFFFFFu);
				C3D_TexEnvSrc(d5, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE1, 0);
				C3D_TexEnvFunc(d5, C3D_RGB, GPU_ADD);
				C3D_TexEnvSrc(d5, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(d5, C3D_Alpha, GPU_REPLACE);
				s3d_emit_draw(c);
				rttDraws++;
				continue;
			}
			/* Stage 0: tex0 * fc0 -> written to TexEnvBuf (available in Stage 2). */
			C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
			C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE0, GPU_CONSTANT, 0);
			C3D_TexEnvFunc(env0, C3D_Both, GPU_MODULATE);
			C3D_TexEnvBufUpdate(C3D_Both, GPU_TEV_BUFFER_WRITE_CONFIG(1, 0, 0, 0));
			/* Stage 1: tex1 * fc1 -> PREVIOUS. */
			C3D_TexEnv *env1 = C3D_GetTexEnv(1);
			C3D_TexEnvColor(env1, s3d_pack_rgba(c->fconst1));
			C3D_TexEnvSrc(env1, C3D_Both, GPU_TEXTURE1, GPU_CONSTANT, 0);
			C3D_TexEnvFunc(env1, C3D_Both, GPU_MODULATE);
			C3D_TexEnv *env2 = C3D_GetTexEnv(2);
			if (c->fplan.tex2Mul) {
				/* Two-texture multiply: (tex0 * fc0) * (tex1 * fc1) */
				static bool mulNoted;
				if (!mulNoted) {
					mulNoted = true;
					pica_note("Stage3D PICA: dual-texture multiply TEV plan");
				}
				C3D_TexEnvSrc(env2, C3D_Both, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, 0);
				C3D_TexEnvFunc(env2, C3D_Both, GPU_MODULATE);
			} else if (c->fplan.tex2Screen) {
				/* Exact screen blend: 1 - (1 - A) * (1 - B). */
				C3D_TexEnvSrc(env2, C3D_Both, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, 0);
				C3D_TexEnvOpRgb(env2, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, 0);
				C3D_TexEnvOpAlpha(env2, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, 0);
				C3D_TexEnvFunc(env2, C3D_Both, GPU_MODULATE);
				C3D_TexEnv *env3 = C3D_GetTexEnv(3);
				C3D_TexEnvSrc(env3, C3D_Both, GPU_PREVIOUS, 0, 0);
				C3D_TexEnvOpRgb(env3, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, 0, 0);
				C3D_TexEnvOpAlpha(env3, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, 0, 0);
				C3D_TexEnvFunc(env3, C3D_Both, GPU_REPLACE);
			} else {
				/* Additive dual-texture combine: A + B. */
				C3D_TexEnvSrc(env2, C3D_Both, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, 0);
				C3D_TexEnvFunc(env2, C3D_Both, GPU_ADD);
			}
		} else if (t0 != NULL) {
			bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
			uint32_t wrapMode = (c->fplan.sampFlags >> 20) & 3u;
			if (c->cubeRtt >= 0) {
				C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(t0, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				static bool cubeNoted;
				if (!cubeNoted) {
					cubeNoted = true;
					pica_note("Stage3D PICA: cube RTT draw sampling C3D_TexCube faces rendered directly (%d px)", s3dCubeRtts[c->cubeRtt].side);
				}
			} else if (c->rttTex[0] < 0 && !c->fplan.isCube && c->fplan.hasTex) {
				C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(t0, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
					s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
			}
			C3D_TexBind(0, t0);
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *env0 = C3D_GetTexEnv(0);
			if (c->fplan.litShadowMap && c->shadowRtt >= 0 && c->shadowRtt < S3D_MAX_RTT &&
				s3dRtts[c->shadowRtt].shadow && s3dRtts[c->shadowRtt].rt != NULL) {
				/* Pass 1: lit colour (albedo * light constant (+ spec tint)), no shadow yet */
				C3D_TexBind(1, t0);
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE1, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_MODULATE);
				if (c->fplan.litApprox && c->fplan.litAdd) {
					C3D_TexEnv *e1p = C3D_GetTexEnv(1);
					C3D_TexEnvColor(e1p, s3d_pack_rgba(c->fconst1));
					C3D_TexEnvSrc(e1p, C3D_Both, GPU_PREVIOUS, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(e1p, C3D_Both, GPU_ADD);
				}
				s3d_emit_draw(c);
				/* Pass 2: 2-tap shadow mask (TEV compare on the RGBA8 depth map), multiplied in */
				if (c->vprogShadow2 != NULL) {
					C3D_BindProgram(&c->vprogShadow2->prog);
					C3D_FVUnifSet(GPU_VERTEX_SHADER, 92, 0.001953125f, 0.001953125f, 0.0f, 0.0f);
					if (c->vprogShadow2->maxConst <= 93) {
						C3D_FVUnifSet(GPU_VERTEX_SHADER, 93, 0.15915494f, 2.0f, 4.0f, 0.225f);
					}
					if (c->vprogShadow2->maxConst <= 94) {
						C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
					}
					int maxA0s = c->vprogShadow2->hasRel ? ((int)c->vprogShadow2->maxConst - 1 - (int)c->vprogShadow2->maxRelOff) : 0;
					if (maxA0s < 0) {
						maxA0s = 0;
					}
					C3D_FVUnifSet(GPU_VERTEX_SHADER, 95, drawEye, -drawConv, (float)maxA0s, fourth);
					for (int r = 0; r < c->vconstCount; r++) {
						const float *fc = &c->vconst[r * 4];
						C3D_FVUnifSet(GPU_VERTEX_SHADER, r, fc[0], fc[1], fc[2], fc[3]);
						memcpy(&s3dLastVConst[r * 4], fc, 16);
						s3dLastVValid[r] = 1;
					}
					lastProg = c->vprogShadow2;
					for (int st = 0; st < 6; st++) {
						C3D_TexEnvInit(C3D_GetTexEnv(st));
					}
					C3D_TexEnvBufUpdate(C3D_Both, 0);
					C3D_TexBind(0, &s3dRtts[c->shadowRtt].tex);
					C3D_TexBind(1, &s3dRtts[c->shadowRtt].tex);
					static const float shBias[4] = {0.04f, 0.04f, 0.04f, 1.0f};
					C3D_TexEnv *m0 = C3D_GetTexEnv(0);
					C3D_TexEnvColor(m0, 0xFFFFFFFFu);
					C3D_TexEnvSrc(m0, C3D_RGB, GPU_PRIMARY_COLOR, GPU_TEXTURE0, 0);
					C3D_TexEnvFunc(m0, C3D_RGB, GPU_SUBTRACT);
					C3D_TexEnvScale(m0, C3D_Both, GPU_TEVSCALE_4);
					C3D_TexEnvSrc(m0, C3D_Alpha, GPU_CONSTANT, 0, 0);
					C3D_TexEnvFunc(m0, C3D_Alpha, GPU_REPLACE);
					C3D_TexEnv *m1 = C3D_GetTexEnv(1);
					C3D_TexEnvColor(m1, s3d_pack_rgba(shBias));
					C3D_TexEnvSrc(m1, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(m1, C3D_RGB, GPU_SUBTRACT);
					C3D_TexEnvScale(m1, C3D_Both, GPU_TEVSCALE_2);
					C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(0, 1, 0, 0));
					C3D_TexEnv *m2 = C3D_GetTexEnv(2);
					C3D_TexEnvSrc(m2, C3D_RGB, GPU_PRIMARY_COLOR, GPU_TEXTURE1, 0);
					C3D_TexEnvFunc(m2, C3D_RGB, GPU_SUBTRACT);
					C3D_TexEnvScale(m2, C3D_Both, GPU_TEVSCALE_4);
					C3D_TexEnv *m3 = C3D_GetTexEnv(3);
					C3D_TexEnvColor(m3, s3d_pack_rgba(shBias));
					C3D_TexEnvSrc(m3, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(m3, C3D_RGB, GPU_SUBTRACT);
					C3D_TexEnvScale(m3, C3D_Both, GPU_TEVSCALE_2);
					C3D_TexEnv *m4 = C3D_GetTexEnv(4);
					C3D_TexEnvSrc(m4, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
					C3D_TexEnvFunc(m4, C3D_RGB, GPU_ADD);
					C3D_TexEnv *m5 = C3D_GetTexEnv(5);
					C3D_TexEnvSrc(m5, C3D_Both, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvOpRgb(m5, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, 0, 0);
					C3D_TexEnvFunc(m5, C3D_Both, GPU_REPLACE);
					C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ZERO, GPU_DST_COLOR, GPU_ZERO);
					C3D_DepthTest(hasDepth, s3d_cmp(c->depthCompare), (GPU_WRITEMASK)(c->colorMask & 0x0F));
					s3d_emit_draw(c);
					C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst),
						s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst));
					C3D_DepthTest(hasDepth, s3d_cmp(c->depthCompare),
						(GPU_WRITEMASK)((c->colorMask & 0x0F) | (c->depthMask ? GPU_WRITE_DEPTH : 0)));
				}
				static bool shRecvNoted;
				if (!shRecvNoted) {
					shRecvNoted = true;
					pica_note("Stage3D PICA: shadow receiver active (RGBA8 depth map slot %d, 2-tap TEV mask pass)", (int)c->shadowRtt);
				}
				rttDraws++;
				continue;
			}
			if (c->fplan.unpremul) {
				static bool upNoted;
				if (!upNoted) {
					upNoted = true;
					pica_note("Stage3D PICA: particle unpremultiply approximation (degree-4 geometric series /4, alpha floor %.3f ignored)", c->unpremulFloor);
				}
				/* Stages 0..3: T = (1 + d + d^2 + d^3 + d^4) / 4 with d = 1 - tex.a
				 * (T = 0.25*d + 0.25, then T = T*d + 0.25 three times). */
				static const float q4[4] = {0.25f, 0.25f, 0.25f, 1.0f};
				for (int st = 0; st < 4; st++) {
					C3D_TexEnv *e = C3D_GetTexEnv(st);
					C3D_TexEnvColor(e, s3d_pack_rgba(q4));
					if (st == 0) {
						C3D_TexEnvSrc(e, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, GPU_CONSTANT);
					} else {
						C3D_TexEnvSrc(e, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, GPU_CONSTANT);
					}
					C3D_TexEnvOpRgb(e,
						st == 0 ? GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR,
						st == 0 ? GPU_TEVOP_RGB_SRC_COLOR : GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA,
						GPU_TEVOP_RGB_SRC_COLOR);
					C3D_TexEnvFunc(e, C3D_RGB, GPU_MULTIPLY_ADD);
					C3D_TexEnvSrc(e, C3D_Alpha, GPU_TEXTURE0, 0, 0);
					C3D_TexEnvFunc(e, C3D_Alpha, GPU_REPLACE);
				}
				/* Stage 4: rgb * T */
				C3D_TexEnv *e4 = C3D_GetTexEnv(4);
				C3D_TexEnvSrc(e4, C3D_RGB, GPU_TEXTURE0, GPU_PREVIOUS, 0);
				C3D_TexEnvFunc(e4, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(e4, C3D_Alpha, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(e4, C3D_Alpha, GPU_REPLACE);
				/* Stage 5: sat(rgb * 4T), alpha = tex.a */
				C3D_TexEnv *e5 = C3D_GetTexEnv(5);
				C3D_TexEnvSrc(e5, C3D_RGB, GPU_PREVIOUS, 0, 0);
				C3D_TexEnvFunc(e5, C3D_RGB, GPU_REPLACE);
				C3D_TexEnvScale(e5, C3D_RGB, GPU_TEVSCALE_4);
				C3D_TexEnvSrc(e5, C3D_Alpha, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(e5, C3D_Alpha, GPU_REPLACE);
				s3d_emit_draw(c);
				rttDraws++;
				continue;
			}
			if (c->fplan.brightPass) {
				static bool bpNoted;
				if (!bpNoted) {
					bpNoted = true;
					pica_note("Stage3D PICA: bright-pass approximation (luma threshold 0.5, 2x)");
				}
				static const float lw[4] = {0.57475f, 0.64675f, 0.5285f, 1.0f};
				C3D_TexEnvColor(env0, s3d_pack_rgba(lw));
				C3D_TexEnvSrc(env0, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_RGB, GPU_DOT3_RGB);
				C3D_TexEnvScale(env0, C3D_RGB, GPU_TEVSCALE_2);
				C3D_TexEnvSrc(env0, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *b1 = C3D_GetTexEnv(1);
				C3D_TexEnvSrc(b1, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
				C3D_TexEnvFunc(b1, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(b1, C3D_Alpha, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(b1, C3D_Alpha, GPU_REPLACE);
				s3d_emit_draw(c);
				rttDraws++;
				continue;
			}
			if (c->fplan.blurApprox) {
				C3D_TexBind(1, t0);
				C3D_TexBind(2, t0);
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE0, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_MODULATE);
				C3D_TexEnv *b1 = C3D_GetTexEnv(1);
				C3D_TexEnvColor(b1, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(b1, C3D_Both, GPU_TEXTURE1, GPU_CONSTANT, GPU_PREVIOUS);
				C3D_TexEnvFunc(b1, C3D_Both, GPU_MULTIPLY_ADD);
				C3D_TexEnv *b2 = C3D_GetTexEnv(2);
				C3D_TexEnvColor(b2, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(b2, C3D_Both, GPU_TEXTURE2, GPU_CONSTANT, GPU_PREVIOUS);
				C3D_TexEnvFunc(b2, C3D_Both, GPU_MULTIPLY_ADD);
				s3d_emit_draw(c);
				rttDraws++;
				continue;
			}
			if (c->litEnv) {
				/* Hardware fragment lighting: GPU_FRAGMENT_PRIMARY_COLOR = sum(diffuse * N.L),
				 * GPU_FRAGMENT_SECONDARY_COLOR = sum(specular0 * D0(N.H)) from C3D_LightEnv.
				 * stage 0: lighting + ambient constant (fc0); stage 1: * albedo;
				 * stage 2: + hardware Blinn-Phong specular (GPU_FRAGMENT_SECONDARY_COLOR). */
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_RGB, GPU_ADD);
				C3D_TexEnvSrc(env0, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *envL = C3D_GetTexEnv(1);
				C3D_TexEnvSrc(envL, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
				C3D_TexEnvFunc(envL, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(envL, C3D_Alpha, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(envL, C3D_Alpha, GPU_REPLACE);
				if (c->fplan.litApprox && c->fplan.litAdd) {
					C3D_TexEnv *envS = C3D_GetTexEnv(2);
					C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
					C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
					C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
				}
				s3d_emit_draw(c);
				rttDraws++;
				continue;
			}
			if (c->fplan.hasConstMul && !c->fplan.projTex) {
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE0, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_MODULATE);
			} else {
				C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_REPLACE);
			}
			if (c->fplan.litApprox && c->fplan.litAdd) {
				static bool litNoted;
				if (!litNoted) {
					litNoted = true;
					pica_note("Stage3D PICA: lit shader approximation (albedo * light + spec tint)");
				}
				C3D_TexEnv *env1 = C3D_GetTexEnv(1);
				C3D_TexEnvColor(env1, s3d_pack_rgba(c->fconst1));
				C3D_TexEnvSrc(env1, C3D_Both, GPU_PREVIOUS, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env1, C3D_Both, GPU_ADD);
			}
			s3d_emit_draw(c);
			rttDraws++;
			continue;
		} else {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *env0 = C3D_GetTexEnv(0);
			C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
			C3D_TexEnvSrc(env0, C3D_Both, GPU_CONSTANT, 0, 0);
			C3D_TexEnvFunc(env0, C3D_Both, GPU_REPLACE);
		}
		s3d_emit_draw(c);
		rttDraws++;
	}
	if (matchRt >= 0) {
		(void)rttClears;
		(void)rttDraws;
	}
}

static void s3d_replay_eye(int eye, float eyeOffset, float zConv)
{
	s3d_replay_target(&s3dTarget[eye]->frameBuf, s3dVpW, s3dVpH, -1, eyeOffset, zConv, NULL);
}

/* PortHooks_bottomStage: the frame's draws once more, into the lower screen's picture at its part and size (sharp: not the top
   screen's smaller picture made larger). A picture that was drawn into a texture first (a filter) keeps that texture's size.
   The lower picture has no depth of its own: it borrows the eyes' (all are drawn one after the other) */
static bool s3dLowerDrawn; /* in this frame */
static void s3d_replay_lower(void)
{
	s3dLowerDrawn = false;
	if (Port_lowerStageW <= 0.0f || Port_lowerStageH <= 0.0f || lower.target == NULL || s3dTarget[0] == NULL ||
		lower.target->frameBuf.width != s3dTarget[0]->frameBuf.width || lower.target->frameBuf.height > s3dTarget[0]->frameBuf.height) {
		return;
	}
	float z = 320.0f / Port_lowerStageW;
	float w = (float)s3dBackW * z, h = (float)s3dBackH * z, high = (float)lower.target->frameBuf.height;
	if (w < 1.0f || h < 1.0f || w > 2048.0f || h > 2048.0f) {
		return;
	}
	S3DPart part;
	part.left = (s3dPresentX - Port_lowerStageX) * z;
	part.bottom = high - (s3dPresentY - Port_lowerStageY) * z - h; /* (row 0 of a texture is its lowest) */
	int vpW = (int)(w + 0.5f), vpH = (int)(h + 0.5f);
	part.viewX = part.left > 0.0f ? (int)part.left : 0;
	part.viewY = part.bottom > 0.0f ? (int)part.bottom : 0;
	part.x = 2.0f * (part.left - (float)part.viewX) / (float)vpW;
	part.y = 2.0f * (part.bottom - (float)part.viewY) / (float)vpH;
	part.boxL = 0, part.boxR = 320;
	part.boxT = (int)high, part.boxB = (int)high - 240;
	C3D_FrameBuf kept = lower.target->frameBuf;
	C3D_FrameBufDepth(&lower.target->frameBuf, s3dTarget[0]->frameBuf.depthBuf, GPU_RB_DEPTH24_STENCIL8);
	s3d_replay_target(&lower.target->frameBuf, vpW, vpH, -1, 0.0f, 0.0f, &part);
	lower.target->frameBuf.depthBuf = kept.depthBuf;
	lower.target->frameBuf.depthFmt = kept.depthFmt;
	lower.target->frameBuf.depthMask = kept.depthMask;
	s3dLowerDrawn = true;
}

/* Renders every sampled/shadow RTT pass in command order. Non-shadow 2D RTTs receive the eye offset and
 * zConv of the stereo eye that is about to sample them (the same VRAM target holds the left picture for
 * the left eye and the right picture for the right eye); shadow maps and reflection cubemaps are world-
 * or light-space (eye independent), so they skip the second eye and cubemaps round-robin 2 faces/frame
 * once all 6 faces have been initialised. */
static void s3d_replay_rtts(float eyeOffset, float zConv, bool isSecondEye)
{
	bool rttDone[S3D_MAX_RTT] = {false};
	bool cubeAdvanced[S3D_MAX_CUBE_RTT] = {false};
	for (int i = 0; i < s3dCmdCount; i++) {
		int r = s3d_cmd_at(i)->rtIdx;
		if (r >= 0 && !rttDone[r] && s3dRtts[r].used && (s3dRtts[r].sampled || s3dRtts[r].shadow)) {
			rttDone[r] = true;
			if (isSecondEye && (s3dRtts[r].shadow || s3dSlotCube[r] >= 0)) {
				continue;
			}
			float ex = (s3dRtts[r].shadow || s3dSlotCube[r] >= 0) ? 0.0f : eyeOffset;
			float zx = (s3dRtts[r].shadow || s3dSlotCube[r] >= 0) ? 0.0f : zConv;
			if (s3dSlotCube[r] >= 0) {
				int g = s3dSlotCube[r], f = s3dSlotFace[r];
				S3DRttCube *cq = (g >= 0 && g < S3D_MAX_CUBE_RTT) ? &s3dCubeRtts[g] : NULL;
				if (cq != NULL && cq->used && f >= 0 && f < 6) {
					bool needFace = ((cq->initedMask & (1u << f)) == 0);
					if (!needFace) {
						if (!cubeAdvanced[g] && cq->rrFrame != renderFrame) {
							cq->rrCursor = (uint8_t)((cq->rrCursor + 2u) % 6u);
							cq->rrFrame = renderFrame;
							cubeAdvanced[g] = true;
						}
						uint8_t f0 = cq->rrCursor;
						uint8_t f1 = (uint8_t)((f0 + 1u) % 6u);
						needFace = ((uint8_t)f == f0 || (uint8_t)f == f1);
					}
					if (needFace) {
						bool hasUnflipped = false;
						for (int j = 0; j < s3dCmdCount; j++) {
							const S3DCmd *fc = s3d_cmd_at(j);
							if (fc->rtIdx == r && !fc->isClear && !fc->cubeFlipY) {
								hasUnflipped = true;
								break;
							}
						}
						s3d_replay_target(&cq->faceFb[f], cq->side, cq->side, (int8_t)r, ex, zx, NULL);
						if (!hasUnflipped) {
							cq->initedMask |= (uint8_t)(1u << f);
						}
					}
				}
			} else if (s3d_ensure_rtt_vram(r)) {
				s3d_replay_target(&s3dRtts[r].rt->frameBuf, s3dRtts[r].texW, s3dRtts[r].texH, (int8_t)r, ex, zx, NULL);
			}
		}
	}
}

static void s3d_replay_frame(void)
{
	s3d_free_retired();
	s3dComposited[0] = false;
	s3dComposited[1] = false;
	s3dLowerDrawn = false;
	if (!s3dHasFrame || s3dTarget[0] == NULL || s3dCmdCount <= 0) {
		for (int r = 0; r < S3D_MAX_RTT; r++) {
			s3dRtts[r].sampled = false;
		}
		s3dCmdCount = 0;
		return;
	}
	C2D_Flush();
	/* Propagate sampled flag backwards through chained RTT passes (e.g. BloomFilter3D). */
	bool changed = true;
	while (changed) {
		changed = false;
		for (int i = 0; i < s3dCmdCount; i++) {
			const S3DCmd *c = s3d_cmd_at(i);
			if (!c->isClear && (c->rtIdx < 0 || (c->rtIdx >= 0 && s3dRtts[c->rtIdx].sampled))) {
				for (int k = 0; k < 2; k++) {
					if (c->rttTex[k] >= 0 && !s3dRtts[c->rttTex[k]].sampled) {
						s3dRtts[c->rttTex[k]].sampled = true;
						changed = true;
					}
				}
			}
		}
	}
	/* Sampled RTTs are rendered in chronological pass order, for each eye separately under stereo. */
	bool rttSeen[S3D_MAX_RTT] = {false};
	for (int i = 0; i < s3dCmdCount; i++) {
		int r = s3d_cmd_at(i)->rtIdx;
		if (r >= 0) {
			rttSeen[r] = true;
		}
	}
	for (int r = 0; r < S3D_MAX_RTT; r++) {
		if (s3dRtts[r].sampled) {
			s3dRtts[r].unsampledStreak = 0;
		} else if (rttSeen[r] && s3dRtts[r].unsampledStreak < 255) {
			s3dRtts[r].unsampledStreak++;
		}
	}
	if (s3dPresentW > 0 && s3dPresentH > 0) { /* (a game of simple draws gave it nowhere else) */
		s3dBackW = s3dPresentW, s3dBackH = s3dPresentH;
	}
	s3d_update_backbuffer(s3dBackW, s3dBackH, Port_sceneScale);
	/* with a shape both eyes' pictures are made from one (s3d_composite_to_scene) */
	bool stereoOn = Port_stereo && Stereo_maxShift > 0 && Port_stage3dShape() == NULL && s3d_ensure_target_eye(1, s3dBackW, s3dBackH);
	if (stereoOn) {
		/* Estimate convergence distance from the first depth-writing draw's MVP translation W. */
		float zConv = 600.0f;
		bool foundDepth = false;
		for (int i = 0; i < s3dCmdCount; i++) {
			const S3DCmd *c = s3d_cmd_at(i);
			if (c->rtIdx == -1 && !c->isClear && c->depthMask && c->vconstCount >= 4 && c->vconst[15] >= 1.0f) {
				zConv = c->vconst[15];
				foundDepth = true;
				break;
			}
		}
		float sep = foundDepth ? (((float)Stereo_maxShift / 400.0f) * 1.5f) : 0.0f;
		static bool stereoRttNoted;
		bool anyRtt = false;
		for (int r = 0; r < S3D_MAX_RTT; r++) {
			if (s3dRtts[r].used && (s3dRtts[r].sampled || s3dRtts[r].shadow)) {
				anyRtt = true;
			}
		}
		if (anyRtt && !stereoRttNoted) {
			stereoRttNoted = true;
			pica_note("Stage3D PICA: stereo RTT passes replayed per eye (left/right eye offset %.3f)", sep);
		}
		s3d_replay_rtts(-sep, zConv, false);
		s3d_replay_eye(0, -sep, zConv);
		s3d_replay_rtts(sep, zConv, true);
		s3d_replay_eye(1, sep, zConv);
	} else {
		s3d_replay_rtts(0.0f, 0.0f, false);
		s3d_replay_eye(0, 0.0f, 0.0f);
	}
	s3dRightDrawn = stereoOn;
	s3d_replay_lower();

	/* Restore Citro2D GPU state cleanly before play() draws the 2D display list. */
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	C3D_TexEnvBufUpdate(C3D_Both, 0);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_CullFace(GPU_CULL_NONE);
	C2D_Prepare();
	currentBlend = -1;
	boundTex = NULL;
	for (int r = 0; r < S3D_MAX_RTT; r++) {
		s3dRtts[r].sampled = false;
	}
	s3dCmdCount = 0;
}

/* Hardware drawToBitmapData: replay the queued frame in a GPU frame of its own (as play_early does
 * for canvases), copy the VRAM target to a linear buffer and decode its 8x8 tiles to the BitmapData. */
static bool s3d_hw_readback(BitmapData *backBuffer, BitmapData *destination)
{
	if (backBuffer == NULL || destination == NULL || !s3dHasFrame || s3dTarget[0] == NULL ||
		(uintptr_t)backBuffer != s3dBackKey) {
		return false;
	}
	C3D_FrameBegin(0);
	s3d_replay_frame();
	C3D_FrameEnd(0);
	u32 size = s3dTargetTex[0].size;
	uint32_t *t = (uint32_t *)linearAlloc(size);
	if (t == NULL) {
		return false;
	}
	GSPGPU_FlushDataCache(t, size);
	copy_now(s3dTargetTex[0].data, t, size);
	GSPGPU_InvalidateDataCache(t, size);
	BITMAP_SETTLE(destination);
	BITMAP_PIXELS(destination);
	BITMAP_WRITTEN(destination);
	uint32_t *px = destination->pixels;
	destination->solid = false;
	destination->rowsGen = 0;
	int dw = destination->width, dh = destination->height;
	int vpW = s3dVpW, vpH = s3dVpH;
	int tw = s3dTargetTex[0].width, th = s3dTargetTex[0].height;
	for (int y = 0; px != NULL && y < dh; y++) {
		int sy = dh == vpH ? y : (int)((int64_t)y * vpH / dh);
		if (sy < 0) { sy = 0; }
		if (sy >= vpH) { sy = vpH - 1; }
		/* memory row 0 is the target's top row, and the viewport (0, 0, vpW, vpH) counts from its bottom: the picture is the
		   last vpH rows, as s3d_composite_to_scene samples it (t from 0 to vpH / th). Read from row 0, a 400x240 back buffer had
		   the 16 rows above the viewport at its top and lost its own last 16 */
		int ty = th - vpH + sy;
		uint32_t py = (uint32_t)ty & 7u;
		const uint32_t *row = t + (((uint32_t)ty >> 3) * (uint32_t)(tw >> 3) << 6) +
			(((py & 1u) << 1) | ((py & 2u) << 2) | ((py & 4u) << 3));
		uint32_t *out = px + (size_t)y * (size_t)dw;
		for (int x = 0; x < dw; x++) {
			int sx = dw == vpW ? x : (int)((int64_t)x * vpW / dw);
			if (sx < 0) { sx = 0; }
			if (sx >= vpW) { sx = vpW - 1; }
			uint32_t v = row[((uint32_t)sx >> 3 << 6) + mortonX[(uint32_t)sx & 7u]];
			uint32_t a = v & 255u;
			if (a == 255u || !destination->transparent) {
				out[x] = 0xFF000000u | (v >> 8);
			} else if (a == 0u) {
				out[x] = 0;
			} else {
				out[x] = (a << 24) | ((v >> 8) & 0x00FFFFFFu); /* straight alpha Stage3D colours */
			}
		}
	}
	linearFree(t);
	return px != NULL;
}

static void s3d_hw_present(BitmapData *backBuffer, Number x, Number y, bool visible)
{
	if (backBuffer == NULL) {
		return;
	}
	s3dPresentX = (float)x;
	s3dPresentY = (float)y;
	s3dPresentW = backBuffer->width;
	s3dPresentH = backBuffer->height;
	s3dPresentVisible = visible;
}

static void s3d_composite_to_scene(int eye)
{
	int e = (eye == 1) ? 1 : 0;
	int src = (e == 1 && s3dTarget[1] != NULL && s3dRightDrawn) ? 1 : 0;
	if (!s3dHasFrame || s3dTarget[src] == NULL || s3dComposited[e]) {
		return;
	}
	s3dComposited[e] = true;
	if (!s3dPresentVisible) {
		return;
	}
	C3D_Tex *tex = &s3dTargetTex[src];
	Tex3DS_SubTexture sub;
	sub.width = (u16)s3dVpW;
	sub.height = (u16)s3dVpH;
	sub.left = 0.0f;
	sub.top = (float)s3dVpH / (float)tex->height;
	sub.right = (float)s3dVpW / (float)tex->width;
	sub.bottom = 0.0f;
	C2D_Image img = {tex, &sub};
	int backW = s3dPresentW > 0 ? s3dPresentW : s3dBackW;
	int backH = s3dPresentH > 0 ? s3dPresentH : s3dBackH;
	if (backW <= 0 || backH <= 0) {
		backW = s3dVpW;
		backH = s3dVpH;
	}
	float sc = Port_sceneScale > 0.0f ? Port_sceneScale : 1.0f;
	float px = (s3dPresentX - Port_sceneOffX) * sc;
	float py = (s3dPresentY - Port_sceneOffY) * sc;
	float pw = (float)backW * sc;
	float ph = (float)backH * sc;
	blend(GPUBLEND_REPLACE);
	const StereoField *shape = e == 1 && src == 0 ? Port_stage3dShape() : NULL;
	if (shape != NULL && Stereo_maxShift > 0) {
		/* the right eye: the same picture, bent (Stereo_field). A scene of flat pictures has one depth for each draw at best;
		   a depth map of the whole gives every place its own, and the scene is drawn once and not twice */
		static GpuField bent;
		GpuCmd c;
		memset(&c, 0, sizeof c);
		bent.f = *shape;
		bent.scale = (float)Stereo_maxShift / 8.0f;
		c.sw = (float)s3dVpW, c.sh = (float)s3dVpH;
		c.a = (float)backW / (float)s3dVpW, c.d = (float)backH / (float)s3dVpH;
		c.tx = s3dPresentX, c.ty = s3dPresentY;
		c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1.0f;
		Place pl = {-Port_sceneOffX * sc, -Port_sceneOffY * sc, sc, {1, 1, 1, 1}};
		fieldNow = &bent;
		quad_plain(tex, tex->width, tex->height, 0.0f, -(float)(tex->height - s3dVpH), &c, 0.0f, &pl);
		fieldNow = NULL;
		run.on = false;
	} else {
		C3D_TexBind(0, tex);
		C2D_DrawImageAt(img, px, py, 0.5f, NULL, pw / (float)s3dVpW, ph / (float)s3dVpH);
	}
	C2D_Flush();
	blend(GPUBLEND_NORMAL);
}

static void s3d_pica_hw_init(void)
{
	/* None of these tables hold GC pointers (only floats, hashes, malloc/linear/VRAM pointers). */
	AS3_SKIP_ROOT_ONCE(s3dCmdBlock0);
	AS3_SKIP_ROOT_ONCE(s3dCmdBlocks);
	AS3_SKIP_ROOT_ONCE(s3dFragIns);
	AS3_SKIP_ROOT_ONCE(s3dTexCache);
	AS3_SKIP_ROOT_ONCE(s3dBufs);
	AS3_SKIP_ROOT_ONCE(s3dVProgs);
	AS3_SKIP_ROOT_ONCE(s3dLastVConst);
	Stage3D_hwClearHook = s3d_hw_clear;
	Stage3D_hwDrawHook = s3d_hw_draw;
	Stage3D_hwHasBackBufferHook = s3d_hw_has_backbuffer;
	Stage3D_hwPresentHook = s3d_hw_present;
	Stage3D_hwReadBackHook = s3d_hw_readback;
}
