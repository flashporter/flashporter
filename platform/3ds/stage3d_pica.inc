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
#define S3D_MAX_PROGS 96
#include "flash/etc1_pica.h"
#define S3D_MAX_TEX 256
#define S3D_TEX_KEPT 64 /* more places than these only for textures in use now */
#define S3D_MAX_BUFS 512
#define S3D_PROCTEX_MARKER 0xFFFF00FFu /* solid 2x2 magenta texture at sampler fs3 requests procedural noise */
#define S3D_MAX_RETIRED 128
#define S3D_MAX_SLOTS 8
#define S3D_MAX_LIGHTS 8
#define S3D_MAX_CONST 95 /* c95 = (eyeOffset, -zConv, maxA0, 0); c93/c94 only reserved when shader uses trig/flipV */
#define S3D_MAX_RTT 8
/* 1: a shadow map is drawn and read by the GPU's own shadow unit (PORT_CFLAGS=-DPORT_S3D_GPU_SHADOW=1): 24 bits of distance and
   four compared texels, where the way without it has 8 bits, a colour, and two. It wants no depth buffer of its own.
   Off until a console has shown it: a first try in December 2026 drew no shadow in Azahar (audit/plans/STAGE3D.md). */
#ifndef PORT_S3D_GPU_SHADOW
#define PORT_S3D_GPU_SHADOW 0
#endif
static bool s3dGpuShadow = PORT_S3D_GPU_SHADOW;
/* how much nearer to the light a point is taken before it is compared, or a slope would shade itself with the texel beside it: a
   texel's depth on a slope of 45 degrees, where the map sees as wide as deep. 0.004 of the range with a map of 512x512 */
#define S3D_SHADOW_BIAS(side) (2.0f / (float)(side))
#define S3D_RTT_SIZE 256
#define S3D_VPROG_TEX1 1u
#define S3D_VPROG_FLIPV 2u /* v = 1 - v: the texture was drawn into, so its rows go from the bottom */
#define S3D_VPROG_PROJTEX 4u
#define S3D_VPROG_BLUR_X 8u  /* 3-tap blur along U: o1=TC0, o2=TC1(-d), o3=TC2(+d), o4=TC0W */
#define S3D_VPROG_BLUR_Y 16u /* 3-tap blur along V */
#define S3D_VPROG_TEX2 32u   /* terrain splat: TEXCOORD0/1/2 = same varying, o1..o3, TC0W=o4 */
#define S3D_VPROG_COLOR 128u /* the varying in bits 8..10 goes out as RESULT_COLOR (PRIMARY_COLOR) */
#define S3D_VPROG_ZFADE 64u  /* depth-fade plan: o<color> = v<texVary>.z (RESULT_COLOR -> PRIMARY_COLOR) */
#define S3D_VPROG_SHADOW 2048u /* shadow-mapped lit: vary bits 12..14 = shadow varying; TC0 = shadow coords, TC1 = albedo uv */
#define S3D_VPROG_SHADOW2 0x8000u /* shadow mask pass: TC1 = TC0 + c92 (second PCF tap); bit 15 (free) */
#define S3D_VPROG_LIGHTENV 0x10000u /* hardware fragment lighting: bits 17..19 = AGAL normal varying index */
/* an attribute of BYTES_4: the unit loads 0..255, a program of AGAL reads 0..1 */
#define S3D_VPROG_BYTES(slot) (1ULL << (56 + (slot)))
#define S3D_VPROG_BYTES_ALL (0xFFULL << 56)
#define S3D_VPROG_REFLECT 0x100000u /* hardware cubemap reflection: R = 2*dot(N,V)*N - V into TC0/TC0W */
#define S3D_VPROG_VIEWVARY 0x200000u /* bits 22..24 = AGAL view-direction varying index (LightEnv / Reflect) */
#define S3D_VPROG_FLIPY 0x2000000ULL /* negate clip-space y (renders cube RTT faces in cubemap top-down orientation) */
#define S3D_VPROG_COLADD 0x4000000ULL /* bits 27..29 = second particle colour varying added to colVary -> RESULT_COLOR */
#define S3D_VPROG_TBN (1ULL << 32) /* 3-varying TBN matrix: bits 33..35 = vA, 36..38 = vB, 39..41 = vC */
#define S3D_VPROG_BUMP (1ULL << 42) /* full TBN->quaternion + +V output for hardware GPU_BUMP_AS_BUMP */
#define S3D_VPROG_POINTPOS (1ULL << 43) /* keep unnormalized view/worldPos in RESULT_VIEW for positional PointLights */
#define S3D_VPROG_TANLIT (1ULL << 44)   /* LightingShaderCompiler tangent-space lights -> object-space TBN + LightEnv */
#define S3D_VPROG_AMBTEX (1ULL << 45)   /* ambientTexture on Unit 2: o3 = TC2 instead of TC0W, o4 = NORMALQUAT, o5 = VIEW */
#define S3D_VPROG_PROBENRM (1ULL << 46) /* LightProbe cubemap diffuse: o1/o3 = TC0/TC0W (world N), o2 = TC1 (albedo UV) */
#define S3D_VPROG_UVOFF (1ULL << 47)    /* add c92.xy scrolling UV offset to TC1 (e.g. SimpleWaterNormalMethod) */
#define S3D_VPROG_CUBE (1ULL << 48)     /* Unit 0 samples GPU_TEX_CUBE_MAP -> emit RESULT_TEXCOORD0W (omit on 2D) */
#define S3D_VPROG_SHCLIP (1ULL << 49)   /* shadowOut clip-space cascade varying: TC0.xy = xy * 0.5 + 0.5 */
#define S3D_VPROG_SHFULL (1ULL << 50)   /* cascade shadow remapped to full RTT: TC0.xy = xy + (qx?0:1, qy?1:0) */
#define S3D_VPROG_SHQX (1ULL << 51)     /* full-RTT cascade quadrant X == 1 */
#define S3D_VPROG_SHQY (1ULL << 52)     /* full-RTT cascade quadrant Y == 1 */
#define S3D_VPROG_SH1PASS (1ULL << 53)  /* unified 1-pass non-bump lit + Unit 1 shadow map (TC1=shUV, COLOR=shZ) */
#define S3D_VPROG_SKYBOX (1ULL << 54)   /* clamp clip z to (1 - c92.x) * w so real PICA200 f24 never far-clips skybox corners */
#define S3D_VPROG_DEPTHPACK (1ULL << 55) /* shadow depth pass: o<color> = sat(v<texVary>.z) via c94 (immune to c92/rel-idx) */
#define S3D_VPROG_FLIPV1 (1ULL << 30)   /* FLIPV for the second texture (S3D_VPROG_TEX1) */
_Static_assert((S3D_VPROG_BYTES_ALL & (S3D_VPROG_BUMP | S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT | S3D_VPROG_AMBTEX | S3D_VPROG_PROBENRM |
	S3D_VPROG_UVOFF | S3D_VPROG_CUBE | S3D_VPROG_SHCLIP | S3D_VPROG_SHFULL | S3D_VPROG_SHQX |
	S3D_VPROG_SHQY | S3D_VPROG_SH1PASS | S3D_VPROG_SKYBOX | S3D_VPROG_DEPTHPACK)) == 0,
	"two flags of a vertex program share a bit");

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
	uint32_t lastFrame; /* renderFrame it was last asked for in */
	DVLB_s *dvlb;
	u32 *binary; /* the shader binary: dvlb points into it, DVLB_Free leaves it */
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
	uint8_t skinNormAttr;
	uint8_t skinIdxAttr;
	uint8_t skinWgtAttr;
	uint8_t skinUvAttr;
	uint8_t skinOff0;
	uint8_t skinJoints;
	uint8_t skinMvpBase;
	uint8_t skinModelBase;
	uint8_t skinNormMatBase;
	uint8_t worldMatConst; /* vc base of local->world 3x4/4x4 matrix (0xFF unknown) */
	uint8_t camPosConst;
	bool pointUseCamRel;
	uint8_t tanPosAttr;
	uint8_t tanNormAttr;
	uint8_t tanTangAttr;
	uint8_t tanCamConst;
	uint8_t tanLightConst[8]; /* indexed by AGAL varying 0..7: vc reg of object-space light dir/pos */
	bool tanLightIsPos[8];    /* true: sub tmp, vcPos, vaPos ; m33 vLight, tmp, TBN */
	uint8_t texVary;
	uint64_t flags;
	bool zFade; /* RESULT_COLOR output carrying the varying z fade factor */
	bool hasLitEnv; /* vertex shader actually emitted RESULT_NORMALQUAT + RESULT_VIEW */
	bool hasBump;   /* vertex shader actually emitted full TBN quaternion (+world/+obj space) */
	bool hasSh1Pass; /* unified 1-pass non-bump lit + Unit 1 shadow receiver active */
	bool hasTrig;    /* live vertex shader uses AGAL SIN/COS (e.g. particle oscillation/rotation) */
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

/* the temporary register that holds an attribute of bytes divided by 255, 0xFF: the attribute is read itself (set by
   s3d_bytes_prologue) */
static uint8_t s3dByteTemp[S3D_MAX_SLOTS] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static uint8_t s3d_pica_src_reg(uint8_t type, uint8_t idx)
{
	switch (type) {
	case AGAL_REG_ATTRIBUTE: return idx < S3D_MAX_SLOTS && s3dByteTemp[idx] != 0xFF ? PICA_SRC_TEMP(s3dByteTemp[idx]) : PICA_SRC_VERTEX_ATTR(idx);
	case AGAL_REG_CONSTANT: return PICA_SRC_CONSTANT(idx);
	case AGAL_REG_TEMP: return PICA_SRC_TEMP(idx);
	case AGAL_REG_VARYING: return PICA_SRC_TEMP(8 + (idx & 3)); /* unreachable in vsh normally */
	default: return PICA_SRC_CONSTANT(94);
	}
}

/* shadowVaryNow/normVaryNow/viewVaryNow/tbnVaryNow: extra varyings kept in r8..r11 (0xFF none); set by s3d_compile_vsh */
static uint8_t s3dShadowVaryNow = 0xFF;
static uint8_t s3dNormVaryNow = 0xFF;
static uint8_t s3dViewVaryNow = 0xFF;
static uint8_t s3dTbnVaryNow[3] = {0xFF, 0xFF, 0xFF};
static bool s3dTbn2InR7;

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
	if (s3dTbnVaryNow[0] < 8 && idx == s3dTbnVaryNow[0]) {
		return PICA_DST_TEMP(8);
	}
	if (s3dTbnVaryNow[1] < 8 && idx == s3dTbnVaryNow[1]) {
		return PICA_DST_TEMP(9);
	}
	if (s3dTbnVaryNow[2] < 8 && idx == s3dTbnVaryNow[2]) {
		return s3dTbn2InR7 ? PICA_DST_TEMP(7) : PICA_DST_TEMP(10);
	}
	if (s3dNormVaryNow < 8 && idx == s3dNormVaryNow) {
		return s3dShadowVaryNow < 8 ? PICA_DST_TEMP(9) : PICA_DST_TEMP(10);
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

static bool s3d_emit_bin(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask,
	uint8_t s1, uint8_t swz1, bool n1, uint8_t s2, uint8_t swz2, bool n2);

/* The vertex colour in output o. The PICA takes the absolute value of a colour below 0, so a dark place shone: it is 0 here,
   which Flash's picture comes to in the end. (Above 1 it is 1 at the corner already; that stays.) Uses r12. */
static bool s3d_emit_colour(PicaProgram *pp, uint8_t o, uint8_t src, uint8_t swz)
{
	const uint8_t id = PICA_SWIZZLE(0, 1, 2, 3);
	return s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0xF, src, id, false, src, id, false) &&
		s3d_emit_bin(pp, AGAL_MAX, PICA_DST_OUTPUT(o), 0xF, PICA_SRC_TEMP(12), id, false, src, swz, false);
}

/* what a shadow is compared with, the point's distance from the light: to texture unit 0's third coordinate (no less than 0, as the
   unit drops the sign), or as a colour for the combiners */
static bool s3d_emit_light_z(PicaProgram *pp, uint8_t o)
{
	if (s3dGpuShadow) {
		return s3d_emit_bin(pp, AGAL_MAX, PICA_DST_OUTPUT(o), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false,
			PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2), false);
	}
	return s3d_emit_colour(pp, o, PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2));
}

static bool s3d_emit_bin_idx(PicaProgram *pp, uint32_t agal, uint8_t dst, uint8_t mask,
	uint8_t s1, uint8_t swz1, bool n1, uint8_t s2, uint8_t swz2, bool n2, uint8_t idx)
{
	/* an instruction reads one input register at most: `add vt0, va0, va1` gave nonsense on a console and not in an emulator
	   (picasso's manual: "specifying different input registers will produce incorrect results"). The second one waits in r13 */
	const bool twoInputs = s1 < 0x10 && s2 < 0x10 && s1 != s2;
	if (twoInputs || (idx != 0 && s2 >= 0x20)) {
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

/* Divides the attributes of bytes by 255 (c92.z) into temporary registers, none of `taken`. The unit has no normalized
   attributes: GPU_UNSIGNED_BYTE gives 0..255. false: no register is free. */
static bool s3d_bytes_prologue(PicaProgram *pp, uint64_t flags, uint16_t taken)
{
	memset(s3dByteTemp, 0xFF, sizeof s3dByteTemp);
	int t = 11;
	for (int slot = 0; slot < S3D_MAX_SLOTS; slot++) {
		if ((flags & S3D_VPROG_BYTES(slot)) == 0) {
			continue;
		}
		while (t >= 0 && (taken >> t & 1u) != 0) {
			t--;
		}
		if (t < 0 || !s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(t), 0xF, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(2, 2, 2, 2), false,
				PICA_SRC_VERTEX_ATTR(slot), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		s3dByteTemp[slot] = (uint8_t)t--;
	}
	return true;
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

/* the constant registers an operation's second source takes */
static int s3d_matrix_rows(uint32_t opcode)
{
	return opcode == AGAL_M44 ? 4 : opcode == AGAL_M34 || opcode == AGAL_M33 ? 3 : 1;
}

/* the operations below that put an index register (vc[va0.x + n]) into their instruction, for source s */
static bool s3d_takes_index(uint32_t opcode, int s)
{
	switch (opcode) {
	case AGAL_MOV: case AGAL_NEG: case AGAL_RCP: case AGAL_RSQ: case AGAL_LOG: case AGAL_EXP:
	case AGAL_ADD: case AGAL_SUB: case AGAL_MUL: case AGAL_MIN: case AGAL_MAX:
	case AGAL_DP3: case AGAL_DP4: case AGAL_SGE: case AGAL_SLT:
		return true;
	case AGAL_M44: case AGAL_M34: case AGAL_M33:
		return s == 1;
	default:
		return false;
	}
}

static bool s3d_compile_vsh(const uint8_t *bytes, int len, uint8_t texVary, uint64_t flags, S3DVProg *out)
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
	const uint8_t colAddVary = (flags & S3D_VPROG_COLADD) != 0 ? (uint8_t)((flags >> 27) & 7u) : 0xFF;
	const uint8_t shadowVary = (flags & S3D_VPROG_SHADOW) != 0 ? (uint8_t)((flags >> 12) & 7u) : 0xFF;
	const uint8_t wantNormVary = (flags & (S3D_VPROG_LIGHTENV | S3D_VPROG_REFLECT)) != 0 ? (uint8_t)((flags >> 17) & 7u) : 0xFF;
	const uint8_t wantViewVary = (flags & S3D_VPROG_VIEWVARY) != 0 ? (uint8_t)((flags >> 22) & 7u) : 0xFF;
	const bool wantTbn = (flags & S3D_VPROG_TBN) != 0;
	const bool wantBump = (flags & S3D_VPROG_BUMP) != 0;
	uint8_t maxTemp = 0;
	for (int i = 0; i < n; i++) {
		if (ins[i].hasDest && ins[i].dstType == AGAL_REG_TEMP && ins[i].dstIndex > maxTemp) {
			maxTemp = ins[i].dstIndex;
		}
	}
	s3dShadowVaryNow = shadowVary;
	s3dTbnVaryNow[0] = s3dTbnVaryNow[1] = s3dTbnVaryNow[2] = 0xFF;
	s3dTbn2InR7 = false;
	bool allowTbnShadow = (flags & S3D_VPROG_SH1PASS) != 0 && !wantBump && shadowVary < 8 && maxTemp < 7;
	if (wantTbn && ((shadowVary == 0xFF && maxTemp < 8) || allowTbnShadow)) {
		uint8_t ta = (uint8_t)((flags >> 33) & 7u);
		uint8_t tb = (uint8_t)((flags >> 36) & 7u);
		uint8_t tc = (uint8_t)((flags >> 39) & 7u);
		if (ta != tb && ta != tc && tb != tc &&
			ta != texVary && tb != texVary && tc != texVary &&
			ta != colVary && tb != colVary && tc != colVary &&
			ta != shadowVary && tb != shadowVary && tc != shadowVary) {
			s3dTbnVaryNow[0] = ta;
			s3dTbnVaryNow[1] = tb;
			s3dTbnVaryNow[2] = tc;
			if (allowTbnShadow) {
				s3dTbn2InR7 = true;
			}
		}
	}
	s3dNormVaryNow = (s3dTbnVaryNow[0] == 0xFF && wantNormVary < 8 &&
		((shadowVary == 0xFF && maxTemp < 10) || (shadowVary < 8 && maxTemp < 9))) ? wantNormVary : 0xFF;
	if (s3dNormVaryNow == 0xFF && s3dTbnVaryNow[0] == 0xFF && colAddVary < 8 && shadowVary == 0xFF && maxTemp < 10) {
		s3dNormVaryNow = colAddVary;
	}
	s3dViewVaryNow = (colVary == 0xFF && wantViewVary < 8 && maxTemp < 11) ? wantViewVary : 0xFF;
	bool usesC93 = false, usesC94 = ((flags & (S3D_VPROG_FLIPV | S3D_VPROG_FLIPV1 | S3D_VPROG_PROJTEX | S3D_VPROG_LIGHTENV | S3D_VPROG_ZFADE | S3D_VPROG_DEPTHPACK | S3D_VPROG_SHADOW)) != 0);
	uint8_t maxRelOff = 0;
	bool hasSkin = false;
	uint8_t skinPosAttr = 0, skinNormAttr = 0xFF, skinIdxAttr = 0, skinWgtAttr = 0, skinUvAttr = 0xFF;
	uint8_t skinOff0 = 0, skinJoints = 0, skinMvpBase = 0, skinModelBase = 0xFF, skinNormMatBase = 0xFF;
	uint8_t worldMatConst = 0xFF;
	uint8_t camPosConst = 0xFF;
	uint8_t tanPosAttr = 0xFF, tanNormAttr = 0xFF, tanTangAttr = 0xFF, tanCamConst = 0xFF;
	uint8_t tanLightConst[8];
	bool tanLightIsPos[8];
	memset(tanLightConst, 0xFF, sizeof tanLightConst);
	memset(tanLightIsPos, 0, sizeof tanLightIsPos);
	uint8_t tmpSubCam[16], tmpAttrOrigin[16];
	memset(tmpSubCam, 0xFF, sizeof tmpSubCam);
	memset(tmpAttrOrigin, 0xFF, sizeof tmpAttrOrigin);
	uint8_t tmpM44Base[16], tmpM44Prev[16];
	memset(tmpM44Base, 0xFF, sizeof tmpM44Base);
	memset(tmpM44Prev, 0xFF, sizeof tmpM44Prev);

	/* First pass: collect written varyings, MVP/model/normal constant bases, camera position constant,
	 * UV attribute, tangent-space light bindings, and skeletal skinning blocks across the whole AGAL body. */
	uint8_t allVaryMask = 0;
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *in = &ins[i];
		if (in->hasDest && in->dstType == AGAL_REG_VARYING && in->dstIndex < 8) {
			allVaryMask |= (uint8_t)(1u << in->dstIndex);
		}
		if ((in->opcode == AGAL_MOV || in->opcode == AGAL_NRM) && in->dstType == AGAL_REG_TEMP && in->dstIndex < 16) {
			if (in->srcType[0] == AGAL_REG_ATTRIBUTE && in->srcIndex[0] < 8) {
				tmpAttrOrigin[in->dstIndex] = in->srcIndex[0];
			} else if (in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16 && tmpAttrOrigin[in->srcIndex[0]] != 0xFF) {
				tmpAttrOrigin[in->dstIndex] = tmpAttrOrigin[in->srcIndex[0]];
			}
		}
		if (in->opcode == AGAL_CRS && tanNormAttr == 0xFF) {
			uint8_t na = in->srcType[0] == AGAL_REG_ATTRIBUTE ? in->srcIndex[0] :
				(in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16 ? tmpAttrOrigin[in->srcIndex[0]] : 0xFF);
			uint8_t ta = in->srcType[1] == AGAL_REG_ATTRIBUTE ? in->srcIndex[1] :
				(in->srcType[1] == AGAL_REG_TEMP && in->srcIndex[1] < 16 ? tmpAttrOrigin[in->srcIndex[1]] : 0xFF);
			if (na < 8 && ta < 8 && na != ta) {
				tanNormAttr = na;
				tanTangAttr = ta;
			}
		}
		if (in->opcode == AGAL_SUB && in->srcType[0] == AGAL_REG_CONSTANT && !in->rel[1]) {
			if (worldMatConst == 0xFF && in->srcType[1] == AGAL_REG_TEMP && in->srcIndex[1] < 16 &&
				tmpM44Base[in->srcIndex[1]] != 0xFF) {
				worldMatConst = tmpM44Base[in->srcIndex[1]];
			}
			if (in->dstType == AGAL_REG_VARYING && in->dstIndex < 8) {
				if (in->dstIndex == s3dViewVaryNow && camPosConst == 0xFF) {
					camPosConst = in->srcIndex[0];
				} else if (tanLightConst[in->dstIndex] == 0xFF) {
					tanLightConst[in->dstIndex] = in->srcIndex[0];
					tanLightIsPos[in->dstIndex] = true;
				}
			} else if (in->dstType == AGAL_REG_TEMP && in->dstIndex < 16) {
				tmpSubCam[in->dstIndex] = in->srcIndex[0];
				if (tanPosAttr == 0xFF) {
					uint8_t pa = in->srcType[1] == AGAL_REG_ATTRIBUTE ? in->srcIndex[1] :
						(in->srcType[1] == AGAL_REG_TEMP && in->srcIndex[1] < 16 ? tmpAttrOrigin[in->srcIndex[1]] : 0xFF);
					if (pa < 8) {
						tanPosAttr = pa;
					}
				}
			}
		} else if (in->opcode == AGAL_MOV && in->dstType == AGAL_REG_VARYING && in->dstIndex < 8 &&
			in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16 && tmpSubCam[in->srcIndex[0]] != 0xFF) {
			if (in->dstIndex == s3dViewVaryNow && camPosConst == 0xFF) {
				camPosConst = tmpSubCam[in->srcIndex[0]];
			} else if (tanLightConst[in->dstIndex] == 0xFF) {
				tanLightConst[in->dstIndex] = tmpSubCam[in->srcIndex[0]];
				tanLightIsPos[in->dstIndex] = true;
			}
		}
		if (in->opcode == AGAL_M33 && in->dstType == AGAL_REG_VARYING && in->dstIndex < 8) {
			if (in->srcType[0] == AGAL_REG_CONSTANT && !in->rel[1]) {
				tanLightConst[in->dstIndex] = in->srcIndex[0];
				tanLightIsPos[in->dstIndex] = false;
			} else if (in->srcType[0] == AGAL_REG_TEMP && in->srcIndex[0] < 16 && tmpSubCam[in->srcIndex[0]] != 0xFF) {
				tanLightConst[in->dstIndex] = tmpSubCam[in->srcIndex[0]];
				tanLightIsPos[in->dstIndex] = true;
				if (in->dstIndex == s3dViewVaryNow && tanCamConst == 0xFF) {
					tanCamConst = tmpSubCam[in->srcIndex[0]];
				}
			}
		}
		if (in->opcode == AGAL_M33 && in->srcType[1] == AGAL_REG_CONSTANT && skinNormMatBase == 0xFF) {
			skinNormMatBase = in->srcIndex[1];
		}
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
			} else if (in->dstType == AGAL_REG_VARYING && in->dstIndex == s3dViewVaryNow &&
				worldMatConst == 0xFF && tmpM44Base[in->srcIndex[0]] != 0xFF) {
				worldMatConst = tmpM44Base[in->srcIndex[0]];
			}
		}
		if (in->opcode == AGAL_MOV && in->dstType == AGAL_REG_VARYING && in->dstIndex == texVary &&
			in->srcType[0] == AGAL_REG_ATTRIBUTE && skinUvAttr == 0xFF) {
			skinUvAttr = in->srcIndex[0];
		}
		if (hasSkin && skinNormAttr == 0xFF && i + 2 < n &&
			ins[i].opcode == AGAL_DP3 && ins[i].dstMask == 0x1 &&
			ins[i].srcType[0] == AGAL_REG_ATTRIBUTE && ins[i].srcIndex[0] != skinPosAttr &&
			ins[i].srcType[1] == AGAL_REG_CONSTANT && ins[i].rel[2] &&
			ins[i].srcIndex[1] == skinIdxAttr && ins[i].relOff[1] == skinOff0 &&
			ins[i + 1].opcode == AGAL_DP3 && ins[i + 1].dstMask == 0x2 &&
			ins[i + 1].rel[2] && ins[i + 1].relOff[1] == skinOff0 + 1 &&
			ins[i + 2].opcode == AGAL_DP3 && ins[i + 2].dstMask == 0x4 &&
			ins[i + 2].rel[2] && ins[i + 2].relOff[1] == skinOff0 + 2) {
			skinNormAttr = ins[i].srcIndex[0];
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
	}

	/* Determine exact live varyings read by our PICA epilogue so backwards DCE can strip dead AGAL
	 * computations (e.g. unused cascade shadow matrices in the base pass, dead TBN/view/UV in shadow
	 * mask pass, and dead tangent-space light transforms when tanLitOut reads va<norm>/va<tang>). */
	const bool preProjTex = (flags & S3D_VPROG_PROJTEX) != 0;
	const bool preNeedTex1 = (flags & S3D_VPROG_TEX1) != 0;
	const bool preNeedTex2 = (flags & S3D_VPROG_TEX2) != 0;
	const bool preBlur = (flags & (S3D_VPROG_BLUR_X | S3D_VPROG_BLUR_Y)) != 0;
	const bool preTbnActive = s3dTbnVaryNow[0] < 8 && s3dTbnVaryNow[1] < 8 && s3dTbnVaryNow[2] < 8 &&
		(allVaryMask & (1u << s3dTbnVaryNow[0])) != 0 &&
		(allVaryMask & (1u << s3dTbnVaryNow[1])) != 0 &&
		(allVaryMask & (1u << s3dTbnVaryNow[2])) != 0;
	const bool preTanLitAvail = (flags & S3D_VPROG_TANLIT) != 0 && tanPosAttr < 8 && tanNormAttr < 8 && tanTangAttr < 8 &&
		colVary == 0xFF && (allVaryMask & (1u << texVary)) != 0;
	const bool preTbnSh1 = preTbnActive && s3dTbn2InR7;
	const bool preSh1Pass = (flags & S3D_VPROG_SH1PASS) != 0 && shadowVary != 0xFF && !wantBump &&
		(!preTbnActive || preTbnSh1) && (flags & S3D_VPROG_SHADOW2) == 0 && !preProjTex && !preNeedTex2 && !preBlur &&
		(flags & (S3D_VPROG_ZFADE | S3D_VPROG_DEPTHPACK | S3D_VPROG_PROBENRM | S3D_VPROG_REFLECT | S3D_VPROG_COLOR)) == 0 &&
		(allVaryMask & (1u << texVary)) != 0 && (allVaryMask & (1u << shadowVary)) != 0 &&
		(preTanLitAvail || preTbnSh1 || (s3dNormVaryNow < 8 && (allVaryMask & (1u << s3dNormVaryNow)) != 0));
	const bool preShadowOut = !preSh1Pass && (flags & S3D_VPROG_SHADOW) != 0 && shadowVary != 0xFF &&
		(allVaryMask & (1u << texVary)) != 0;
	const bool preReflectOut = !preSh1Pass && !preShadowOut && (flags & S3D_VPROG_REFLECT) != 0 &&
		!preProjTex && !preNeedTex2 && !preBlur && s3dViewVaryNow < 8 && (allVaryMask & (1u << s3dViewVaryNow)) != 0 &&
		((preTbnActive && (!preNeedTex1 || (wantBump && (allVaryMask & (1u << texVary)) != 0))) ||
		 (!preNeedTex1 && s3dNormVaryNow < 8 && s3dNormVaryNow != s3dViewVaryNow &&
		  (allVaryMask & (1u << s3dNormVaryNow)) != 0));
	const bool preProbeOut = !preSh1Pass && !preShadowOut && !preReflectOut && (flags & S3D_VPROG_PROBENRM) != 0 &&
		!preProjTex && !preNeedTex2 && !preBlur && (allVaryMask & (1u << texVary)) != 0 &&
		(preTbnActive || (s3dNormVaryNow < 8 && (allVaryMask & (1u << s3dNormVaryNow)) != 0));
	const bool preAmbTexOut = !preShadowOut && !preReflectOut && !preProbeOut && (flags & S3D_VPROG_AMBTEX) != 0 &&
		!preProjTex && !preNeedTex2 && !preBlur && (allVaryMask & (1u << texVary)) != 0;
	const bool preHasTex = preProjTex || preReflectOut || preProbeOut || preAmbTexOut || preSh1Pass ||
		(allVaryMask & (1u << texVary)) != 0;
	const bool preZFade = !preSh1Pass && !preShadowOut && (flags & (S3D_VPROG_ZFADE | S3D_VPROG_DEPTHPACK)) != 0 &&
		(allVaryMask & (1u << texVary)) != 0;
	const bool preTanLitOut = !preShadowOut && !preBlur && !preNeedTex2 && !preZFade &&
		!preProbeOut && colVary == 0xFF && preHasTex && (flags & S3D_VPROG_TANLIT) != 0 &&
		tanPosAttr < 8 && tanNormAttr < 8 && tanTangAttr < 8;
	const bool preLitEnvOut = (flags & S3D_VPROG_LIGHTENV) != 0 && (flags & S3D_VPROG_SHADOW2) == 0 &&
		!preZFade && !preBlur && !preNeedTex2 &&
		(preTanLitOut || preTbnActive || (s3dNormVaryNow < 8 && (allVaryMask & (1u << s3dNormVaryNow)) != 0));
	uint8_t liveVaryMask = 0;
	if (preShadowOut) {
		liveVaryMask |= (uint8_t)(1u << shadowVary);
		if ((flags & S3D_VPROG_SHADOW2) == 0 && texVary < 8) {
			liveVaryMask |= (uint8_t)(1u << texVary);
		}
	} else {
		if (preSh1Pass) {
			liveVaryMask |= (uint8_t)((1u << shadowVary) | (1u << texVary));
			if (!preTanLitOut) {
				if (preTbnSh1) {
					liveVaryMask |= (uint8_t)((1u << s3dTbnVaryNow[0]) | (1u << s3dTbnVaryNow[1]) | (1u << s3dTbnVaryNow[2]));
				} else {
					liveVaryMask |= (uint8_t)(1u << s3dNormVaryNow);
				}
				if (s3dViewVaryNow < 8) {
					liveVaryMask |= (uint8_t)(1u << s3dViewVaryNow);
				}
			}
		} else {
			if (texVary < 8 && (!preProjTex || preNeedTex1) && (!preReflectOut || preNeedTex1)) {
				liveVaryMask |= (uint8_t)(1u << texVary);
			}
			if (preReflectOut || preProbeOut) {
				if (preTbnActive) {
					liveVaryMask |= (uint8_t)((1u << s3dTbnVaryNow[0]) | (1u << s3dTbnVaryNow[1]) | (1u << s3dTbnVaryNow[2]));
				} else if (s3dNormVaryNow < 8) {
					liveVaryMask |= (uint8_t)(1u << s3dNormVaryNow);
				}
				if (preReflectOut && s3dViewVaryNow < 8) {
					liveVaryMask |= (uint8_t)(1u << s3dViewVaryNow);
				}
			}
			if (colVary < 8) {
				liveVaryMask |= (uint8_t)(1u << colVary);
				if (colAddVary < 8 && s3dNormVaryNow == colAddVary) {
					liveVaryMask |= (uint8_t)(1u << colAddVary);
				}
			}
			if (preLitEnvOut && !preTanLitOut) {
				if (preTbnActive) {
					liveVaryMask |= (uint8_t)((1u << s3dTbnVaryNow[0]) | (1u << s3dTbnVaryNow[1]) | (1u << s3dTbnVaryNow[2]));
				} else if (s3dNormVaryNow < 8) {
					liveVaryMask |= (uint8_t)(1u << s3dNormVaryNow);
				}
				if (s3dViewVaryNow < 8) {
					liveVaryMask |= (uint8_t)(1u << s3dViewVaryNow);
				}
			}
		}
	}
	bool liveIns[160];
	if (hasSkin) {
		for (int i = 0; i < n; i++) {
			liveIns[i] = true;
		}
	} else {
		uint8_t liveOut = 0xFu;
		uint8_t liveVary[8] = {0};
		uint8_t liveTemp[16] = {0};
		for (int v = 0; v < 8; v++) {
			if ((liveVaryMask & (1u << v)) != 0) {
				liveVary[v] = 0xFu;
			}
		}
		for (int i = n - 1; i >= 0; i--) {
			const S3DAgalIn *in = &ins[i];
			bool keep = true;
			if (in->hasDest && !in->rel[0]) {
				uint8_t dm = in->dstMask & 0xFu;
				if (in->dstType == AGAL_REG_OUTPUT) {
					keep = (liveOut & dm) != 0;
				} else if (in->dstType == AGAL_REG_VARYING && in->dstIndex < 8) {
					keep = (liveVary[in->dstIndex] & dm) != 0;
				} else if (in->dstType == AGAL_REG_TEMP && in->dstIndex < 16) {
					keep = (liveTemp[in->dstIndex] & dm) != 0;
				}
			}
			liveIns[i] = keep;
			if (!keep) {
				continue;
			}
			if (in->hasDest && !in->rel[0]) {
				uint8_t dm = in->dstMask & 0xFu;
				if (in->dstType == AGAL_REG_OUTPUT) {
					liveOut &= (uint8_t)~dm;
				} else if (in->dstType == AGAL_REG_VARYING && in->dstIndex < 8) {
					liveVary[in->dstIndex] &= (uint8_t)~dm;
				} else if (in->dstType == AGAL_REG_TEMP && in->dstIndex < 16) {
					liveTemp[in->dstIndex] &= (uint8_t)~dm;
				}
			}
			int ops = s3d_agal_ops(in->opcode);
			for (int s = 0; s < 2; s++) {
				if (ops < s + 2 || in->isSampler) {
					continue;
				}
				if (in->rel[s + 1]) {
					if (in->relRegType[s] == AGAL_REG_TEMP && in->srcIndex[s] < 16) {
						liveTemp[in->srcIndex[s]] |= (uint8_t)(1u << (in->relComp[s] & 3u));
					}
				} else if (in->srcType[s] == AGAL_REG_TEMP && in->srcIndex[s] < 16) {
					int tspan = (s == 1) ? (in->opcode == AGAL_M44 ? 4 : (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) ? 3 : 1) : 1;
					for (int r = 0; r < tspan && in->srcIndex[s] + r < 16; r++) {
						liveTemp[in->srcIndex[s] + r] = 0xFu;
					}
				}
			}
		}
	}
	/* Second pass over LIVE instructions: compute constant bounds, relative-index bounds, and the
	 * exact minimal temp zero-init mask (only temps that can be read with an unwritten component). */
	uint8_t firstMaxConst = 0;
	uint16_t initMask = 0;
	uint8_t writtenTemp[16] = {0};
	for (int i = 0; i < n; i++) {
		if (!liveIns[i]) {
			continue;
		}
		const S3DAgalIn *in = &ins[i];
		if (in->opcode == AGAL_SIN || in->opcode == AGAL_COS) {
			usesC93 = true;
		} else if (in->opcode == AGAL_SEQ || in->opcode == AGAL_SNE || in->opcode == AGAL_SAT) {
			usesC94 = true;
		}
		int ops = s3d_agal_ops(in->opcode);
		for (int s = 0; s < 2; s++) {
			if (ops >= s + 2 && !in->isSampler && in->rel[s + 1]) {
				hasRel = true;
				/* the last register an index of 0 reaches: a matrix has 3 or 4 */
				int last = in->relOff[s] + (s == 1 ? s3d_matrix_rows(in->opcode) - 1 : 0);
				if (last >= S3D_MAX_CONST) {
					pica_note("S3D vsh fail: rel offset %d at %d", last, i);
					return false;
				}
				if (last > maxRelOff) {
					maxRelOff = (uint8_t)last;
				}
				if (in->relRegType[s] == AGAL_REG_TEMP && in->srcIndex[s] < 12 &&
					(writtenTemp[in->srcIndex[s]] & (1u << (in->relComp[s] & 3u))) == 0) {
					initMask |= (uint16_t)(1u << in->srcIndex[s]);
				}
			} else if (ops >= s + 2 && !in->isSampler) {
				if (in->srcType[s] == AGAL_REG_TEMP && in->srcIndex[s] < 12) {
					int tspan = (s == 1) ? (in->opcode == AGAL_M44 ? 4 : (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) ? 3 : 1) : 1;
					for (int r = 0; r < tspan && in->srcIndex[s] + r < 12; r++) {
						if (writtenTemp[in->srcIndex[s] + r] != 0xFu) {
							initMask |= (uint16_t)(1u << (in->srcIndex[s] + r));
						}
					}
				} else if (in->srcType[s] == AGAL_REG_CONSTANT) {
					int span = (s == 1) ? (in->opcode == AGAL_M44 ? 4 : (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) ? 3 : 1) : 1;
					int endC = in->srcIndex[s] + span;
					if (endC > firstMaxConst && endC <= S3D_MAX_CONST) {
						firstMaxConst = (uint8_t)endC;
					}
				}
			}
		}
		if (in->hasDest && !in->rel[0]) {
			uint8_t d = s3d_pica_dst_reg(in->dstType, in->dstIndex, texVary, colVary);
			if (d >= 0x10 && d < 0x20) {
				writtenTemp[d - 0x10] |= (uint8_t)(in->dstMask & 0xFu);
			}
		}
	}
	if (writtenTemp[14] != 0xFu) {
		initMask |= (uint16_t)(1u << 14);
	}
	for (int v = 0; v < 8; v++) {
		if ((liveVaryMask & (1u << v)) != 0) {
			uint8_t vd = s3d_vary_temp((uint8_t)v, texVary, colVary);
			if (vd >= 0x10 && vd < 0x20 && writtenTemp[vd - 0x10] != 0xFu) {
				initMask |= (uint16_t)(1u << (vd - 0x10));
			}
		}
	}
	/* c92: the scale or place of these (s3d_set_c92) */
	const bool usesC92 = (flags & (S3D_VPROG_SHADOW2 | S3D_VPROG_PROJTEX | S3D_VPROG_TEX2 | S3D_VPROG_ZFADE | S3D_VPROG_UVOFF)) != 0;
	uint8_t constLimit = usesC92 ? 92 : usesC93 ? 93 : (usesC94 ? 94 : 95);
	if (hasRel && firstMaxConst < constLimit) {
		firstMaxConst = constLimit;
	}
	/* Real PICA200 hardware does NOT zero-initialise temp registers r0..r15 before each vertex
	 * (unlike Citra/Azahar), and NaN floats propagated from unwritten components hang real PICA200.
	 * Zero only temp registers that can be read with an unwritten component from c94.xxxx (0.0f). */
	const bool canZeroTemps = (firstMaxConst <= 94);
	const bool canClampEps = (firstMaxConst <= 92);
	if (canZeroTemps) {
		for (int r = 0; r < 16; r++) {
			if ((initMask & (1u << r)) != 0) {
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(r), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false)) {
					return false;
				}
			}
		}
	}

	uint16_t takenTemps = initMask; /* what the program reads or writes, and r8..r11 that hold a varying */
	for (int r = 0; r < 16; r++) {
		takenTemps |= (uint16_t)(writtenTemp[r] != 0 ? 1u << r : 0u);
	}
	for (int v = 0; v < 8; v++) {
		takenTemps |= (uint16_t)(1u << (s3d_vary_temp((uint8_t)v, texVary, colVary) - PICA_DST_TEMP(0)));
	}
	if ((flags & S3D_VPROG_BYTES_ALL) != 0 && (hasRel || firstMaxConst > 92)) {
		pica_note("S3D vsh fail: c92 is taken, no place for the bytes' scale"); /* (an index register reaches any) */
		return false;
	}
	if (!s3d_bytes_prologue(pp, flags, takenTemps)) {
		pica_note("S3D vsh fail: no register for the bytes");
		return false;
	}

	/* Track varying outputs: AGAL v0..v7 -> o1..o8 (mapped to texcoord0..2 / color). */
	for (int i = 0; i < n; i++) {
		if (!liveIns[i]) {
			continue;
		}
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
			if (!s3d_takes_index(in->opcode, relS)) { /* (div, sat... read vc[n] without the index) */
				pica_note("S3D vsh fail: rel op=%lu at %d", (unsigned long)in->opcode, i);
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
				if (endC > constLimit) { /* (S3D_MAX_CONST let a program's vc93 and vc94 through beside sin and sat) */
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
			if (canClampEps && relS != 0) {
				/* Sign-preserving non-zero guard so RCP(0) never emits +/-Inf/NaN on real PICA200. */
				ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
					s3d_emit_bin(pp, AGAL_SGE, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), idSwz, false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
						PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(3, 3, 3, 3), false) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
						PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false,
						PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_scalar(pp, AGAL_RCP, d, dm, PICA_SRC_TEMP(12), idSwz, false, 0);
			} else {
				ok = s3d_emit_scalar(pp, in->opcode, d, dm, s1, sw1, false, relS == 0 ? relIdxMode : 0);
			}
			break;
		case AGAL_RSQ:
		case AGAL_LOG:
			if (canClampEps && relS != 0) {
				ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
					s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false,
						PICA_SRC_TEMP(12), idSwz, false) &&
					s3d_emit_scalar(pp, in->opcode, d, dm, PICA_SRC_TEMP(12), idSwz, false, 0);
			} else {
				ok = s3d_emit_scalar(pp, in->opcode, d, dm, s1, sw1, false, relS == 0 ? relIdxMode : 0);
			}
			break;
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
			ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s2, sw2, false);
			if (ok && canClampEps) {
				ok = s3d_emit_bin(pp, AGAL_SGE, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), idSwz, false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
						PICA_SRC_TEMP(13), idSwz, false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(3, 3, 3, 3), false) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
						PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false) &&
					s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false,
						PICA_SRC_TEMP(13), idSwz, false);
			}
			if (ok) {
				ok = s3d_emit_scalar(pp, AGAL_RCP, PICA_DST_TEMP(12), dm, PICA_SRC_TEMP(12), idSwz, false, 0) &&
					s3d_emit_bin(pp, AGAL_MUL, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
			}
			break;
		case AGAL_SQT:
			if (canClampEps) {
				ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
					s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false,
						PICA_SRC_TEMP(12), idSwz, false) &&
					s3d_emit_scalar(pp, AGAL_RSQ, PICA_DST_TEMP(12), dm, PICA_SRC_TEMP(12), idSwz, false, 0) &&
					s3d_emit_bin(pp, AGAL_MUL, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
			} else {
				ok = s3d_emit_scalar(pp, AGAL_RSQ, PICA_DST_TEMP(12), dm, s1, sw1, false, 0) &&
					s3d_emit_bin(pp, AGAL_MUL, d, dm, s1, sw1, false, PICA_SRC_TEMP(12), idSwz, false);
			}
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
			if (ok && canClampEps) {
				ok = s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(13), 0x8, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false,
					PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 0, 0, 0), false);
			}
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
			if (canClampEps) {
				ok = s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, s1, sw1, false) &&
					s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0xF, PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false,
						PICA_SRC_TEMP(12), idSwz, false) &&
					s3d_emit_scalar(pp, AGAL_LOG, PICA_DST_TEMP(12), dm, PICA_SRC_TEMP(12), idSwz, false, 0) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, s2, sw2, false) &&
					s3d_emit_scalar(pp, AGAL_EXP, d, dm, PICA_SRC_TEMP(12), idSwz, false, 0);
			} else {
				ok = s3d_emit_scalar(pp, AGAL_LOG, PICA_DST_TEMP(12), dm, s1, sw1, false, 0) &&
					s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, s2, sw2, false) &&
					s3d_emit_scalar(pp, AGAL_EXP, d, dm, PICA_SRC_TEMP(12), idSwz, false, 0);
			}
			break;
		case AGAL_M44:
		case AGAL_M34:
		case AGAL_M33: {
			int rows = in->opcode == AGAL_M44 ? 4 : 3;
			uint32_t dotOp = in->opcode == AGAL_M33 ? AGAL_DP3 : AGAL_DP4;
			uint8_t srcVec = s1;
			uint8_t srcVecSwz = sw1;
			/* Stage source vector when it is a constant/attr or aliases dst (e.g. m44 vt1, vt1, vc8).
			 * Also support temp-register matrices (e.g. LightingShaderCompiler: m33 v1.xyz, vt3, vt0). */
			bool srcAliasesDst = (in->srcType[0] == in->dstType && in->srcIndex[0] == in->dstIndex);
			bool matAliasesDst = (in->srcType[1] == in->dstType && in->dstIndex >= in->srcIndex[1] &&
				in->dstIndex < in->srcIndex[1] + rows);
			if (srcVec >= 0x20 || srcAliasesDst) {
				ok = s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, srcVec, srcVecSwz, false);
				srcVec = PICA_SRC_TEMP(13);
				srcVecSwz = idSwz;
			}
			uint8_t dotDst = matAliasesDst ? PICA_DST_TEMP(12) : d;
			for (int r = 0; r < rows && ok; r++) {
				/* (with an index register srcIndex is that register's number) */
				uint8_t mReg = relS == 1 ? PICA_SRC_CONSTANT(in->relOff[1] + r) : s3d_pica_src_reg(in->srcType[1], (uint8_t)(in->srcIndex[1] + r));
				uint8_t bit = (uint8_t)(1u << (3 - r));
				if ((dm & bit) != 0) {
					ok = s3d_emit_bin_idx(pp, dotOp, dotDst, bit, mReg, idSwz, false, srcVec, srcVecSwz, false, relIdxMode);
				}
			}
			if (ok && matAliasesDst) {
				ok = s3d_emit_mov(pp, d, dm, PICA_SRC_TEMP(12), idSwz, false);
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
	/* Real PICA200 uses 24-bit float in vertex shaders: a skybox at distance far/sqrt(3)
	 * can round z/w slightly above 1.0 at the 8 cube corners and far-clip to black. Pin z to
	 * (1 - c92.x) * w (~0.99805 * w) so all 8 corners stay cleanly inside the far plane. */
	if ((flags & S3D_VPROG_SKYBOX) != 0 &&
		(!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
			PICA_SRC_CONSTANT(92), PICA_SWIZZLE(0, 0, 0, 0), false) ||
		 !s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(14), 0x2, PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false,
			PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false))) {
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
	bool isCube = (flags & S3D_VPROG_CUBE) != 0;
	bool tbnActive = s3dTbnVaryNow[0] < 8 && s3dTbnVaryNow[1] < 8 && s3dTbnVaryNow[2] < 8 &&
		(varyMask & (1u << s3dTbnVaryNow[0])) != 0 &&
		(varyMask & (1u << s3dTbnVaryNow[1])) != 0 &&
		(varyMask & (1u << s3dTbnVaryNow[2])) != 0;
	const bool tanLitAvail = (flags & S3D_VPROG_TANLIT) != 0 && tanPosAttr < 8 && tanNormAttr < 8 && tanTangAttr < 8 &&
		colVary == 0xFF;
	const bool sh1Pass = preSh1Pass && (varyMask & (1u << texVary)) != 0 &&
		(varyMask & (1u << shadowVary)) != 0 &&
		(tanLitAvail || (tbnActive && s3dTbn2InR7) || (s3dNormVaryNow < 8 && (varyMask & (1u << s3dNormVaryNow)) != 0));
	const bool shadowOut = !sh1Pass && (flags & S3D_VPROG_SHADOW) != 0 && shadowVary != 0xFF &&
		(varyMask & (1u << shadowVary)) != 0 && ((flags & S3D_VPROG_SHADOW2) != 0 || (varyMask & (1u << texVary)) != 0);
	bool reflectOut = !sh1Pass && (flags & S3D_VPROG_REFLECT) != 0 && !projTex && !shadowOut && !needTex2 &&
		!(blurX || blurY) && s3dViewVaryNow < 8 && (varyMask & (1u << s3dViewVaryNow)) != 0 &&
		((tbnActive && (!needTex1 || (wantBump && (varyMask & (1u << texVary)) != 0))) ||
		 (!needTex1 && s3dNormVaryNow < 8 && s3dNormVaryNow != s3dViewVaryNow &&
		  (varyMask & (1u << s3dNormVaryNow)) != 0));
	bool probeOut = !sh1Pass && (flags & S3D_VPROG_PROBENRM) != 0 && !projTex && !shadowOut && !reflectOut && !needTex2 &&
		!(blurX || blurY) && (varyMask & (1u << texVary)) != 0 &&
		(tbnActive || (s3dNormVaryNow < 8 && (varyMask & (1u << s3dNormVaryNow)) != 0));
	bool ambTexOut = (flags & S3D_VPROG_AMBTEX) != 0 && !projTex && !shadowOut && !reflectOut && !probeOut &&
		!needTex2 && !(blurX || blurY) && (varyMask & (1u << texVary)) != 0;
	if (probeOut || ambTexOut || sh1Pass) {
		needTex1 = true;
	}
	bool hasTex = projTex || reflectOut || probeOut || ambTexOut || sh1Pass || (varyMask & (1u << texVary)) != 0;
	bool blurOut = !sh1Pass && (blurX || blurY) && !projTex && !reflectOut && !probeOut && !ambTexOut && !needTex1 && hasTex;
	bool triOut = !sh1Pass && needTex2 && !projTex && !reflectOut && !probeOut && !ambTexOut && !needTex1 && !flipV && !(blurX || blurY) && hasTex;
	/* Only emit RESULT_TEXCOORD0W when Unit 0 actually needs W/Q (GPU_TEX_CUBE_MAP or GPU_TEX_PROJECTION).
	 * Plain 2D textures on real PICA200 hardware (and all 3ds-examples) never clock RESULT_TEXCOORD0W. */
	bool needTc0w = !shadowOut && !sh1Pass && !ambTexOut && !blurOut && !triOut &&
		(projTex || reflectOut || probeOut || (isCube && hasTex));
	/* Output registers must be contiguous from o0: the PICA outmap packs enabled output
	 * registers in order, so sparse o1/o3/o4/o5 would shift TC1/TC2/TC0W on the separable path. */
	uint8_t nextReg = 1u;
	uint8_t tc0wReg = 0u;
	if (shadowOut) {
		nextReg = 4u; /* o1=TC0, o2=TC1, o3=COLOR */
	} else if (hasTex) {
		nextReg = 2u; /* o1=TC0 */
		if (blurOut || triOut) {
			nextReg = 4u; /* o2=TC1, o3=TC2 */
		} else {
			if (needTex1) {
				nextReg = 3u; /* o2=TC1 */
			}
			if (ambTexOut || needTc0w) {
				tc0wReg = nextReg++;
			}
		}
	}
	bool wantZFade = (flags & (S3D_VPROG_ZFADE | S3D_VPROG_DEPTHPACK)) != 0;
	bool zFade = !sh1Pass && wantZFade && (varyMask & (1u << texVary)) != 0;
	uint8_t zColorReg = shadowOut ? 3u : nextReg;
	if (!shadowOut && (sh1Pass || zFade || colVary != 0xFF)) {
		nextReg++;
	}
	bool tanLitOut = (flags & S3D_VPROG_TANLIT) != 0 && tanPosAttr < 8 && tanNormAttr < 8 && tanTangAttr < 8 &&
		!shadowOut && !blurOut && !triOut && !zFade && !probeOut && colVary == 0xFF && hasTex;
	if (tanLitOut) {
		attrMask |= (uint8_t)((1u << tanPosAttr) | (1u << tanNormAttr) | (wantBump ? (1u << tanTangAttr) : 0u));
	}
	bool bumpOut = wantBump && (tanLitOut || tbnActive) && hasTex && !sh1Pass && !shadowOut && !blurOut && !triOut && !zFade && !probeOut && colVary == 0xFF;
	bool haveNorm = tanLitOut || tbnActive || (s3dNormVaryNow < 8 && (varyMask & (1u << s3dNormVaryNow)) != 0);
	bool litEnvOut = (flags & S3D_VPROG_LIGHTENV) != 0 && (flags & S3D_VPROG_SHADOW2) == 0 &&
		(!reflectOut || bumpOut) && !zFade && (!needTex1 || bumpOut || ambTexOut || probeOut || sh1Pass) && !blurOut && !triOut && haveNorm;
	uint8_t litEnvLqReg = 0, litEnvViewReg = 0;
	if (litEnvOut) {
		litEnvLqReg = nextReg;
		litEnvViewReg = (uint8_t)(litEnvLqReg + 1u);
		if (litEnvViewReg > 6u) {
			litEnvOut = false;
			bumpOut = false;
			tanLitOut = false;
		}
	} else {
		bumpOut = false;
		tanLitOut = false;
	}
	if (sh1Pass) {
		/* Unified 1-pass non-bump lit + Unit 1 shadow map:
		 * o1 = TC0 (albedo UV), o2 = TC1 (shadow map UV), [o3 = TC2 (specMap UV)], o<zColorReg> = COLOR (shadow Z).
		 * With the GPU's shadow unit, which is texture unit 0, the first two change places and the Z is TC0W. */
		const uint8_t albedoOut = PICA_DST_OUTPUT(s3dGpuShadow ? 2 : 1), mapOut = PICA_DST_OUTPUT(s3dGpuShadow ? 1 : 2);
		if (!s3d_emit_mov(pp, albedoOut, 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		if ((flags & S3D_VPROG_SHCLIP) != 0) {
			if ((flags & S3D_VPROG_SHFULL) != 0) {
				uint8_t ox = ((flags & S3D_VPROG_SHQX) != 0) ? 0u : 1u;
				uint8_t oy = ((flags & S3D_VPROG_SHQY) != 0) ? 1u : 0u;
				if (!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC,
						PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(ox, oy, 0, 0), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x3, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_mov(pp, mapOut, 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			} else {
				if (!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xC,
						PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC,
						PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x3, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_mov(pp, mapOut, 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			}
		} else {
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xB, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x4,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_mov(pp, mapOut, 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		}
		if (ambTexOut && !s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		if (s3dGpuShadow ? !s3d_emit_light_z(pp, zColorReg) : !s3d_emit_mov(pp, PICA_DST_OUTPUT(zColorReg), 0xF, PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
	} else if (shadowOut) {
		/* Shadow-mapped lit material: TC0 (unit 0) = light-space coords of the shadow varying.
		 * Standard shadow maps pass [0..1] top-down UV (flip V to 1 - v for bottom-up PICA200 RTTs);
		 * CascadeShadowMapMethod passes clip-space [-1..1] coords already shifted to their quadrant,
		 * so PICA200 bottom-up UV is (x * 0.5 + 0.5, y * 0.5 + 0.5). */
		if ((flags & S3D_VPROG_SHCLIP) != 0) {
			if ((flags & S3D_VPROG_SHFULL) != 0) {
				uint8_t ox = ((flags & S3D_VPROG_SHQX) != 0) ? 0u : 1u; /* c94.x=0.0, c94.y=1.0 */
				uint8_t oy = ((flags & S3D_VPROG_SHQY) != 0) ? 1u : 0u;
				if (!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC,
						PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(ox, oy, 0, 0), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x3, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			} else {
				if (!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xC,
						PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC,
						PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x3, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			}
		} else {
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xB, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x4,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		}
		if ((flags & S3D_VPROG_SHADOW2) != 0) {
			/* mask pass: TC1.xy = TC0.xy + c92.xy (second shadow tap, half texel; leave zw intact) */
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xC, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		} else if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
		zColorReg = 3; /* RESULT_COLOR = receiver light z (PRIMARY_COLOR for the TEV compare) */
	} else if (projTex) {
		/* Hardware projective texture (GPU_TEX_PROJECTION): emit un-divided
		 * TC0 = (0.5*w + c92.x*x, 0.5*w + c92.y*y) and TC0W = w so PICA200 clips first
		 * and divides per pixel (handles vertices crossing w <= 0 and PlanarReflection textureRatio). */
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xC, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false,
				PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xC, PICA_SRC_CONSTANT(92), idSwz, false,
				PICA_SRC_TEMP(14), idSwz, false) ||
			!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(12), idSwz, false,
				PICA_SRC_TEMP(13), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x3, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 1, 0, 1), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3), false)) {
			return false;
		}
		/* every declared output is written: a real PICA200 can hang on one that is not (Azahar does not show it) */
		if (needTex1 && !s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), idSwz, false)) {
			return false;
		}
	} else if (reflectOut) {
		/* Hardware cubemap reflection: R = 2 * dot(N_unit, V_raw) * N_unit - V_raw into TC0 (xy) + TC0W (z).
		 * Keeping V_raw unnormalized preserves perspective-correct reflection rays across huge low-poly planes. */
		uint8_t nSrc;
		uint8_t vSrc = s3d_vary_temp(s3dViewVaryNow, texVary, colVary);
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (tbnActive) {
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x8, PICA_SRC_TEMP(8), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x4, PICA_SRC_TEMP(9), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x2, PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2), false)) {
				return false;
			}
			nSrc = PICA_SRC_TEMP(1);
		} else {
			nSrc = s3d_vary_temp(s3dNormVaryNow, texVary, colVary);
		}
		if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, nSrc, idSwz, false, nSrc, idSwz, false) ||
			(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
				PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
			!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0xE, nSrc, idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(1), idSwz, false, vSrc, idSwz, false) ||
			!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xE, PICA_SRC_TEMP(1), idSwz, false,
				PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(13), 0xE, PICA_SRC_TEMP(13), idSwz, false,
				vSrc, idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0x1, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 2, 2, 2), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(13), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
		if (needTex1) {
			if ((flags & S3D_VPROG_UVOFF) != 0) {
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
					!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(15), idSwz, false,
						PICA_SRC_CONSTANT(92), idSwz, false) ||
					!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(12), idSwz, false)) {
					return false;
				}
			} else if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), idSwz, false)) {
				return false;
			}
		}
	} else if (probeOut) {
		/* LightProbe hardware cubemap diffuse: TC0/TC0W = normalized world normal N (Unit 0 CubeMap),
		 * TC1 = 2D albedo UV (Unit 1). */
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		uint8_t nSrc;
		if (tbnActive) {
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0x8, PICA_SRC_TEMP(8), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0x4, PICA_SRC_TEMP(9), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0x2, PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2), false)) {
				return false;
			}
			nSrc = PICA_SRC_TEMP(13);
		} else {
			nSrc = s3d_vary_temp(s3dNormVaryNow, texVary, colVary);
		}
		if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, nSrc, idSwz, false, nSrc, idSwz, false) ||
			(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
				PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
			!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xE, nSrc, idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(13), 0x1, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 2, 2, 2), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(13), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(2, 2, 2, 2), false)) {
			return false;
		}
	} else if (hasTex && triOut) {
		/* Terrain splat: TC0 = v * c92.x (layer0), TC1 = v (mask), TC2 = v * c92.y (layer1/2). */
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(15), idSwz, false,
				PICA_SRC_CONSTANT(92), PICA_SWIZZLE(0, 0, 0, 0), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(15), idSwz, false) ||
			!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(15), idSwz, false,
				PICA_SRC_CONSTANT(92), PICA_SWIZZLE(1, 1, 1, 1), false) ||
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_TEMP(12), idSwz, false)) {
			return false;
		}
	} else if (hasTex && blurOut) {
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
			!s3d_emit_mov(pp, PICA_DST_OUTPUT(3), 0xF, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3), false)) {
			return false;
		}
	} else if (hasTex) {
		/* Mirror the fragment shader's diffuse varying (r15) to o1 (texcoord0), and emit
		 * RESULT_TEXCOORD0W only when Unit 0 is a cubemap or projective texture (needTc0w). */
		if (flipV) {
			/* Flash render-to-texture has v=0 at top; PICA200 render targets have v=0 at bottom.
			 * Build in temp r12 and write each output register once with mask 0xF (real PICA200 rule). */
			if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xB, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x4,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		} else {
			if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		}
		if (needTex1) {
			if ((flags & S3D_VPROG_FLIPV1) != 0) {
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xB, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x4,
						PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
						PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			} else if ((flags & S3D_VPROG_UVOFF) != 0) {
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false,
						PICA_SRC_CONSTANT(92), PICA_SWIZZLE(0, 1, 2, 3), false) ||
					!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			} else {
				if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(2), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
					return false;
				}
			}
		}
		if (ambTexOut) {
			/* (the ambient texture is an uploaded one always) */
			if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(0, 1, 2, 3), false)) {
				return false;
			}
		} else if (needTc0w) {
			if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(tc0wReg), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false)) {
				return false;
			}
		}
	}
	if (zFade) {
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if ((flags & S3D_VPROG_DEPTHPACK) != 0) {
			/* Shadow depth pass: o<color> = sat(v<texVary>.z) using c94=(0,1) only, so GPU-skinned
			 * shadow casters (hasRel -> maxConst=94) never depend on c92. */
			if (!s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_MIN, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(13), idSwz, false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(zColorReg), 0xF, PICA_SRC_TEMP(13), idSwz, false)) {
				return false;
			}
		} else {
			/* zFade: o<color> = sat((v<texVary>.z - c92.x) * c92.y) as RESULT_COLOR -> GPU_PRIMARY_COLOR. */
			if (!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(15), PICA_SWIZZLE(2, 2, 2, 2), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(13), 0xF, PICA_SRC_TEMP(13), idSwz, false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_TEMP(13), idSwz, false) ||
				!s3d_emit_bin(pp, AGAL_MIN, PICA_DST_TEMP(13), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false,
					PICA_SRC_TEMP(13), idSwz, false) ||
				!s3d_emit_mov(pp, PICA_DST_OUTPUT(zColorReg), 0xF, PICA_SRC_TEMP(13), idSwz, false)) {
				return false;
			}
		}
	}
	if (shadowOut && !s3d_emit_light_z(pp, zColorReg)) {
		return false;
	}
	if (!shadowOut && colVary != 0xFF) {
		if ((varyMask & (1u << colVary)) == 0 || zFade) {
			return false;
		}
		uint8_t cSrc = PICA_SRC_TEMP(colVary == texVary ? 15 : 11);
		if (colAddVary < 8 && s3dNormVaryNow == colAddVary && (varyMask & (1u << colAddVary)) != 0) {
			if (!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(13), 0xF, cSrc, PICA_SWIZZLE(0, 1, 2, 3), false,
					PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 1, 2, 3), false) ||
				!s3d_emit_colour(pp, zColorReg, PICA_SRC_TEMP(13), PICA_SWIZZLE(0, 1, 2, 3))) {
				return false;
			}
		} else if (!s3d_emit_colour(pp, zColorReg, cSrc, PICA_SWIZZLE(0, 1, 2, 3))) {
			return false;
		}
	}
	if (litEnvOut) {
		uint8_t idSwz = PICA_SWIZZLE(0, 1, 2, 3);
		if (bumpOut) {
			/* Full TBN -> quaternion in +World/+Object Space for hardware GPU_BUMP_AS_BUMP.
			 * Either tanLitOut (object-space va<norm>/va<tang>) or r8..r10 world TBN rows. */
			if (tanLitOut) {
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0xE, PICA_SRC_VERTEX_ATTR(tanNormAttr), idSwz, false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(0), 0xE, PICA_SRC_VERTEX_ATTR(tanTangAttr), idSwz, false)) {
					return false;
				}
			} else {
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x8, PICA_SRC_TEMP(8), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x4, PICA_SRC_TEMP(9), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x2, PICA_SRC_TEMP(10), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(0), 0x8, PICA_SRC_TEMP(8), PICA_SWIZZLE(0, 0, 0, 0), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(0), 0x4, PICA_SRC_TEMP(9), PICA_SWIZZLE(0, 0, 0, 0), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(0), 0x2, PICA_SRC_TEMP(10), PICA_SWIZZLE(0, 0, 0, 0), false)) {
					return false;
				}
			}
			if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(2), idSwz, false, PICA_SRC_TEMP(2), idSwz, false) ||
				(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(2), 0xE, PICA_SRC_TEMP(2), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(0), idSwz, false) ||
				(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				/* B (r1) = norm(cross(N (r2), T (r0))) */
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 2, 0, 3), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 0, 1, 3), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xE, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 0, 1, 3), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 2, 0, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(12), idSwz, false) ||
				!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(1), idSwz, false) ||
				(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0xE, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				/* T (r0) = cross(B (r1), N (r2)) */
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(1), PICA_SWIZZLE(1, 2, 0, 3), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 0, 1, 3), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xE, PICA_SRC_TEMP(1), PICA_SWIZZLE(2, 0, 1, 3), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 2, 0, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(0), 0xE, PICA_SRC_TEMP(0), idSwz, false, PICA_SRC_TEMP(12), idSwz, false) ||
				/* r3 = (t0, t1, t2, t3), r6 = (m21-m12, m02-m20, m10-m01), r7 = (m10+m01, m02+m20, m21+m12) */
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x4, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(12), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(3), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(3), 0x4, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(3), 0x2, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(3), 0x1, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(6), 0x8, PICA_SRC_TEMP(1), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(6), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(6), 0x2, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(7), 0x8, PICA_SRC_TEMP(0), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(1), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(7), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(0), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(7), 0x2, PICA_SRC_TEMP(1), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				/* Branchless 4-way Shepperd quaternion select via SGE (avoids JMPC/CMP quirks):
				 * r4 = (use0, use1, use2, use3) with exactly one 1.0, others 0.0. */
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0x8, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x4, PICA_SRC_TEMP(3), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(3), PICA_SWIZZLE(3, 3, 3, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SGE, PICA_DST_TEMP(4), 0x8, PICA_SRC_TEMP(3), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(4), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_SGE, PICA_DST_TEMP(4), 0x4, PICA_SRC_TEMP(3), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(4), 0x4, PICA_SRC_TEMP(4), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(12), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(4), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_SGE, PICA_DST_TEMP(4), 0x2, PICA_SRC_TEMP(3), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(3), PICA_SWIZZLE(3, 3, 3, 3), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(4), 0x2, PICA_SRC_TEMP(4), PICA_SWIZZLE(2, 2, 2, 2), false, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(4), 0x1, PICA_SRC_TEMP(12), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_TEMP(4), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				/* q_w = (r6.xyz, r3.x) * r4.xxxx -> r5 */
				!s3d_emit_mov(pp, PICA_DST_TEMP(5), 0xE, PICA_SRC_TEMP(6), idSwz, false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(5), 0x1, PICA_SRC_TEMP(3), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				/* + q_x = (r3.y, r7.xy, r6.x) * r4.yyyy */
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(3), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x6, PICA_SRC_TEMP(7), PICA_SWIZZLE(0, 0, 1, 0), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(6), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), idSwz, false) ||
				/* + q_y = (r7.x, r3.z, r7.z, r6.y) * r4.zzzz */
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(7), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x4, PICA_SRC_TEMP(3), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x2, PICA_SRC_TEMP(7), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(6), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), idSwz, false) ||
				/* + q_z = (r7.yz, r3.w, r6.z) * r4.wwww */
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0xC, PICA_SRC_TEMP(7), PICA_SWIZZLE(1, 2, 0, 0), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x2, PICA_SRC_TEMP(3), PICA_SWIZZLE(3, 3, 3, 3), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(12), 0x1, PICA_SRC_TEMP(6), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(12), 0xF, PICA_SRC_TEMP(12), idSwz, false, PICA_SRC_TEMP(4), PICA_SWIZZLE(3, 3, 3, 3), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(5), 0xF, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(12), idSwz, false) ||
				!s3d_emit_bin(pp, AGAL_DP4, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(5), idSwz, false, PICA_SRC_TEMP(5), idSwz, false) ||
				(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_OUTPUT(litEnvLqReg), 0xF, PICA_SRC_TEMP(5), idSwz, false,
					PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false)) {
				return false;
			}
			if (tanLitOut) {
				if (tanCamConst < 92) {
					if (!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(2), 0xE, PICA_SRC_CONSTANT(tanCamConst), idSwz, false,
							PICA_SRC_VERTEX_ATTR(tanPosAttr), idSwz, false) ||
						!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
						!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
						return false;
					}
				} else {
					if (!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0xE, PICA_SRC_VERTEX_ATTR(tanPosAttr), idSwz, true) ||
						!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
						!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
						return false;
					}
				}
			} else if (s3dViewVaryNow < 8 && (varyMask & (1u << s3dViewVaryNow)) != 0) {
				uint8_t vSrc = s3d_vary_temp(s3dViewVaryNow, texVary, colVary);
				if ((flags & (S3D_VPROG_POINTPOS | S3D_VPROG_REFLECT)) != 0) {
					bool negView = ((flags & S3D_VPROG_POINTPOS) != 0) && (camPosConst == 0xFF);
					if (!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0xE, vSrc, idSwz, negView) ||
						!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
						!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
						return false;
					}
				} else if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, vSrc, idSwz, false, vSrc, idSwz, false) ||
					(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
						PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
					!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
					!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(2), 0xE, vSrc, idSwz, false, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
					!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
					return false;
				}
			} else if (!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 3, 0), false)) {
				return false;
			}
		} else {
			/* Hardware fragment lighting (C3D_LightEnv): negate N, L, V together so dot(-N, -L) == dot(N, L)
			 * and dot(-N, -H) == dot(N, H), while moving the short-arc quaternion singularity (n.z == -1)
			 * from front-facing geometry (Away3D -Z) onto back-facing geometry (+Z). */
			uint8_t nSrc;
			if (tanLitOut) {
				nSrc = PICA_SRC_VERTEX_ATTR(tanNormAttr);
			} else if (tbnActive) {
				/* Reconstruct world normal column N = (r8.z, r9.z, r10.z/r7.z) into r3. */
				uint8_t tbn2Reg = s3dTbn2InR7 ? PICA_SRC_TEMP(7) : PICA_SRC_TEMP(10);
				if (!s3d_emit_mov(pp, PICA_DST_TEMP(3), 0x8, PICA_SRC_TEMP(8), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(3), 0x4, PICA_SRC_TEMP(9), PICA_SWIZZLE(2, 2, 2, 2), false) ||
					!s3d_emit_mov(pp, PICA_DST_TEMP(3), 0x2, tbn2Reg, PICA_SWIZZLE(2, 2, 2, 2), false)) {
					return false;
				}
				nSrc = PICA_SRC_TEMP(3);
			} else {
				nSrc = s3d_vary_temp(s3dNormVaryNow, texVary, colVary);
			}
			if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, nSrc, idSwz, false, nSrc, idSwz, false) ||
				(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(2), 0xE, nSrc, idSwz, true, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				/* a normal of exactly (0,0,1), as the side of a box has, is no turn at all and was lit from its other side:
				 * 1/256 more in x makes it half a turn there and changes nothing anyone sees elsewhere (1/4, 1/16, 1/256) */
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0x8, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(2, 2, 2, 2), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(1), idSwz, false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_TEMP(1), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(1), idSwz, false) ||
				!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(1), 0x8, PICA_SRC_TEMP(1), idSwz, false,
					PICA_SRC_TEMP(2), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x4, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_mov(pp, PICA_DST_TEMP(1), 0x2, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_ADD, PICA_DST_TEMP(1), 0x1, PICA_SRC_TEMP(2), PICA_SWIZZLE(2, 2, 2, 2), false,
					PICA_SRC_CONSTANT(94), PICA_SWIZZLE(1, 1, 1, 1), false) ||
				!s3d_emit_bin(pp, AGAL_DP4, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(1), idSwz, false, PICA_SRC_TEMP(1), idSwz, false) ||
				(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
					PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
				!s3d_emit_un(pp, AGAL_RSQ, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false) ||
				!s3d_emit_bin(pp, AGAL_MUL, PICA_DST_OUTPUT(litEnvLqReg), 0xF, PICA_SRC_TEMP(1), idSwz, false,
					PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false)) {
				return false;
			}
			if (tanLitOut) {
				if (tanCamConst < 92) {
					if (!s3d_emit_bin(pp, AGAL_SUB, PICA_DST_TEMP(2), 0xE, PICA_SRC_VERTEX_ATTR(tanPosAttr), idSwz, false,
							PICA_SRC_CONSTANT(tanCamConst), idSwz, false) ||
						!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
						!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
						return false;
					}
				} else {
					if (!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0xE, PICA_SRC_VERTEX_ATTR(tanPosAttr), idSwz, false) ||
						!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
						!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
						return false;
					}
				}
			} else if (s3dViewVaryNow < 8 && (varyMask & (1u << s3dViewVaryNow)) != 0) {
				uint8_t vSrc = s3d_vary_temp(s3dViewVaryNow, texVary, colVary);
				if ((flags & S3D_VPROG_POINTPOS) != 0) {
					bool negView = (camPosConst != 0xFF);
					if (!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0xE, vSrc, idSwz, negView) ||
						!s3d_emit_mov(pp, PICA_DST_TEMP(2), 0x1, PICA_SRC_CONSTANT(94), PICA_SWIZZLE(0, 0, 0, 0), false) ||
						!s3d_emit_mov(pp, PICA_DST_OUTPUT(litEnvViewReg), 0xF, PICA_SRC_TEMP(2), idSwz, false)) {
						return false;
					}
				} else if (!s3d_emit_bin(pp, AGAL_DP3, PICA_DST_TEMP(12), 0x8, vSrc, idSwz, false, vSrc, idSwz, false) ||
					(canClampEps && !s3d_emit_bin(pp, AGAL_MAX, PICA_DST_TEMP(12), 0x8, PICA_SRC_TEMP(12), PICA_SWIZZLE(0, 0, 0, 0), false,
						PICA_SRC_CONSTANT(92), PICA_SWIZZLE(3, 3, 3, 3), false)) ||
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
	}
	if (!Pica_programEnd(pp)) {
		return false;
	}

	sh.outputs[sh.outputCount].type = RESULT_POSITION;
	sh.outputs[sh.outputCount].reg = 0;
	sh.outputs[sh.outputCount].mask = 0xF;
	sh.outputCount++;

	int texOuts = 1 + ((blurOut || triOut) ? 2 : (needTex1 ? 1 : 0)) + ((ambTexOut || needTc0w) ? 1 : 0);
	if (shadowOut && sh.outputCount + 3 <= PICA_MAX_OUTPUTS) {
		sh.outputs[sh.outputCount].type = RESULT_TEXCOORD0;
		sh.outputs[sh.outputCount].reg = 1;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
		sh.outputs[sh.outputCount].type = RESULT_TEXCOORD1;
		sh.outputs[sh.outputCount].reg = 2;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
		sh.outputs[sh.outputCount].type = s3dGpuShadow ? RESULT_TEXCOORD0W : RESULT_COLOR;
		sh.outputs[sh.outputCount].reg = 3;
		sh.outputs[sh.outputCount].mask = 0xF;
		sh.outputCount++;
	} else if (hasTex && sh.outputCount + texOuts <= PICA_MAX_OUTPUTS) {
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
		if (ambTexOut || needTc0w) {
			sh.outputs[sh.outputCount].type = ambTexOut ? RESULT_TEXCOORD2 : RESULT_TEXCOORD0W;
			sh.outputs[sh.outputCount].reg = tc0wReg;
			sh.outputs[sh.outputCount].mask = 0xF;
			sh.outputCount++;
		}
	}
	if ((sh1Pass || zFade || colVary != 0xFF) && !shadowOut && sh.outputCount < PICA_MAX_OUTPUTS) {
		sh.outputs[sh.outputCount].type = sh1Pass && s3dGpuShadow ? RESULT_TEXCOORD0W : RESULT_COLOR;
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
	/* Keep maxConst large enough for CPU-side lighting/AABB culling constants even when DCE drops
	 * the dead AGAL instructions that referenced them (e.g. tanLitOut object-space light positions). */
	uint8_t wmBase = skinModelBase != 0xFF ? skinModelBase : worldMatConst;
	if (wmBase < 92 && (uint8_t)(wmBase + 3) > maxConst && (uint8_t)(wmBase + 3) <= S3D_MAX_CONST) {
		maxConst = (uint8_t)(wmBase + 3);
	}
	if (camPosConst < 92 && (uint8_t)(camPosConst + 1) > maxConst) {
		maxConst = (uint8_t)(camPosConst + 1);
	}
	if (tanCamConst < 92 && (uint8_t)(tanCamConst + 1) > maxConst) {
		maxConst = (uint8_t)(tanCamConst + 1);
	}
	for (int tl = 0; tl < 8; tl++) {
		if (tanLightConst[tl] < 92 && (uint8_t)(tanLightConst[tl] + 1) > maxConst) {
			maxConst = (uint8_t)(tanLightConst[tl] + 1);
		}
	}
	sh.inputMask = attrMask;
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
	out->binary = heapBin;
	out->attrMask = attrMask;
	out->varyMask = varyMask;
	out->maxConst = maxConst;
	out->hasTc0w = hasTex;
	out->hasRel = hasRel;
	out->maxRelOff = maxRelOff;
	out->hasSkin = hasSkin;
	out->skinPosAttr = skinPosAttr;
	out->skinNormAttr = skinNormAttr;
	out->skinIdxAttr = skinIdxAttr;
	out->skinWgtAttr = skinWgtAttr;
	out->skinUvAttr = skinUvAttr;
	out->skinOff0 = skinOff0;
	out->skinJoints = skinJoints;
	out->skinMvpBase = skinMvpBase;
	out->skinModelBase = skinModelBase;
	out->skinNormMatBase = skinNormMatBase;
	out->worldMatConst = skinModelBase != 0xFF ? skinModelBase : worldMatConst;
	out->camPosConst = camPosConst;
	out->pointUseCamRel = ((flags & S3D_VPROG_POINTPOS) != 0 && camPosConst != 0xFF);
	out->tanPosAttr = tanPosAttr;
	out->tanNormAttr = tanNormAttr;
	out->tanTangAttr = tanTangAttr;
	out->tanCamConst = tanCamConst;
	memcpy(out->tanLightConst, tanLightConst, sizeof tanLightConst);
	memcpy(out->tanLightIsPos, tanLightIsPos, sizeof tanLightIsPos);
	out->texVary = texVary;
	out->flags = flags;
	out->zFade = zFade;
	out->hasLitEnv = litEnvOut;
	out->hasBump = bumpOut;
	out->hasSh1Pass = sh1Pass && litEnvOut;
	out->hasTrig = usesC93;
	out->valid = true;
	return true;
}

static uint8_t s3dVProgMap[256];

static bool s3d_vprog_queued(const S3DVProg *p); /* a recorded draw of this frame uses it (below the queue) */

/* the place of the program not used for longest, emptied; -1: this frame's draws use every one */
static int s3d_vprog_drop(void)
{
	int old = -1;
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		if ((old < 0 || renderFrame - s3dVProgs[i].lastFrame > renderFrame - s3dVProgs[old].lastFrame) && !s3d_vprog_queued(&s3dVProgs[i])) {
			old = i;
		}
	}
	if (old < 0) {
		return -1;
	}
	S3DVProg *p = &s3dVProgs[old];
	if (p->valid) {
		shaderProgramFree(&p->prog);
		DVLB_Free(p->dvlb);
		free(p->binary);
	}
	free(p->bytes);
	return old;
}

static uint64_t s3d_bytes_hash_cached(const As3Bytes *bytes)
{
	typedef struct {
		uintptr_t obj;
		const uint8_t *data;
		int len;
		uint64_t head;
		uint64_t tail;
		uint64_t hash;
	} S3DBytesHash;
	static S3DBytesHash cache[64];
	int len = (int)bytes->length;
	const uint8_t *d = (const uint8_t *)bytes->data;
	uint64_t head = 0, tail = 0;
	if (len >= 8) {
		memcpy(&head, d, 8);
		memcpy(&tail, d + len - 8, 8);
	}
	uint32_t slot = (uint32_t)(((uintptr_t)bytes >> 4) ^ ((uintptr_t)bytes >> 10)) & 63u;
	S3DBytesHash *e = &cache[slot];
	if (e->obj == (uintptr_t)bytes && e->data == d && e->len == len && e->head == head && e->tail == tail) {
		return e->hash;
	}
	uint64_t h = s3d_hash_bytes(d, len);
	e->obj = (uintptr_t)bytes;
	e->data = d;
	e->len = len;
	e->head = head;
	e->tail = tail;
	e->hash = h;
	return h;
}

static uint32_t s3d_vprog_map_slot(uint64_t h, uint8_t texVary, uint64_t flags)
{
	uint64_t k = h ^ (flags * 11400714819323198485ULL) ^ ((uint64_t)texVary * 2654435761ULL);
	return (uint32_t)((k ^ (k >> 32)) & 255u);
}

static S3DVProg *s3d_get_vprog_h(As3Bytes *bytes, uint64_t h, uint8_t texVary, uint64_t flags)
{
	if (bytes == NULL || bytes->data == NULL || bytes->length < 7) {
		return NULL;
	}
	uint32_t ms = s3d_vprog_map_slot(h, texVary, flags);
	if (s3dVProgMap[ms] != 0) {
		S3DVProg *mp = &s3dVProgs[(int)s3dVProgMap[ms] - 1];
		if (mp->used && mp->hash == h && mp->byteLen == (int)bytes->length &&
			mp->texVary == texVary && mp->flags == flags) {
			mp->lastFrame = renderFrame;
			return mp->valid ? mp : NULL;
		}
	}
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		S3DVProg *p = &s3dVProgs[i];
		if (p->used && p->hash == h && p->byteLen == (int)bytes->length &&
			p->texVary == texVary && p->flags == flags &&
			memcmp(p->bytes, bytes->data, (size_t)p->byteLen) == 0) {
			s3dVProgMap[ms] = (uint8_t)(i + 1);
			p->lastFrame = renderFrame;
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
		/* always the first place before: the draws recorded with its program were drawn with the new one, and two programs
		   past the last place took it from each other in every frame, each time compiled again */
		slot = s3d_vprog_drop();
		if (slot < 0) {
			static bool noted;
			if (!noted) {
				noted = true;
				pica_note("Stage3D PICA: more than %d vertex programs in a frame; the CPU draws the rest", S3D_MAX_PROGS);
			}
			return NULL;
		}
		memset(s3dVProgMap, 0, sizeof s3dVProgMap);
	}
	S3DVProg *p = &s3dVProgs[slot];
	memset(p, 0, sizeof *p);
	p->used = true;
	p->lastFrame = renderFrame;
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
	s3dVProgMap[ms] = (uint8_t)(slot + 1);
	return p->valid ? p : NULL;
}

static S3DVProg *s3d_get_vprog(As3Bytes *bytes, uint8_t texVary, uint64_t flags)
{
	if (bytes == NULL || bytes->data == NULL || bytes->length < 7) {
		return NULL;
	}
	return s3d_get_vprog_h(bytes, s3d_bytes_hash_cached(bytes), texVary, flags);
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
	bool envFresnel; /* FresnelEnvMapMethod: modulate raw reflection for darker metallic contrast */
	bool envBlend;   /* 2D albedo material with secondary EnvMapMethod cubemap reflection blend */
	bool envHasTbn;  /* envReflect / envBlend normal comes from m33(nm, TBN) */
	uint8_t envTbnVary[3];
	uint8_t envBlendSampler;
	uint8_t envBlendAlphaReg;
	uint8_t envBlendAlphaComp;
	uint8_t envNormVary;
	uint8_t envViewVary;
	bool hasKil;
	bool hasKilConst; /* alpha cutout: sub.w ft, alpha, fcK.x ; kil ft */
	uint8_t kilConstReg;
	uint8_t kilConstComp;
	bool tevChain; /* general straight-line TEV chain (textures + constants via MOV/ADD/SUB/MUL/SAT) */
	uint8_t tevStageCount;
	uint8_t tevFunc[6];    /* 0 replace, 1 mul, 2 add, 3 sub leaf-prev, 4 sub prev-leaf, 5 add leaf * prev.a (the alpha stays), 6 the leaf itself */
	uint8_t tevLeaf[6];    /* 0 constant, 1 texture0, 2 texture1, 3 the vertex colour, 4 what the stage before made */
	uint8_t tevScale[6];   /* the stage's result times 1, 2 or 4 (GPU_TEVSCALE) */
	bool vcolor;           /* a leaf is the varying vcolorVary (S3D_VPROG_COLOR) */
	uint8_t vcolorVary;
	bool colorMatrix;      /* Starling's ColorMatrixFilter: s3d_color_matrix writes the chain for each draw */
	uint8_t matrixReg, offsetReg;
	uint8_t tevLeafReg[6]; /* fc register for constant leaves */
	uint8_t tevLeafSwz[6], tevPrevSwz[6]; /* swizzles as AGAL has them, XOR 0xE4 (0: xyzw) */
	uint8_t tevKeeps[6];   /* what the instruction does not write: 1 the colour, 2 the alpha */
	bool unpremul; /* particle unpremultiply: sat(rgb / (a + k)), alpha kept */
	uint8_t unpremulKReg;
	uint8_t unpremulKComp;
	uint8_t unpremulAddVary; /* optional ParticleColorNode offset varying (0xFF none) */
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
	bool terrainSplat; /* Away3D multi-layer terrain: layer0 + mask + layer1/2 blended, lit */
	uint8_t splatMaskComp;    /* 0 = mask.r (layer1), 1 = mask.g (layer2) */
	uint8_t splatTileReg[2];  /* fc register for layer0 / layer1 UV tiling scale (0xFF = 1.0) */
	uint8_t splatTileComp[2]; /* component (0..3) of splatTileReg */
	bool blurApprox; /* multi-tap same-sampler sum * const (post-process blur) -> 3-tap TEV */
	uint8_t blurTaps;
	uint8_t blurAxis; /* 0 = U, 1 = V */
	uint8_t blurStepReg;
	uint8_t blurStepComp;
	uint8_t blurScaleReg;
	uint8_t blurScaleComp;
	bool litApprox; /* Away3D SuperShader: albedo * (ambient+0.5*diffuse) + 0.1*specular */
	bool litShadowMap; /* shadow-mapped lit material: PCF taps/depth unpack are skipped */
	bool shadowClipUv; /* CascadeShadowMapMethod: shadowVary holds clip-space [-1..1] quadrant coords */
	uint8_t shadowVary;  /* shadow-mapped lit: varying holding the light-space coords (v<N>.xyz) */
	uint8_t shadowSampler; /* shadow-mapped lit: texture unit/sampler of the shadow map (fs<N>) */
	bool litAdd;    /* additive specular constant in TEV stage 1 */
	uint8_t litAmbientReg;
	uint8_t litDiffuseReg[S3D_MAX_LIGHTS];
	uint8_t litDiffuseCount;
	uint8_t litDirReg[S3D_MAX_LIGHTS]; /* fc register of each light's direction or PointLight world pos */
	bool litIsPoint[S3D_MAX_LIGHTS];   /* true: positional PointLight (litDirReg = world pos) */
	uint8_t litAttnSpecReg[S3D_MAX_LIGHTS]; /* fcSpec reg whose .w holds fallOffFactor (0xFF none) */
	uint8_t litPointPosVary; /* AGAL varying holding world position (vGlobalPos) for PointLights (0xFF none) */
	uint8_t litNormalVary; /* AGAL varying index holding the view-space normal (0xFF none) */
	uint8_t litViewVary;   /* AGAL varying index holding the view direction (0xFF none) */
	uint8_t litEnvLights; /* >0: lights captured for the hardware LightEnv path */
	bool litHasTbn;       /* normal comes from m33(nm, TBN) where TBN rows are 3 varyings */
	bool litTangentLights; /* LightingShaderCompiler tangent-space lights (dir/pos in vertex constants) */
	uint8_t litLightVary[S3D_MAX_LIGHTS]; /* AGAL varying carrying tangent-space light vector */
	uint8_t litTbnVary[3]; /* AGAL varying indices holding TBN rows 0, 1, 2 */
	int8_t litNormalSampler; /* 2D normal map sampler index for GPU_BUMP_AS_BUMP (-1 none) */
	uint32_t litNormalSampFlags;
	uint8_t litNormalUvOffReg; /* fc register for scrolling normal UV offset (0xFF none) */
	uint8_t litNormalUvOffSwz; /* (xComp) | (yComp << 2) of litNormalUvOffReg */
	int8_t litAmbientSampler; /* 2D ambientTexture sampler (BasicAmbientMethod, e.g. EarthNight, -1 none) */
	uint32_t litAmbientSampFlags;
	bool litFresnelDiffuse; /* CompositeDiffuseMethod modulating diffuse by dot(V,N)^2 (e.g. atmosphere halo) */
	uint8_t litMatColorReg; /* fc register holding solid ColorMaterial colour for untextured lit pass (0xFF none) */
	bool litProbeDiffuse; /* diffuse irradiance from LightProbe cubemap(s) instead of dp3 */
	uint8_t litProbeCount;
	uint8_t litProbeSampler[4];
	uint8_t litProbeWeightReg[4];
	uint8_t litProbeWeightComp[4];
	uint8_t projScaleReg; /* projTex: fc register scaling NDC xy before +0.5 (PlanarReflectionMethod textureRatio*0.5, 0xFF none) */
	uint8_t litSpecReg[S3D_MAX_LIGHTS];
	uint8_t litSpecCount;
	uint8_t litSpecGlossReg;  /* fc register holding the specular Phong shininess (0xFF none) */
	uint8_t litSpecGlossComp; /* component (0..3) of litSpecGlossReg */
	uint8_t litSpecMatReg;    /* fc register holding material specular colour*strength rgb (0xFF none) */
	int8_t litSpecMapSampler; /* 2D specular map sampler scaling gloss (.g) (-1 none) */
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
			if (op->opcode == AGAL_M33 && op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] + 2 < 8) {
				/* Tangent-space normal map transform m33 dst, nm, TBN: 3rd matrix row holds N.z. */
				return s3d_lit_find_vary(ins, k, AGAL_REG_TEMP, (uint8_t)(op->srcIndex[1] + 2), depth - 1);
			}
			if (op->opcode != AGAL_MOV && op->opcode != AGAL_NRM) {
				return -1;
			}
			return s3d_lit_find_vary(ins, k, op->srcType[0], op->srcIndex[0], depth - 1);
		}
	}
	return -1;
}

/* Traces a normal operand back to an Away3D BasicNormalMethod / SimpleWaterNormalMethod m33(nm, TBN)
 * transform, returning all three TBN row varyings (vA=(T.x,B.x,N.x), vB=(T.y,B.y,N.y), vC=(T.z,B.z,N.z)),
 * the 2D normal map sampler feeding nm, and any scrolling UV offset constant (add tmp, vUV, fcOff.xy). */
static bool s3d_lit_find_tbn(const S3DAgalIn *ins, int upto, uint8_t type, uint8_t idx, int depth,
	uint8_t tbnOut[3], int *normSampler, uint32_t *normSampFlags, uint8_t *uvOffReg, uint8_t *uvOffSwz, uint8_t texVary)
{
	if (type != AGAL_REG_TEMP || depth <= 0) {
		return false;
	}
	for (int k = upto - 1; k >= 0; k--) {
		const S3DAgalIn *op = &ins[k];
		if (op->dstType == AGAL_REG_TEMP && op->dstIndex == idx && (op->dstMask & 0x7u) != 0) {
			if (op->opcode == AGAL_M33 && op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] + 2 < 8) {
				int va = s3d_lit_find_vary(ins, k, AGAL_REG_TEMP, op->srcIndex[1], depth - 1);
				int vb = s3d_lit_find_vary(ins, k, AGAL_REG_TEMP, (uint8_t)(op->srcIndex[1] + 1), depth - 1);
				int vc = s3d_lit_find_vary(ins, k, AGAL_REG_TEMP, (uint8_t)(op->srcIndex[1] + 2), depth - 1);
				if (va < 0 || vb < 0 || vc < 0 || va == vb || va == vc || vb == vc) {
					return false;
				}
				tbnOut[0] = (uint8_t)va;
				tbnOut[1] = (uint8_t)vb;
				tbnOut[2] = (uint8_t)vc;
				*normSampler = -1;
				*normSampFlags = 0;
				if (uvOffReg != NULL) {
					*uvOffReg = 0xFFu;
				}
				if (uvOffSwz != NULL) {
					*uvOffSwz = 0x04u;
				}
				if (op->srcType[0] == AGAL_REG_TEMP) {
					uint8_t nmReg = op->srcIndex[0];
					for (int m = k - 1; m >= 0 && m >= k - 10; m--) {
						const S3DAgalIn *no = &ins[m];
						if (no->opcode == AGAL_TEX && no->dstType == AGAL_REG_TEMP && no->dstIndex == nmReg &&
							no->srcType[1] == AGAL_REG_SAMPLER && (((no->sampFlags >> 12) & 0xFu) != 1u)) {
							if (no->srcType[0] == AGAL_REG_VARYING && no->srcIndex[0] == texVary) {
								*normSampler = (int)no->srcIndex[1];
								*normSampFlags = no->sampFlags;
								break;
							}
							if (no->srcType[0] == AGAL_REG_TEMP) {
								uint8_t uvTmp = no->srcIndex[0];
								for (int a = m - 1; a >= 0 && a >= m - 3; a--) {
									const S3DAgalIn *ao = &ins[a];
									if (ao->opcode == AGAL_ADD && ao->dstType == AGAL_REG_TEMP && ao->dstIndex == uvTmp) {
										int cSlot = -1;
										if (ao->srcType[0] == AGAL_REG_VARYING && ao->srcIndex[0] == texVary &&
											ao->srcType[1] == AGAL_REG_CONSTANT) {
											cSlot = 1;
										} else if (ao->srcType[1] == AGAL_REG_VARYING && ao->srcIndex[1] == texVary &&
											ao->srcType[0] == AGAL_REG_CONSTANT) {
											cSlot = 0;
										}
										if (cSlot >= 0) {
											*normSampler = (int)no->srcIndex[1];
											*normSampFlags = no->sampFlags;
											if (uvOffReg != NULL) {
												*uvOffReg = ao->srcIndex[cSlot];
											}
											if (uvOffSwz != NULL) {
												uint8_t sw = ao->srcSwz[cSlot];
												*uvOffSwz = (uint8_t)((sw & 3u) | (((sw >> 2) & 3u) << 2));
											}
											break;
										}
									}
								}
								if (*normSampler >= 0) {
									break;
								}
							}
						}
					}
				}
				return true;
			}
			if (op->opcode != AGAL_MOV && op->opcode != AGAL_NRM) {
				return false;
			}
			return s3d_lit_find_tbn(ins, k, op->srcType[0], op->srcIndex[0], depth - 1,
				tbnOut, normSampler, normSampFlags, uvOffReg, uvOffSwz, texVary);
		}
	}
	return false;
}

static void s3d_detect_lit(S3DFragPlan *fp, const S3DAgalIn *ins, int n, int albedoIns)
{
	if (fp->projTex || fp->isCube || n < 8) {
		return;
	}
	int accIdx = -1, mulAt = -1;
	uint8_t accType = 0;
	int matColorReg = -1;
	if (albedoIns >= 0) {
		const S3DAgalIn *alb = &ins[albedoIns];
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
	} else if (fp->hasConstMul) {
		/* Lit ColorMaterial: mul ftAcc.xyz, fcMat, ftAcc ; mov ftAcc.w, fcMat.w */
		for (int i = n - 2; i >= 2; i--) {
			const S3DAgalIn *op = &ins[i];
			if (op->opcode == AGAL_MUL && op->dstType == AGAL_REG_TEMP && op->dstMask == 0x7u) {
				bool c0 = op->srcType[0] == AGAL_REG_CONSTANT && op->srcIndex[0] == fp->constReg &&
					op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == op->dstIndex;
				bool c1 = op->srcType[1] == AGAL_REG_CONSTANT && op->srcIndex[1] == fp->constReg &&
					op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == op->dstIndex;
				if (c0 || c1) {
					accType = AGAL_REG_TEMP;
					accIdx = op->dstIndex;
					mulAt = i;
					matColorReg = (int)fp->constReg;
					break;
				}
			}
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
	bool hasAmbientTex = (ambReg < 0);
	int diff[S3D_MAX_LIGHTS], nd = 0;
	int dir[S3D_MAX_LIGHTS];
	bool isPoint[S3D_MAX_LIGHTS];
	int attnSpec[S3D_MAX_LIGHTS];
	int lightVary[S3D_MAX_LIGHTS];
	bool hasTanLights = false;
	for (int k = 0; k < S3D_MAX_LIGHTS; k++) {
		dir[k] = -1;
		isPoint[k] = false;
		attnSpec[k] = -1;
		lightVary[k] = -1;
	}
	int pointPosVary = -1;
	int normVary = -1;
	bool hasTbn = false;
	uint8_t tbnVary[3] = {0xFF, 0xFF, 0xFF};
	int normSampler = -1;
	uint32_t normSampFlags = 0;
	uint8_t normUvOffReg = 0xFFu;
	uint8_t normUvOffSwz = 0x04u;
	for (int i = 0; i < n && nd < S3D_MAX_LIGHTS; i++) {
		const S3DAgalIn *dp = &ins[i];
		if (dp->opcode != AGAL_DP3) {
			continue;
		}
		bool c0 = dp->srcType[0] == AGAL_REG_CONSTANT;
		bool c1 = dp->srcType[1] == AGAL_REG_CONSTANT;
		int dpDir = -1, dpVary = -1, dpAttnSpec = -1, dpPosVary = -1, dpLightVary = -1;
		bool dpIsPoint = false;
		uint8_t dpNType = 0, dpNIdx = 0;
		if (c0 ^ c1) {
			dpDir = c0 ? (int)dp->srcIndex[0] : (int)dp->srcIndex[1];
			dpNType = c0 ? dp->srcType[1] : dp->srcType[0];
			dpNIdx = c0 ? dp->srcIndex[1] : dp->srcIndex[0];
			dpVary = s3d_lit_find_vary(ins, i, dpNType, dpNIdx, 3);
		} else if (!c0 && !c1 && dp->srcType[0] == AGAL_REG_TEMP && dp->srcType[1] == AGAL_REG_TEMP) {
			/* PointLight pattern: sub ftL, fcPos, vPos ; dp3/sub/mul/sat/sub ; nrm ftL, ftL ; dp3 ftD, ftL, ftNorm */
			for (int s = 0; s < 2 && dpDir < 0; s++) {
				uint8_t lReg = dp->srcIndex[s];
				uint8_t nReg = dp->srcIndex[1 - s];
				for (int j = i - 1; j >= 0 && j >= i - 18; j--) {
					if (ins[j].opcode == AGAL_SUB && ins[j].dstType == AGAL_REG_TEMP && ins[j].dstIndex == lReg &&
						ins[j].srcType[0] == AGAL_REG_CONSTANT && ins[j].srcType[1] == AGAL_REG_VARYING) {
						int nv = s3d_lit_find_vary(ins, i, AGAL_REG_TEMP, nReg, 3);
						bool foundTbnHere = (nv < 0) && s3d_lit_find_tbn(ins, i, AGAL_REG_TEMP, nReg, 3,
							tbnVary, &normSampler, &normSampFlags, &normUvOffReg, &normUvOffSwz, fp->texVary);
						if (foundTbnHere) {
							hasTbn = true;
						}
						if ((nv >= 0 && nv < 8) || foundTbnHere || hasTbn) {
							dpDir = (int)ins[j].srcIndex[0];
							dpVary = nv;
							dpNType = AGAL_REG_TEMP;
							dpNIdx = nReg;
							dpIsPoint = true;
							dpPosVary = (int)ins[j].srcIndex[1];
							for (int k = j + 1; k < i; k++) {
								if (ins[k].opcode == AGAL_MUL && ins[k].dstType == AGAL_REG_TEMP &&
									ins[k].dstIndex == lReg && ins[k].dstMask == 0x8u) {
									if (ins[k].srcType[1] == AGAL_REG_CONSTANT) {
										dpAttnSpec = (int)ins[k].srcIndex[1];
									} else if (ins[k].srcType[0] == AGAL_REG_CONSTANT) {
										dpAttnSpec = (int)ins[k].srcIndex[0];
									}
									break;
								}
							}
						}
						break;
					}
				}
			}
			/* LightingShaderCompiler tangent-space lights:
			 *   [dp3 ftL.w, vL, vL ; sub ; mul ftL.w, ftL.w, fcSpec.w ; sat ; sub]
			 *   nrm ftL.xyz, vL ; dp3 ftD, ftL, ftNorm (where ftNorm comes from 2D normal map tex) */
			if (dpDir < 0) {
				for (int s = 0; s < 2 && dpLightVary < 0; s++) {
					uint8_t lReg = dp->srcIndex[s];
					uint8_t nReg = dp->srcIndex[1 - s];
					for (int j = i - 1; j >= 0 && j >= i - 6; j--) {
						if (ins[j].opcode == AGAL_NRM && ins[j].dstType == AGAL_REG_TEMP && ins[j].dstIndex == lReg &&
							ins[j].srcType[0] == AGAL_REG_VARYING && ins[j].srcIndex[0] < 8) {
							int lv = (int)ins[j].srcIndex[0];
							/* Check ftNorm originated from a 2D normal map texture (not albedo). */
							int nmS = normSampler;
							uint32_t nmF = normSampFlags;
							if (nmS < 0) {
								for (int t = 0; t < i; t++) {
									if (ins[t].opcode == AGAL_TEX && t != albedoIns &&
										ins[t].dstType == AGAL_REG_TEMP && ins[t].dstIndex == nReg &&
										(((ins[t].sampFlags >> 12) & 0xFu) == 0u) &&
										ins[t].srcType[0] == AGAL_REG_VARYING && ins[t].srcIndex[0] == fp->texVary) {
										nmS = (int)ins[t].srcIndex[1];
										nmF = ins[t].sampFlags;
										break;
									}
								}
							}
							int nv = (nmS < 0) ? s3d_lit_find_vary(ins, i, AGAL_REG_TEMP, nReg, 3) : -1;
							if (nmS >= 0 || (nv >= 0 && nv < 8 && nv != lv)) {
								if (nmS >= 0) {
									normSampler = nmS;
									normSampFlags = nmF;
								} else {
									dpVary = nv;
								}
								dpLightVary = lv;
								dpDir = 0; /* placeholder; actual dir/pos comes from vertex constants */
								hasTanLights = true;
								for (int k = j - 1; k >= 0 && k >= j - 8; k--) {
									if (ins[k].opcode == AGAL_MUL && ins[k].dstType == AGAL_REG_TEMP &&
										ins[k].dstIndex == lReg && ins[k].dstMask == 0x8u) {
										if (ins[k].srcType[1] == AGAL_REG_CONSTANT) {
											dpAttnSpec = (int)ins[k].srcIndex[1];
											dpIsPoint = true;
										} else if (ins[k].srcType[0] == AGAL_REG_CONSTANT) {
											dpAttnSpec = (int)ins[k].srcIndex[0];
											dpIsPoint = true;
										}
										break;
									}
								}
							}
							break;
						}
					}
				}
			}
		}
		if (dpDir < 0) {
			continue;
		}
		if (!hasTbn && !hasTanLights && dpNType == AGAL_REG_TEMP) {
			hasTbn = s3d_lit_find_tbn(ins, i, dpNType, dpNIdx, 3,
				tbnVary, &normSampler, &normSampFlags, &normUvOffReg, &normUvOffSwz, fp->texVary);
		}
		if (normVary < 0 && dpVary >= 0 && dpVary < 8) {
			normVary = dpVary;
		}
		if (pointPosVary < 0 && dpPosVary >= 0 && dpPosVary < 8) {
			pointPosVary = dpPosVary;
		}
		for (int j = i + 1; j < n && j <= i + 24; j++) {
			const S3DAgalIn *op = &ins[j];
			if (op->opcode == AGAL_DP3 && op->dstType == dp->dstType && op->dstIndex == dp->dstIndex) {
				/* CompositeDiffuseMethod (e.g. atmosphere rim): dp3 t.w, viewDir, normal ; mul t.w, t.w, t.w */
				if (op->dstMask == 0x8u && j + 1 < n && ins[j + 1].opcode == AGAL_MUL &&
					ins[j + 1].dstType == dp->dstType && ins[j + 1].dstIndex == dp->dstIndex &&
					ins[j + 1].dstMask == 0x8u &&
					ins[j + 1].srcType[0] == dp->dstType && ins[j + 1].srcIndex[0] == dp->dstIndex &&
					ins[j + 1].srcType[1] == dp->dstType && ins[j + 1].srcIndex[1] == dp->dstIndex) {
					fp->litFresnelDiffuse = true;
					continue;
				}
				break;
			}
			if (op->opcode == AGAL_TEX &&
				!(op->srcType[0] == dp->dstType && op->srcIndex[0] == dp->dstIndex) &&
				op->dstType == dp->dstType && op->dstIndex == dp->dstIndex) {
				break;
			}
			if (op->opcode != AGAL_MUL || op->dstType != dp->dstType || op->dstIndex != dp->dstIndex ||
				(op->dstMask & 0x7u) != 0x7u) {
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
					isPoint[nd] = dpIsPoint;
					attnSpec[nd] = dpAttnSpec;
					lightVary[nd] = dpLightVary;
					diff[nd++] = reg;
				}
				break;
			}
		}
	}
	if (hasAmbientTex && (nd == 0 || (!hasTbn && normVary < 0))) {
		return;
	}
	if (hasAmbientTex && mulAt + 1 < n) {
		/* BasicDiffuseMethod with ambientTexture:
		 *   tex ftAmb, v0, fsAmb ; div ftAmb.xyz, ftAmb, ftAmb.w ; ...
		 *   mul ftAlb, ftAlb, ftLight  (mulAt; accIdx == ftLight)
		 *   mul ftLight, ftAmb, ftLight ; sub ftAmb, ftAmb, ftLight ; add ftAmb, ftAlb, ftAmb */
		const S3DAgalIn *m2 = &ins[mulAt + 1];
		int ambTmp = -1;
		if (m2->opcode == AGAL_MUL && m2->dstType == AGAL_REG_TEMP && m2->dstIndex == accIdx) {
			if (m2->srcType[0] == AGAL_REG_TEMP && m2->srcIndex[0] == accIdx && m2->srcType[1] == AGAL_REG_TEMP) {
				ambTmp = (int)m2->srcIndex[1];
			} else if (m2->srcType[1] == AGAL_REG_TEMP && m2->srcIndex[1] == accIdx && m2->srcType[0] == AGAL_REG_TEMP) {
				ambTmp = (int)m2->srcIndex[0];
			}
		}
		if (ambTmp >= 0) {
			for (int i = mulAt - 1; i >= 0; i--) {
				const S3DAgalIn *op = &ins[i];
				if (op->opcode == AGAL_TEX && op->dstType == AGAL_REG_TEMP && (int)op->dstIndex == ambTmp &&
					(((op->sampFlags >> 12) & 0xFu) == 0u) && op->srcType[1] == AGAL_REG_SAMPLER) {
					fp->litAmbientSampler = (int8_t)op->srcIndex[1];
					fp->litAmbientSampFlags = op->sampFlags;
					break;
				}
			}
		}
	}
	if (nd == 0) {
		/* Check for LightProbe diffuse cubemap irradiance feeding the accumulator:
		 *   tex ftDiff, ftNorm, fsCube ; mul ftDiff, ftDiff, fcWeight.x ; ... ; add acc.xyz, ftDiff, acc
		 * Recover TBN / normal from ftNorm and capture each probe cubemap sampler + weight constant. */
		for (int i = 0; i < mulAt; i++) {
			const S3DAgalIn *op = &ins[i];
			if (op->opcode == AGAL_TEX && (((op->sampFlags >> 12) & 0xFu) == 1u) &&
				op->srcType[0] == AGAL_REG_TEMP && op->srcType[1] == AGAL_REG_SAMPLER) {
				fp->litProbeDiffuse = true;
				if (!hasTbn) {
					hasTbn = s3d_lit_find_tbn(ins, i, AGAL_REG_TEMP, op->srcIndex[0], 3,
						tbnVary, &normSampler, &normSampFlags, &normUvOffReg, &normUvOffSwz, fp->texVary);
				}
				if (normVary < 0) {
					int nv = s3d_lit_find_vary(ins, i, AGAL_REG_TEMP, op->srcIndex[0], 3);
					if (nv >= 0 && nv < 8) {
						normVary = nv;
					}
				}
				if (fp->litProbeCount < 4) {
					uint8_t pc = fp->litProbeCount;
					fp->litProbeSampler[pc] = op->srcIndex[1];
					fp->litProbeWeightReg[pc] = 0xFFu;
					fp->litProbeWeightComp[pc] = 0;
					for (int j = i + 1; j < mulAt && j <= i + 3; j++) {
						const S3DAgalIn *mw = &ins[j];
						if (mw->opcode == AGAL_MUL && mw->dstType == AGAL_REG_TEMP && mw->dstIndex == op->dstIndex) {
							int cSlot = mw->srcType[0] == AGAL_REG_CONSTANT ? 0 :
								mw->srcType[1] == AGAL_REG_CONSTANT ? 1 : -1;
							if (cSlot >= 0) {
								fp->litProbeWeightReg[pc] = mw->srcIndex[cSlot];
								fp->litProbeWeightComp[pc] = (uint8_t)(mw->srcSwz[cSlot] & 3u);
								break;
							}
						}
					}
					fp->litProbeCount++;
				}
			}
		}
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
		if (fp->litProbeDiffuse) {
			/* Probe blend weights in diff[] are scalar weights (not light colour); look for a
			 * PointLight (sub ftL, fcPos, vPos) so hardware LightEnv illuminates the mesh with
			 * the real key light + warm hemispherical probe fill. */
			int plDir = -1;
			for (int i = 0; i < mulAt && plDir < 0; i++) {
				if (ins[i].opcode == AGAL_SUB && ins[i].dstType == AGAL_REG_TEMP &&
					ins[i].srcType[0] == AGAL_REG_CONSTANT && ins[i].srcType[1] == AGAL_REG_VARYING) {
					plDir = (int)ins[i].srcIndex[0];
				}
			}
			if (plDir >= 0) {
				dir[0] = plDir;
			}
		}
	}
	if (nd == 0) {
		return;
	}
	int spec[S3D_MAX_LIGHTS], ns = 0;
	int glossReg = -1, glossComp = 0;
	int specMapSampler = -1;
	int viewVary = -1;
	for (int i = 0; i < n && ns < S3D_MAX_LIGHTS; i++) {
		if (ins[i].opcode != AGAL_POW) {
			continue;
		}
		int expReg = -1, expComp = 0;
		if (ins[i].srcType[1] == AGAL_REG_CONSTANT) {
			expReg = ins[i].srcIndex[1]; /* pow(base, fcExponent) is a rim/Fresnel or gloss term, not specular colour */
			expComp = (int)(ins[i].srcSwz[1] & 3u);
		} else if (ins[i].srcType[1] == AGAL_REG_TEMP && i > 0) {
			/* Specular-mapped gloss: mul ftG.w, ftSpecMap.y, fcMat.w ; pow ftS.w, ftS.w, ftG.w */
			for (int g = i - 1; g >= 0 && g >= i - 3; g--) {
				if (ins[g].opcode == AGAL_MUL && ins[g].dstType == AGAL_REG_TEMP &&
					ins[g].dstIndex == ins[i].srcIndex[1]) {
					int tSlot = -1;
					if (ins[g].srcType[1] == AGAL_REG_CONSTANT) {
						expReg = ins[g].srcIndex[1];
						expComp = (int)(ins[g].srcSwz[1] & 3u);
						tSlot = 0;
					} else if (ins[g].srcType[0] == AGAL_REG_CONSTANT) {
						expReg = ins[g].srcIndex[0];
						expComp = (int)(ins[g].srcSwz[0] & 3u);
						tSlot = 1;
					}
					if (tSlot >= 0 && specMapSampler < 0 && ins[g].srcType[tSlot] == AGAL_REG_TEMP) {
						uint8_t smTmp = ins[g].srcIndex[tSlot];
						for (int t = g - 1; t >= 0; t--) {
							if (ins[t].opcode == AGAL_TEX && ins[t].dstType == AGAL_REG_TEMP &&
								ins[t].dstIndex == smTmp && ins[t].srcType[1] == AGAL_REG_SAMPLER) {
								specMapSampler = (int)ins[t].srcIndex[1];
								break;
							}
						}
					}
					if (expReg >= 0) {
						break;
					}
				}
			}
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
									bool isLightV = false;
									for (int li = 0; li < nd; li++) {
										if (lightVary[li] == vv) {
											isLightV = true;
											break;
										}
									}
									if (!isLightV) {
										viewVary = vv;
										break;
									}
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
	if (ns == 0 && !hasTbn && (normVary < 0 || normVary >= 8)) {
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
	if (texCount >= 4 && dp4Count >= 2 && sltCount >= 2 && albedoIns >= 0) {
		int albSampler = (int)ins[albedoIns].srcIndex[1];
		/* Only match an SLT comparing a shadow-coord varying against an unpacked depth TEMP
		 * (never against a CONSTANT such as CascadeShadowMapMethod's vProj.z < fcSplitDist). */
		for (int i = 0; i < n; i++) {
			if (ins[i].opcode == AGAL_SLT && fp->shadowVary == 0) {
				if (ins[i].srcType[0] == AGAL_REG_VARYING && ins[i].srcType[1] == AGAL_REG_TEMP) {
					fp->shadowVary = (uint8_t)(ins[i].srcIndex[0] + 1);
				} else if (ins[i].srcType[1] == AGAL_REG_VARYING && ins[i].srcType[0] == AGAL_REG_TEMP) {
					fp->shadowVary = (uint8_t)(ins[i].srcIndex[1] + 1);
				}
			}
			if (ins[i].opcode == AGAL_TEX && ins[i].srcType[1] == AGAL_REG_SAMPLER && (int)ins[i].srcIndex[1] != albSampler && fp->shadowSampler == 0) {
				fp->shadowSampler = (uint8_t)(ins[i].srcIndex[1] + 1);
			}
		}
		if (fp->shadowVary == 0) {
			/* CascadeShadowMapMethod: blends cascade varyings vN into a TEMP coord register
			 * starting with `mov ftCoord, vOuter`, divides by w, scales by (0.5, -0.5) + 0.5,
			 * then compares `slt ft, ftCoord.z, ftDepth.z` (both TEMP). Use the outermost cascade
			 * varying (covering 0..100% of the frustum) with clip-space UV remap. */
			for (int i = 0; i < n && fp->shadowVary == 0; i++) {
				if (ins[i].opcode == AGAL_SLT && ins[i].srcType[0] == AGAL_REG_TEMP && ins[i].srcType[1] == AGAL_REG_TEMP &&
					i >= 2 && ins[i - 1].opcode == AGAL_DP4 && ins[i - 2].opcode == AGAL_TEX &&
					ins[i - 2].srcType[0] == AGAL_REG_TEMP) {
					uint8_t coordReg = ins[i - 2].srcIndex[0];
					for (int k = i - 3; k >= 0; k--) {
						if (ins[k].opcode == AGAL_MOV && ins[k].dstType == AGAL_REG_TEMP &&
							ins[k].dstIndex == coordReg && ins[k].srcType[0] == AGAL_REG_VARYING &&
							ins[k].srcIndex[0] < 8) {
							fp->shadowVary = (uint8_t)(ins[k].srcIndex[0] + 1);
							fp->shadowClipUv = true;
							break;
						}
					}
				}
			}
		}
		if (fp->shadowVary > 0) {
			fp->litShadowMap = true;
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
	}
	if (fp->litProbeDiffuse && dir[0] >= 0 && ns > 0) {
		/* Replace probe weight reg in diff[0] with the PointLight's colour (spec[0]) for LightEnv. */
		diff[0] = spec[0];
		nd = 1;
	}
	fp->litAmbientReg = ambReg >= 0 ? (uint8_t)ambReg : 0xFFu;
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
	fp->litSpecMapSampler = (int8_t)specMapSampler;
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
	fp->litPointPosVary = (pointPosVary >= 0 && pointPosVary < 8) ? (uint8_t)pointPosVary : 0xFFu;
	fp->litMatColorReg = matColorReg >= 0 ? (uint8_t)matColorReg : 0xFFu;
	if ((hasTanLights || hasTbn || (normVary >= 0 && normVary < 8)) && nd > 0) {
		bool dirsOk = true;
		for (int i = 0; i < nd; i++) {
			if (hasTanLights) {
				if (lightVary[i] < 0 || lightVary[i] >= 8) {
					dirsOk = false;
				}
			} else if (dir[i] < 0 || dir[i] > 63) {
				dirsOk = false;
			}
		}
		if (dirsOk) {
			fp->litNormalVary = (normVary >= 0 && normVary < 8) ? (uint8_t)normVary : tbnVary[2];
			fp->litEnvLights = (uint8_t)nd;
			if (hasTanLights) {
				fp->litTangentLights = true;
				fp->litNormalSampler = (int8_t)normSampler;
				fp->litNormalSampFlags = normSampFlags;
			} else if (hasTbn) {
				fp->litHasTbn = true;
				fp->litTbnVary[0] = tbnVary[0];
				fp->litTbnVary[1] = tbnVary[1];
				fp->litTbnVary[2] = tbnVary[2];
				fp->litNormalSampler = (int8_t)normSampler;
				fp->litNormalSampFlags = normSampFlags;
				fp->litNormalUvOffReg = normUvOffReg;
				fp->litNormalUvOffSwz = normUvOffSwz;
			}
			for (int i = 0; i < nd; i++) {
				fp->litDirReg[i] = (uint8_t)dir[i];
				fp->litIsPoint[i] = isPoint[i];
				fp->litAttnSpecReg[i] = (attnSpec[i] >= 0 && attnSpec[i] < 64) ? (uint8_t)attnSpec[i] : 0xFFu;
				fp->litLightVary[i] = (lightVary[i] >= 0 && lightVary[i] < 8) ? (uint8_t)lightVary[i] : 0xFFu;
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

static float s3d_list_f(const As3List *l, uint32_t i);

/* A STRAIGHT PROGRAM AS COMBINER STAGES: textures, constants and the vertex colour put together by MOV, SAT, MUL, ADD and SUB. The
 * combiners have one value that goes on (PREVIOUS), so each instruction after the first two values takes it, and becomes one stage;
 * a texture, a constant or a copy of either costs none until it is used. Masks: .xyz, .w or all. Swizzles: a constant's any
 * (its colour is put in order for each draw), of a texture and of PREVIOUS xyzw or one component for all.
 * ADAPTATION: a stage's result is held to 0..1, in AGAL only the last one is. */
typedef struct {
	enum { CHAIN_NONE, CHAIN_CONSTANT, CHAIN_TEXTURE, CHAIN_COLOUR, CHAIN_PREVIOUS } kind;
	uint8_t reg, swz;
} S3DChainValue;

typedef struct {
	S3DChainValue temp[32], out;
	int stages;
	bool begun; /* PREVIOUS holds something */
	bool exact; /* false: a swizzle no combiner has is taken as xyzw */
} S3DChain;

static uint8_t s3d_swizzle_of(uint8_t first, uint8_t then)
{
	uint8_t made = 0;
	for (int k = 0; k < 4; k++) {
		made |= (uint8_t)((first >> (2 * (then >> (2 * k) & 3)) & 3) << (2 * k));
	}
	return made;
}

/* the swizzle as far as the written components have it (0xE4: xyzw); false: no combiner has it */
static bool s3d_chain_swizzle(const S3DChain *ch, uint8_t *swz, uint8_t keeps)
{
	const uint8_t rgb = *swz & 0x3Fu;
	if ((keeps & 1u) != 0) {
		*swz = (uint8_t)((*swz & 0xC0u) | 0x24u);
	} else if (rgb != 0x24u && rgb != (rgb & 3u) * 0x15u) {
		if (ch->exact) {
			return false;
		}
		*swz = (uint8_t)((*swz & 0xC0u) | 0x24u);
	}
	if ((keeps & 2u) != 0) {
		*swz = (uint8_t)((*swz & 0x3Fu) | 0xC0u);
	}
	return true;
}

static bool s3d_chain_stage(S3DChain *ch, S3DFragPlan *fp, uint8_t func, S3DChainValue leaf, uint8_t previousSwz, uint8_t keeps)
{
	if (ch->stages >= 6 || (leaf.kind != CHAIN_CONSTANT && !s3d_chain_swizzle(ch, &leaf.swz, keeps)) ||
		(func != 0 && func != 6 && !s3d_chain_swizzle(ch, &previousSwz, keeps))) {
		return false;
	}
	const int at = ch->stages++;
	fp->tevFunc[at] = func;
	fp->tevLeaf[at] = leaf.kind == CHAIN_CONSTANT ? 0 : leaf.kind == CHAIN_TEXTURE ? (uint8_t)(1 + leaf.reg) : leaf.kind == CHAIN_COLOUR ? 3 : 4;
	fp->tevLeafReg[at] = leaf.reg;
	fp->tevLeafSwz[at] = leaf.swz ^ 0xE4u;
	fp->tevPrevSwz[at] = previousSwz ^ 0xE4u;
	fp->tevKeeps[at] = keeps;
	for (int i = 0; i < 32; i++) { /* the value of before is gone */
		if (ch->temp[i].kind == CHAIN_PREVIOUS) {
			ch->temp[i].kind = CHAIN_NONE;
		}
	}
	ch->begun = true;
	return true;
}

static bool s3d_chain_same(S3DChainValue a, S3DChainValue b)
{
	return a.kind == b.kind && (a.kind == CHAIN_PREVIOUS || a.reg == b.reg);
}

static bool s3d_detect_tev_chain(S3DFragPlan *fp, const S3DAgalIn *ins, int n, bool exact)
{
	const S3DChainValue previous = {CHAIN_PREVIOUS, 0, 0xE4u};
	S3DChain ch;
	S3DFragPlan made = *fp;
	int textures = 0, varying = -1, colour = -1;
	if (n < 2 || n > 16) {
		return false;
	}
	memset(&ch, 0, sizeof ch);
	ch.exact = exact;
	for (int i = 0; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		const bool out = op->dstType == AGAL_REG_OUTPUT;
		if (!op->hasDest || out != (i == n - 1) || (!out && (op->dstType != AGAL_REG_TEMP || op->dstIndex >= 32)) || (out && op->dstMask != 0xFu)) {
			return false;
		}
		S3DChainValue *to = out ? &ch.out : &ch.temp[op->dstIndex];
		if (op->opcode == AGAL_TEX) {
			if (textures >= 2 || op->dstMask != 0xFu || op->srcType[0] != AGAL_REG_VARYING || op->srcIndex[0] > 7 ||
				(varying >= 0 && varying != op->srcIndex[0]) || (op->sampFlags >> 12 & 0xFu) != 0 ||
				(exact && op->srcIndex[1] == 3)) { /* (fs3 without a texture: the noise unit, C3D_ProcTex) */
				return false;
			}
			varying = op->srcIndex[0];
			if (textures == 0) {
				made.sampler = op->srcIndex[1], made.sampFlags = op->sampFlags;
			} else {
				made.sampler2 = op->srcIndex[1], made.sampFlags2 = op->sampFlags;
			}
			*to = (S3DChainValue){CHAIN_TEXTURE, (uint8_t)textures++, 0xE4u};
			continue;
		}
		const bool one = op->opcode == AGAL_MOV || op->opcode == AGAL_SAT;
		if (!one && op->opcode != AGAL_MUL && op->opcode != AGAL_ADD && op->opcode != AGAL_SUB) {
			return false;
		}
		const uint8_t mask = op->dstMask & 0xFu;
		if (mask != 0xFu && mask != 0x7u && mask != 0x8u) {
			return false;
		}
		const uint8_t keeps = mask == 0x7u ? 2 : mask == 0x8u ? 1 : 0;
		S3DChainValue src[2];
		for (int k = 0; k < (one ? 1 : 2); k++) {
			const uint8_t type = op->srcType[k], index = op->srcIndex[k], swz = op->srcSwz[k];
			if (type == AGAL_REG_CONSTANT) {
				src[k] = (S3DChainValue){CHAIN_CONSTANT, index, swz};
			} else if (type == AGAL_REG_TEMP && index < 32 && ch.temp[index].kind != CHAIN_NONE) {
				src[k] = ch.temp[index];
				src[k].swz = s3d_swizzle_of(src[k].swz, swz);
			} else if (type == AGAL_REG_VARYING && op->opcode == AGAL_MUL && index < 8 && (colour < 0 || colour == index)) {
				colour = index; /* (a varying that multiplies is a colour: s3d_detect_tint) */
				src[k] = (S3DChainValue){CHAIN_COLOUR, index, swz};
			} else {
				return false;
			}
		}
		if (one && keeps == 0 && !(op->opcode == AGAL_SAT && src[0].kind == CHAIN_CONSTANT)) {
			if (src[0].kind == CHAIN_PREVIOUS && src[0].swz != 0xE4u) {
				if (!s3d_chain_stage(&ch, &made, 6, src[0], 0xE4u, 0)) {
					return false;
				}
				src[0] = previous;
			}
			*to = src[0];
			continue;
		}
		if (one && op->opcode == AGAL_SAT) {
			return false;
		}
		/* what goes on: PREVIOUS, or the first value the chain begins with. With a mask it is the register that is written */
		int goes = -1;
		if (keeps != 0) {
			if (to->kind == CHAIN_NONE || (to->kind == CHAIN_PREVIOUS) != ch.begun) {
				return false;
			}
			for (int k = 0; k < 2 && !one && goes < 0; k++) {
				goes = s3d_chain_same(src[k], *to) ? k : -1;
			}
			if (goes < 0 && !one) {
				return false;
			}
		} else {
			for (int k = 0; k < 2 && goes < 0; k++) {
				goes = src[k].kind == CHAIN_PREVIOUS ? k : -1;
			}
			for (int k = 0; k < 2 && goes < 0 && !ch.begun; k++) {
				goes = src[k].kind != CHAIN_CONSTANT ? k : -1;
			}
			if (goes < 0) {
				return false;
			}
		}
		if (!ch.begun) {
			S3DChainValue first = keeps != 0 ? *to : src[goes];
			if (first.kind != CHAIN_CONSTANT) {
				if (keeps != 0 && first.swz != 0xE4u) {
					return false;
				}
				first.swz = 0xE4u;
			} else if (!one) {
				return false; /* (its components are in order already) */
			}
			if (!s3d_chain_stage(&ch, &made, 0, first, 0xE4u, 0)) {
				return false;
			}
			for (int k = 0; k < (one ? 1 : 2); k++) { /* the other operand may be the same value */
				if (first.kind != CHAIN_CONSTANT && s3d_chain_same(src[k], first)) {
					src[k].kind = CHAIN_PREVIOUS;
				}
			}
		}
		const uint8_t func = one ? 6 : op->opcode == AGAL_MUL ? 1 : op->opcode == AGAL_ADD ? 2 : goes == 0 ? 4 : 3;
		if (!s3d_chain_stage(&ch, &made, func, one ? src[0] : src[1 - goes], one ? 0xE4u : src[goes].swz, keeps)) {
			return false;
		}
		*to = previous;
	}
	if (textures == 0) {
		return false; /* the other plans know the ones without a texture */
	}
	if (ch.out.kind != CHAIN_PREVIOUS && (ch.begun || ch.out.kind != CHAIN_TEXTURE || (exact && ch.out.swz == 0xE4u) ||
		!s3d_chain_stage(&ch, &made, 0, ch.out, 0xE4u, 0))) {
		return false; /* (a texture as it is: the plain plan) */
	}
	made.hasTex = made.tevChain = true;
	made.hasTex2 = textures == 2;
	made.tevStageCount = (uint8_t)ch.stages;
	made.texVary = (uint8_t)varying;
	made.vcolor = colour >= 0;
	made.vcolorVary = (uint8_t)(colour >= 0 ? colour : 0);
	*fp = made;
	return true;
}

/* The constants of a combiner chain for this draw. A combiner's constant is a byte of 0..1: a factor up to 4 becomes one of 0..1 and
   the stage's own times 2 or 4, and adding what is negative becomes subtracting. (A constant with both signs loses the
   negative components, and one above 1 is 1 where it is not a factor.) */
static void s3d_chain_constants(S3DFragPlan *fp, float colour[6][4], const As3List *fragmentConstants)
{
	for (int i = 0; i < (int)fp->tevStageCount; i++) {
		if (fp->tevLeaf[i] != 0) {
			continue;
		}
		const uint8_t swizzle = fp->tevLeafSwz[i] ^ 0xE4u;
		float least = 0.0f, most = 0.0f;
		for (int k = 0; k < 4; k++) {
			colour[i][k] = s3d_list_f(fragmentConstants, (uint32_t)((int)fp->tevLeafReg[i] * 4 + (swizzle >> (2 * k) & 3)));
			if ((fp->tevKeeps[i] & (k < 3 ? 1u : 2u)) == 0) {
				least = colour[i][k] < least ? colour[i][k] : least;
				most = colour[i][k] > most ? colour[i][k] : most;
			}
		}
		if (fp->tevFunc[i] == 1 && most > 1.0f) {
			fp->tevScale[i] = most <= 2.0f ? 1 : 2;
			for (int k = 0; k < 4; k++) {
				colour[i][k] /= (float)(1 << fp->tevScale[i]);
			}
		} else if ((fp->tevFunc[i] == 2 || fp->tevFunc[i] == 4) && least < 0.0f && most <= 0.0f) {
			fp->tevFunc[i] = (uint8_t)(6 - fp->tevFunc[i]); /* 2 add, 4 sub prev-leaf */
			for (int k = 0; k < 4; k++) {
				colour[i][k] = -colour[i][k];
			}
		}
	}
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
	/* 1-layer and multi-layer TerrainDiffuseMethod both sample 3 distinct textures (layer0, mask, layer1). */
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
	/* If a second splat layer uses mask.y (Green, typically the primary grass/mid-elevation layer
	 * on 3-layer terrains where mask.x is a narrow shoreline), prefer it for the 3rd PICA tex unit. */
	int pickLayerIns = layer1Ins;
	uint8_t maskComp = 0;
	for (int i = blendAt + 1; i < n; i++) {
		const S3DAgalIn *ad = &ins[i];
		if (ad->opcode != AGAL_ADD || ad->dstType != AGAL_REG_TEMP || ad->dstIndex != accIdx) {
			continue;
		}
		const S3DAgalIn *mu = &ins[i - 1];
		if (mu->opcode != AGAL_MUL || mu->dstType != AGAL_REG_TEMP) {
			continue;
		}
		bool usesY = false;
		for (int s = 0; s < 2; s++) {
			if (mu->srcType[s] == AGAL_REG_TEMP && mu->srcIndex[s] == maskIdx && (mu->srcSwz[s] & 3u) == 1u) {
				usesY = true;
			}
		}
		if (usesY) {
			int d2 = mu->dstIndex;
			for (int j = i - 2; j >= blendAt; j--) {
				if (ins[j].opcode == AGAL_TEX && ins[j].dstType == AGAL_REG_TEMP && ins[j].dstIndex == d2) {
					pickLayerIns = j;
					maskComp = 1;
					break;
				}
			}
			break;
		}
	}
	fp->hasTex = true;
	fp->terrainSplat = true;
	fp->splatMaskComp = maskComp;
	fp->splatTileReg[0] = 0xFFu;
	fp->splatTileReg[1] = 0xFFu;
	int tIns[2] = {layer0Ins, pickLayerIns};
	for (int L = 0; L < 2; L++) {
		const S3DAgalIn *tx = &ins[tIns[L]];
		if (tx->srcType[0] == AGAL_REG_TEMP && tIns[L] > 0) {
			const S3DAgalIn *pv = &ins[tIns[L] - 1];
			if (pv->opcode == AGAL_MUL && pv->dstType == AGAL_REG_TEMP && pv->dstIndex == tx->srcIndex[0]) {
				int cSlot = pv->srcType[0] == AGAL_REG_CONSTANT ? 0 : pv->srcType[1] == AGAL_REG_CONSTANT ? 1 : -1;
				if (cSlot >= 0) {
					fp->splatTileReg[L] = pv->srcIndex[cSlot];
					fp->splatTileComp[L] = (uint8_t)(pv->srcSwz[cSlot] & 3u);
				}
			}
		}
	}
	fp->sampler = (uint8_t)ins[layer0Ins].srcIndex[1];
	fp->sampFlags = ins[layer0Ins].sampFlags;
	fp->sampler2 = (uint8_t)mt->srcIndex[1];
	fp->sampFlags2 = mt->sampFlags;
	fp->sampler3 = (uint8_t)ins[pickLayerIns].srcIndex[1];
	fp->sampFlags3 = ins[pickLayerIns].sampFlags;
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
	int mulVary = -1, addVary = -1;
	for (int i = subAt + 1; i < n; i++) {
		const S3DAgalIn *op = &ins[i];
		if (op->opcode == AGAL_SAT && op->dstMask == 0x7 && op->dstType == AGAL_REG_TEMP &&
			op->dstIndex == t && op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == t) {
			satSeen = true;
		} else if (satSeen && op->opcode == AGAL_MUL && op->dstType == AGAL_REG_TEMP && op->dstIndex == t) {
			if (op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == t && op->srcType[1] == AGAL_REG_VARYING && op->srcIndex[1] < 8) {
				mulVary = (int)op->srcIndex[1];
			} else if (op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == t && op->srcType[0] == AGAL_REG_VARYING && op->srcIndex[0] < 8) {
				mulVary = (int)op->srcIndex[0];
			}
		} else if (satSeen && op->opcode == AGAL_ADD && op->dstType == AGAL_REG_TEMP && op->dstIndex == t) {
			if (op->srcType[0] == AGAL_REG_TEMP && op->srcIndex[0] == t && op->srcType[1] == AGAL_REG_VARYING && op->srcIndex[1] < 8) {
				addVary = (int)op->srcIndex[1];
			} else if (op->srcType[1] == AGAL_REG_TEMP && op->srcIndex[1] == t && op->srcType[0] == AGAL_REG_VARYING && op->srcIndex[0] < 8) {
				addVary = (int)op->srcIndex[0];
			}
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
	if (mulVary >= 0) {
		fp->vcolor = true;
		fp->vcolorVary = (uint8_t)mulVary;
		if (addVary >= 0) {
			fp->unpremulAddVary = (uint8_t)addVary;
		}
	} else if (addVary >= 0) {
		fp->vcolor = true;
		fp->vcolorVary = (uint8_t)addVary;
	}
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
	fp->litNormalSampler = -1;
	fp->litAmbientSampler = -1;
	fp->litMatColorReg = 0xFFu;
	fp->litNormalUvOffReg = 0xFFu;
	fp->litNormalUvOffSwz = 0x04u;
	fp->projScaleReg = 0xFFu;
	fp->litSpecGlossReg = 0xFFu;
	fp->litSpecMatReg = 0xFFu;
	fp->litSpecMapSampler = -1;
	fp->unpremulAddVary = 0xFFu;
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
	if (s3d_detect_tint(fp, ins, n) || s3d_detect_color_matrix(fp, ins, n) || s3d_detect_tev_chain(fp, ins, n, true)) {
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
				/* Prefer direct varying-UV diffuse textures over temp-indexed lookup tables or
				 * unpremultiplied ambient textures (e.g. EarthNight: tex ft2, v1, fs2 ; div ft2.xyz, ft2, ft2.w). */
				bool bestIsDiv = (bestTex >= 0 && bestTex + 1 < n && ins[bestTex + 1].opcode == AGAL_DIV &&
					ins[bestTex + 1].dstType == ins[bestTex].dstType && ins[bestTex + 1].dstIndex == ins[bestTex].dstIndex);
				if (bestTex < 0 ||
					(ins[bestTex].srcType[0] != AGAL_REG_VARYING && in->srcType[0] == AGAL_REG_VARYING) ||
					(bestIsDiv && in->srcType[0] == AGAL_REG_VARYING)) {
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
	if (s3d_detect_tev_chain(fp, ins, n, false)) {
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
					uint8_t envTbn[3] = {0xFF, 0xFF, 0xFF};
					int dummyS = -1;
					uint32_t dummyF = 0;
					bool hasEnvTbn = s3d_lit_find_tbn(ins, k - 1, mulOp->srcType[nSlot], mulOp->srcIndex[nSlot], 4,
						envTbn, &dummyS, &dummyF, NULL, NULL, fp->texVary);
					int nVary = s3d_lit_find_vary(ins, k - 1, mulOp->srcType[nSlot], mulOp->srcIndex[nSlot], 4);
					int vVary = s3d_lit_find_vary(ins, k, subOp->srcType[vSlot], subOp->srcIndex[vSlot], 4);
					if ((hasEnvTbn || (nVary >= 0 && nVary < 8 && nVary != vVary)) && vVary >= 0 && vVary < 8) {
						fp->envReflect = true;
						fp->envHasTbn = hasEnvTbn;
						if (hasEnvTbn) {
							fp->envTbnVary[0] = envTbn[0];
							fp->envTbnVary[1] = envTbn[1];
							fp->envTbnVary[2] = envTbn[2];
						}
						fp->envNormVary = (nVary >= 0 && nVary < 8) ? (uint8_t)nVary : envTbn[2];
						fp->envViewVary = (uint8_t)vVary;
						fp->hasConstMul = false;
						for (int f = pick + 1; f < n; f++) {
							if (ins[f].opcode == AGAL_POW) {
								fp->envFresnel = true;
								break;
							}
						}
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
					for (int m = k + 1; m < pick; m++) {
						const S3DAgalIn *mo = &ins[m];
						if (mo->opcode == AGAL_MUL && mo->dstType == AGAL_REG_TEMP && mo->dstIndex == dv->dstIndex) {
							if (mo->srcType[0] == AGAL_REG_CONSTANT) {
								fp->projScaleReg = mo->srcIndex[0];
								break;
							} else if (mo->srcType[1] == AGAL_REG_CONSTANT) {
								fp->projScaleReg = mo->srcIndex[1];
								break;
							}
						}
					}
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
	} else if (pick < 0 && fp->hasConstMul && !fp->hasTex2) {
		s3d_detect_lit(fp, ins, n, -1);
	}
	/* Detect secondary EnvMapMethod cubemap reflection blended onto a 2D albedo material (e.g. R2-D2). */
	if (pick >= 0 && !fp->isCube && !fp->projTex && !fp->envReflect) {
		for (int ci = 0; ci < n; ci++) {
			const S3DAgalIn *ct = &ins[ci];
			if (ct->opcode != AGAL_TEX || (((ct->sampFlags >> 12) & 0xFu) != 1u) || ct->srcType[0] != AGAL_REG_TEMP) {
				continue;
			}
			uint8_t tIdx = ct->srcIndex[0];
			int k = ci - 1;
			if (k >= 0 && ins[k].opcode == AGAL_NEG && ins[k].dstType == AGAL_REG_TEMP && ins[k].dstIndex == tIdx) {
				k--;
			}
			if (k < 3 || ins[k].opcode != AGAL_SUB || ins[k].dstType != AGAL_REG_TEMP || ins[k].dstIndex != tIdx ||
				ins[k - 1].opcode != AGAL_MUL || ins[k - 1].dstType != AGAL_REG_TEMP || ins[k - 1].dstIndex != tIdx) {
				continue;
			}
			const S3DAgalIn *subOp = &ins[k];
			const S3DAgalIn *mulOp = &ins[k - 1];
			int vSlot = (subOp->srcType[0] == AGAL_REG_TEMP && subOp->srcIndex[0] == tIdx) ? 1 :
				(subOp->srcType[1] == AGAL_REG_TEMP && subOp->srcIndex[1] == tIdx) ? 0 : -1;
			int nSlot = (mulOp->srcType[0] == AGAL_REG_TEMP && mulOp->srcIndex[0] == tIdx) ? 1 :
				(mulOp->srcType[1] == AGAL_REG_TEMP && mulOp->srcIndex[1] == tIdx) ? 0 : -1;
			if (vSlot < 0 || nSlot < 0) {
				continue;
			}
			uint8_t envTbn[3] = {0xFF, 0xFF, 0xFF};
			int dummyS = -1;
			uint32_t dummyF = 0;
			bool hasEnvTbn = s3d_lit_find_tbn(ins, k - 1, mulOp->srcType[nSlot], mulOp->srcIndex[nSlot], 4,
				envTbn, &dummyS, &dummyF, NULL, NULL, fp->texVary);
			int nVary = s3d_lit_find_vary(ins, k - 1, mulOp->srcType[nSlot], mulOp->srcIndex[nSlot], 4);
			int vVary = s3d_lit_find_vary(ins, k, subOp->srcType[vSlot], subOp->srcIndex[vSlot], 4);
			if ((!hasEnvTbn && (nVary < 0 || nVary >= 8 || nVary == vVary)) || vVary < 0 || vVary >= 8) {
				continue;
			}
			for (int j = ci + 1; j < n && j <= ci + 4; j++) {
				const S3DAgalIn *mo = &ins[j];
				if (mo->opcode == AGAL_MUL && mo->dstType == AGAL_REG_TEMP && mo->dstIndex == ct->dstIndex) {
					int cSlot = mo->srcType[0] == AGAL_REG_CONSTANT ? 0 : mo->srcType[1] == AGAL_REG_CONSTANT ? 1 : -1;
					if (cSlot >= 0) {
						fp->envBlend = true;
						fp->envHasTbn = hasEnvTbn;
						if (hasEnvTbn) {
							fp->envTbnVary[0] = envTbn[0];
							fp->envTbnVary[1] = envTbn[1];
							fp->envTbnVary[2] = envTbn[2];
						}
						fp->envBlendSampler = ct->srcIndex[1];
						fp->envBlendAlphaReg = mo->srcIndex[cSlot];
						fp->envBlendAlphaComp = (uint8_t)(mo->srcSwz[cSlot] & 3u);
						fp->envNormVary = (nVary >= 0 && nVary < 8) ? (uint8_t)nVary : envTbn[2];
						fp->envViewVary = (uint8_t)vVary;
						break;
					}
				}
			}
			if (fp->envBlend) {
				break;
			}
		}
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
	uint8_t srcFmt;   /* BitmapData.stage3dFormat when cached */
	uint8_t gpuFmt;   /* GPU_TEXCOLOR of the stored texture (RGBA8, RGB565, RGBA4) */
	bool mip;         /* texture owns a generated mip chain */
	bool inVram;      /* texture lives in fast PICA200 VRAM (static textures) */
	uint8_t mipFilter; /* sampler flags bits 24..27: 0 none, 1 nearest, 2 linear */
	bool solid;
} S3DTex;

static S3DTex s3dTexCache[S3D_MAX_TEX];
static int s3dTexTop; /* the places in use are below it */

static void s3d_retire(void *ptr);
static void s3d_retire_tex(C3D_Tex *tex);

/* A texture goes. The frame before may still be read by the GPU, and the draws of this one wait in the queue: the memory of a
   texture drawn in one of the two is given back later (s3d_free_retired). */
static void s3d_tex_free(S3DTex *e)
{
	if (renderFrame - e->lastFrame >= 2u) {
		C3D_TexDelete(&e->tex);
	} else if (e->isCube) {
		for (int f = 0; f < 6; f++) {
			s3d_retire(e->cube.data[f]);
		}
	} else {
		s3d_retire_tex(&e->tex); /* (it may lie in video memory, which linearFree does not know) */
	}
	memset(e, 0, sizeof *e);
}

/* A place for one more texture: the longest unused gives its own, but not one that this frame's queue or the GPU still needs (its
   draws would show the new picture). -1: all of them are needed. */
static int s3d_tex_slot(void)
{
	int old = -1;
	for (int i = 0; i < s3dTexTop; i++) {
		const S3DTex *e = &s3dTexCache[i];
		if (!e->used) {
			return i;
		}
		if (renderFrame - e->lastFrame >= 2u && (old < 0 || renderFrame - e->lastFrame > renderFrame - s3dTexCache[old].lastFrame)) {
			old = i;
		}
	}
	if (s3dTexTop < S3D_TEX_KEPT || (old < 0 && s3dTexTop < S3D_MAX_TEX)) {
		return s3dTexTop++;
	}
	if (old >= 0) {
		s3d_tex_free(&s3dTexCache[old]);
	}
	return old;
}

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

static bool s3d_is_opaque_bd(const BitmapData *bd)
{
	if (bd == NULL) {
		return false;
	}
	if (bd->solid && bd->pixels == NULL) {
		return !bd->transparent || ((bd->solidColor >> 24) == 0xFFu);
	}
	if (!bd->transparent) {
		return true;
	}
	int sw = bd->width, sh = bd->height, stride = sw;
	const uint32_t *src = bd->pixels;
	if (src == NULL && bd->viewPixels != NULL && !bd->viewPacked) {
		stride = bd->viewStride;
		src = bd->viewPixels + bd->viewY * stride + bd->viewX;
	}
	if (src == NULL || sw < 1 || sh < 1) {
		return false;
	}
	for (int y = 0; y < sh; y++) {
		const uint32_t *row = src + y * stride;
		for (int x = 0; x < sw; x++) {
			if ((row[x] & 0xFF000000u) != 0xFF000000u) {
				return false;
			}
		}
	}
	return true;
}

static void s3d_swizzle_argb(u8 *dst, int w, int h, const uint32_t *src, GPU_TEXCOLOR fmt)
{
	bool wide = fmt == GPU_RGBA8;
	int tilesX = w >> 3;
	uint32_t *d32 = (uint32_t *)dst;
	uint16_t *d16 = (uint16_t *)dst;
	for (int ty = 0; ty < h; ty++) {
		const uint32_t *srow = src + (h - 1 - ty) * w;
		int tileY = (ty >> 3) * tilesX;
		int ly = ty & 7;
		for (int tx = 0; tx < w; tx++) {
			uint32_t c = srow[tx];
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

static void s3d_upload_face(u8 *dst, int tw, int th, const BitmapData *bd, GPU_TEXCOLOR fmt);

static void s3d_upload_mip_chain(C3D_Tex *tex, u8 *base, int tw, int th, int maxLevel, const BitmapData *bd, GPU_TEXCOLOR fmt)
{
	s3d_upload_face(base, tw, th, bd, fmt);
	if (maxLevel <= 0) {
		return;
	}
	if (bd->solid && bd->pixels == NULL) {
		int mw = tw >> 1, mh = th >> 1;
		for (int lv = 1; lv <= maxLevel && mw >= 8 && mh >= 8; lv++, mw >>= 1, mh >>= 1) {
			u8 *ldst = (u8 *)C3D_TexGetImagePtr(tex, base, lv, NULL);
			s3d_upload_face(ldst, mw, mh, bd, fmt);
		}
		return;
	}
	int sw = bd->width, sh = bd->height, stride = sw;
	const uint32_t *src = bd->pixels;
	if (src == NULL && bd->viewPixels != NULL && !bd->viewPacked) {
		stride = bd->viewStride;
		src = bd->viewPixels + bd->viewY * stride + bd->viewX;
	}
	if (src == NULL || sw < 1 || sh < 1) {
		return;
	}
	int mw = tw >> 1, mh = th >> 1;
	uint32_t *buf = (uint32_t *)malloc((size_t)mw * (size_t)mh * sizeof(uint32_t));
	if (buf == NULL) {
		return;
	}
	for (int y = 0; y < mh; y++) {
		int sy0 = (int)((int64_t)(y * 2) * sh / th);
		int sy1 = (int)((int64_t)(y * 2 + 1) * sh / th);
		if (sy1 >= sh) { sy1 = sh - 1; }
		const uint32_t *r0 = src + sy0 * stride;
		const uint32_t *r1 = src + sy1 * stride;
		uint32_t *out = buf + y * mw;
		for (int x = 0; x < mw; x++) {
			int sx0 = (int)((int64_t)(x * 2) * sw / tw);
			int sx1 = (int)((int64_t)(x * 2 + 1) * sw / tw);
			if (sx1 >= sw) { sx1 = sw - 1; }
			uint32_t c00 = r0[sx0], c10 = r0[sx1], c01 = r1[sx0], c11 = r1[sx1];
			uint32_t a = (((c00 >> 24) & 255u) + ((c10 >> 24) & 255u) + ((c01 >> 24) & 255u) + ((c11 >> 24) & 255u) + 2u) >> 2;
			uint32_t r = (((c00 >> 16) & 255u) + ((c10 >> 16) & 255u) + ((c01 >> 16) & 255u) + ((c11 >> 16) & 255u) + 2u) >> 2;
			uint32_t g = (((c00 >> 8) & 255u) + ((c10 >> 8) & 255u) + ((c01 >> 8) & 255u) + ((c11 >> 8) & 255u) + 2u) >> 2;
			uint32_t b = ((c00 & 255u) + (c10 & 255u) + (c01 & 255u) + (c11 & 255u) + 2u) >> 2;
			out[x] = (a << 24) | (r << 16) | (g << 8) | b;
		}
	}
	s3d_swizzle_argb((u8 *)C3D_TexGetImagePtr(tex, base, 1, NULL), mw, mh, buf, fmt);
	for (int lv = 2; lv <= maxLevel && mw >= 16 && mh >= 16; lv++) {
		int nw = mw >> 1, nh = mh >> 1;
		for (int y = 0; y < nh; y++) {
			const uint32_t *r0 = buf + (y * 2) * mw;
			const uint32_t *r1 = buf + (y * 2 + 1) * mw;
			uint32_t *out = buf + y * nw;
			for (int x = 0; x < nw; x++) {
				uint32_t c00 = r0[x * 2], c10 = r0[x * 2 + 1], c01 = r1[x * 2], c11 = r1[x * 2 + 1];
				uint32_t a = (((c00 >> 24) & 255u) + ((c10 >> 24) & 255u) + ((c01 >> 24) & 255u) + ((c11 >> 24) & 255u) + 2u) >> 2;
				uint32_t r = (((c00 >> 16) & 255u) + ((c10 >> 16) & 255u) + ((c01 >> 16) & 255u) + ((c11 >> 16) & 255u) + 2u) >> 2;
				uint32_t g = (((c00 >> 8) & 255u) + ((c10 >> 8) & 255u) + ((c01 >> 8) & 255u) + ((c11 >> 8) & 255u) + 2u) >> 2;
				uint32_t b = ((c00 & 255u) + (c10 & 255u) + (c01 & 255u) + (c11 & 255u) + 2u) >> 2;
				out[x] = (a << 24) | (r << 16) | (g << 8) | b;
			}
		}
		mw = nw;
		mh = nh;
		s3d_swizzle_argb((u8 *)C3D_TexGetImagePtr(tex, base, lv, NULL), mw, mh, buf, fmt);
	}
	free(buf);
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
	for (int i = 0; i < s3dTexTop; i++) {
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
/* A texture gets new pixels, but a draw of this frame that shows the old ones waits in the queue: it keeps this copy, and the
   new pixels go into another. false: no such draw, they can go into this one. */
static bool s3d_tex_aside(S3DTex *e)
{
	if (e->lastFrame != renderFrame) {
		return false;
	}
	for (int i = 0; i < s3dTexTop; i++) { /* those of earlier frames, which nothing reads any more */
		S3DTex *old = &s3dTexCache[i];
		if (old->used && old->key == 0 && renderFrame - old->lastFrame >= 2u) {
			C3D_TexDelete(&old->tex);
			memset(old, 0, sizeof *old);
		}
	}
	e->key = 0; /* nobody's: not found again */
	return true;
}

static C3D_Tex *s3d_get_tex_etc(BitmapData *bd, bool linear, uint32_t wrapMode)
{
	int w = bd->width, h = bd->height, first = 0;
	if (bd->etc == NULL || w < 8 || h < 8 || (w & (w - 1)) != 0 || (h & (h - 1)) != 0) {
		return NULL;
	}
	int slot = -1;
	for (int i = 0; i < s3dTexTop; i++) {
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
			s3d_tex_free(e);
		}
	}
	S3DTex *e;
	if (slot < 0) {
		slot = s3d_tex_slot();
		if (slot < 0) {
			return NULL;
		}
		e = &s3dTexCache[slot];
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

static uint16_t s3dTexMap[128]; /* place in s3dTexCache + 1, 0: none */
static bool s3dRightEyeDone;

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
	uint32_t tms = (uint32_t)(((uintptr_t)bd >> 4) ^ ((uintptr_t)bd >> 11)) & 127u;
	if (bd->pixels != NULL || bd->viewPixels != NULL || bd->solid) {
		uintptr_t fkey = (uintptr_t)bd;
		if (s3dTexMap[tms] != 0) {
			S3DTex *me = &s3dTexCache[(int)s3dTexMap[tms] - 1];
			if (me->used && !me->isCube && me->key == fkey && me->serial == bd->serial && me->gen == bd->gen &&
				me->srcFmt == bd->stage3dFormat && (!me->mip || bd->stage3dMipmap) &&
				me->w == bd->width && me->h == bd->height &&
				me->linear == (bool)linear && me->wrapMode == (uint8_t)wrapMode && me->mipFilter == (uint8_t)mipFilter) {
				me->lastFrame = renderFrame;
				return &me->tex;
			}
		}
		for (int i = 0; i < s3dTexTop; i++) {
			S3DTex *fe = &s3dTexCache[i];
			if (fe->used && !fe->isCube && fe->key == fkey && fe->serial == bd->serial && fe->gen == bd->gen &&
				fe->srcFmt == bd->stage3dFormat && (!fe->mip || bd->stage3dMipmap) &&
				fe->w == bd->width && fe->h == bd->height &&
				fe->linear == (bool)linear && fe->wrapMode == (uint8_t)wrapMode && fe->mipFilter == (uint8_t)mipFilter) {
				fe->lastFrame = renderFrame;
				s3dTexMap[tms] = (uint16_t)(i + 1);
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
	for (int i = 0; i < s3dTexTop && !have; i++) {
		have = s3dTexCache[i].used && !s3dTexCache[i].isCube && s3dTexCache[i].key == (uintptr_t)bd;
	}
	if (!have) {
		s3d_tex_room(6u * 1024u * 1024u, 120); /* (with less its picture is made smaller, below) */
	}
	size_t linFree = linearSpaceFree();
	GPU_TEXCOLOR wantFmt = s3d_gpu_format(bd);
	if (wantFmt == GPU_RGBA8 && s3d_is_opaque_bd(bd)) {
		/* Opaque Stage3D textures use 16-bit RGB565 (2x less memory/bandwidth, fits in fast VRAM). */
		wantFmt = GPU_RGB565;
	}
	bool wantMip = bd->stage3dMipmap;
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
	bool forceLinear = false;
	for (int i = 0; i < s3dTexTop; i++) {
		S3DTex *e = &s3dTexCache[i];
		if (e->used && !e->isCube && e->key == key && e->w == bd->width && e->h == bd->height) {
			if (e->serial != bd->serial) {
				/* The pointer was reused by a new BitmapData: the cached pixels belong to the old one. */
				s3d_tex_free(e);
				slot = i;
				break;
			}
			if (e->srcFmt != bd->stage3dFormat || (e->mip && !bd->stage3dMipmap)) {
				s3d_tex_free(e);
				slot = i;
				break;
			}
			if (e->gen != bd->gen && (e->inVram || e->lastFrame == renderFrame)) {
				/* Dynamic texture: from now on in linear RAM, so updates never stall on DMA. */
				forceLinear = true;
				if (!s3d_tex_aside(e)) {
					s3d_tex_free(e);
					slot = i;
				}
				break;
			}
			GPU_TEXCOLOR curFmt = (GPU_TEXCOLOR)e->gpuFmt;
			if (e->gen != bd->gen) {
				if (bd->texDirtyValid && !e->mip && bd->stage3dFormat == (uint8_t)(curFmt == GPU_RGB565 ? 1 : curFmt == GPU_RGBA4 ? 2 : 0)) {
					s3d_upload_dirty_rect((u8 *)e->tex.data, e->tex.width, e->tex.height, bd, curFmt);
					bd->texDirtyValid = false;
				} else if (e->mip) {
					s3d_upload_mip_chain(&e->tex, (u8 *)e->tex.data, e->tex.width, e->tex.height, e->tex.maxLevel, bd, curFmt);
					bd->texDirtyValid = false;
				} else {
					s3d_upload_face((u8 *)e->tex.data, e->tex.width, e->tex.height, bd, curFmt);
					bd->texDirtyValid = false;
				}
				C3D_TexFlush(&e->tex);
				e->gen = bd->gen;
			}
			if (e->linear != linear || e->wrapMode != (uint8_t)wrapMode || e->mipFilter != (uint8_t)mipFilter) {
				C3D_TexSetFilter(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
				C3D_TexSetWrap(&e->tex, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
					s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
				if (e->mip) {
					C3D_TexSetFilterMipmap(&e->tex, GPU_NEAREST);
				}
				e->linear = linear;
				e->wrapMode = (uint8_t)wrapMode;
				e->mipFilter = (uint8_t)mipFilter;
			}
			e->lastFrame = renderFrame;
			s3dTexMap[tms] = (uint16_t)(i + 1);
			return &e->tex;
		}
	}
	if (slot < 0) {
		slot = s3d_tex_slot();
		if (slot < 0) {
			return NULL;
		}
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
	bool usedVram = false;
	u8 maxLv = 0;
	u32 totalBytes = 0;
	while (!inited) {
		maxLv = wantMip ? (u8)C3D_TexCalcMaxLevel((u32)tw, (u32)th) : 0u;
		u32 lv0Bytes = (u32)tw * (u32)th * (wantFmt == GPU_RGBA8 ? 4u : 2u);
		totalBytes = wantMip ? C3D_TexCalcTotalSize(lv0Bytes, maxLv) : lv0Bytes;
		size_t vramReserve = !s3dRightEyeDone ? (2560u * 1024u) : (1024u * 1024u);
		if (!forceLinear && !inRender && !isSolidLazy && totalBytes <= 256u * 1024u &&
			Gpu3ds_vramRoom((size_t)totalBytes + vramReserve)) {
			if (C3D_TexInitWithParams(&e->tex, NULL,
					(C3D_TexInitParams){(u16)tw, (u16)th, maxLv, wantFmt, GPU_TEX_2D, true})) {
				inited = true;
				usedVram = true;
				break;
			}
		}
		inited = C3D_TexInitWithParams(&e->tex, NULL,
			(C3D_TexInitParams){(u16)tw, (u16)th, maxLv, wantFmt, GPU_TEX_2D, false});
		if (inited) {
			usedVram = false;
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
	if (usedVram) {
		u8 *stage = (u8 *)linearAlloc(totalBytes);
		if (stage != NULL) {
			s3d_upload_mip_chain(&e->tex, stage, tw, th, maxLv, bd, wantFmt);
			GSPGPU_FlushDataCache(stage, totalBytes);
			dma_now(stage, e->tex.data, totalBytes);
			linearFree(stage);
			static bool vramTexNoted;
			if (!vramTexNoted) {
				vramTexNoted = true;
				pica_note("Stage3D PICA: static textures promoted to VRAM (RGB565/bilinear-mip)");
			}
		} else {
			C3D_TexDelete(&e->tex);
			memset(&e->tex, 0, sizeof e->tex);
			usedVram = false;
			if (!C3D_TexInitWithParams(&e->tex, NULL,
					(C3D_TexInitParams){(u16)tw, (u16)th, maxLv, wantFmt, GPU_TEX_2D, false})) {
				return NULL;
			}
			s3d_upload_mip_chain(&e->tex, (u8 *)e->tex.data, tw, th, maxLv, bd, wantFmt);
			C3D_TexFlush(&e->tex);
		}
	} else {
		bool preSwz = wantFmt == GPU_RGBA8 && !isSolidLazy &&
			s3d_load_swz(&e->tex, bd, tw, th, wantMip);
		if (!preSwz) {
			s3d_upload_mip_chain(&e->tex, (u8 *)e->tex.data, tw, th, maxLv, bd, wantFmt);
		}
		C3D_TexFlush(&e->tex);
	}
	if (bd->texDirtyValid) {
		bd->texDirtyValid = false;
	}
	C3D_TexSetFilter(&e->tex, linear ? GPU_LINEAR : GPU_NEAREST, linear ? GPU_LINEAR : GPU_NEAREST);
	if (wantMip) {
		C3D_TexSetFilterMipmap(&e->tex, GPU_NEAREST);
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
	e->srcFmt = bd->stage3dFormat;
	e->gpuFmt = (uint8_t)wantFmt;
	e->mip = wantMip;
	e->inVram = usedVram;
	e->mipFilter = (uint8_t)mipFilter;
	e->solid = isSolidLazy;
	e->lastFrame = renderFrame;
	s3dTexMap[tms] = (uint16_t)(slot + 1);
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
	bool allEtc = true;
	int etcSide = faces[0]->width;
	for (int f = 0; f < 6; f++) {
		if (faces[f] == NULL || faces[f]->etc == NULL || faces[f]->etcAlpha ||
			faces[f]->width != etcSide || faces[f]->height != etcSide || etcSide < 8 || etcSide > 512) {
			allEtc = false;
			break;
		}
	}
	int side = allEtc ? etcSide : pow2(faces[0]->width > 256 ? 256 : faces[0]->width, 8);
	GPU_TEXCOLOR cubeFmt = allEtc ? GPU_ETC1 : s3d_gpu_format(faces[0]);
	uintptr_t key = (uintptr_t)faces[0] ^ 0xCAFEBABEu;
	uint32_t genSum = 0;
	for (int f = 0; f < 6; f++) {
		if (faces[f] != NULL) {
			genSum = genSum * 131u + faces[f]->gen + 1u;
			genSum = genSum * 131u + faces[f]->serial + 1u;
		}
	}
	for (int i = 0; i < s3dTexTop; i++) {
		S3DTex *e = &s3dTexCache[i];
		if (e->used && e->isCube && e->key == key && e->w == side && e->gpuFmt == (uint8_t)cubeFmt) {
			if (e->gen != genSum && s3d_tex_aside(e)) {
				break;
			}
			if (e->gen != genSum) {
				for (int f = 0; f < 6; f++) {
					if (faces[f] != NULL && e->cube.data[f] != NULL) {
						if (allEtc) {
							Etc1_toPica((uint8_t *)e->cube.data[f], faces[f]->etc, NULL, side, side);
							GSPGPU_FlushDataCache(e->cube.data[f], (size_t)side * (size_t)side / 2u);
						} else {
							BITMAP_READ(faces[f]);
							BITMAP_SETTLE(faces[f]);
							BitmapData_pixelsNow(faces[f]);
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
	int slot = s3d_tex_slot();
	if (slot < 0) {
		return NULL;
	}
	S3DTex *e = &s3dTexCache[slot];
	if (!C3D_TexInitWithParams(&e->tex, &e->cube, (C3D_TexInitParams){(u16)side, (u16)side, 0, cubeFmt, GPU_TEX_CUBE_MAP, false})) {
		return NULL;
	}
	for (int f = 0; f < 6; f++) {
		if (faces[f] != NULL && e->cube.data[f] != NULL) {
			if (allEtc) {
				Etc1_toPica((uint8_t *)e->cube.data[f], faces[f]->etc, NULL, side, side);
				GSPGPU_FlushDataCache(e->cube.data[f], (size_t)side * (size_t)side / 2u);
			} else {
				BITMAP_READ(faces[f]);
				BITMAP_SETTLE(faces[f]);
				BitmapData_pixelsNow(faces[f]);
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
	bool hasBounds;
	uint8_t boundOff;
	uint8_t boundStride;
	float bMin[3];
	float bMax[3];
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
#define S3D_MAX_RETIRED_TEX 32
static C3D_Tex s3dRetiredTex[S3D_MAX_RETIRED_TEX];
static bool s3dRetiredTexUsed[S3D_MAX_RETIRED_TEX];
static uint32_t s3dRetiredTexAt[S3D_MAX_RETIRED_TEX];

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

static void s3d_retire_tex(C3D_Tex *tex)
{
	if (tex == NULL || tex->data == NULL) {
		return;
	}
	for (int i = 0; i < S3D_MAX_RETIRED_TEX; i++) {
		if (!s3dRetiredTexUsed[i]) {
			s3dRetiredTex[i] = *tex;
			s3dRetiredTexUsed[i] = true;
			s3dRetiredTexAt[i] = renderFrame;
			memset(tex, 0, sizeof *tex);
			return;
		}
	}
	C3D_TexDelete(tex);
	memset(tex, 0, sizeof *tex);
}

static void s3d_free_retired(void)
{
	for (int i = 0; i < S3D_MAX_RETIRED; i++) {
		if (s3dRetired[i] != NULL && renderFrame - s3dRetiredAt[i] >= 2) {
			linearFree(s3dRetired[i]);
			s3dRetired[i] = NULL;
		}
	}
	for (int i = 0; i < S3D_MAX_RETIRED_TEX; i++) {
		if (s3dRetiredTexUsed[i] && renderFrame - s3dRetiredTexAt[i] >= 2) {
			C3D_TexDelete(&s3dRetiredTex[i]);
			s3dRetiredTexUsed[i] = false;
		}
	}
}

static void s3d_free_retired_now(void)
{
	for (int i = 0; i < S3D_MAX_RETIRED; i++) {
		if (s3dRetired[i] != NULL) {
			linearFree(s3dRetired[i]);
			s3dRetired[i] = NULL;
		}
	}
	for (int i = 0; i < S3D_MAX_RETIRED_TEX; i++) {
		if (s3dRetiredTexUsed[i]) {
			C3D_TexDelete(&s3dRetiredTex[i]);
			s3dRetiredTexUsed[i] = false;
		}
	}
}

/* Reclaim stale Stage3D linear VBO/IBO allocations when linearAlloc fails (e.g. replaced procedural
 * meshes such as regenerated fractal trees whose old buffers were not explicitly disposed). */
static bool s3d_buf_drop(uint32_t idle)
{
	int pick = -1;
	size_t bestBytes = 0;
	for (int i = 0; i < S3D_MAX_BUFS; i++) {
		const S3DBuf *e = &s3dBufs[i];
		if (e->used && renderFrame - e->lastFrame >= idle && e->bytes > bestBytes) {
			bestBytes = e->bytes;
			pick = i;
		}
	}
	if (pick < 0) {
		return false;
	}
	S3DBuf *e = &s3dBufs[pick];
	if (e->data != NULL) {
		linearFree(e->data);
	}
	if (e->alt != NULL) {
		linearFree(e->alt);
	}
	memset(e, 0, sizeof *e);
	for (int m = 0; m < S3D_BUF_MAP; m++) {
		if (s3dBufMap[m] == (uint16_t)(pick + 1)) {
			s3dBufMap[m] = 0;
		}
	}
	return true;
}

static void *s3d_linear_alloc_buf(size_t bytes)
{
	void *mem = linearAlloc(bytes);
	if (mem != NULL) {
		return mem;
	}
	s3d_free_retired();
	mem = linearAlloc(bytes);
	while (mem == NULL && s3d_buf_drop(2)) {
		mem = linearAlloc(bytes);
	}
	while (mem == NULL && s3d_tex_drop(2)) {
		mem = linearAlloc(bytes);
	}
	if (mem == NULL && !inRender) {
		/* Sync GPU so previous-frame (idle == 1) buffers/textures can be safely freed immediately. */
		C3D_FrameSync();
		s3d_free_retired_now();
		mem = linearAlloc(bytes);
		while (mem == NULL && s3d_buf_drop(1)) {
			mem = linearAlloc(bytes);
		}
		while (mem == NULL && s3d_tex_drop(1)) {
			mem = linearAlloc(bytes);
		}
	}
	return mem;
}

static float s3d_list_f(const As3List *l, uint32_t i)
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

static void *s3d_get_vbo_entry(void *p, size_t *outBytes, S3DBuf **outBuf)
{
	if (outBuf != NULL) {
		*outBuf = NULL;
	}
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
				if (outBuf != NULL) {
					*outBuf = mb;
				}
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
				mb->hashGen = Stage3D_bufferGen;
				mb->lastFrame = renderFrame;
				mb->usedAt[mb->curBuf & 1u] = renderFrame;
				*outBytes = mb->bytes;
				if (outBuf != NULL) {
					*outBuf = mb;
				}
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
				if (outBuf != NULL) {
					*outBuf = b;
				}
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
			b->hasBounds = false;
			s3dBufMap[mapAt] = (uint16_t)(reuseSlot + 1);
			b->lastFrame = renderFrame;
			b->usedAt[b->curBuf & 1u] = renderFrame;
			*outBytes = b->bytes;
			if (outBuf != NULL) {
				*outBuf = b;
			}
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
	float *mem = (float *)s3d_linear_alloc_buf(bytes);
	if (mem == NULL) {
		static int vboOom = 0;
		if (vboOom < 3) {
			vboOom++;
			pica_note("S3D vbo linearAlloc(%u) failed (linearFree=%u)", (unsigned)bytes, (unsigned)linearSpaceFree());
		}
		b->used = false;
		b->alt = NULL;
		b->hasBounds = false;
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
	b->hasBounds = false;
	s3dBufMap[mapAt] = (uint16_t)(slot + 1);
	*outBytes = bytes;
	if (outBuf != NULL) {
		*outBuf = b;
	}
	return mem;
}

static void *s3d_get_vbo(void *p, size_t *outBytes)
{
	return s3d_get_vbo_entry(p, outBytes, NULL);
}

static bool s3d_vbo_bounds(S3DBuf *b, const void *vboPtr, uint8_t off, uint8_t stride, float outMin[3], float outMax[3])
{
	if (b == NULL || vboPtr == NULL || stride < 3 || b->len < (uint32_t)off + 3u) {
		return false;
	}
	if (!b->hasBounds || b->boundOff != off || b->boundStride != stride) {
		const float *f = (const float *)vboPtr;
		uint32_t st = (uint32_t)stride;
		uint32_t i = (uint32_t)off;
		float mn0 = f[i], mn1 = f[i + 1u], mn2 = f[i + 2u];
		float mx0 = mn0, mx1 = mn1, mx2 = mn2;
		for (i += st; i + 2u < b->len; i += st) {
			float x = f[i], y = f[i + 1u], z = f[i + 2u];
			if (x < mn0) { mn0 = x; }
			if (x > mx0) { mx0 = x; }
			if (y < mn1) { mn1 = y; }
			if (y > mx1) { mx1 = y; }
			if (z < mn2) { mn2 = z; }
			if (z > mx2) { mx2 = z; }
		}
		b->bMin[0] = mn0; b->bMin[1] = mn1; b->bMin[2] = mn2;
		b->bMax[0] = mx0; b->bMax[1] = mx1; b->bMax[2] = mx2;
		b->boundOff = off;
		b->boundStride = stride;
		b->hasBounds = true;
	}
	for (int k = 0; k < 3; k++) {
		outMin[k] = b->bMin[k];
		outMax[k] = b->bMax[k];
	}
	return true;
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
	uint16_t *mem = (uint16_t *)s3d_linear_alloc_buf(bytes);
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
	bool isSkybox;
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
	float projScale[2]; /* projTex: c92.xy scale applied to NDC xy before +0.5*w (default 0.5, 0.5) */
	float splatTile[2]; /* terrainSplat VPROG c92.xy UV tiling scales for layer0 and layer1/2 */
	float unpremulFloor; /* fc0.z-like alpha floor added by the shader before the divide */
	float zfadeBase[4];  /* CPU-evaluated sat(base.rgb/(base.a+k)), base.a */
	float zfadeTarget[4];
	float zfadeRange[2]; /* fcR.x (start), fcR.y (scale) */
	float tevColor[6][4]; /* constant leaves of a general TEV chain */
	bool depthMask;
	int8_t shadowRtt;   /* litShadowMap: RTT slot holding the shadow map (-1 none) */
	bool sh1Pass;       /* unified 1-pass non-bump lit + Unit 1 shadow receiver (skips Pass 2 mask) */
	S3DVProg *vprogShadow2; /* shadow mask pass (second PCF tap) */
	bool litEnv;        /* hardware fragment lighting path active for this draw */
	bool litBump;       /* hardware GPU_BUMP_AS_BUMP normal mapping active on Unit 1 */
	bool hasNormalUvOff; /* scrolling UV offset in normalUvOff applied to Unit 1 normal map */
	float normalUvOff[2];
	C3D_Tex *normalTex; /* Unit 1 tangent-space normal map when litBump is true */
	C3D_Tex *specTex;   /* Unit 2 hardware specularMap (TEX2 * FRAGMENT_SECONDARY_COLOR) */
	C3D_Tex *ambientTex; /* Unit 2 ambientTexture (BasicAmbientMethod, e.g. EarthNight) */
	C3D_Tex *probeTex;   /* Unit 0 LightProbe cubemap for hardware diffuse irradiance */
	float litMatColor[4]; /* solid material colour for untextured lit ColorMaterial */
	uint8_t litEnvLights;
	float litEnvDir[S3D_MAX_LIGHTS][4]; /* directional dir (w=0) or positional pos (w=1) */
	float litEnvCol[S3D_MAX_LIGHTS][4]; /* light diffuse colour */
	float litEnvSpec[S3D_MAX_LIGHTS][4]; /* light specular colour */
	bool litEnvPoint[S3D_MAX_LIGHTS];   /* true: positional PointLight with distance attenuation */
	float litEnvRadius[S3D_MAX_LIGHTS]; /* PointLight inner radius */
	float litEnvFallOff[S3D_MAX_LIGHTS]; /* PointLight outer fallOff (<= radius disables DA) */
	float litEnvGloss;     /* Phong shininess captured from AGAL pow exponent */
	uint8_t litDiffScale;  /* 1 or 2 (GPU_TEVSCALE_2 for overbright diffuse > 1.0) */
	uint8_t litSpecScale;  /* 1, 2, or 4 (GPU_TEVSCALE_2/4 for high specular > 1.0) */
	bool procTex;       /* untextured fs3 draw: sample the procedural noise texture (C3D_ProcTex) */
	bool procTex2;      /* dual-texture multiply albedo * untextured fs3 noise (C3D_ProcTex) */
	int8_t cubeRtt;     /* >=0: cube-map draw sampling S3DRttCube */
	bool cubeFlipY;     /* drawn into S3DRttCube face with S3D_VPROG_FLIPY */
	S3DVProg *vprogEnvBlend; /* pass 2 reflection vprog for Albedo + EnvMapMethod */
	C3D_Tex *envBlendTex;    /* pass 2 cubemap texture (Unit 0) */
	float envBlendAlpha;     /* EnvMapMethod blend alpha [0, 1] */
	float envAlbedoAlpha;    /* albedo alpha for translucent EnvMapMethod materials (default 1.0) */
	bool envReflectBump;     /* unified 1-pass CubeMap reflection + Unit 1 GPU_BUMP_AS_BUMP + LightEnv */
	bool fog;           /* this draw's shader had the FogMethod tail */
	float fogColor[4];  /* fc fog colour (rgb used) */
	float fogMin, fogInvRange;
	float vconst[S3D_MAX_CONST * 4]; /* kept last so draw recording only zeroes up to vconst */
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
	bool shadowValid; /* shadow map matches shadowSig and can skip redundant re-renders */
	bool eyeFixed;    /* per-frame: RTT already holds an app-rendered stereo eye (skip extra stereo shift) */
	bool cascadeAllHalf; /* all shadow depthPack draws in this RTT used half-size quadrant scissors */
	uint8_t cascadeQx, cascadeQy, cascadeMaxQ; /* quadrant (0/1, 0/1) of the outermost (max qy*2+qx) cascade */
	uint16_t cascadeDraws;
	bool prevCascadeActive; /* previous frame remapped this slot to full RTT; drop inner cascades early in s3d_hw_draw */
	uint8_t prevCascadeMaxQ;
	int prevCascadeW, prevCascadeH;
	uint64_t shadowSig;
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

static bool s3d_vprog_queued(const S3DVProg *p)
{
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->vprog == p || c->vprogShadow2 == p || c->vprogEnvBlend == p) {
			return true;
		}
	}
	return false;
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
	int allocSide = side > 128 ? 128 : side; /* 128x128 per cube face: 4x less PICA200 fillrate & VRAM on 400x240 */
	/* Reserve headroom for the second stereo target (512 KB) when choosing cube face resolution. */
	size_t needBytes = (size_t)allocSide * (size_t)allocSide * 26u + 512u * 1024u;
	if (allocSide > 64 && !Gpu3ds_vramRoom(needBytes)) {
		allocSide = 64;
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
static int s3dTargetW = 512, s3dTargetH = 256;
static bool s3dHas3dDepth, s3dHiResFailed;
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
	e->shadowValid = false;
	e->cascadeAllHalf = false;
	e->cascadeQx = 0;
	e->cascadeQy = 0;
	e->cascadeMaxQ = 0;
	e->cascadeDraws = 0;
	e->shadowSig = 0;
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
	if (e->shadow) {
		/* Shadow maps always need DEPTH16 and never need stencil. Try 512x512 RGBA8 + DEPTH16
		 * atomically first (evicting idle 2D VRAM textures via Gpu3ds_vramRoom); if either fails,
		 * fall back cleanly to 256x256 RGBA8 + DEPTH16 so a shadow map never runs without depth. */
		int trySide = (e->w >= 512 && e->h >= 512) ? 512 : side;
		for (int attempt = 0; attempt < 2; attempt++) {
			if (attempt == 1) {
				if (trySide <= 256) {
					break;
				}
				trySide = 256;
			}
			if (!Gpu3ds_vramRoom((size_t)trySide * (size_t)trySide * 4u)) {
				continue;
			}
			if (s3dGpuShadow) { /* (no depth buffer: the shadow unit compares with the map itself) */
				if (!C3D_TexInitShadow(&e->tex, (u16)trySide, (u16)trySide)) {
					continue;
				}
				C3D_TexSetFilter(&e->tex, GPU_LINEAR, GPU_LINEAR);
				C3D_TexSetWrap(&e->tex, GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
				e->tex.border = 0xFFFFFFFFu; /* beside the map there is light */
				e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, -1);
				if (e->rt != NULL) {
					e->texW = trySide;
					e->texH = trySide;
					pica_note("Stage3D PICA: shadow RTT slot %d active (%dx%d VRAM, shadow unit)", r, trySide, trySide);
					return true;
				}
				C3D_TexDelete(&e->tex);
				memset(&e->tex, 0, sizeof e->tex);
				continue;
			}
			if (!C3D_TexInitVRAM(&e->tex, (u16)trySide, (u16)trySide, GPU_RGBA8)) {
				continue;
			}
			if (!Gpu3ds_vramRoom((size_t)trySide * (size_t)trySide * 2u)) {
				C3D_TexDelete(&e->tex);
				memset(&e->tex, 0, sizeof e->tex);
				continue;
			}
			C3D_TexSetFilter(&e->tex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetWrap(&e->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
			e->rt = C3D_RenderTargetCreateFromTex(&e->tex, GPU_TEXFACE_2D, 0, GPU_RB_DEPTH16);
			if (e->rt != NULL) {
				e->texW = trySide;
				e->texH = trySide;
				e->depth = true;
				e->depthStencil = false;
				pica_note("Stage3D PICA: shadow RTT slot %d active (%dx%d VRAM, RGBA8 + DEPTH16)", r, trySide, trySide);
				return true;
			}
			C3D_TexDelete(&e->tex);
			memset(&e->tex, 0, sizeof e->tex);
		}
		e->allocFailed = true;
		pica_note("Stage3D PICA: not enough VRAM for shadow RTT slot %d (%dx%d + DEPTH16)", r, side, side);
		return false;
	}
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
	pica_note("Stage3D PICA: hardware RTT slot %d active (%dx%d VRAM)", r, side, side);
	return true;
}

/* a draw or a clear that uses the depth goes into slot r */
static bool s3d_rtt_enable_depth(int r)
{
	S3DRtt *e = &s3dRtts[r];
	if (!s3d_ensure_rtt_vram(r)) {
		return false;
	}
	if (e->depth || (e->shadow && s3dGpuShadow)) {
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

/* O(1) per-frame opaque-draw table used to drop redundant MultiPassMaterial additive light passes
 * at record time instead of scanning every prior command twice per stereo frame during replay. */
#define S3D_OPAQUE_CAP 1024
static void *s3dOpaqueVbo[S3D_OPAQUE_CAP];
static uint16_t *s3dOpaqueIbo[S3D_OPAQUE_CAP];
static int8_t s3dOpaqueRt[S3D_OPAQUE_CAP];
static uint32_t s3dOpaqueGen[S3D_OPAQUE_CAP];
static uint32_t s3dOpaqueEpoch = 1;

static uint32_t s3d_opaque_slot(int8_t rtIdx, const void *vbo0, const uint16_t *ibo)
{
	uintptr_t h = ((uintptr_t)vbo0 >> 4) * 2654435761u ^ ((uintptr_t)ibo >> 3) * 2246822519u ^ (uint32_t)(rtIdx + 2);
	return (uint32_t)(h & (S3D_OPAQUE_CAP - 1u));
}

static void s3d_opaque_reset(void)
{
	s3dOpaqueEpoch++;
	if (s3dOpaqueEpoch == 0) {
		memset(s3dOpaqueGen, 0, sizeof s3dOpaqueGen);
		s3dOpaqueEpoch = 1;
	}
}

static void s3d_opaque_mark(int8_t rtIdx, void *vbo0, uint16_t *ibo)
{
	if (vbo0 == NULL || ibo == NULL) {
		return;
	}
	uint32_t s = s3d_opaque_slot(rtIdx, vbo0, ibo);
	for (uint32_t k = 0; k < 16; k++) {
		uint32_t i = (s + k) & (S3D_OPAQUE_CAP - 1u);
		if (s3dOpaqueGen[i] != s3dOpaqueEpoch ||
			(s3dOpaqueRt[i] == rtIdx && s3dOpaqueVbo[i] == vbo0 && s3dOpaqueIbo[i] == ibo)) {
			s3dOpaqueGen[i] = s3dOpaqueEpoch;
			s3dOpaqueRt[i] = rtIdx;
			s3dOpaqueVbo[i] = vbo0;
			s3dOpaqueIbo[i] = ibo;
			return;
		}
	}
}

static bool s3d_opaque_seen(int8_t rtIdx, const void *vbo0, const uint16_t *ibo)
{
	if (vbo0 == NULL || ibo == NULL) {
		return false;
	}
	uint32_t s = s3d_opaque_slot(rtIdx, vbo0, ibo);
	for (uint32_t k = 0; k < 16; k++) {
		uint32_t i = (s + k) & (S3D_OPAQUE_CAP - 1u);
		if (s3dOpaqueGen[i] != s3dOpaqueEpoch) {
			return false;
		}
		if (s3dOpaqueRt[i] == rtIdx && s3dOpaqueVbo[i] == vbo0 && s3dOpaqueIbo[i] == ibo) {
			return true;
		}
	}
	return false;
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
	s3d_opaque_reset();
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (!c->isClear && c->blendDst == 0 && c->vbo[0] != NULL && c->ibo != NULL) {
			s3d_opaque_mark(c->rtIdx, c->vbo[0], c->ibo);
		}
	}
}

/* Back buffer logical size -> hardware viewport fitted inside the 512x256 VRAM target with the
 * same aspect ratio (at most 1:1). The composite maps that viewport back onto the back buffer's
 * rectangle on the stage, so configureBackBuffer(400x240) keeps 400x240 and e.g. 640x480 uses 320x240.
 * shown: how large a stage pixel is on the screen. The picture is drawn at the size it is shown at: 950x750 as
 * 324x256 and then shown at 304x240 made every line soft, and drew 14 % more pixels (Samorost 1, 2026-12-22) */
static bool s3dHeavyScene; /* true on high-poly scenes (>30k tris/eye): drop SSAA to native 400x240 */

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
	int maxW = s3dTarget[0] != NULL ? (int)s3dTargetTex[0].width : s3dTargetW;
	int maxH = s3dTarget[0] != NULL ? (int)s3dTargetTex[0].height : s3dTargetH;
	if (s3dHas3dDepth && !s3dHeavyScene) {
		/* Hardware SSAA for light/medium 3D depth-buffered scenes: up to 2x per axis inside the VRAM
		 * target (512x480 -> 400x240 = 2.56x SSAA in 2D; 512x256 -> 400x240 = 1.37x SSAA in Stereo).
		 * Heavy high-poly scenes (>30k tris/eye) and flat 2D scenes render at exact 1:1 native screen size. */
		int ssw = vw * 2;
		int ssh = vh * 2;
		if (ssw > maxW) {
			ssw = maxW;
		}
		if (ssh > maxH) {
			ssh = maxH;
		}
		vw = ssw;
		vh = ssh;
	} else if (vw > maxW || vh > maxH) {
		if ((int64_t)vw * maxH > (int64_t)vh * maxW) {
			vh = vh * maxW / vw;
			vw = maxW;
		} else {
			vw = vw * maxH / vh;
			vh = maxH;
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
	int tw = (eye == 1 && s3dTarget[0] != NULL) ? (int)s3dTargetTex[0].width : s3dTargetW;
	int th = (eye == 1 && s3dTarget[0] != NULL) ? (int)s3dTargetTex[0].height : s3dTargetH;
	size_t colorBytes = (size_t)tw * (size_t)th * 4u;
	if (eye == 1 && !Gpu3ds_vramRoom(colorBytes)) {
		s3dTargetFailed[1] = true;
		s3dRightEyeDone = true;
		Port_note("Stage3D PICA: not enough VRAM for second stereo target; sharing eye 0");
		return false;
	}
	/* VRAM color + shared DEPTH24_STENCIL8 (512x512 in 2D SSAA mode, 512x256 in Stereo mode; eye 1 allocated
	 * only when stereo is active and always shares eye 0's depth buffer). */
	if (!C3D_TexInitVRAM(&s3dTargetTex[eye], (u16)tw, (u16)th, GPU_RGBA8)) {
		if (eye == 0 && th > 256) {
			s3dTargetH = 256;
			s3dHiResFailed = true;
			th = 256;
			if (!C3D_TexInitVRAM(&s3dTargetTex[0], (u16)tw, (u16)th, GPU_RGBA8)) {
				s3dTargetFailed[0] = true;
				Port_note("Stage3D PICA: failed to allocate 512x256 VRAM texture");
				return false;
			}
		} else {
			s3dTargetFailed[eye] = true;
			pica_note("Stage3D PICA: failed to allocate %dx%d VRAM texture", tw, th);
			return false;
		}
	}
	C3D_TexSetFilter(&s3dTargetTex[eye], GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&s3dTargetTex[eye], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	if (eye == 0) {
		s3dTarget[0] = C3D_RenderTargetCreateFromTex(&s3dTargetTex[0], GPU_TEXFACE_2D, 0, GPU_RB_DEPTH24_STENCIL8);
		if (s3dTarget[0] == NULL && th > 256) {
			C3D_TexDelete(&s3dTargetTex[0]);
			memset(&s3dTargetTex[0], 0, sizeof s3dTargetTex[0]);
			s3dTargetH = 256;
			s3dHiResFailed = true;
			th = 256;
			if (C3D_TexInitVRAM(&s3dTargetTex[0], (u16)tw, (u16)th, GPU_RGBA8)) {
				C3D_TexSetFilter(&s3dTargetTex[0], GPU_LINEAR, GPU_LINEAR);
				C3D_TexSetWrap(&s3dTargetTex[0], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				s3dTarget[0] = C3D_RenderTargetCreateFromTex(&s3dTargetTex[0], GPU_TEXFACE_2D, 0, GPU_RB_DEPTH24_STENCIL8);
			}
		}
	} else {
		s3dTarget[1] = C3D_RenderTargetCreateFromTex(&s3dTargetTex[1], GPU_TEXFACE_2D, 0, -1);
		if (s3dTarget[1] != NULL) {
			C3D_FrameBufDepth(&s3dTarget[1]->frameBuf, s3dTarget[0]->frameBuf.depthBuf, GPU_RB_DEPTH24_STENCIL8);
		}
	}
	if (s3dTarget[eye] == NULL) {
		C3D_TexDelete(&s3dTargetTex[eye]);
		memset(&s3dTargetTex[eye], 0, sizeof s3dTargetTex[eye]);
		s3dTargetFailed[eye] = true;
		Port_note("Stage3D PICA: failed to allocate VRAM depth render target");
		return false;
	}
	if (eye == 0) {
		s3dTargetW = tw;
		s3dTargetH = th;
		s3d_update_backbuffer(w, h, Port_sceneScale);
		Stereo_wanted = true;
		pica_note("Stage3D PICA: hardware 3D target active (%dx%d VRAM + DEPTH24_STENCIL8, stereo ready, built " __DATE__ " " __TIME__ ")", tw, th);
	} else {
		s3dRightEyeDone = true;
		pica_note("Stage3D PICA: right-eye stereo VRAM target active (%dx%d)", tw, th);
	}
	return true;
}

/* Between-frame resize (called from Gpu3ds_prepare, strictly outside C3D_FrameBegin):
 * switches between 512x512 (2.56x SSAA in 2D mode) and 512x256 (1.37x SSAA in Stereo / lower-3D mode). */
static void s3d_prepare_targets(void)
{
	if (s3dTarget[0] == NULL) {
		return;
	}
	bool stereoWant = Port_stereo && Stereo_maxShift > 0 && Port_stage3dShape() == NULL;
	bool lower3dWant = Port_lowerStageW > 0.0f && Port_lowerStageH > 0.0f && !Port_lowerStageSkip3d;
	int wantH = (!stereoWant && !lower3dWant && s3dHas3dDepth && !s3dHeavyScene && !s3dHiResFailed) ? 512 : 256;
	if (wantH == s3dTargetH) {
		return;
	}
	if (wantH == 512) {
		size_t currentBytes = (size_t)s3dTargetW * (size_t)s3dTargetH * 8u +
			(s3dTarget[1] != NULL ? (size_t)s3dTargetW * (size_t)s3dTargetH * 4u : 0u);
		if (vramSpaceFree() + currentBytes < 2560u * 1024u) {
			return;
		}
	}
	for (int e = 1; e >= 0; e--) {
		if (s3dTarget[e] != NULL) {
			if (e == 1) {
				s3dTarget[1]->frameBuf.depthBuf = NULL;
			}
			C3D_RenderTargetDelete(s3dTarget[e]);
			C3D_TexDelete(&s3dTargetTex[e]);
			s3dTarget[e] = NULL;
			memset(&s3dTargetTex[e], 0, sizeof s3dTargetTex[e]);
		}
		s3dTargetFailed[e] = false;
	}
	s3dTargetW = 512;
	s3dTargetH = wantH;
	s3d_ensure_target_eye(0, s3dBackW > 0 ? s3dBackW : 400, s3dBackH > 0 ? s3dBackH : 240);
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
	if (s3d_find_rtt((uintptr_t)target) >= 0) {
		return true;
	}
	if (s3dBackKey != 0 && (uintptr_t)target == s3dBackKey) {
		return false;
	}
	/* A reconfigured Stage3D back buffer (Context3D.configureBackBuffer) is opaque and matches
	 * the stage dimensions (Gpu_screen), whereas opaque RenderTexture targets (e.g. Away3D
	 * shadow maps) have different dimensions. */
	if (Gpu_screen != NULL &&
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
			if (!s3dRtts[r].shadow && (mask & AGAL_CLEAR_STENCIL) != 0 && !s3d_rtt_enable_stencil(r)) {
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
	} else if ((mask & AGAL_CLEAR_COLOR) != 0) {
		s3dRtts[rtIdx].cascadeDraws = 0;
		s3dRtts[rtIdx].cascadeMaxQ = 0;
		s3dRtts[rtIdx].cascadeAllHalf = true;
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
	if (!s3d_compile_vsh(patched, src->byteLen, 0, S3D_VPROG_SKYBOX, &skyProg)) {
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
		enum { SKY_SUB = 4, SKY_VERTS = 12 * SKY_SUB * SKY_SUB * 3 };
		if (skyVbo == NULL) {
			skyVbo = linearAlloc((size_t)SKY_VERTS * 5u * sizeof(float));
			skyIbo = linearAlloc((size_t)SKY_VERTS * sizeof(uint16_t));
			if (skyVbo == NULL || skyIbo == NULL) {
				return false;
			}
			for (int i = 0; i < SKY_VERTS; i++) {
				skyIbo[i] = (uint16_t)i;
			}
			GSPGPU_FlushDataCache(skyIbo, (size_t)SKY_VERTS * sizeof(uint16_t));
		}
		/* Subdivide each skybox triangle into SKY_SUB x SKY_SUB sub-triangles so huge cube faces
		 * crossing w = 0 never overflow real PICA200's fixed-point rasterizer guard band at corners. */
		int at = 0;
		const float invN = 1.0f / (float)SKY_SUB;
		for (int f = 0; f < 6; f++) {
			skyFaceOff[f] = at;
			for (int tv = 0; tv + 2 < cnt[f]; tv += 3) {
				const float *a = &faceVerts[f][tv * 5];
				const float *b = &faceVerts[f][(tv + 1) * 5];
				const float *cv = &faceVerts[f][(tv + 2) * 5];
				for (int i = 0; i < SKY_SUB; i++) {
					for (int j = 0; j < SKY_SUB - i; j++) {
						const int pts[6][2] = {
							{i, j}, {i + 1, j}, {i, j + 1},
							{i + 1, j}, {i + 1, j + 1}, {i, j + 1}
						};
						int nEmit = (i + j + 1 < SKY_SUB) ? 6 : 3;
						for (int p = 0; p < nEmit; p++) {
							float u1 = (float)pts[p][0] * invN;
							float u2 = (float)pts[p][1] * invN;
							float u0 = 1.0f - u1 - u2;
							float *dst = &skyVbo[at * 5];
							for (int k = 0; k < 5; k++) {
								dst[k] = u0 * a[k] + u1 * b[k] + u2 * cv[k];
							}
							at++;
						}
					}
				}
			}
			skyFaceCnt[f] = at - skyFaceOff[f];
		}
		GSPGPU_FlushDataCache(skyVbo, (size_t)SKY_VERTS * 5u * sizeof(float));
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
		c->isSkybox = true;
		c->rtIdx = -1;
		c->rttTex[0] = -1;
		c->rttTex[1] = -1;
		c->shadowRtt = -1;
		c->cubeRtt = -1;
		c->vprog = vp2d;
		s3d_cmd_fill_stencil(c);
		c->tex = tex;
		c->fplan.hasTex = true;
		c->fplan.sampFlags = (1u << 28); /* GPU_LINEAR, GPU_CLAMP_TO_EDGE */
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

#define S3D_FPLAN_CAP 128
static S3DFPlanCache s3dFPlanCache[S3D_FPLAN_CAP];

static void s3d_get_fplan(As3Bytes *bytes, S3DFragPlan *out)
{
	if (bytes == NULL || bytes->data == NULL || bytes->length < 7) {
		memset(out, 0, sizeof *out);
		return;
	}
	uint64_t h = s3d_bytes_hash_cached(bytes);
	int base = (int)(h & (S3D_FPLAN_CAP - 1u));
	int empty = -1;
	for (int k = 0; k < 4; k++) {
		int idx = (base + k) & (S3D_FPLAN_CAP - 1);
		S3DFPlanCache *ce = &s3dFPlanCache[idx];
		if (ce->used && ce->hash == h && ce->byteLen == (int)bytes->length) {
			*out = ce->plan;
			return;
		}
		if (!ce->used && empty < 0) {
			empty = idx;
		}
	}
	s3d_analyze_fsh(bytes, out);
	int slot = empty >= 0 ? empty : base;
	S3DFPlanCache *ce = &s3dFPlanCache[slot];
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

static S3DVProg *s3d_get_skin_lit_vprog(bool withWorldPos)
{
	static S3DVProg skinLitProg[2];
	int idx = withWorldPos ? 1 : 0;
	if (skinLitProg[idx].used) {
		return skinLitProg[idx].valid ? &skinLitProg[idx] : NULL;
	}
	/* AGAL v1: m44 op, va0, vc0 ; mov v0, va1 ; mov v1, va2 [; mov v2, va3] */
	static const uint8_t bc3[79] = {
		0xA0, 0x01, 0x00, 0x00, 0x00, 0xA1, 0x00,
		0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x03,
		0x00, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0xE4, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x04,
		0x01, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0F, 0x04,
		0x02, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	static const uint8_t bc4[103] = {
		0xA0, 0x01, 0x00, 0x00, 0x00, 0xA1, 0x00,
		0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x03,
		0x00, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0xE4, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x04,
		0x01, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0F, 0x04,
		0x02, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x0F, 0x04,
		0x03, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	memset(&skinLitProg[idx], 0, sizeof skinLitProg[idx]);
	skinLitProg[idx].used = true;
	uint64_t fl = S3D_VPROG_LIGHTENV | (1ULL << 17) |
		(withWorldPos ? (S3D_VPROG_VIEWVARY | (2ULL << 22) | S3D_VPROG_POINTPOS) : 0ULL);
	skinLitProg[idx].valid = s3d_compile_vsh(withWorldPos ? bc4 : bc3, withWorldPos ? (int)sizeof bc4 : (int)sizeof bc3,
		0, fl, &skinLitProg[idx]);
	return skinLitProg[idx].valid ? &skinLitProg[idx] : NULL;
}

static S3DVProg *s3d_get_skin_depth_vprog(void)
{
	static S3DVProg skinDepthProg;
	if (skinDepthProg.used) {
		return skinDepthProg.valid ? &skinDepthProg : NULL;
	}
	/* AGAL v1: m44 vt0, va0, vc0 ; mov op, vt0 ; mov v0, vt0 */
	static const uint8_t bc[79] = {
		0xA0, 0x01, 0x00, 0x00, 0x00, 0xA1, 0x00,
		0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x02,
		0x00, 0x00, 0x00, 0xE4, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0xE4, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x03,
		0x00, 0x00, 0x00, 0xE4, 0x02, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x04,
		0x00, 0x00, 0x00, 0xE4, 0x02, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	memset(&skinDepthProg, 0, sizeof skinDepthProg);
	skinDepthProg.used = true;
	skinDepthProg.valid = s3d_compile_vsh(bc, (int)sizeof bc, 0, S3D_VPROG_DEPTHPACK, &skinDepthProg);
	return skinDepthProg.valid ? &skinDepthProg : NULL;
}

static bool s3d_populate_lit_env(S3DCmd *c, As3List *fragmentConstants, As3List *textures, const float *camPos, bool allowPoint,
	bool wantBump, C3D_Tex *bumpNormalTex)
{
	int nlit = (int)c->fplan.litEnvLights;
	if (nlit < 1 || fragmentConstants == NULL) {
		return false;
	}
	if (nlit > S3D_MAX_LIGHTS) {
		nlit = S3D_MAX_LIGHTS;
	}
	bool tanLights = c->fplan.litTangentLights && c->vprog != NULL &&
		(((c->vprog->flags & S3D_VPROG_TANLIT) != 0) ||
		 (c->fplan.litLightVary[0] < 8 && c->vprog->tanLightConst[c->fplan.litLightVary[0]] < c->vconstCount));
	const float *tanCam = (tanLights && (c->vprog->flags & S3D_VPROG_TANLIT) != 0 && c->vprog->tanCamConst < c->vconstCount) ?
		&c->vconst[(int)c->vprog->tanCamConst * 4] : camPos;
	bool anyLight = false;
	for (int i = 0; i < nlit; i++) {
		int ca = (int)c->fplan.litDiffuseReg[i] * 4;
		if (ca < 0 || ca + 2 >= 64 * 4 || ca + 2 >= (int)fragmentConstants->length) {
			return false;
		}
		bool isPt = false;
		if (tanLights) {
			uint8_t lv = c->fplan.litLightVary[i];
			if (lv >= 8) {
				return false;
			}
			uint8_t vcReg = c->vprog->tanLightConst[lv];
			if (vcReg >= c->vconstCount) {
				return false;
			}
			for (int k = 0; k < 3; k++) {
				c->litEnvDir[i][k] = c->vconst[(int)vcReg * 4 + k];
			}
			isPt = c->vprog->tanLightIsPos[lv] || c->fplan.litIsPoint[i];
		} else {
			int da = (int)c->fplan.litDirReg[i] * 4;
			if (da < 0 || da + 2 >= 64 * 4 || da + 2 >= (int)fragmentConstants->length) {
				return false;
			}
			for (int k = 0; k < 3; k++) {
				c->litEnvDir[i][k] = s3d_list_f(fragmentConstants, (uint32_t)(da + k));
			}
			isPt = allowPoint && c->fplan.litIsPoint[i];
		}
		for (int k = 0; k < 3; k++) {
			c->litEnvCol[i][k] = s3d_list_f(fragmentConstants, (uint32_t)(ca + k));
		}
		c->litEnvCol[i][3] = 1.0f;
		c->litEnvPoint[i] = false;
		c->litEnvRadius[i] = 0.0f;
		c->litEnvFallOff[i] = 0.0f;
		if (isPt) {
			const float *refCam = tanLights ? tanCam : camPos;
			if (refCam != NULL) {
				for (int k = 0; k < 3; k++) {
					c->litEnvDir[i][k] -= refCam[k];
				}
			}
			c->litEnvDir[i][3] = 1.0f;
			c->litEnvPoint[i] = true;
			float r2 = (ca + 3 < (int)fragmentConstants->length) ? s3d_list_f(fragmentConstants, (uint32_t)(ca + 3)) : 0.0f;
			float invSpan2 = 0.0f;
			if (c->fplan.litAttnSpecReg[i] != 0xFFu) {
				int sa = (int)c->fplan.litAttnSpecReg[i] * 4 + 3;
				if (sa >= 0 && sa < 64 * 4 && sa < (int)fragmentConstants->length) {
					invSpan2 = s3d_list_f(fragmentConstants, (uint32_t)sa);
				}
			}
			if (invSpan2 > 1e-12f && r2 >= 0.0f) {
				float rad = r2 > 0.0f ? sqrtf(r2) : 0.0f;
				float fo = sqrtf(r2 + 1.0f / invSpan2);
				if (fo > rad + 1e-3f && fo < 1e7f) {
					c->litEnvRadius[i] = rad;
					c->litEnvFallOff[i] = fo;
				}
			}
			anyLight = true;
		} else {
			c->litEnvDir[i][3] = 0.0f;
			float dx = c->litEnvDir[i][0], dy = c->litEnvDir[i][1], dz = c->litEnvDir[i][2];
			float d2 = dx * dx + dy * dy + dz * dz;
			if (d2 > 1e-8f) {
				float invD = 1.0f / sqrtf(d2);
				c->litEnvDir[i][0] *= invD;
				c->litEnvDir[i][1] *= invD;
				c->litEnvDir[i][2] *= invD;
				anyLight = true;
			}
		}
	}
	if (!anyLight || (c->vprog != NULL && !c->vprog->hasLitEnv)) {
		return false;
	}
	c->litEnv = true;
	c->litEnvLights = (uint8_t)nlit;
	if (wantBump && bumpNormalTex != NULL && c->vprog != NULL && c->vprog->hasBump) {
		c->litBump = true;
		c->normalTex = bumpNormalTex;
	}
	float maxDiff = 0.0f;
	for (int i = 0; i < nlit; i++) {
		for (int k = 0; k < 3; k++) {
			if (c->litEnvCol[i][k] > maxDiff) {
				maxDiff = c->litEnvCol[i][k];
			}
		}
	}
	c->litDiffScale = (maxDiff > 1.3f) ? 2u : 1u;
	if (c->litDiffScale > 1u) {
		float invD = 1.0f / (float)c->litDiffScale;
		for (int i = 0; i < nlit; i++) {
			for (int k = 0; k < 3; k++) {
				c->litEnvCol[i][k] *= invD;
			}
		}
	}
	float specMapR = 1.0f;
	float specMapG = 1.0f;
	if (c->fplan.litSpecMapSampler >= 0 && textures != NULL && (int)c->fplan.litSpecMapSampler < (int)textures->length) {
		BitmapData *sbd = any_to_obj(List_get(textures, c->fplan.litSpecMapSampler));
		if (sbd != NULL) {
			if (sbd->solid) {
				specMapR = (float)((sbd->solidColor >> 16) & 0xFFu) / 255.0f;
				specMapG = (float)((sbd->solidColor >> 8) & 0xFFu) / 255.0f;
			} else {
				typedef struct { uintptr_t key; void *px; int w, h; float r, g; } S3DSpecAvg;
				static AS3_PLAIN S3DSpecAvg specAvgCache[32];
				static int specAvgNext;
				uintptr_t skey = (uintptr_t)sbd;
				bool hit = false;
				for (int ci = 0; ci < 32; ci++) {
					if (specAvgCache[ci].key == skey && specAvgCache[ci].px == sbd->pixels &&
						specAvgCache[ci].w == sbd->width && specAvgCache[ci].h == sbd->height) {
						specMapR = specAvgCache[ci].r;
						specMapG = specAvgCache[ci].g;
						hit = true;
						break;
					}
				}
				if (!hit) {
					BitmapData_pixelsNow(sbd);
					if (sbd->pixels != NULL && sbd->width > 0 && sbd->height > 0) {
						uint32_t sumR = 0, sumG = 0;
						for (int gy = 0; gy < 4; gy++) {
							int py = ((gy * 2 + 1) * sbd->height) / 8;
							for (int gx = 0; gx < 4; gx++) {
								int px = ((gx * 2 + 1) * sbd->width) / 8;
								uint32_t spx = sbd->pixels[py * sbd->width + px];
								sumR += (spx >> 16) & 0xFFu;
								sumG += (spx >> 8) & 0xFFu;
							}
						}
						specMapR = (float)sumR / (16.0f * 255.0f);
						specMapG = (float)sumG / (16.0f * 255.0f);
					}
					int dst = specAvgNext++ & 31;
					specAvgCache[dst].key = skey;
					specAvgCache[dst].px = sbd->pixels;
					specAvgCache[dst].w = sbd->width;
					specAvgCache[dst].h = sbd->height;
					specAvgCache[dst].r = specMapR;
					specAvgCache[dst].g = specMapG;
				}
			}
			if (specMapR < 0.08f) {
				specMapR = 0.08f;
			}
			if (specMapG < 0.1f) {
				specMapG = 0.1f;
			}
		}
	}
	if (c->specTex != NULL) {
		/* Hardware TEV modulates FRAGMENT_SECONDARY_COLOR by Unit 2 specularMap per pixel. */
		specMapR = 1.0f;
	}
	float matSpec[3] = {specMapR, specMapR, specMapR};
	if (c->fplan.litSpecMatReg != 0xFFu) {
		int ma = (int)c->fplan.litSpecMatReg * 4;
		if (ma >= 0 && ma + 2 < 64 * 4 && ma + 2 < (int)fragmentConstants->length) {
			for (int k = 0; k < 3; k++) {
				float mv = s3d_list_f(fragmentConstants, (uint32_t)(ma + k)) * specMapR;
				matSpec[k] = mv < 0.0f ? 0.0f : mv;
			}
		}
	}
	float rawSpec[S3D_MAX_LIGHTS][3];
	float maxSpec = 0.0f;
	for (int i = 0; i < nlit; i++) {
		int sa = -1;
		if (c->fplan.litIsPoint[i] && c->fplan.litAttnSpecReg[i] != 0xFFu) {
			sa = (int)c->fplan.litAttnSpecReg[i] * 4;
		} else {
			int sIdx = i < (int)c->fplan.litSpecCount ? i : ((int)c->fplan.litSpecCount > 0 ? 0 : -1);
			if (sIdx >= 0) {
				sa = (int)c->fplan.litSpecReg[sIdx] * 4;
			}
		}
		if (sa >= 0 && sa + 2 < 64 * 4 && sa + 2 < (int)fragmentConstants->length) {
			for (int k = 0; k < 3; k++) {
				float sv = s3d_list_f(fragmentConstants, (uint32_t)(sa + k)) * matSpec[k];
				if (sv < 0.0f) {
					sv = 0.0f;
				}
				rawSpec[i][k] = sv;
				if (sv > maxSpec) {
					maxSpec = sv;
				}
			}
		} else {
			rawSpec[i][0] = rawSpec[i][1] = rawSpec[i][2] = 0.0f;
		}
	}
	uint8_t spScale = maxSpec > 2.2f ? 4u : maxSpec > 1.2f ? 2u : 1u;
	c->litSpecScale = spScale;
	float invSp = 1.0f / (float)spScale;
	for (int i = 0; i < nlit; i++) {
		for (int k = 0; k < 3; k++) {
			float sv = rawSpec[i][k] * invSp;
			c->litEnvSpec[i][k] = sv < 0.0f ? 0.0f : sv > 1.0f ? 1.0f : sv;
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
	if (c->fplan.litSpecMapSampler >= 0) {
		gl *= specMapG;
		if (gl < 2.0f) {
			gl = 2.0f;
		}
	}
	c->litEnvGloss = gl;
	return true;
}

static void s3d_fill_lit_consts(S3DCmd *c, As3List *fragmentConstants)
{
	float light[3] = {0.0f, 0.0f, 0.0f};
	float spec[3] = {0.0f, 0.0f, 0.0f};
	if (c->fplan.litAmbientReg == 0xFFu) {
		if (c->blendDst == 1) {
			/* Additive MultiPassMaterial secondary pass has no ambient term. */
			light[0] = 0.0f;
			light[1] = 0.0f;
			light[2] = 0.0f;
		} else {
			light[0] = 0.05f;
			light[1] = 0.06f;
			light[2] = 0.12f;
		}
	} else {
		int ambAt = (int)c->fplan.litAmbientReg * 4;
		if (ambAt >= 0 && ambAt + 2 < 64 * 4) {
			for (int k = 0; k < 3; k++) {
				light[k] = s3d_list_f(fragmentConstants, (uint32_t)(ambAt + k));
			}
		}
	}
	if (c->fplan.litProbeDiffuse) {
		/* LightProbe diffuse cubemaps supply warm hemispherical fill on top of ambient. */
		light[0] += 0.52f;
		light[1] += 0.48f;
		light[2] += 0.44f;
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
	float ambScale = (c->litEnv && c->litDiffScale > 1u) ? (1.0f / (float)c->litDiffScale) : 1.0f;
	for (int k = 0; k < 3; k++) {
		float lk = light[k] * ambScale;
		c->fconst0[k] = lk < 0.0f ? 0.0f : lk > 1.0f ? 1.0f : lk;
		c->fconst1[k] = spec[k] < 0.0f ? 0.0f : spec[k] > 1.0f ? 1.0f : spec[k];
	}
	c->fconst0[3] = 1.0f;
	c->fconst1[3] = 0.0f;
}

/* Room for the vertices of a mesh whose joints are worked out here, until its draw is over: the frame's queue is drawn at its end,
   and the GPU still reads the last frame's while this one is made. With a fixed ring of 8 the ninth mesh in two frames was drawn
   with the vertices of another. */
#define S3D_SKIN_BUFS 32 /* kept from frame to frame; more of them at once: from linear memory and back */
static float *s3d_skin_room(int floats)
{
	static struct { float *mem; int room; uint32_t at; } kept[S3D_SKIN_BUFS];
	const int room = floats < 8192 ? 8192 : floats;
	int pick = -1;
	for (int i = 0; i < S3D_SKIN_BUFS; i++) {
		if (kept[i].mem != NULL && renderFrame - kept[i].at < 2u) {
			continue;
		}
		if (kept[i].room >= floats) {
			pick = i;
			break;
		}
		if (pick < 0) {
			pick = i;
		}
	}
	if (pick < 0) {
		float *once = linearAlloc((size_t)room * sizeof(float));
		s3d_retire(once);
		return once;
	}
	if (kept[pick].room < floats) {
		linearFree(kept[pick].mem);
		kept[pick].mem = linearAlloc((size_t)room * sizeof(float));
		kept[pick].room = kept[pick].mem != NULL ? room : 0;
	}
	kept[pick].at = renderFrame;
	return kept[pick].mem;
}

static bool s3d_try_skin_draw(S3DVProg *vp, int8_t rtIdx, const S3DFragPlan *prePlan,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures,
	uint16_t *ibo, int idxCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight)
{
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
	void *normList = (rtIdx < 0 && prePlan->litApprox && prePlan->litEnvLights >= 1 && vp->skinNormAttr != 0xFF) ?
		any_to_obj(List_get(attributeBuffers, vp->skinNormAttr)) : NULL;
	int normOff = (normList != NULL) ? (int)any_to_num(List_get(attributeOffsets, vp->skinNormAttr)) : 0;
	int normStride = (normList != NULL) ? (int)any_to_num(List_get(attributeStrides, vp->skinNormAttr)) : 0;
	bool skinLit = (normList != NULL && normStride >= 3 && fragmentConstants != NULL);
	bool skinHasPoint = false;
	if (skinLit) {
		for (int li = 0; li < (int)prePlan->litEnvLights && li < S3D_MAX_LIGHTS; li++) {
			if (prePlan->litIsPoint[li]) {
				skinHasPoint = true;
				break;
			}
		}
	}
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
	size_t sb = 0;
	const float *posF = (s3d_buf_is_bytes(posList) && ((As3Bytes *)posList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)posList)->data : NULL;
	if (posF == NULL && s3d_buf_is_bytes(posList)) {
		posF = (const float *)s3d_get_vbo(posList, &sb);
	}
	const float *idxF = (s3d_buf_is_bytes(idxList) && ((As3Bytes *)idxList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)idxList)->data : NULL;
	if (idxF == NULL && s3d_buf_is_bytes(idxList)) {
		idxF = (const float *)s3d_get_vbo(idxList, &sb);
	}
	const float *wgtF = (s3d_buf_is_bytes(wgtList) && ((As3Bytes *)wgtList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)wgtList)->data : NULL;
	if (wgtF == NULL && s3d_buf_is_bytes(wgtList)) {
		wgtF = (const float *)s3d_get_vbo(wgtList, &sb);
	}
	const float *uvF = (uvList != NULL && s3d_buf_is_bytes(uvList) && ((As3Bytes *)uvList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)uvList)->data : NULL;
	if (uvF == NULL && uvList != NULL && s3d_buf_is_bytes(uvList)) {
		uvF = (const float *)s3d_get_vbo(uvList, &sb);
	}
	const float *normF = (skinLit && s3d_buf_is_bytes(normList) && ((As3Bytes *)normList)->pages == NULL) ? (const float *)(const void *)((As3Bytes *)normList)->data : NULL;
	if (normF == NULL && skinLit && s3d_buf_is_bytes(normList)) {
		normF = (const float *)s3d_get_vbo(normList, &sb);
	}
	const double *idxD = (!s3d_buf_is_bytes(idxList) && ((As3List *)idxList)->compact == 2) ? (const double *)(const void *)((As3List *)idxList)->items : NULL;
	const double *wgtD = (!s3d_buf_is_bytes(wgtList) && ((As3List *)wgtList)->compact == 2) ? (const double *)(const void *)((As3List *)wgtList)->items : NULL;
	const double *posD = (!s3d_buf_is_bytes(posList) && ((As3List *)posList)->compact == 2) ? (const double *)(const void *)((As3List *)posList)->items : NULL;
	const double *uvD = (uvList != NULL && !s3d_buf_is_bytes(uvList) && ((As3List *)uvList)->compact == 2) ? (const double *)(const void *)((As3List *)uvList)->items : NULL;
	const double *normD = (skinLit && !s3d_buf_is_bytes(normList) && ((As3List *)normList)->compact == 2) ? (const double *)(const void *)((As3List *)normList)->items : NULL;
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
	S3DVProg *vpSkin = prePlan->depthPack ? s3d_get_skin_depth_vprog() :
		(skinLit ? s3d_get_skin_lit_vprog(skinHasPoint) : s3d_get_skin_vprog());
	if (vpSkin == NULL) {
		skinLit = false;
		skinHasPoint = false;
		vpSkin = s3d_get_skin_vprog();
	}
	if (vpSkin == NULL || !s3d_cmd_reserve(rtIdx >= 0 ? 32 : 1)) {
		return false;
	}
	const int vFloats = skinLit ? (skinHasPoint ? 11 : 8) : 5, need = numVerts * vFloats;
	float *out = s3d_skin_room(need);
	if (out == NULL) {
		return false;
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
	const float *nMat = NULL;
	if (skinLit) {
		uint8_t nBase = vp->skinNormMatBase != 0xFF ? vp->skinNormMatBase : vp->skinModelBase;
		if (nBase != 0xFF && (int)nBase * 4 + 12 <= copyN) {
			nMat = &vcAll[(int)nBase * 4];
		}
	}
	const float *wMat = (skinHasPoint && vp->skinModelBase != 0xFF && (int)vp->skinModelBase * 4 + 16 <= copyN) ?
		&vcAll[(int)vp->skinModelBase * 4] : NULL;
	const float *skinCam = (skinHasPoint && vp->camPosConst != 0xFF && (int)vp->camPosConst * 4 + 3 <= copyN) ?
		&vcAll[(int)vp->camPosConst * 4] : NULL;
	int maxReg = copyN / 4;
	if (posF != NULL && idxF != NULL && wgtF != NULL && (!skinLit || normF != NULL)) {
		const float *pPtr = posF + posOff;
		const float *iPtr = idxF + idxOff;
		const float *wPtr = wgtF + wgtOff;
		const float *uPtr = (uvF != NULL && uvStride >= 2) ? (uvF + uvOff) : NULL;
		const float *nPtr = skinLit ? (normF + normOff) : NULL;
		float *dst = out;
		for (int v = 0; v < numVerts; v++) {
			float px = pPtr[0], py = pPtr[1], pz = pPtr[2];
			float sx = 0.0f, sy = 0.0f, sz = 0.0f;
			float snx = 0.0f, sny = 0.0f, snz = 0.0f;
			float nx = skinLit ? nPtr[0] : 0.0f;
			float ny = skinLit ? nPtr[1] : 0.0f;
			float nz = skinLit ? nPtr[2] : 0.0f;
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
				if (skinLit) {
					snx += w * (m0[0] * nx + m0[1] * ny + m0[2] * nz);
					sny += w * (m0[4] * nx + m0[5] * ny + m0[6] * nz);
					snz += w * (m0[8] * nx + m0[9] * ny + m0[10] * nz);
				}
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
			if (skinLit) {
				if (nMat != NULL) {
					dst[5] = nMat[0] * snx + nMat[1] * sny + nMat[2] * snz;
					dst[6] = nMat[4] * snx + nMat[5] * sny + nMat[6] * snz;
					dst[7] = nMat[8] * snx + nMat[9] * sny + nMat[10] * snz;
				} else {
					dst[5] = snx;
					dst[6] = sny;
					dst[7] = snz;
				}
				if (skinHasPoint) {
					float wx, wy, wz;
					if (wMat != NULL) {
						wx = wMat[0] * sx + wMat[1] * sy + wMat[2] * sz + wMat[3];
						wy = wMat[4] * sx + wMat[5] * sy + wMat[6] * sz + wMat[7];
						wz = wMat[8] * sx + wMat[9] * sy + wMat[10] * sz + wMat[11];
					} else {
						wx = sx;
						wy = sy;
						wz = sz;
					}
					if (skinCam != NULL) {
						dst[8] = wx - skinCam[0];
						dst[9] = wy - skinCam[1];
						dst[10] = wz - skinCam[2];
					} else {
						dst[8] = wx;
						dst[9] = wy;
						dst[10] = wz;
					}
				}
				nPtr += normStride;
			}
			pPtr += posStride;
			iPtr += idxStride;
			wPtr += wgtStride;
			dst += vFloats;
		}
	} else if (posD != NULL && idxD != NULL && wgtD != NULL && (!skinLit || normD != NULL)) {
		const double *pPtr = posD + posOff;
		const double *iPtr = idxD + idxOff;
		const double *wPtr = wgtD + wgtOff;
		const double *uPtr = (uvD != NULL && uvStride >= 2) ? (uvD + uvOff) : NULL;
		const double *nPtr = skinLit ? (normD + normOff) : NULL;
		float *dst = out;
		for (int v = 0; v < numVerts; v++) {
			float px = (float)pPtr[0], py = (float)pPtr[1], pz = (float)pPtr[2];
			float sx = 0.0f, sy = 0.0f, sz = 0.0f;
			float snx = 0.0f, sny = 0.0f, snz = 0.0f;
			float nx = skinLit ? (float)nPtr[0] : 0.0f;
			float ny = skinLit ? (float)nPtr[1] : 0.0f;
			float nz = skinLit ? (float)nPtr[2] : 0.0f;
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
				if (skinLit) {
					snx += w * (m0[0] * nx + m0[1] * ny + m0[2] * nz);
					sny += w * (m0[4] * nx + m0[5] * ny + m0[6] * nz);
					snz += w * (m0[8] * nx + m0[9] * ny + m0[10] * nz);
				}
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
			if (skinLit) {
				if (nMat != NULL) {
					dst[5] = nMat[0] * snx + nMat[1] * sny + nMat[2] * snz;
					dst[6] = nMat[4] * snx + nMat[5] * sny + nMat[6] * snz;
					dst[7] = nMat[8] * snx + nMat[9] * sny + nMat[10] * snz;
				} else {
					dst[5] = snx;
					dst[6] = sny;
					dst[7] = snz;
				}
				if (skinHasPoint) {
					float wx, wy, wz;
					if (wMat != NULL) {
						wx = wMat[0] * sx + wMat[1] * sy + wMat[2] * sz + wMat[3];
						wy = wMat[4] * sx + wMat[5] * sy + wMat[6] * sz + wMat[7];
						wz = wMat[8] * sx + wMat[9] * sy + wMat[10] * sz + wMat[11];
					} else {
						wx = sx;
						wy = sy;
						wz = sz;
					}
					if (skinCam != NULL) {
						dst[8] = wx - skinCam[0];
						dst[9] = wy - skinCam[1];
						dst[10] = wz - skinCam[2];
					} else {
						dst[8] = wx;
						dst[9] = wy;
						dst[10] = wz;
					}
				}
				nPtr += normStride;
			}
			pPtr += posStride;
			iPtr += idxStride;
			wPtr += wgtStride;
			dst += vFloats;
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
			float snx = 0.0f, sny = 0.0f, snz = 0.0f;
			float nx = 0.0f, ny = 0.0f, nz = 0.0f;
			if (skinLit) {
				int nb = normOff + v * normStride;
				nx = s3d_buf_f(normList, (uint32_t)(nb + 0));
				ny = s3d_buf_f(normList, (uint32_t)(nb + 1));
				nz = s3d_buf_f(normList, (uint32_t)(nb + 2));
			}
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
				if (skinLit) {
					snx += w * (m0[0] * nx + m0[1] * ny + m0[2] * nz);
					sny += w * (m0[4] * nx + m0[5] * ny + m0[6] * nz);
					snz += w * (m0[8] * nx + m0[9] * ny + m0[10] * nz);
				}
			}
			int ob = v * vFloats;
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
			if (skinLit) {
				if (nMat != NULL) {
					out[ob + 5] = nMat[0] * snx + nMat[1] * sny + nMat[2] * snz;
					out[ob + 6] = nMat[4] * snx + nMat[5] * sny + nMat[6] * snz;
					out[ob + 7] = nMat[8] * snx + nMat[9] * sny + nMat[10] * snz;
				} else {
					out[ob + 5] = snx;
					out[ob + 6] = sny;
					out[ob + 7] = snz;
				}
				if (skinHasPoint) {
					float wx, wy, wz;
					if (wMat != NULL) {
						wx = wMat[0] * sx + wMat[1] * sy + wMat[2] * sz + wMat[3];
						wy = wMat[4] * sx + wMat[5] * sy + wMat[6] * sz + wMat[7];
						wz = wMat[8] * sx + wMat[9] * sy + wMat[10] * sz + wMat[11];
					} else {
						wx = sx;
						wy = sy;
						wz = sz;
					}
					if (skinCam != NULL) {
						out[ob + 8] = wx - skinCam[0];
						out[ob + 9] = wy - skinCam[1];
						out[ob + 10] = wz - skinCam[2];
					} else {
						out[ob + 8] = wx;
						out[ob + 9] = wy;
						out[ob + 10] = wz;
					}
				}
			}
		}
	}
	GSPGPU_FlushDataCache(out, (u32)((size_t)need * sizeof(float)));
	S3DCmd *c = s3d_cmd_at(s3dCmdCount++);
	memset(c, 0, offsetof(S3DCmd, vconst));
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
	c->attrStride[0] = (uint8_t)vFloats;
	c->vbo[1] = out;
	c->attrOff[1] = 3;
	c->attrFmt[1] = 2;
	c->attrStride[1] = (uint8_t)vFloats;
	if (skinLit) {
		c->vbo[2] = out;
		c->attrOff[2] = 5;
		c->attrFmt[2] = 3;
		c->attrStride[2] = (uint8_t)vFloats;
		if (skinHasPoint) {
			c->vbo[3] = out;
			c->attrOff[3] = 8;
			c->attrFmt[3] = 3;
			c->attrStride[3] = (uint8_t)vFloats;
		}
	}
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
	if (c->fplan.litApprox && fragmentConstants != NULL) {
		if (skinLit) {
			if (s3d_populate_lit_env(c, fragmentConstants, textures, skinCam, skinHasPoint, false, NULL)) {
				static bool skinLitNoted;
				if (!skinLitNoted) {
					skinLitNoted = true;
					pica_note("Stage3D PICA: CPU-skinned mesh lit via hardware C3D_LightEnv (%d light(s)%s)",
						(int)c->litEnvLights, skinHasPoint ? ", positional PointLights" : "");
				}
			}
		}
		s3d_fill_lit_consts(c, fragmentConstants);
	} else if (c->fplan.hasConstMul && fragmentConstants != NULL) {
		int base = c->fplan.constReg * 4;
		for (int k = 0; k < 4; k++) {
			c->fconst0[k] = s3d_list_f(fragmentConstants, (uint32_t)(base + k));
		}
		c->fconst1[0] = c->fconst1[1] = c->fconst1[2] = c->fconst1[3] = 0.0f;
	} else {
		c->fconst0[0] = c->fconst0[1] = c->fconst0[2] = c->fconst0[3] = 1.0f;
		c->fconst1[0] = c->fconst1[1] = c->fconst1[2] = c->fconst1[3] = 0.0f;
	}
	if (c->fplan.tevChain && !c->fplan.colorMatrix && fragmentConstants != NULL) {
		s3d_chain_constants(&c->fplan, c->tevColor, fragmentConstants);
	}
	return true;
}

static void s3d_copy_vconst_range(S3DCmd *c, As3List *vertexConstants, int fromReg, int toReg)
{
	if (toReg > S3D_MAX_CONST) {
		toReg = S3D_MAX_CONST;
	}
	if (fromReg < 0) {
		fromReg = 0;
	}
	if (toReg <= fromReg) {
		return;
	}
	int startF = fromReg * 4;
	int endF = toReg * 4;
	if (vertexConstants == NULL) {
		for (int i = startF; i < endF; i++) {
			c->vconst[i] = 0.0f;
		}
	} else {
		int vLen = (int)vertexConstants->length;
		int copyEnd = endF < vLen ? endF : vLen;
		if (copyEnd > startF) {
			if (vertexConstants->compact == 5) {
				memcpy(&c->vconst[startF], (const float *)vertexConstants->items + startF, (size_t)(copyEnd - startF) * sizeof(float));
			} else if (vertexConstants->compact == 2) {
				const double *vcd = (const double *)(const void *)vertexConstants->items;
				for (int i = startF; i < copyEnd; i++) {
					c->vconst[i] = (float)vcd[i];
				}
			} else {
				for (int i = startF; i < copyEnd; i++) {
					c->vconst[i] = s3d_list_f(vertexConstants, (uint32_t)i);
				}
			}
		}
		for (int i = copyEnd > startF ? copyEnd : startF; i < endF; i++) {
			c->vconst[i] = 0.0f;
		}
	}
	if (toReg > c->vconstCount) {
		c->vconstCount = toReg;
	}
}

/* what a program has to turn over for textures that were drawn into (their S3DRtt, -1: an uploaded one) */
static uint64_t s3d_flip_flags(int rtt0, int rtt1, bool hasTex2)
{
	return (rtt0 >= 0 ? S3D_VPROG_FLIPV : 0) | (hasTex2 && rtt1 >= 0 ? S3D_VPROG_FLIPV1 : 0);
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
	if (cullFace == 3) {
		return true;
	}
	if (!prePlan.hasTex && !prePlan.zfade && !prePlan.tevChain && !depthMask && blendSource == 1 && blendDestination == 3) {
		/* Untextured screen-blend fog pass skipped at replay; drop early before recording. */
		return true;
	}
	int count = triangleCount < 0 ? ((int)s3d_idx_len(indices) - firstIndex) / 3 : triangleCount;
	if (count <= 0) {
		return true;
	}
	int idxCount = count * 3;
	if (prePlan.hasTex && blendDestination == 1 && (blendSource == 1 || blendSource == 4) &&
		!(prePlan.litEnvLights > 0 && s3dCmdCount < 512) &&
		attributeBuffers != NULL && attributeBuffers->length > 0) {
		/* ADAPTATION: MultiPassMaterial secondary additive light passes re-draw the exact same
		 * opaque mesh; keep hardware-lit additive passes up to 512 commands (supports multi-light
		 * architectural scenes such as Sponza's torch PointLights). */
		uint16_t *probeIbo = s3d_get_ibo(indices, firstIndex, idxCount);
		void *buf0 = any_to_obj(List_get(attributeBuffers, 0));
		size_t b0Bytes = 0;
		void *probeVbo0 = buf0 != NULL ? s3d_get_vbo(buf0, &b0Bytes) : NULL;
		if (s3d_opaque_seen(rtIdx, probeVbo0, probeIbo)) {
			return true;
		}
	}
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
			if (s3dSlotCube[rtIdx] < 0 && (depthMask || depthCompare != AGAL_CMP_ALWAYS)) {
				s3d_rtt_enable_depth(rtIdx);
			}
		}
		if (se->w >= 2 && se->h >= 2 && scissorWidth > 0 && scissorHeight > 0 &&
			scissorWidth * 2 <= se->w + 2 && scissorHeight * 2 <= se->h + 2) {
			uint8_t dqx = (uint8_t)(scissorX * 2 >= se->w ? 1 : 0);
			uint8_t dqy = (uint8_t)(scissorY * 2 >= se->h ? 1 : 0);
			uint8_t dq = (uint8_t)(dqy * 2u + dqx);
			if (se->prevCascadeActive && se->w == se->prevCascadeW && se->h == se->prevCascadeH) {
				if (dq < se->prevCascadeMaxQ) {
					return true; /* inner cascade unused under full-RTT remap: skip CPU recording work */
				}
				if (dq > se->prevCascadeMaxQ) {
					se->prevCascadeActive = false; /* cascade count grew: record everything this frame */
				}
			}
			if (se->cascadeDraws == 0 || dq >= se->cascadeMaxQ) {
				se->cascadeMaxQ = dq;
				se->cascadeQx = dqx;
				se->cascadeQy = dqy;
			}
			if (se->cascadeDraws < 0xFFFFu) {
				se->cascadeDraws++;
			}
		} else {
			se->cascadeAllHalf = false;
			se->prevCascadeActive = false;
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
	bool litEnvOk = prePlan.litApprox && (prePlan.hasTex || prePlan.litMatColorReg != 0xFFu) &&
		!prePlan.hasTex2 && !prePlan.projTex && !prePlan.isCube && !prePlan.blurApprox && !prePlan.terrainSplat &&
		prePlan.litEnvLights >= 1 && prePlan.litEnvLights <= S3D_MAX_LIGHTS;
	bool hasPointLight = false;
	if (litEnvOk) {
		for (int li = 0; li < (int)prePlan.litEnvLights; li++) {
			if (prePlan.litIsPoint[li]) {
				hasPointLight = true;
				break;
			}
		}
	}
	uint8_t useViewVary = prePlan.litViewVary;
	if (hasPointLight && useViewVary >= 8 && prePlan.litPointPosVary < 8) {
		useViewVary = prePlan.litPointPosVary;
	}
	C3D_Tex *probeTex = NULL;
	if (litEnvOk && prePlan.litProbeDiffuse && prePlan.litProbeCount > 0 && prePlan.hasTex && cubeFaces != NULL) {
		int bestProbe = 0;
		float bestW = -1.0f;
		for (int pi = 0; pi < (int)prePlan.litProbeCount; pi++) {
			float w = 1.0f;
			if (prePlan.litProbeWeightReg[pi] != 0xFFu && fragmentConstants != NULL) {
				int wa = (int)prePlan.litProbeWeightReg[pi] * 4 + (int)prePlan.litProbeWeightComp[pi];
				if (wa >= 0 && wa < 64 * 4 && wa < (int)fragmentConstants->length) {
					w = s3d_list_f(fragmentConstants, (uint32_t)wa);
				}
			}
			if (w > bestW) {
				bestW = w;
				bestProbe = pi;
			}
		}
		BitmapData *pfaces[6] = {NULL};
		int psamp = (int)prePlan.litProbeSampler[bestProbe];
		for (int f = 0; f < 6; f++) {
			int idx = psamp * 6 + f;
			if (idx < (int)cubeFaces->length) {
				pfaces[f] = any_to_obj(List_get(cubeFaces, idx));
			}
		}
		probeTex = s3d_get_tex_cube(pfaces, true);
	}
	bool wantProbe = probeTex != NULL;
	C3D_Tex *ambientTex = NULL;
	if (litEnvOk && !wantProbe && prePlan.litAmbientSampler >= 0 && prePlan.hasTex &&
		textures != NULL && prePlan.litAmbientSampler < (int)textures->length) {
		BitmapData *abd = any_to_obj(List_get(textures, prePlan.litAmbientSampler));
		if (abd != NULL && s3d_find_rtt((uintptr_t)abd) < 0) {
			bool alin = ((prePlan.litAmbientSampFlags >> 28) & 0xFu) != 0;
			uint32_t awrap = (prePlan.litAmbientSampFlags >> 20) & 3u;
			uint32_t amip = (prePlan.litAmbientSampFlags >> 24) & 0xFu;
			ambientTex = s3d_get_tex2d(abd, alin, awrap, amip);
		}
	}
	bool wantAmbTex = ambientTex != NULL;
	bool heavyAddFast = s3dHeavyScene && rtIdx < 0 && blendDestination == 1 && !depthMask;
	bool heavyNoBump = s3dHeavyScene && rtIdx < 0 && !wantProbe;
	bool hasBumpNormal = false;
	C3D_Tex *bumpNormalTex = NULL;
	if (litEnvOk && !wantProbe && (prePlan.litHasTbn || prePlan.litTangentLights) && prePlan.litNormalSampler >= 0 &&
		prePlan.hasTex && textures != NULL && prePlan.litNormalSampler < (int)textures->length) {
		BitmapData *nbd = any_to_obj(List_get(textures, prePlan.litNormalSampler));
		if (nbd != NULL && s3d_find_rtt((uintptr_t)nbd) < 0) {
			hasBumpNormal = true;
			if (!heavyNoBump) {
				bool nlin = ((prePlan.litNormalSampFlags >> 28) & 0xFu) != 0;
				uint32_t nwrap = (prePlan.litNormalSampFlags >> 20) & 3u;
				uint32_t nmip = (prePlan.litNormalSampFlags >> 24) & 0xFu;
				bumpNormalTex = s3d_get_tex2d(nbd, nlin, nwrap, nmip);
			}
		}
	}
	bool wantBump = bumpNormalTex != NULL;
	bool canTanFast = heavyNoBump && hasBumpNormal && prePlan.litTangentLights;
	bool usePointPos = hasPointLight && (!prePlan.litTangentLights || (!wantBump && !canTanFast)) && useViewVary < 8;
	bool wantNormalUvOff = wantBump && prePlan.litNormalUvOffReg != 0xFFu && fragmentConstants != NULL;
	C3D_Tex *envReflectBumpTex = NULL;
	float envReflectBumpAlpha = 0.0f;
	if (litEnvOk && wantBump && !wantProbe && !wantAmbTex && prePlan.envBlend && prePlan.envHasTbn &&
		cubeFaces != NULL && fragmentConstants != NULL) {
		int aAt = (int)prePlan.envBlendAlphaReg * 4 + (int)prePlan.envBlendAlphaComp;
		float ea = (aAt >= 0 && aAt < 64 * 4 && aAt < (int)fragmentConstants->length) ?
			s3d_list_f(fragmentConstants, (uint32_t)aAt) : 0.0f;
		if (ea >= 0.5f) {
			if (ea > 1.0f) {
				ea = 1.0f;
			}
			BitmapData *faces[6] = {NULL};
			for (int f = 0; f < 6; f++) {
				int idx = (int)prePlan.envBlendSampler * 6 + f;
				if (idx < (int)cubeFaces->length) {
					faces[f] = any_to_obj(List_get(cubeFaces, idx));
				}
			}
			envReflectBumpTex = s3d_get_tex_cube(faces, true);
			if (envReflectBumpTex != NULL) {
				envReflectBumpAlpha = ea;
			}
		}
	}
	bool wantEnvReflectBump = envReflectBumpTex != NULL;
	C3D_Tex *specMapTex = NULL;
	if (litEnvOk && !heavyAddFast && !wantProbe && !wantAmbTex && !wantEnvReflectBump && prePlan.hasTex &&
		prePlan.litSpecMapSampler >= 0 && textures != NULL && prePlan.litSpecMapSampler < (int)textures->length) {
		BitmapData *sbd = any_to_obj(List_get(textures, prePlan.litSpecMapSampler));
		if (sbd != NULL && !sbd->solid && s3d_find_rtt((uintptr_t)sbd) < 0) {
			bool slin = ((prePlan.sampFlags >> 28) & 0xFu) != 0;
			uint32_t swrap = (prePlan.sampFlags >> 20) & 3u;
			specMapTex = s3d_get_tex2d(sbd, slin, swrap, 0);
		}
	}
	bool wantSpecTex = specMapTex != NULL;
	int8_t shadowRttPre = -1;
	if (prePlan.litShadowMap && textures != NULL) {
		for (int si = 0; si < (int)textures->length && si < 16; si++) {
			BitmapData *bds = any_to_obj(List_get(textures, si));
			int rs = s3d_find_rtt((uintptr_t)bds);
			if (rs >= 0 && s3dRtts[rs].shadow) {
				shadowRttPre = (int8_t)rs;
				break;
			}
		}
	}
	bool wantSh1Pass = rtIdx < 0 && blendDestination == 0 && depthMask && litEnvOk && !wantBump &&
		!wantProbe && !wantAmbTex && !wantEnvReflectBump && prePlan.hasTex && prePlan.litShadowMap &&
		prePlan.shadowVary > 0 && shadowRttPre >= 0 && !prePlan.litFresnelDiffuse && count > 2 &&
		!(s3dGpuShadow && s3dRtts[shadowRttPre].allocFailed) &&
		(!prePlan.litTangentLights || canTanFast);
	uint64_t sh1Flags = 0ULL;
	if (wantSh1Pass) {
		sh1Flags = S3D_VPROG_SH1PASS | S3D_VPROG_SHADOW | ((uint64_t)(prePlan.shadowVary - 1) << 12);
		if (prePlan.shadowClipUv) {
			sh1Flags |= S3D_VPROG_SHCLIP;
			if (s3dRtts[shadowRttPre].cascadeAllHalf && s3dRtts[shadowRttPre].cascadeDraws > 0) {
				sh1Flags |= S3D_VPROG_SHFULL;
				if (s3dRtts[shadowRttPre].cascadeQx != 0) {
					sh1Flags |= S3D_VPROG_SHQX;
				}
				if (s3dRtts[shadowRttPre].cascadeQy != 0) {
					sh1Flags |= S3D_VPROG_SHQY;
				}
			}
		}
	}
	uint64_t tbnFlags = (litEnvOk && prePlan.litHasTbn) ?
		(S3D_VPROG_TBN | ((uint64_t)(prePlan.litTbnVary[0] & 7u) << 33) |
		((uint64_t)(prePlan.litTbnVary[1] & 7u) << 36) |
		((uint64_t)(prePlan.litTbnVary[2] & 7u) << 39) |
		(wantBump ? (S3D_VPROG_BUMP | S3D_VPROG_TEX1) : 0ULL) |
		(wantNormalUvOff ? S3D_VPROG_UVOFF : 0ULL)) :
		((prePlan.envReflect && prePlan.envHasTbn) ?
		(S3D_VPROG_TBN | ((uint64_t)(prePlan.envTbnVary[0] & 7u) << 33) |
		((uint64_t)(prePlan.envTbnVary[1] & 7u) << 36) |
		((uint64_t)(prePlan.envTbnVary[2] & 7u) << 39)) : 0ULL);
	uint64_t tanFlags = (litEnvOk && prePlan.litTangentLights && (wantBump || canTanFast)) ?
		(S3D_VPROG_TANLIT | (wantBump ? (S3D_VPROG_BUMP | S3D_VPROG_TEX1) : 0ULL)) : 0ULL;
	uint64_t extraLitFlags = (wantProbe ? (S3D_VPROG_PROBENRM | S3D_VPROG_TEX1) : 0ULL) |
		((wantAmbTex || wantSpecTex) ? (S3D_VPROG_AMBTEX | S3D_VPROG_TEX1) : 0ULL) |
		(wantEnvReflectBump ? (S3D_VPROG_REFLECT | S3D_VPROG_VIEWVARY | ((uint64_t)(prePlan.envViewVary & 7u) << 22)) : 0ULL);
	uint64_t vpFlagsBase = (uint64_t)((prePlan.hasTex2 ? S3D_VPROG_TEX1 : 0) |
		s3d_flip_flags(rttTex0, rttTex1, prePlan.hasTex2) |
		(prePlan.projTex ? S3D_VPROG_PROJTEX : 0) |
		(prePlan.blurApprox ? (prePlan.blurAxis ? S3D_VPROG_BLUR_Y : S3D_VPROG_BLUR_X) : 0) |
		(prePlan.terrainSplat ? S3D_VPROG_TEX2 : 0) |
		(prePlan.vcolor ? S3D_VPROG_COLOR | (uint32_t)prePlan.vcolorVary << 8 : 0) |
		((prePlan.unpremul && prePlan.unpremulAddVary < 8) ? (S3D_VPROG_COLADD | ((uint32_t)(prePlan.unpremulAddVary & 7u) << 27)) : 0u) |
		(prePlan.depthPack ? S3D_VPROG_DEPTHPACK : (prePlan.zfade ? (uint64_t)S3D_VPROG_ZFADE : 0ULL)) |
		(litEnvOk ? (S3D_VPROG_LIGHTENV | ((uint32_t)(prePlan.litNormalVary & 7u) << 17) |
			(useViewVary < 8 ? (S3D_VPROG_VIEWVARY | ((uint32_t)(useViewVary & 7u) << 22)) : 0u)) : 0u) |
		(prePlan.envReflect ? (S3D_VPROG_REFLECT | ((uint32_t)(prePlan.envNormVary & 7u) << 17) |
			S3D_VPROG_VIEWVARY | ((uint32_t)(prePlan.envViewVary & 7u) << 22)) : 0u) |
		(cubeFlipY ? S3D_VPROG_FLIPY : 0ULL)) | tbnFlags | tanFlags | extraLitFlags |
		(usePointPos ? S3D_VPROG_POINTPOS : 0ULL) | (prePlan.isCube ? S3D_VPROG_CUBE : 0ULL);
	uint64_t vpFlags = vpFlagsBase | sh1Flags;
	uint64_t vpHash = (vertexProgram != NULL && vertexProgram->data != NULL && vertexProgram->length >= 7) ?
		s3d_bytes_hash_cached(vertexProgram) : 0ULL;
	S3DVProg *vp = s3d_get_vprog_h(vertexProgram, vpHash, prePlan.texVary, vpFlags);
	uint64_t byteFlags = 0; /* (only of the attributes it reads: another program's may still be set) */
	for (int i = 0; vp != NULL && attributeFormats != NULL && i < S3D_MAX_SLOTS; i++) {
		if ((vp->attrMask & (1u << i)) != 0 && i < (int)attributeFormats->length && (int)any_to_num(List_get(attributeFormats, i)) == 5) {
			byteFlags |= S3D_VPROG_BYTES(i);
		}
	}
	if (byteFlags != 0) {
		vpFlagsBase |= byteFlags; /* (the variants for shadows and flat clouds are made from it) */
		vpFlags |= byteFlags;
		vp = s3d_get_vprog_h(vertexProgram, vpHash, prePlan.texVary, vpFlags);
	}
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
	if (prePlan.depthPack && rtIdx >= 0 && vp->hasTrig && idxCount > 24000) {
		/* Sub-texel floating particle clouds (e.g. 3000 snowflakes) clutter 2-tap 512x512
		 * shadow maps with sharp dark dashes and waste ~30 ms/frame in DepthMapPass. */
		return true;
	}
	if (litEnvOk && rtIdx < 0 && !prePlan.hasTex && prePlan.litMatColorReg != 0xFFu &&
		vp->hasTrig && idxCount > 24000) {
		/* Untextured trig-animated particle clouds: drop LightEnv so backwards DCE strips
		 * per-vertex normal rotation (halving PICA vertex cost) and use flat lit color. */
		uint64_t flatFlags = vpFlagsBase & ~(S3D_VPROG_LIGHTENV | S3D_VPROG_VIEWVARY | S3D_VPROG_POINTPOS |
			(7ULL << 17) | (7ULL << 22));
		S3DVProg *vpFlat = s3d_get_vprog_h(vertexProgram, vpHash, prePlan.texVary, flatFlags);
		if (vpFlat != NULL) {
			vp = vpFlat;
			vpFlagsBase = flatFlags;
			vpFlags = flatFlags;
			litEnvOk = false;
			wantSh1Pass = false;
		}
		if (idxCount > 90000) {
			idxCount = 90000;
		}
	}
	if (litEnvOk && (prePlan.hasTex && !vp->hasTc0w)) {
		litEnvOk = false;
		wantBump = false;
	}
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
	memset(c, 0, offsetof(S3DCmd, vconst));
	c->isClear = false;
	c->rtIdx = rtIdx;
	c->rttTex[0] = rttTex0;
	c->rttTex[1] = rttTex1;
	s3d_cmd_fill_stencil(c);
	c->vprog = vp;
	c->vprogShadow2 = NULL;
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
	S3DBuf *lastBufEnt = NULL;
	S3DBuf *vboBuf0 = NULL;
	for (int i = 0; i < S3D_MAX_SLOTS; i++) {
		if ((vp->attrMask & (1u << i)) == 0 || attributeBuffers == NULL) {
			continue;
		}
		void *buf = any_to_obj(List_get(attributeBuffers, i));
		void *vbo = (buf != NULL && buf == lastBuf) ? lastVbo : NULL;
		S3DBuf *bufEnt = (buf != NULL && buf == lastBuf) ? lastBufEnt : NULL;
		if (vbo == NULL) {
			size_t bytes = 0;
			vbo = s3d_get_vbo_entry(buf, &bytes, &bufEnt);
			lastBuf = buf;
			lastVbo = vbo;
			lastBufEnt = bufEnt;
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
		if (i == 0) {
			vboBuf0 = bufEnt;
		}
		c->vbo[i] = vbo;
		c->attrOff[i] = (uint8_t)any_to_num(List_get(attributeOffsets, i));
		int fmt = (int)any_to_num(List_get(attributeFormats, i));
		c->attrFmt[i] = (uint8_t)(fmt < 1 ? 1 : fmt > 5 ? 5 : fmt);
		c->attrStride[i] = (uint8_t)any_to_num(List_get(attributeStrides, i));
	}
	if (blendDestination == 0 && c->vbo[0] != NULL && c->ibo != NULL) {
		s3d_opaque_mark(rtIdx, c->vbo[0], c->ibo);
	}

	c->vconstCount = 0;
	s3d_copy_vconst_range(c, vertexConstants, 0, (int)vp->maxConst);

	c->shadowRtt = shadowRttPre;
	c->sh1Pass = false;
	c->litEnv = false;
	c->litEnvLights = 0;
	c->procTex = false;
	c->procTex2 = false;
	c->cubeRtt = -1;
	if (prePlan.litShadowMap && prePlan.shadowVary > 0 && !(wantSh1Pass && vp->hasSh1Pass)) {
		uint64_t sh2Flags = (vpFlagsBase & ~(S3D_VPROG_LIGHTENV | S3D_VPROG_VIEWVARY | S3D_VPROG_TBN | S3D_VPROG_BUMP |
			S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT | S3D_VPROG_TEX1 | S3D_VPROG_AMBTEX | S3D_VPROG_PROBENRM | S3D_VPROG_CUBE |
			(7ULL << 17) | (7ULL << 22) | (0x1FFULL << 33))) |
			S3D_VPROG_SHADOW | ((uint64_t)(prePlan.shadowVary - 1) << 12) | S3D_VPROG_SHADOW2;
		if (prePlan.shadowClipUv) {
			sh2Flags |= S3D_VPROG_SHCLIP;
			if (c->shadowRtt >= 0 && s3dRtts[c->shadowRtt].cascadeAllHalf && s3dRtts[c->shadowRtt].cascadeDraws > 0) {
				sh2Flags |= S3D_VPROG_SHFULL;
				if (s3dRtts[c->shadowRtt].cascadeQx != 0) {
					sh2Flags |= S3D_VPROG_SHQX;
				}
				if (s3dRtts[c->shadowRtt].cascadeQy != 0) {
					sh2Flags |= S3D_VPROG_SHQY;
				}
			}
		}
		c->vprogShadow2 = s3d_get_vprog_h(vertexProgram, vpHash, prePlan.texVary, sh2Flags);
		if (c->vprogShadow2 != NULL && (int)c->vprogShadow2->maxConst > c->vconstCount) {
			/* Base-pass DCE strips shadow-projection constants (e.g. vc13..vc17); ensure Pass 2 has them. */
			s3d_copy_vconst_range(c, vertexConstants, c->vconstCount, (int)c->vprogShadow2->maxConst);
		}
	}
	c->fplan = prePlan;
	c->projScale[0] = 0.5f;
	c->projScale[1] = 0.5f;
	if (c->fplan.projTex && c->fplan.projScaleReg != 0xFFu && fragmentConstants != NULL) {
		int ps = (int)c->fplan.projScaleReg * 4;
		if (ps >= 0 && ps + 1 < 64 * 4 && ps + 1 < (int)fragmentConstants->length) {
			float sx = s3d_list_f(fragmentConstants, (uint32_t)ps);
			float sy = s3d_list_f(fragmentConstants, (uint32_t)(ps + 1));
			if (fabsf(sx) > 0.01f && fabsf(sy) > 0.01f) {
				c->projScale[0] = sx;
				c->projScale[1] = sy;
			}
		}
	}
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
		if (!c->fplan.hasTex && c->blendDst == 1) {
			/* Additive untextured Fresnel/atmosphere shell: attenuate flat constant into a soft halo. */
			for (int k = 0; k < 3; k++) {
				c->fconst0[k] *= 0.25f;
			}
		}
		if (c->fplan.hasTex2) {
			int base2 = c->fplan.constReg2 * 4;
			for (int k = 0; k < 4; k++) {
				c->fconst1[k] = s3d_list_f(fragmentConstants, (uint32_t)(base2 + k));
			}
		}
	} else if (c->fplan.envReflect && c->fplan.envFresnel) {
		c->fplan.hasConstMul = true;
		c->fconst0[0] = 0.72f;
		c->fconst0[1] = 0.72f;
		c->fconst0[2] = 0.70f;
		c->fconst0[3] = 1.0f;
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
		if (fragmentConstants != NULL) {
			s3d_chain_constants(&c->fplan, c->tevColor, fragmentConstants);
		}
		static bool chainNoted;
		if (!chainNoted) {
			chainNoted = true;
			pica_note("Stage3D PICA: general TEV chain plan (%d stages)", (int)c->fplan.tevStageCount);
		}
	}
	if (c->fplan.litApprox && fragmentConstants != NULL) {
		if (c->fplan.litMatColorReg != 0xFFu) {
			int mca = (int)c->fplan.litMatColorReg * 4;
			if (mca >= 0 && mca + 3 < 64 * 4 && mca + 3 < (int)fragmentConstants->length) {
				for (int k = 0; k < 4; k++) {
					c->litMatColor[k] = s3d_list_f(fragmentConstants, (uint32_t)(mca + k));
				}
			} else {
				c->litMatColor[0] = c->litMatColor[1] = c->litMatColor[2] = c->litMatColor[3] = 1.0f;
			}
		}
		bool hwLit = litEnvOk && c->vprog != NULL && (c->vprog->flags & S3D_VPROG_LIGHTENV) != 0 &&
			(!c->fplan.hasTex || c->vprog->hasTc0w);
		if (hwLit) {
			bool allowPt = (c->vprog->flags & S3D_VPROG_POINTPOS) != 0 &&
				(c->vprog->pointUseCamRel ? (c->vprog->camPosConst < c->vconstCount) : (prePlan.litViewVary >= 8));
			const float *camPos = (allowPt && c->vprog->pointUseCamRel) ? &c->vconst[(int)c->vprog->camPosConst * 4] : NULL;
			if (wantSpecTex && (c->vprog->flags & S3D_VPROG_AMBTEX) != 0) {
				c->specTex = specMapTex;
			}
			s3d_populate_lit_env(c, fragmentConstants, textures, camPos, allowPt, wantBump, bumpNormalTex);
			if (!c->litEnv) {
				c->specTex = NULL;
			}
			if (c->litEnv) {
				if (wantProbe && (c->vprog->flags & S3D_VPROG_PROBENRM) != 0) {
					c->probeTex = probeTex;
				}
				if (wantAmbTex && (c->vprog->flags & S3D_VPROG_AMBTEX) != 0) {
					c->ambientTex = ambientTex;
				}
			}
		}
		s3d_fill_lit_consts(c, fragmentConstants);
		if (wantSh1Pass && c->vprog != NULL && c->vprog->hasSh1Pass && c->litEnv && !c->litBump && c->shadowRtt >= 0) {
			c->sh1Pass = true;
			c->vprogShadow2 = NULL;
		} else if (wantSh1Pass && c->vprog != NULL && c->vprog->hasSh1Pass) {
			S3DVProg *vpFall = s3d_get_vprog_h(vertexProgram, vpHash, prePlan.texVary, vpFlagsBase);
			if (vpFall != NULL) {
				c->vprog = vpFall;
			}
			if (prePlan.litShadowMap && prePlan.shadowVary > 0) {
				uint64_t sh2Flags = (vpFlagsBase & ~(S3D_VPROG_LIGHTENV | S3D_VPROG_VIEWVARY | S3D_VPROG_TBN | S3D_VPROG_BUMP |
					S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT | S3D_VPROG_TEX1 | S3D_VPROG_AMBTEX | S3D_VPROG_PROBENRM | S3D_VPROG_CUBE |
					(7ULL << 17) | (7ULL << 22) | (0x1FFULL << 33))) |
					S3D_VPROG_SHADOW | ((uint64_t)(prePlan.shadowVary - 1) << 12) | S3D_VPROG_SHADOW2;
				if (prePlan.shadowClipUv) {
					sh2Flags |= S3D_VPROG_SHCLIP;
					if (c->shadowRtt >= 0 && s3dRtts[c->shadowRtt].cascadeAllHalf && s3dRtts[c->shadowRtt].cascadeDraws > 0) {
						sh2Flags |= S3D_VPROG_SHFULL;
						if (s3dRtts[c->shadowRtt].cascadeQx != 0) { sh2Flags |= S3D_VPROG_SHQX; }
						if (s3dRtts[c->shadowRtt].cascadeQy != 0) { sh2Flags |= S3D_VPROG_SHQY; }
					}
				}
				c->vprogShadow2 = s3d_get_vprog_h(vertexProgram, vpHash, prePlan.texVary, sh2Flags);
				if (c->vprogShadow2 != NULL && (int)c->vprogShadow2->maxConst > c->vconstCount) {
					s3d_copy_vconst_range(c, vertexConstants, c->vconstCount, (int)c->vprogShadow2->maxConst);
				}
			}
		}
		if (c->blendDst == 1 && !c->depthMask && c->litEnv && !c->fplan.unpremul &&
			c->litEnvLights >= 1 && c->attrFmt[0] == 3 && vboBuf0 != NULL &&
			c->fconst0[0] <= 1e-4f && c->fconst0[1] <= 1e-4f && c->fconst0[2] <= 1e-4f) {
			bool allPtFalloff = true;
			for (int li = 0; li < (int)c->litEnvLights; li++) {
				if (!c->litEnvPoint[li] || !(c->litEnvFallOff[li] > 0.0f)) {
					allPtFalloff = false;
					break;
				}
			}
			if (allPtFalloff) {
				bool tanLights = c->fplan.litTangentLights && c->vprog != NULL &&
					(((c->vprog->flags & S3D_VPROG_TANLIT) != 0) ||
					 (c->fplan.litLightVary[0] < 8 && c->vprog->tanLightConst[c->fplan.litLightVary[0]] < c->vconstCount));
				bool allowPt2 = c->vprog != NULL && (c->vprog->flags & S3D_VPROG_POINTPOS) != 0 &&
					(c->vprog->pointUseCamRel ? (c->vprog->camPosConst < c->vconstCount) : (prePlan.litViewVary >= 8));
				const float *camPos2 = (allowPt2 && c->vprog->pointUseCamRel) ? &c->vconst[(int)c->vprog->camPosConst * 4] : NULL;
				float bMin[3], bMax[3], wMin[3], wMax[3];
				bool haveBox = false;
				if (tanLights && (c->vprog->tanPosAttr == 0 || c->vprog->tanPosAttr == 0xFF) &&
					s3d_vbo_bounds(vboBuf0, c->vbo[0], c->attrOff[0], c->attrStride[0], bMin, bMax)) {
					const float *tanCam = ((c->vprog->flags & S3D_VPROG_TANLIT) != 0 && c->vprog->tanCamConst < c->vconstCount) ?
						&c->vconst[(int)c->vprog->tanCamConst * 4] : camPos2;
					for (int k = 0; k < 3; k++) {
						float sh = tanCam != NULL ? tanCam[k] : 0.0f;
						wMin[k] = bMin[k] - sh;
						wMax[k] = bMax[k] - sh;
					}
					haveBox = true;
				} else if (!tanLights && c->vprog != NULL && c->vprog->worldMatConst < c->vconstCount &&
					(int)c->vprog->worldMatConst + 3 <= c->vconstCount &&
					s3d_vbo_bounds(vboBuf0, c->vbo[0], c->attrOff[0], c->attrStride[0], bMin, bMax)) {
					const float *wm = &c->vconst[(int)c->vprog->worldMatConst * 4];
					for (int row = 0; row < 3; row++) {
						const float *mr = &wm[row * 4];
						float lo = mr[3], hi = mr[3];
						for (int col = 0; col < 3; col++) {
							float a = mr[col] * bMin[col];
							float bv = mr[col] * bMax[col];
							lo += a < bv ? a : bv;
							hi += a > bv ? a : bv;
						}
						float sh = camPos2 != NULL ? camPos2[row] : 0.0f;
						wMin[row] = lo - sh;
						wMax[row] = hi - sh;
					}
					haveBox = true;
				}
				if (haveBox) {
					int keptLights = 0;
					for (int li = 0; li < (int)c->litEnvLights; li++) {
						float d2 = 0.0f;
						for (int k = 0; k < 3; k++) {
							float pv = c->litEnvDir[li][k];
							float d = pv < wMin[k] ? (wMin[k] - pv) : pv > wMax[k] ? (pv - wMax[k]) : 0.0f;
							d2 += d * d;
						}
						float fo = c->litEnvFallOff[li] * 1.02f + 1.0f;
						if (d2 <= fo * fo) {
							if (keptLights != li) {
								memcpy(c->litEnvDir[keptLights], c->litEnvDir[li], sizeof c->litEnvDir[keptLights]);
								memcpy(c->litEnvCol[keptLights], c->litEnvCol[li], sizeof c->litEnvCol[keptLights]);
								memcpy(c->litEnvSpec[keptLights], c->litEnvSpec[li], sizeof c->litEnvSpec[keptLights]);
								c->litEnvPoint[keptLights] = c->litEnvPoint[li];
								c->litEnvRadius[keptLights] = c->litEnvRadius[li];
								c->litEnvFallOff[keptLights] = c->litEnvFallOff[li];
							}
							keptLights++;
						}
					}
					if (keptLights == 0) {
						static bool ptCullNoted;
						if (!ptCullNoted) {
							ptCullNoted = true;
							pica_note("Stage3D PICA: additive PointLight AABB falloff culling active");
						}
						s3dCmdCount--;
						return true;
					}
					if (keptLights < (int)c->litEnvLights) {
						c->litEnvLights = (uint8_t)keptLights;
					}
				}
			}
		}
		static bool litEnvDbg;
		if (!litEnvDbg && !c->litEnv) {
			litEnvDbg = true;
			pica_note("Stage3D PICA: lit shader uses the constant approximation (LightEnv plan: %d light(s), normal vary v%d)",
				(int)c->fplan.litEnvLights, (int)c->fplan.litNormalVary);
		}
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
				pica_note("Stage3D PICA: hardware fragment lighting active (%d light(s), C3D_LightEnv%s)",
					(int)c->litEnvLights, c->litBump ? " + GPU_BUMP_AS_BUMP" : "");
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
		c->splatTile[0] = 1.0f;
		c->splatTile[1] = 1.0f;
		if (fragmentConstants != NULL) {
			for (int L = 0; L < 2; L++) {
				if (c->fplan.splatTileReg[L] != 0xFFu) {
					int ta = (int)c->fplan.splatTileReg[L] * 4 + (int)c->fplan.splatTileComp[L];
					if (ta >= 0 && ta < 64 * 4 && ta < (int)fragmentConstants->length) {
						float tv = s3d_list_f(fragmentConstants, (uint32_t)ta);
						if (tv >= 0.01f && tv <= 512.0f) {
							c->splatTile[L] = tv;
						}
					}
				}
			}
		}
		static bool terrainNoted;
		if (!terrainNoted) {
			terrainNoted = true;
			pica_note("Stage3D PICA: terrain splat approximation (2 layers + mask.%c + tile %.1fx/%.1fx + lit)",
				c->fplan.splatMaskComp ? 'g' : 'r', c->splatTile[0], c->splatTile[1]);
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

	c->envAlbedoAlpha = 1.0f;
	if (blendDestination != 0 && textures != NULL && c->fplan.sampler < (int)textures->length) {
		BitmapData *bda = any_to_obj(List_get(textures, c->fplan.sampler));
		if (bda != NULL && bda->transparent) {
			if (bda->solid) {
				c->envAlbedoAlpha = (float)((bda->solidColor >> 24) & 0xFFu) / 255.0f;
			} else if (bda->pixels != NULL && bda->width > 0 && bda->height > 0) {
				uint32_t px = bda->pixels[(bda->height / 2) * bda->width + (bda->width / 2)];
				c->envAlbedoAlpha = (float)((px >> 24) & 0xFFu) / 255.0f;
			}
		}
	}
	if (wantNormalUvOff && c->litBump) {
		int ux = (int)c->fplan.litNormalUvOffReg * 4 + (int)(c->fplan.litNormalUvOffSwz & 3u);
		int uy = (int)c->fplan.litNormalUvOffReg * 4 + (int)((c->fplan.litNormalUvOffSwz >> 2) & 3u);
		if (ux >= 0 && ux < 64 * 4 && uy >= 0 && uy < 64 * 4 &&
			ux < (int)fragmentConstants->length && uy < (int)fragmentConstants->length) {
			c->normalUvOff[0] = s3d_list_f(fragmentConstants, (uint32_t)ux);
			c->normalUvOff[1] = s3d_list_f(fragmentConstants, (uint32_t)uy);
			c->hasNormalUvOff = true;
		}
	}
	if (wantEnvReflectBump && c->litEnv && c->litBump && c->normalTex != NULL) {
		c->envReflectBump = true;
		c->envBlendTex = envReflectBumpTex;
		c->envBlendAlpha = envReflectBumpAlpha;
	}

	if (!c->envReflectBump && c->fplan.envBlend && cubeFaces != NULL && fragmentConstants != NULL) {
		int aAt = (int)c->fplan.envBlendAlphaReg * 4 + (int)c->fplan.envBlendAlphaComp;
		float ea = (aAt >= 0 && aAt < 64 * 4 && aAt < (int)fragmentConstants->length) ?
			s3d_list_f(fragmentConstants, (uint32_t)aAt) : 0.0f;
		if (ea > 0.01f) {
			if (ea > 1.0f) {
				ea = 1.0f;
			}
			BitmapData *faces[6] = {NULL};
			int8_t cs[6] = {-1, -1, -1, -1, -1, -1};
			bool allRtt = true;
			for (int f = 0; f < 6; f++) {
				int idx = (int)c->fplan.envBlendSampler * 6 + f;
				if (idx < (int)cubeFaces->length) {
					faces[f] = any_to_obj(List_get(cubeFaces, idx));
				}
				cs[f] = faces[f] != NULL ? (int8_t)s3d_find_rtt((uintptr_t)faces[f]) : -1;
				if (cs[f] < 0) {
					allRtt = false;
				}
			}
			C3D_Tex *ebTex = NULL;
			if (allRtt) {
				int side = s3d_rtt_side(s3dRtts[cs[0]].w, s3dRtts[cs[0]].h);
				int8_t g = s3d_cube_rtt_for(cs, side);
				if (g >= 0) {
					ebTex = &s3dCubeRtts[g].tex;
					if (rtIdx < 0) {
						for (int f = 0; f < 6; f++) {
							s3dRtts[cs[f]].sampled = true;
						}
					}
				}
			}
			if (ebTex == NULL) {
				ebTex = s3d_get_tex_cube(faces, true);
			}
			if (ebTex != NULL) {
				uint64_t ebFlags = byteFlags | (uint64_t)(S3D_VPROG_REFLECT | ((uint32_t)(c->fplan.envNormVary & 7u) << 17) |
					S3D_VPROG_VIEWVARY | ((uint32_t)(c->fplan.envViewVary & 7u) << 22)) |
					(cubeFlipY ? S3D_VPROG_FLIPY : 0ULL) |
					(c->fplan.envHasTbn ? (S3D_VPROG_TBN | ((uint64_t)(c->fplan.envTbnVary[0] & 7u) << 33) |
					((uint64_t)(c->fplan.envTbnVary[1] & 7u) << 36) |
					((uint64_t)(c->fplan.envTbnVary[2] & 7u) << 39)) : 0ULL);
				S3DVProg *ebVp = s3d_get_vprog(vertexProgram, prePlan.texVary, ebFlags);
				if (ebVp != NULL) {
					c->vprogEnvBlend = ebVp;
					c->envBlendTex = ebTex;
					c->envBlendAlpha = ea;
				}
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

static float s3d_finite(float v)
{
	if (!(v == v) || v > 1e18f || v < -1e18f) {
		return 0.0f;
	}
	if (v > -1e-18f && v < 1e-18f) {
		return 0.0f;
	}
	return v;
}

static void s3d_set_c92(float x, float y, float z)
{
	/* c92.w is always 1e-6f (denominator / RSQ / LOG safety floor for real PICA200), c92.z the scale of a byte
	 * (s3d_bytes_prologue): no program reads the z its caller gives. */
	(void)z;
	C3D_FVUnifSet(GPU_VERTEX_SHADER, 92, s3d_finite(x), s3d_finite(y), 1.0f / 255.0f, 1e-6f);
	s3dLastVValid[92] = 0;
}

typedef struct {
	int slot;
	int loader;
	const void *vbo;
	int offBytes;
	int sizeBytes;
	int strideBytes;
} S3DAttrSlot;

static bool s3d_emit_pad_nibs(int gap, u64 *perm, int *nib)
{
	if (gap < 0 || (gap & 3) != 0) {
		return false;
	}
	while (gap >= 16) {
		if (*nib >= 12) {
			return false;
		}
		*perm |= ((u64)0xFu << (*nib * 4));
		(*nib)++;
		gap -= 16;
	}
	if (gap > 0) {
		if (*nib >= 12) {
			return false;
		}
		u64 padNib = gap == 4 ? 0xCu : (gap == 8 ? 0xDu : 0xEu);
		*perm |= (padNib << (*nib * 4));
		(*nib)++;
	}
	return true;
}

static bool s3d_setup_attribs(C3D_AttrInfo *attr, C3D_BufInfo *buf, const S3DCmd *c, uint32_t attrMask)
{
	AttrInfo_Init(attr);
	BufInfo_Init(buf);
	S3DAttrSlot items[S3D_MAX_SLOTS];
	int count = 0;
	for (int s = 0; s < S3D_MAX_SLOTS; s++) {
		if ((attrMask & (1u << s)) == 0 || c->vbo[s] == NULL) {
			continue;
		}
		int strideBytes = (int)c->attrStride[s] * 4;
		if (strideBytes <= 0 || strideBytes > 255) {
			continue;
		}
		int fmt = c->attrFmt[s];
		int sizeBytes = fmt == 5 ? 4 : (fmt >= 1 && fmt <= 4 ? fmt * 4 : 0);
		if (sizeBytes <= 0) {
			continue;
		}
		int offBytes = (int)c->attrOff[s] * 4;
		if (offBytes < 0 || offBytes + sizeBytes > strideBytes) {
			continue;
		}
		int loader = fmt == 5 ? AttrInfo_AddLoader(attr, s, GPU_UNSIGNED_BYTE, 4)
			: AttrInfo_AddLoader(attr, s, GPU_FLOAT, fmt);
		if (loader < 0 || loader > 11) {
			continue;
		}
		items[count].slot = s;
		items[count].loader = loader;
		items[count].vbo = c->vbo[s];
		items[count].offBytes = offBytes;
		items[count].sizeBytes = sizeBytes;
		items[count].strideBytes = strideBytes;
		count++;
	}
	if (count == 0) {
		return false;
	}
	/* Real PICA200 hardware requires every BufInfo_Add stream's attributes + padding nibbles
	 * (0xC=4B, 0xD=8B, 0xE=12B, 0xF=16B) to sum to EXACTLY strideBytes; omitting trailing
	 * padding (e.g. 44B out of Away3D's 52B CompactSubGeometry) hangs real 3DS on Frame 0
	 * while Azahar/Citra ignores it. Pack attributes sharing (vbo, strideBytes) into one
	 * 16-byte-aligned stream with leading, middle, AND trailing padding to strideBytes. */
	bool done[S3D_MAX_SLOTS] = {false};
	for (int i = 0; i < count; i++) {
		if (done[i]) {
			continue;
		}
		int grp[S3D_MAX_SLOTS];
		int gn = 0;
		for (int j = i; j < count; j++) {
			if (!done[j] && items[j].vbo == items[i].vbo && items[j].strideBytes == items[i].strideBytes) {
				done[j] = true;
				grp[gn++] = j;
			}
		}
		for (int a = 1; a < gn; a++) {
			int key = grp[a];
			int b = a - 1;
			while (b >= 0 && items[grp[b]].offBytes > items[key].offBytes) {
				grp[b + 1] = grp[b];
				b--;
			}
			grp[b + 1] = key;
		}
		bool canPack = true;
		u64 perm = 0;
		int nib = 0;
		int cursor = 0;
		for (int a = 0; a < gn; a++) {
			const S3DAttrSlot *it = &items[grp[a]];
			if (it->offBytes < cursor || !s3d_emit_pad_nibs(it->offBytes - cursor, &perm, &nib) || nib >= 12) {
				canPack = false;
				break;
			}
			perm |= ((u64)(unsigned int)it->loader << (nib * 4));
			nib++;
			cursor = it->offBytes + it->sizeBytes;
		}
		if (canPack && !s3d_emit_pad_nibs(items[i].strideBytes - cursor, &perm, &nib)) {
			canPack = false;
		}
		if (canPack && nib > 0 && nib <= 12 && buf->bufCount < 12) {
			BufInfo_Add(buf, items[i].vbo, (ptrdiff_t)items[i].strideBytes, nib, perm);
		} else {
			for (int a = 0; a < gn; a++) {
				if (buf->bufCount >= 12) {
					return false;
				}
				const S3DAttrSlot *it = &items[grp[a]];
				u64 fp = 0;
				int fn = 0;
				if (s3d_emit_pad_nibs(it->offBytes, &fp, &fn) && fn < 12) {
					fp |= ((u64)(unsigned int)it->loader << (fn * 4));
					fn++;
					if (s3d_emit_pad_nibs(it->strideBytes - (it->offBytes + it->sizeBytes), &fp, &fn)) {
						BufInfo_Add(buf, it->vbo, (ptrdiff_t)it->strideBytes, fn, fp);
						continue;
					}
				}
				fp = (u64)(unsigned int)it->loader;
				fn = 1;
				const void *ptr = (const char *)it->vbo + (size_t)it->offBytes;
				if (s3d_emit_pad_nibs(it->strideBytes - it->sizeBytes, &fp, &fn)) {
					BufInfo_Add(buf, ptr, (ptrdiff_t)it->strideBytes, fn, fp);
				} else {
					BufInfo_Add(buf, ptr, (ptrdiff_t)it->strideBytes, 1, (u64)(unsigned int)it->loader);
				}
			}
		}
	}
	if (buf->bufCount <= 0) {
		return false;
	}
	C3D_SetAttrInfo(attr);
	C3D_SetBufInfo(buf);
	return true;
}

static u32 s3d_pack_rgba(const float f[4])
{
	uint32_t cr = !(f[0] > 0.0f) ? 0u : (f[0] >= 1.0f ? 255u : (uint32_t)(f[0] * 255.0f + 0.5f));
	uint32_t cg = !(f[1] > 0.0f) ? 0u : (f[1] >= 1.0f ? 255u : (uint32_t)(f[1] * 255.0f + 0.5f));
	uint32_t cb = !(f[2] > 0.0f) ? 0u : (f[2] >= 1.0f ? 255u : (uint32_t)(f[2] * 255.0f + 0.5f));
	uint32_t ca = !(f[3] > 0.0f) ? 0u : (f[3] >= 1.0f ? 255u : (uint32_t)(f[3] * 255.0f + 0.5f));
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
static void s3d_lit_env_unbind(void);

static bool s3dPendingDraws;

static bool s3dStencilWasOn = true;

static void s3d_emit_draw_ex(const S3DCmd *c, bool allowLitEnv, bool allowFog)
{
	if (c->ibo == NULL || c->idxCount <= 0) {
		return;
	}
	s3dPendingDraws = true;
	if (allowFog) {
		s3d_fog_apply(c);
	}
	if (allowLitEnv) {
		s3d_lit_env_apply(c);
	} else {
		s3d_lit_env_unbind();
	}
	bool stActive = s3d_cmd_stencil_active(c);
	bool faceDiff = c->stencilFrontCompare != c->stencilBackCompare ||
		c->stencilFrontPass != c->stencilBackPass || c->stencilFrontDepthFail != c->stencilBackDepthFail ||
		c->stencilFrontStencilFail != c->stencilBackStencilFail;
	if (stActive && faceDiff && c->cullFace == 0) {
		s3dStencilWasOn = true;
		C3D_CullFace(GPU_CULL_FRONT_CCW); /* keep front (clockwise) faces */
		s3d_stencil_apply_face(c, false);
		C3D_DrawElements(GPU_TRIANGLES, c->idxCount, C3D_UNSIGNED_SHORT, c->ibo);
		C3D_CullFace(GPU_CULL_BACK_CCW); /* keep back faces */
		s3d_stencil_apply_face(c, true);
		C3D_DrawElements(GPU_TRIANGLES, c->idxCount, C3D_UNSIGNED_SHORT, c->ibo);
		return;
	}
	if (stActive) {
		s3dStencilWasOn = true;
		s3d_stencil_apply_face(c, faceDiff && c->cullFace == 1);
	} else if (s3dStencilWasOn) {
		C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
		s3dStencilWasOn = false;
	}
	C3D_DrawElements(GPU_TRIANGLES, c->idxCount, C3D_UNSIGNED_SHORT, c->ibo);
}

static void s3d_emit_draw(const S3DCmd *c)
{
	s3d_emit_draw_ex(c, true, true);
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
static bool s3dFogCached;
static bool s3dFogBuiltValid;
static uint32_t s3dFogLastAbgr;
static float s3dFogLastMin, s3dFogLastInv, s3dFogLastA, s3dFogLastB;
static float s3dFogBuiltMin, s3dFogBuiltInv, s3dFogBuiltA, s3dFogBuiltB;

/* Visibility table for one fogged draw (Away3D FogMethod), from the constants captured at record
 * time and the draw's mvp rows in its vertex constants (vconst[8..11] = clip-z row r2,
 * vconst[12..15] = clip-w row r3):
 *   fog index i <-> z_agal = i/128       (measured: fog_index = 128*z_agal for m44 vt5; mov op, vt5)
 *   Away3D's fog coordinate is the interpolated clip z, and the projection rows satisfy
 *   r2.xyz ~ a * r3.xyz with r2.w = a*r3.w + b  ->  w_clip = b/(z_agal - a)
 *   clipZ = a*w_clip + b                (covers tilted/rotated cameras whose w is not along z)
 *   visibility = 1 - sat((clipZ - minDistance) * 1/(maxDistance - minDistance))
 * Draws whose rows are not proportional (no perspective clip pair) keep the identity table. */
static bool s3d_fog_params(const S3DCmd *c, float *outA, float *outB)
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
	*outA = a;
	*outB = b;
	return true;
}

static void s3d_fog_build_ab(const S3DCmd *c, float a, float b, C3D_FogLut *lut)
{
	float vals[129], data[256];
	for (int i = 0; i <= 128; i++) {
		float z = (float)i / 128.0f;
		float ratio = 0.0f;
		if (z < 1.0f && fabsf(z - a) > 1e-6f) {
			float w = b / (z - a);
			float clipZ = a * w + b;
			ratio = (clipZ - c->fogMin) * c->fogInvRange;
		} else if (a > 1.0f + 1e-7f) {
			float w = b / (1.0f - a);
			float clipZ = a * w + b;
			ratio = (clipZ - c->fogMin) * c->fogInvRange;
		} else {
			ratio = 1.0f;
		}
		if (ratio < 0.0f) {
			ratio = 0.0f;
		} else if (ratio > 1.0f) {
			ratio = 1.0f;
		}
		vals[i] = 1.0f - ratio;
	}
	for (int i = 0; i < 128; i++) {
		data[i] = vals[i];
		data[i + 128] = vals[i + 1] - vals[i];
	}
	FogLut_FromArray(lut, data);
}

/* When a main-screen fogged scene uses an extreme far/near camera ratio (e.g. near=1, far=30000
 * with fogMin=1000), the entire fog range collapses past z_ndc = 127/128 (the last FogLut bucket).
 * Remap the camera's near plane consistently on all main-screen draws sharing that exact (a, b)
 * perspective pair so 24-bit Z precision improves and C3D_FogLut spans multiple smooth buckets. */
static void s3d_remap_extreme_fog_near(void)
{
	float origA = 0.0f, origB = 0.0f, refDist = 0.0f, maxNear = 40.0f;
	bool found = false;
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->isClear || c->rtIdx >= 0 || !c->fog) {
			continue;
		}
		float fogSpan = c->fogMin + (c->fogInvRange > 1e-8f ? 1.0f / c->fogInvRange : 0.0f);
		float rDist = c->fogMin >= 200.0f ? c->fogMin : fogSpan * 0.125f;
		if (rDist < 200.0f) {
			continue;
		}
		float a = 0.0f, b = 0.0f;
		if (!s3d_fog_params(c, &a, &b) || a <= 1.0f + 1e-7f || b >= -1e-5f) {
			continue;
		}
		float nearD = -b / a;
		if (nearD > 0.0f && nearD < rDist * 0.01f) {
			origA = a;
			origB = b;
			refDist = rDist;
			maxNear = c->fogMin >= 200.0f ? 40.0f : 500.0f;
			found = true;
			break;
		}
	}
	if (!found) {
		return;
	}
	float farD = -origB / (origA - 1.0f);
	float nearNew = refDist * 0.04f;
	if (nearNew > maxNear) {
		nearNew = maxNear;
	}
	if (nearNew > farD * 0.05f) {
		nearNew = farD * 0.05f;
	}
	if (nearNew <= -origB / origA * 1.5f) {
		return;
	}
	float aNew = farD / (farD - nearNew);
	float bNew = -nearNew * farD / (farD - nearNew);
	float scaleB = bNew / origB;
	for (int i = 0; i < s3dCmdCount; i++) {
		S3DCmd *c = s3d_cmd_at(i);
		if (c->isClear || c->rtIdx >= 0 || c->vconstCount < 4) {
			continue;
		}
		float r2x = c->vconst[8], r2y = c->vconst[9], r2z = c->vconst[10], r2w = c->vconst[11];
		float r3x = c->vconst[12], r3y = c->vconst[13], r3z = c->vconst[14], r3w = c->vconst[15];
		float n3 = r3x * r3x + r3y * r3y + r3z * r3z;
		float n2 = r2x * r2x + r2y * r2y + r2z * r2z;
		if (n3 < 1e-8f || n2 < 1e-8f) {
			continue;
		}
		float a = (r2x * r3x + r2y * r3y + r2z * r3z) / n3;
		float b = r2w - a * r3w;
		float px = r2x - a * r3x, py = r2y - a * r3y, pz = r2z - a * r3z;
		if (px * px + py * py + pz * pz > 1e-4f * n2) {
			continue;
		}
		if (fabsf(a - origA) < 2e-4f && fabsf(b - origB) < 0.05f * fabsf(origB) + 1e-3f) {
			for (int k = 0; k < 4; k++) {
				float r2k = c->vconst[8 + k];
				float r3k = c->vconst[12 + k];
				c->vconst[8 + k] = aNew * r3k + scaleB * (r2k - a * r3k);
			}
		}
	}
}

static void s3d_fog_reset(void)
{
	s3dFogCached = false;
	if (!s3dFogActive) {
		return;
	}
	if (!s3dFogInited) {
		s3d_fog_init();
	}
	C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
	C3D_FogColor(0u);
	C3D_FogLutBind(&s3dFogIdent);
	s3dFogActive = false;
}

static void s3d_fog_apply(const S3DCmd *c)
{
	if (!c->fog) {
		if (s3dFogActive) {
			s3d_fog_reset();
		}
		return;
	}
	float a = 0.0f, b = 0.0f;
	if (!s3d_fog_params(c, &a, &b)) {
		s3d_fog_reset();
		return;
	}
	if (!s3dFogInited) {
		s3d_fog_init();
	}
	uint32_t ch[3];
	for (int k = 0; k < 3; k++) {
		float v = c->fogColor[k];
		ch[k] = (uint32_t)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f);
	}
	uint32_t abgr = ch[0] | (ch[1] << 8) | (ch[2] << 16) | 0xFF000000u;
	float bTol = fabsf(b) * 1e-3f + 1e-2f;
	if (s3dFogActive && s3dFogCached && abgr == s3dFogLastAbgr &&
		fabsf(c->fogMin - s3dFogLastMin) < 1e-4f && fabsf(c->fogInvRange - s3dFogLastInv) < 1e-6f &&
		fabsf(a - s3dFogLastA) < 1e-4f && fabsf(b - s3dFogLastB) < bTol) {
		return;
	}
	if (!s3dFogBuiltValid ||
		fabsf(c->fogMin - s3dFogBuiltMin) >= 1e-4f || fabsf(c->fogInvRange - s3dFogBuiltInv) >= 1e-6f ||
		fabsf(a - s3dFogBuiltA) >= 1e-4f || fabsf(b - s3dFogBuiltB) >= bTol) {
		s3d_fog_build_ab(c, a, b, &s3dFogScene);
		s3dFogBuiltValid = true;
		s3dFogBuiltMin = c->fogMin;
		s3dFogBuiltInv = c->fogInvRange;
		s3dFogBuiltA = a;
		s3dFogBuiltB = b;
	}
	/* The mode stays GPU_FOG (never NO_FOG: a switch loses draws on hardware); asserting it here
	 * also repairs a mode the 2D layer may have reset between frames. */
	C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
	C3D_FogColor(abgr); /* ABGR8888 */
	C3D_FogLutBind(&s3dFogScene);
	s3dFogActive = true;
	s3dFogCached = true;
	s3dFogLastAbgr = abgr;
	s3dFogLastMin = c->fogMin;
	s3dFogLastInv = c->fogInvRange;
	s3dFogLastA = a;
	s3dFogLastB = b;
}

static C3D_LightEnv s3dLitEnv;
static C3D_Light s3dLitLights[S3D_MAX_LIGHTS];
static C3D_LightLut s3dLitSpecLuts[5];
static C3D_LightLut s3dLitFresnelLut;
static C3D_LightLutDA s3dLitDaLuts[S3D_MAX_LIGHTS];
static float s3dLitDaRadius[S3D_MAX_LIGHTS];
static float s3dLitDaFallOff[S3D_MAX_LIGHTS];
static int s3dLitSpecBucket = -1;
static bool s3dLitEnvInit;
static bool s3dLitStateValid;
static bool s3dLitStateOn;
static bool s3dLitStateBump;
static bool s3dLitStateFresnel;
static int s3dLitStateLights;
static int s3dLitStateBucket;
static float s3dLitStateDir[S3D_MAX_LIGHTS][4];
static float s3dLitStateCol[S3D_MAX_LIGHTS][3];
static float s3dLitStateSpec[S3D_MAX_LIGHTS][3];
static bool s3dLitStatePoint[S3D_MAX_LIGHTS];
static float s3dLitStateRadius[S3D_MAX_LIGHTS];
static float s3dLitStateFallOff[S3D_MAX_LIGHTS];

static bool s3dLitStateEnabled[S3D_MAX_LIGHTS];
static float s3dLitStateDirSign;

static inline uint8_t s3d_gloss_bucket(float g)
{
	return (uint8_t)(g < 8.0f ? 0 : g < 14.0f ? 1 : g < 26.0f ? 2 : g < 48.0f ? 3 : 4);
}

static float s3d_fresnel_sq(float x, float p)
{
	(void)p;
	return x * x;
}

static float s3d_point_attn(float dist, float r2, float invSpan2)
{
	float w = (dist * dist - r2) * invSpan2;
	if (w <= 0.0f) {
		return 1.0f;
	}
	if (w >= 1.0f) {
		return 0.0f;
	}
	return 1.0f - w;
}

static void s3d_lit_env_reset(void)
{
	s3dLitStateValid = false;
	s3dLitStateOn = false;
}

static void s3d_lit_env_unbind(void)
{
	if (!s3dLitStateValid || s3dLitStateOn) {
		C3D_LightEnvBind(NULL);
		s3dLitStateValid = true;
		s3dLitStateOn = false;
	}
}

static void s3d_lit_env_apply(const S3DCmd *c)
{
	if (!c->litEnv) {
		if (!s3dLitStateValid || s3dLitStateOn) {
			C3D_LightEnvBind(NULL);
			s3dLitStateValid = true;
			s3dLitStateOn = false;
		}
		return;
	}
	static bool s3dLitDaBound[S3D_MAX_LIGHTS];
	static bool s3dLitFrBound;
	if (!s3dLitEnvInit) {
		static const float glossBuckets[5] = {2.5f, 6.0f, 16.0f, 32.0f, 64.0f};
		C3D_LightEnvInit(&s3dLitEnv);
		for (int i = 0; i < S3D_MAX_LIGHTS; i++) {
			C3D_LightInit(&s3dLitLights[i], &s3dLitEnv);
			C3D_LightEnable(&s3dLitLights[i], false);
			C3D_LightSpecular1(&s3dLitLights[i], 0.0f, 0.0f, 0.0f);
			C3D_LightAmbient(&s3dLitLights[i], 0.0f, 0.0f, 0.0f);
			s3dLitDaRadius[i] = -1.0f;
			s3dLitDaFallOff[i] = -1.0f;
			s3dLitDaBound[i] = false;
			s3dLitStateEnabled[i] = false;
		}
		for (int i = 0; i < 5; i++) {
			LightLut_Phong(&s3dLitSpecLuts[i], glossBuckets[i]);
		}
		LightLut_FromFunc(&s3dLitFresnelLut, s3d_fresnel_sq, 0.0f, false);
		s3dLitFrBound = false;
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
	int bucket = (int)s3d_gloss_bucket(c->litEnvGloss);
	bool wantBump = c->litBump && c->normalTex != NULL;
	bool wantFresnel = c->fplan.litFresnelDiffuse;
	int nl = (int)c->litEnvLights;
	if (nl < 1) {
		nl = 1;
	}
	if (nl > S3D_MAX_LIGHTS) {
		nl = S3D_MAX_LIGHTS;
	}
	bool fullInit = !s3dLitStateValid || !s3dLitStateOn;
	if (!fullInit && s3dLitStateBump == wantBump &&
		s3dLitStateFresnel == wantFresnel &&
		s3dLitStateLights == nl && s3dLitStateBucket == bucket) {
		bool same = true;
		for (int i = 0; i < nl && same; i++) {
			if (s3dLitStatePoint[i] != c->litEnvPoint[i] ||
				s3dLitStateRadius[i] != c->litEnvRadius[i] ||
				s3dLitStateFallOff[i] != c->litEnvFallOff[i]) {
				same = false;
				break;
			}
			for (int k = 0; k < 3; k++) {
				if (s3dLitStateDir[i][k] != c->litEnvDir[i][k] ||
					s3dLitStateCol[i][k] != c->litEnvCol[i][k] ||
					s3dLitStateSpec[i][k] != c->litEnvSpec[i][k]) {
					same = false;
					break;
				}
			}
		}
		if (same) {
			return;
		}
	}
	if (bucket != s3dLitSpecBucket) {
		C3D_LightEnvLut(&s3dLitEnv, GPU_LUT_D0, GPU_LUTINPUT_NH, false, &s3dLitSpecLuts[bucket]);
		s3dLitSpecBucket = bucket;
	}
	if (fullInit || wantBump != s3dLitStateBump) {
		if (wantBump) {
			C3D_LightEnvBumpMode(&s3dLitEnv, GPU_BUMP_AS_BUMP);
			C3D_LightEnvBumpSel(&s3dLitEnv, 1);
			C3D_LightEnvBumpNormalZ(&s3dLitEnv, true);
		} else {
			C3D_LightEnvBumpMode(&s3dLitEnv, GPU_BUMP_NOT_USED);
		}
	}
	if (fullInit || wantFresnel != s3dLitStateFresnel) {
		if (wantFresnel) {
			if (!s3dLitFrBound) {
				C3D_LightEnvLut(&s3dLitEnv, GPU_LUT_FR, GPU_LUTINPUT_NV, true, &s3dLitFresnelLut);
				s3dLitFrBound = true;
			}
			C3D_LightEnvFresnel(&s3dLitEnv, GPU_PRI_ALPHA_FRESNEL);
		} else {
			C3D_LightEnvFresnel(&s3dLitEnv, GPU_NO_FRESNEL);
		}
	}
	if (fullInit) {
		C3D_LightEnvBind(&s3dLitEnv);
	}
	float dirSign = wantBump ? 1.0f : -1.0f;
	for (int i = 0; i < S3D_MAX_LIGHTS; i++) {
		C3D_Light *l = &s3dLitLights[i];
		if (i < nl) {
			bool wasEn = !fullInit && s3dLitStateEnabled[i];
			if (!wasEn) {
				C3D_LightEnable(l, true);
				s3dLitStateEnabled[i] = true;
			}
			if (!wasEn || dirSign != s3dLitStateDirSign || s3dLitStatePoint[i] != c->litEnvPoint[i] ||
				s3dLitStateDir[i][0] != c->litEnvDir[i][0] ||
				s3dLitStateDir[i][1] != c->litEnvDir[i][1] ||
				s3dLitStateDir[i][2] != c->litEnvDir[i][2]) {
				float pw = c->litEnvPoint[i] ? 1.0f : 0.0f;
				C3D_FVec pos = FVec4_New(s3d_finite(dirSign * c->litEnvDir[i][0]),
					s3d_finite(dirSign * c->litEnvDir[i][1]),
					s3d_finite(dirSign * c->litEnvDir[i][2]), pw);
				C3D_LightPosition(l, &pos);
				s3dLitStatePoint[i] = c->litEnvPoint[i];
				s3dLitStateDir[i][0] = c->litEnvDir[i][0];
				s3dLitStateDir[i][1] = c->litEnvDir[i][1];
				s3dLitStateDir[i][2] = c->litEnvDir[i][2];
			}
			if (c->litEnvPoint[i] && c->litEnvFallOff[i] > c->litEnvRadius[i] + 1e-3f) {
				float rad = s3d_finite(c->litEnvRadius[i]);
				float fo = s3d_finite(c->litEnvFallOff[i]);
				float tolR = rad * 0.01f + 0.5f;
				float tolF = fo * 0.01f + 0.5f;
				bool daDirty = false;
				if (fabsf(s3dLitDaRadius[i] - rad) > tolR || fabsf(s3dLitDaFallOff[i] - fo) > tolF) {
					float r2 = rad * rad;
					float span2 = fo * fo - r2;
					float invSpan2 = span2 > 1e-6f ? (1.0f / span2) : 0.0f;
					LightLutDA_Create(&s3dLitDaLuts[i], s3d_point_attn, rad, fo, r2, invSpan2);
					s3dLitDaRadius[i] = rad;
					s3dLitDaFallOff[i] = fo;
					daDirty = true;
				}
				if (daDirty || !s3dLitDaBound[i]) {
					C3D_LightDistAttn(l, &s3dLitDaLuts[i]);
					s3dLitDaBound[i] = true;
				}
				s3dLitStateRadius[i] = c->litEnvRadius[i];
				s3dLitStateFallOff[i] = c->litEnvFallOff[i];
			} else if (s3dLitDaBound[i]) {
				C3D_LightDistAttn(l, NULL);
				s3dLitDaBound[i] = false;
				s3dLitStateRadius[i] = 0.0f;
				s3dLitStateFallOff[i] = 0.0f;
			}
			if (!wasEn ||
				s3dLitStateCol[i][0] != c->litEnvCol[i][0] ||
				s3dLitStateCol[i][1] != c->litEnvCol[i][1] ||
				s3dLitStateCol[i][2] != c->litEnvCol[i][2]) {
				C3D_LightDiffuse(l, s3d_finite(c->litEnvCol[i][0]), s3d_finite(c->litEnvCol[i][1]), s3d_finite(c->litEnvCol[i][2]));
				s3dLitStateCol[i][0] = c->litEnvCol[i][0];
				s3dLitStateCol[i][1] = c->litEnvCol[i][1];
				s3dLitStateCol[i][2] = c->litEnvCol[i][2];
			}
			if (!wasEn ||
				s3dLitStateSpec[i][0] != c->litEnvSpec[i][0] ||
				s3dLitStateSpec[i][1] != c->litEnvSpec[i][1] ||
				s3dLitStateSpec[i][2] != c->litEnvSpec[i][2]) {
				C3D_LightSpecular0(l, s3d_finite(c->litEnvSpec[i][0]), s3d_finite(c->litEnvSpec[i][1]), s3d_finite(c->litEnvSpec[i][2]));
				s3dLitStateSpec[i][0] = c->litEnvSpec[i][0];
				s3dLitStateSpec[i][1] = c->litEnvSpec[i][1];
				s3dLitStateSpec[i][2] = c->litEnvSpec[i][2];
			}
		} else if (fullInit || s3dLitStateEnabled[i]) {
			C3D_LightEnable(l, false);
			s3dLitStateEnabled[i] = false;
		}
	}
	s3dLitStateDirSign = dirSign;
	s3dLitStateValid = true;
	s3dLitStateOn = true;
	s3dLitStateBump = wantBump;
	s3dLitStateFresnel = wantFresnel;
	s3dLitStateLights = nl;
	s3dLitStateBucket = bucket;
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

/* citro3d's C3D_TexBind(unitId, tex) calls C3D_TexGetType(tex) whenever unitId > 0 without
 * checking tex != NULL, causing an ARM11 Data Abort at 0x0000000c on real 3DS hardware.
 * Leaving a dummy texture bound on units 1/2 instead would keep GPU_TEXUNIT1/2 enabled in
 * GPUREG_TEXUNIT_CONFIG during 2D citro2d draws that do not clock TEXCOORD1/2 (stalling real
 * PICA200). Self-verify __C3D_Context's tex[unit] & flags slots once against C3D_TexBind, then
 * clear ctx->tex[unit] = NULL and mark C3DiF_Tex(unit) dirty cleanly. */
static C3D_Tex s3dDummyTex;
static int s3dCtxTexVerified; /* 0 = untested, 1 = verified, -1 = fallback to dummy */
static C3D_Tex *s3d_dummy_tex(void)
{
	if (s3dDummyTex.data == NULL && C3D_TexInit(&s3dDummyTex, 8, 8, GPU_RGBA8)) {
		memset(s3dDummyTex.data, 0xFF, s3dDummyTex.size);
		GSPGPU_FlushDataCache(s3dDummyTex.data, s3dDummyTex.size);
		C3D_TexSetFilter(&s3dDummyTex, GPU_NEAREST, GPU_NEAREST);
		C3D_TexSetWrap(&s3dDummyTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	}
	return s3dDummyTex.data != NULL ? &s3dDummyTex : NULL;
}

static void s3d_tex_bind(int unit, C3D_Tex *tex)
{
	if (tex == NULL) {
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
		if (s3dCtxTexVerified == 0) {
			C3D_Tex *d = s3d_dummy_tex();
			if (d != NULL) {
				C3D_TexBind(unit, d);
				if ((ctx[8] & 1u) != 0u &&
					ctx[70 + unit] == (u32)(uintptr_t)d &&
					(ctx[8] & (1u << (23 + unit))) != 0u) {
					s3dCtxTexVerified = 1;
				} else {
					s3dCtxTexVerified = -1;
				}
			}
		}
		if (s3dCtxTexVerified == 1) {
			if ((ctx[8] & 1u) != 0u) {
				ctx[70 + unit] = 0u;
				ctx[8] |= (1u << (23 + unit));
			}
			return;
		}
		tex = s3d_dummy_tex();
		if (tex == NULL) {
			return;
		}
	}
	C3D_TexBind(unit, tex);
}

static void s3d_emit_env_blend(const S3DCmd *c, bool hasDepth, float drawEye, float drawConv, float fourth, S3DVProg **lastProg)
{
	if (c->envBlendTex == NULL || c->vprogEnvBlend == NULL || c->envBlendAlpha <= 0.01f) {
		return;
	}
	/* Pass 2: Albedo + EnvMapMethod hardware cubemap blend (PICA CubeMap is Unit 0 only). */
	static bool ebNoted;
	if (!ebNoted) {
		ebNoted = true;
		pica_note("Stage3D PICA: Albedo + EnvMapMethod 2-pass hardware cubemap blend (alpha=%.2f)", c->envBlendAlpha);
	}
	C3D_BindProgram(&c->vprogEnvBlend->prog);
	if (c->vprogEnvBlend->maxConst <= 92) {
		s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
	}
	if (c->vprogEnvBlend->maxConst <= 93) {
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 93, 0.15915494f, 2.0f, 4.0f, 0.225f);
	}
	if (c->vprogEnvBlend->maxConst <= 94) {
		C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
	}
	int maxA0e = c->vprogEnvBlend->hasRel ? ((int)c->vprogEnvBlend->maxConst - 1 - (int)c->vprogEnvBlend->maxRelOff) : 0;
	if (maxA0e < 0) {
		maxA0e = 0;
	}
	C3D_FVUnifSet(GPU_VERTEX_SHADER, 95, s3d_finite(drawEye), s3d_finite(-drawConv), (float)maxA0e, s3d_finite(fourth));
	for (int r = 0; r < c->vconstCount; r++) {
		const float *fc = &c->vconst[r * 4];
		float sf[4] = {s3d_finite(fc[0]), s3d_finite(fc[1]), s3d_finite(fc[2]), s3d_finite(fc[3])};
		C3D_FVUnifSet(GPU_VERTEX_SHADER, r, sf[0], sf[1], sf[2], sf[3]);
		memcpy(&s3dLastVConst[r * 4], sf, 16);
		s3dLastVValid[r] = 1;
	}
	*lastProg = c->vprogEnvBlend;
	C3D_TexSetFilter(c->envBlendTex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(c->envBlendTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	C3D_TexBind(0, c->envBlendTex);
	for (int st = 0; st < 6; st++) {
		C3D_TexEnvInit(C3D_GetTexEnv(st));
	}
	C3D_TexEnvBufUpdate(C3D_Both, 0);
	float ebCol[4] = {1.0f, 1.0f, 1.0f, c->envBlendAlpha * c->envAlbedoAlpha};
	C3D_TexEnv *e0 = C3D_GetTexEnv(0);
	C3D_TexEnvColor(e0, s3d_pack_rgba(ebCol));
	C3D_TexEnvSrc(e0, C3D_RGB, GPU_TEXTURE0, 0, 0);
	C3D_TexEnvFunc(e0, C3D_RGB, GPU_REPLACE);
	C3D_TexEnvSrc(e0, C3D_Alpha, GPU_CONSTANT, 0, 0);
	C3D_TexEnvFunc(e0, C3D_Alpha, GPU_REPLACE);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
	C3D_DepthTest(hasDepth, GPU_LEQUAL, (GPU_WRITEMASK)(c->colorMask & 0x0F));
	s3d_emit_draw_ex(c, false, true);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst),
		s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst));
	C3D_DepthTest(hasDepth, s3d_cmp(c->depthCompare),
		(GPU_WRITEMASK)((c->colorMask & 0x0F) | (c->depthMask ? GPU_WRITE_DEPTH : 0)));
}

/* Batched Pass 2 shadow mask for lit shadow receivers: runs all queued shadow-receiving draws
 * in [fromIdx, toIdx) together so C3D_LightEnvBind(NULL), the 6-stage PCF TEV setup, shadow
 * texture binding, depth test, and alpha blend are programmed ONCE per batch instead of
 * thrashing per mesh (eliminates hundreds of GPU queue restarts on multi-mesh scenes). */
/* Subdivide a giant 2-triangle quad (e.g. 50000x50000 or 100000x100000 PlaneGeometry)
 * around the visible camera-frustum or shadow-frustum patch into a 40x40 grid so per-vertex
 * RESULT_COLOR (light-space depth z) never clamps to [0, 1] at distant corners (both Pass 2
 * shadow receivers and depthPack shadow casters with castsShadows=true). */
static bool s3d_shadow_subdiv_quad(const S3DCmd *c, const S3DVProg *vp, bool isDepthPass, S3DCmd *subCmd)
{
	enum { N = 40, NV = (N + 1) * (N + 1), NI = N * N * 6 };
	static float *gridVbo[2];
	static int gridCapFloats[2];
	static uint16_t *gridIbo;
	static float cachedCorners[2][64];
	static float cachedBounds[2][4];
	static uint32_t cachedMask[2];
	static int cachedStride[2];
	static bool cachedValid[2];
	int slot = isDepthPass ? 1 : 0;
	if (c->idxCount != 6 || c->ibo == NULL || c->vbo[0] == NULL || c->attrFmt[0] != 3 ||
		vp == NULL || vp->hasRel || (vp->attrMask & 1u) == 0) {
		return false;
	}
	uint32_t mask = vp->attrMask;
	int dstOff[S3D_MAX_SLOTS];
	int totalFloats = 0;
	for (int s = 0; s < S3D_MAX_SLOTS; s++) {
		dstOff[s] = 0;
		if ((mask & (1u << s)) == 0) {
			continue;
		}
		if (c->vbo[s] == NULL || c->attrFmt[s] < 1 || c->attrFmt[s] > 4 || c->attrStride[s] <= 0) {
			return false;
		}
		dstOff[s] = totalFloats;
		totalFloats += (int)c->attrFmt[s];
	}
	if (totalFloats <= 0 || totalFloats > 16) {
		return false;
	}
	/* Extract the 4 unique vertex indices of the 2-triangle quad and orient corners (c00, c10, c01, c11). */
	uint16_t uniq[4];
	int nu = 0;
	for (int k = 0; k < 6; k++) {
		uint16_t idx = c->ibo[k];
		bool seen = false;
		for (int j = 0; j < nu; j++) {
			if (uniq[j] == idx) {
				seen = true;
				break;
			}
		}
		if (!seen) {
			if (nu >= 4) {
				return false;
			}
			uniq[nu++] = idx;
		}
	}
	if (nu != 4) {
		return false;
	}
	/* Find the 2 shared diagonal vertices (each appears twice in the 6 indices). */
	int cnt[4] = {0, 0, 0, 0};
	for (int k = 0; k < 6; k++) {
		for (int j = 0; j < 4; j++) {
			if (c->ibo[k] == uniq[j]) {
				cnt[j]++;
			}
		}
	}
	int diag[2], opp[2], nd = 0, no = 0;
	for (int j = 0; j < 4; j++) {
		if (cnt[j] == 2 && nd < 2) {
			diag[nd++] = uniq[j];
		} else if (cnt[j] == 1 && no < 2) {
			opp[no++] = uniq[j];
		}
	}
	if (nd != 2 || no != 2) {
		return false;
	}
	/* Corners: p00 = opp[0], p10 = diag[0], p01 = diag[1], p11 = opp[1] (preserving winding of tri0). */
	int cid[4] = {opp[0], diag[0], diag[1], opp[1]};
	/* Check winding of (p00, p10, p01) against original triangle 0 (ibo[0], ibo[1], ibo[2]). */
	int t0[3] = {c->ibo[0], c->ibo[1], c->ibo[2]};
	bool hasOpp0 = (t0[0] == opp[0] || t0[1] == opp[0] || t0[2] == opp[0]);
	int refA = hasOpp0 ? opp[0] : opp[1];
	int posA = (t0[0] == refA) ? 0 : (t0[1] == refA) ? 1 : 2;
	int nextB = t0[(posA + 1) % 3];
	bool flipWinding = (hasOpp0 && nextB == diag[1]) || (!hasOpp0 && nextB == diag[0]);
	if (flipWinding) {
		int tmp = cid[1];
		cid[1] = cid[2];
		cid[2] = tmp;
	}
	float corners[64];
	for (int j = 0; j < 4; j++) {
		for (int s = 0; s < S3D_MAX_SLOTS; s++) {
			if ((mask & (1u << s)) == 0) {
				continue;
			}
			const float *src = (const float *)c->vbo[s];
			const float *p = &src[cid[j] * (int)c->attrStride[s] + (int)c->attrOff[s]];
			int fmt = (int)c->attrFmt[s];
			for (int k = 0; k < fmt; k++) {
				corners[j * totalFloats + dstOff[s] + k] = p[k];
			}
		}
	}
	/* Only subdivide large quads (edge > 500 units) where vertex depth can clamp outside [0, 1]. */
	float ex = corners[totalFloats + 0] - corners[0];
	float ey = corners[totalFloats + 1] - corners[1];
	float ez = corners[totalFloats + 2] - corners[2];
	float fx = corners[2 * totalFloats + 0] - corners[0];
	float fy = corners[2 * totalFloats + 1] - corners[1];
	float fz = corners[2 * totalFloats + 2] - corners[2];
	float lenU2 = ex * ex + ey * ey + ez * ez;
	float lenV2 = fx * fx + fy * fy + fz * fz;
	if (lenU2 < 2.5e5f && lenV2 < 2.5e5f) {
		return false;
	}
	float uMin = 0.0f, uMax = 1.0f, vMin = 0.0f, vMax = 1.0f;
	if ((lenU2 > 64e6f || lenV2 > 64e6f) && c->vconstCount >= 4) {
		/* Concentrate the 40x40 grid onto the near/mid visible patch around the camera so
		 * even 100000x100000 planes get ~150-unit cells and zero RESULT_COLOR clamping. */
		const float *M = c->vconst;
		float p0x = corners[0], p0y = corners[1], p0z = corners[2];
		float c0x = M[0] * p0x + M[1] * p0y + M[2] * p0z + M[3];
		float c0y = M[4] * p0x + M[5] * p0y + M[6] * p0z + M[7];
		float c0w = M[12] * p0x + M[13] * p0y + M[14] * p0z + M[15];
		float cux = M[0] * ex + M[1] * ey + M[2] * ez;
		float cuy = M[4] * ex + M[5] * ey + M[6] * ez;
		float cuw = M[12] * ex + M[13] * ey + M[14] * ez;
		float cvx = M[0] * fx + M[1] * fy + M[2] * fz;
		float cvy = M[4] * fx + M[5] * fy + M[6] * fz;
		float cvw = M[12] * fx + M[13] * fy + M[14] * fz;
		static const float rayXCam[9] = {-0.9f, 0.0f, 0.9f, -0.9f, 0.0f, 0.9f, -0.8f, 0.0f, 0.8f};
		static const float rayYCam[9] = {-0.9f, -0.9f, -0.9f, -0.35f, -0.35f, -0.35f, 0.2f, 0.2f, 0.2f};
		static const float rayXSh[9] = {-1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f};
		static const float rayYSh[9] = {-1.0f, -1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
		const float *rayX = isDepthPass ? rayXSh : rayXCam;
		const float *rayY = isDepthPass ? rayYSh : rayYCam;
		float wMin = isDepthPass ? 0.01f : 1.0f;
		float huMin = 1.0f, huMax = 0.0f, hvMin = 1.0f, hvMax = 0.0f;
		bool anyHit = false;
		for (int r = 0; r < 9; r++) {
			float sx = rayX[r], sy = rayY[r];
			float a11 = cux - sx * cuw, a12 = cvx - sx * cvw, b1 = sx * c0w - c0x;
			float a21 = cuy - sy * cuw, a22 = cvy - sy * cvw, b2 = sy * c0w - c0y;
			float det = a11 * a22 - a12 * a21;
			if (fabsf(det) > 1e-6f) {
				float u = (b1 * a22 - b2 * a12) / det;
				float v = (a11 * b2 - a21 * b1) / det;
				float w = c0w + u * cuw + v * cvw;
				if (w > wMin && w < 4000.0f && u >= -0.05f && u <= 1.05f && v >= -0.05f && v <= 1.05f) {
					float cu = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
					float cv = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
					if (cu < huMin) { huMin = cu; }
					if (cu > huMax) { huMax = cu; }
					if (cv < hvMin) { hvMin = cv; }
					if (cv > hvMax) { hvMax = cv; }
					anyHit = true;
				}
			}
		}
		if (anyHit) {
			float lenU = sqrtf(lenU2), lenV = sqrtf(lenV2);
			float padWorld = isDepthPass ? 200.0f : 2500.0f;
			float padU = lenU > 1.0f ? (padWorld / lenU) : 1.0f;
			float padV = lenV > 1.0f ? (padWorld / lenV) : 1.0f;
			uMin = floorf((huMin - padU) * 256.0f) / 256.0f;
			uMax = ceilf((huMax + padU) * 256.0f) / 256.0f;
			vMin = floorf((hvMin - padV) * 256.0f) / 256.0f;
			vMax = ceilf((hvMax + padV) * 256.0f) / 256.0f;
			if (uMin < 0.0f) { uMin = 0.0f; }
			if (uMax > 1.0f) { uMax = 1.0f; }
			if (vMin < 0.0f) { vMin = 0.0f; }
			if (vMax > 1.0f) { vMax = 1.0f; }
			if (uMax <= uMin + 1e-4f || vMax <= vMin + 1e-4f) {
				uMin = 0.0f; uMax = 1.0f; vMin = 0.0f; vMax = 1.0f;
			}
		}
	}
	if (gridIbo == NULL) {
		gridIbo = (uint16_t *)linearAlloc((size_t)NI * sizeof(uint16_t));
		if (gridIbo == NULL) {
			return false;
		}
		int w = 0;
		for (int y = 0; y < N; y++) {
			for (int x = 0; x < N; x++) {
				uint16_t i00 = (uint16_t)(y * (N + 1) + x);
				uint16_t i10 = (uint16_t)(i00 + 1);
				uint16_t i01 = (uint16_t)(i00 + (N + 1));
				uint16_t i11 = (uint16_t)(i01 + 1);
				gridIbo[w++] = i00;
				gridIbo[w++] = i10;
				gridIbo[w++] = i01;
				gridIbo[w++] = i10;
				gridIbo[w++] = i11;
				gridIbo[w++] = i01;
			}
		}
		GSPGPU_FlushDataCache(gridIbo, (u32)((size_t)NI * sizeof(uint16_t)));
	}
	if (gridVbo[slot] == NULL || totalFloats > gridCapFloats[slot]) {
		float *nv = (float *)linearAlloc((size_t)NV * (size_t)totalFloats * sizeof(float));
		if (nv == NULL) {
			return false;
		}
		if (gridVbo[slot] != NULL) {
			linearFree(gridVbo[slot]);
		}
		gridVbo[slot] = nv;
		gridCapFloats[slot] = totalFloats;
		cachedValid[slot] = false;
	}
	float bounds[4] = {uMin, uMax, vMin, vMax};
	size_t cornerBytes = (size_t)(4 * totalFloats) * sizeof(float);
	if (!cachedValid[slot] || cachedMask[slot] != mask || cachedStride[slot] != totalFloats ||
		memcmp(cachedBounds[slot], bounds, sizeof bounds) != 0 ||
		memcmp(cachedCorners[slot], corners, cornerBytes) != 0) {
		int w = 0;
		float uSpan = uMax - uMin, vSpan = vMax - vMin;
		for (int y = 0; y <= N; y++) {
			float v = vMin + ((float)y / (float)N) * vSpan;
			float iv = 1.0f - v;
			for (int x = 0; x <= N; x++) {
				float u = uMin + ((float)x / (float)N) * uSpan;
				float iu = 1.0f - u;
				float w00 = iu * iv, w10 = u * iv, w01 = iu * v, w11 = u * v;
				for (int k = 0; k < totalFloats; k++) {
					gridVbo[slot][w++] = w00 * corners[k] + w10 * corners[totalFloats + k] +
						w01 * corners[2 * totalFloats + k] + w11 * corners[3 * totalFloats + k];
				}
			}
		}
		GSPGPU_FlushDataCache(gridVbo[slot], (u32)((size_t)NV * (size_t)totalFloats * sizeof(float)));
		memcpy(cachedCorners[slot], corners, cornerBytes);
		memcpy(cachedBounds[slot], bounds, sizeof bounds);
		cachedMask[slot] = mask;
		cachedStride[slot] = totalFloats;
		cachedValid[slot] = true;
		static bool subdivNoted[2];
		if (!subdivNoted[slot]) {
			subdivNoted[slot] = true;
			pica_note("Stage3D PICA: shadow %s quad subdivided (%dx%d, mask=0x%x, stride=%d)",
				isDepthPass ? "caster" : "receiver", N, N, (unsigned)mask, totalFloats);
		}
	}
	memcpy(subCmd, c, offsetof(S3DCmd, vconst));
	for (int s = 0; s < S3D_MAX_SLOTS; s++) {
		if ((mask & (1u << s)) != 0) {
			subCmd->vbo[s] = gridVbo[slot];
			subCmd->attrOff[s] = (uint8_t)dstOff[s];
			subCmd->attrFmt[s] = c->attrFmt[s];
			subCmd->attrStride[s] = (uint8_t)totalFloats;
		}
	}
	subCmd->ibo = gridIbo;
	subCmd->idxCount = NI;
	return true;
}

static int s3d_cmp_draw(const S3DCmd *a, const S3DCmd *b, bool forShadow)
{
	if (forShadow) {
		if (a->shadowRtt != b->shadowRtt) { return a->shadowRtt < b->shadowRtt ? -1 : 1; }
		if (a->vprogShadow2 != b->vprogShadow2) { return (uintptr_t)a->vprogShadow2 < (uintptr_t)b->vprogShadow2 ? -1 : 1; }
		if (a->ibo != b->ibo) { return (uintptr_t)a->ibo < (uintptr_t)b->ibo ? -1 : 1; }
		return 0;
	}
	if (a->vprog != b->vprog) { return (uintptr_t)a->vprog < (uintptr_t)b->vprog ? -1 : 1; }
	if (a->litBump != b->litBump) { return a->litBump < b->litBump ? -1 : 1; }
	if (a->litEnvLights != b->litEnvLights) { return a->litEnvLights < b->litEnvLights ? -1 : 1; }
	uint8_t ga = s3d_gloss_bucket(a->litEnvGloss), gb = s3d_gloss_bucket(b->litEnvGloss);
	if (ga != gb) { return ga < gb ? -1 : 1; }
	if (a->normalTex != b->normalTex) { return (uintptr_t)a->normalTex < (uintptr_t)b->normalTex ? -1 : 1; }
	if (a->specTex != b->specTex) { return (uintptr_t)a->specTex < (uintptr_t)b->specTex ? -1 : 1; }
	if (a->tex != b->tex) { return (uintptr_t)a->tex < (uintptr_t)b->tex ? -1 : 1; }
	return 0;
}

/* Insertion sort for small/medium runs of order-independent draws (opaque Z-buffered runs,
 * commutative additive light passes, or shadow mask batches) to minimise PICA200 shader binds,
 * LightEnv switches, and GPU command-buffer restarts. */
static void s3d_sort_run(uint16_t *arr, int n, bool forShadow)
{
	for (int i = 1; i < n; i++) {
		uint16_t key = arr[i];
		const S3DCmd *kc = s3d_cmd_at((int)key);
		int j = i - 1;
		while (j >= 0 && s3d_cmp_draw(s3d_cmd_at((int)arr[j]), kc, forShadow) > 0) {
			arr[j + 1] = arr[j];
			j--;
		}
		arr[j + 1] = key;
	}
}

static void s3d_flush_shadow_masks(C3D_FrameBuf *fb, int vpW, int vpH, const S3DPart *part,
	const uint16_t *order, int fromIdx, int toIdx, int matchRt, bool hasDepth, float eyeOffset, float zConv,
	S3DVProg **lastProg, bool *lastAttrValid, uint32_t *lastAttrMask, void *lastVbo[S3D_MAX_SLOTS],
	uint8_t lastAttrOff[S3D_MAX_SLOTS], uint8_t lastAttrFmt[S3D_MAX_SLOTS], uint8_t lastAttrStride[S3D_MAX_SLOTS])
{
	if (fromIdx < 0 || fromIdx >= toIdx) {
		return;
	}
	static AS3_PLAIN uint16_t shOrder[1024];
	int shN = 0;
	for (int oi = fromIdx; oi < toIdx && shN < (int)(sizeof shOrder / sizeof shOrder[0]); oi++) {
		const S3DCmd *sc = s3d_cmd_at((int)order[oi]);
		if (sc->isClear || sc->rtIdx != matchRt || !sc->fplan.litShadowMap ||
			sc->shadowRtt < 0 || sc->shadowRtt >= S3D_MAX_RTT ||
			!s3dRtts[sc->shadowRtt].shadow || s3dRtts[sc->shadowRtt].rt == NULL || sc->vprogShadow2 == NULL) {
			continue;
		}
		shOrder[shN++] = order[oi];
	}
	if (shN == 0) {
		return;
	}
	if (shN > 1) {
		s3d_sort_run(shOrder, shN, true);
	}
	bool started = false;
	int curShRtt = -1;
	int curCull = -1;
	uint32_t curShFloorPack = 0xFFFFFFFFu;
	uint8_t curColorMask = 0xFFu;
	int curDepthCmp = -1;
	bool curDepthBias = false;
	C3D_AttrInfo attr;
	C3D_BufInfo buf;
	for (int oi = 0; oi < shN; oi++) {
		const S3DCmd *c = s3d_cmd_at((int)shOrder[oi]);
		if (c->isClear || c->rtIdx != matchRt || !c->fplan.litShadowMap ||
			c->shadowRtt < 0 || c->shadowRtt >= S3D_MAX_RTT ||
			!s3dRtts[c->shadowRtt].shadow || s3dRtts[c->shadowRtt].rt == NULL || c->vprogShadow2 == NULL) {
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
			s3dStencilWasOn = false;
			C3D_LightEnvBind(NULL);
			s3d_lit_env_reset();
			s3dFogCached = false;
			*lastProg = NULL;
			*lastAttrValid = false;
			memset(s3dLastVValid, 0, sizeof s3dLastVValid);
			started = false;
			curShRtt = -1;
			curCull = -1;
			curShFloorPack = 0xFFFFFFFFu;
			curColorMask = 0xFFu;
			curDepthCmp = -1;
			curDepthBias = false;
		}
		if (!started) {
			started = true;
			s3d_lit_env_unbind();
			s3d_fog_reset();
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			if (!s3dGpuShadow) {
				static const float shBias[4] = {0.020f, 0.020f, 0.020f, 1.0f};
				C3D_TexEnv *m0 = C3D_GetTexEnv(0);
				C3D_TexEnvColor(m0, 0xFFFFFFFFu);
				C3D_TexEnvSrc(m0, C3D_RGB, GPU_PRIMARY_COLOR, GPU_TEXTURE0, 0);
				C3D_TexEnvOpRgb(m0, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_R, 0);
				C3D_TexEnvFunc(m0, C3D_RGB, GPU_SUBTRACT);
				C3D_TexEnvScale(m0, C3D_Both, GPU_TEVSCALE_4);
				C3D_TexEnvSrc(m0, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(m0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *m1 = C3D_GetTexEnv(1);
				C3D_TexEnvColor(m1, s3d_pack_rgba(shBias));
				C3D_TexEnvSrc(m1, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(m1, C3D_RGB, GPU_SUBTRACT);
				C3D_TexEnvScale(m1, C3D_Both, GPU_TEVSCALE_4);
				C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(0, 1, 0, 0));
				C3D_TexEnv *m2 = C3D_GetTexEnv(2);
				C3D_TexEnvSrc(m2, C3D_RGB, GPU_PRIMARY_COLOR, GPU_TEXTURE1, 0);
				C3D_TexEnvOpRgb(m2, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_R, 0);
				C3D_TexEnvFunc(m2, C3D_RGB, GPU_SUBTRACT);
				C3D_TexEnvScale(m2, C3D_Both, GPU_TEVSCALE_4);
				C3D_TexEnv *m3 = C3D_GetTexEnv(3);
				C3D_TexEnvColor(m3, s3d_pack_rgba(shBias));
				C3D_TexEnvSrc(m3, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(m3, C3D_RGB, GPU_SUBTRACT);
				C3D_TexEnvScale(m3, C3D_Both, GPU_TEVSCALE_4);
				C3D_TexEnv *m4 = C3D_GetTexEnv(4);
				C3D_TexEnvSrc(m4, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
				C3D_TexEnvFunc(m4, C3D_RGB, GPU_ADD);
				C3D_TexEnvScale(m4, C3D_RGB, GPU_TEVSCALE_4);
			}
			C3D_TexEnv *m5 = C3D_GetTexEnv(5);
			C3D_TexEnvSrc(m5, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_CONSTANT);
			C3D_TexEnvOpRgb(m5, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
			if (s3dGpuShadow) { /* (unit 0 has compared: 1 in the light, 0 in the shadow) */
				C3D_TexEnvSrc(m5, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, GPU_CONSTANT);
				C3D_TexEnvOpRgb(m5, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
			}
			C3D_TexEnvFunc(m5, C3D_RGB, GPU_MULTIPLY_ADD);
			C3D_TexEnvSrc(m5, C3D_Alpha, GPU_CONSTANT, 0, 0);
			C3D_TexEnvFunc(m5, C3D_Alpha, GPU_REPLACE);
			C3D_AlphaTest(false, GPU_ALWAYS, 0);
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ZERO, GPU_DST_COLOR, GPU_ZERO);
			s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
		}
		if (c->shadowRtt != curShRtt) {
			if (s3dGpuShadow) {
				C3D_TexShadowParams(false, S3D_SHADOW_BIAS(s3dRtts[c->shadowRtt].texW));
			}
			C3D_TexBind(0, &s3dRtts[c->shadowRtt].tex);
			C3D_TexBind(1, s3dGpuShadow ? NULL : &s3dRtts[c->shadowRtt].tex);
			float pcf = s3dRtts[c->shadowRtt].texW > 0 ? (1.0f / (float)s3dRtts[c->shadowRtt].texW) : 0.001953125f;
			s3d_set_c92(pcf, pcf, 0.0f);
			curShRtt = c->shadowRtt;
		}
		float shFloor[4] = {0.28f, 0.24f, 0.22f, 1.0f};
		if (c->fplan.litApprox) {
			float ambMul = (c->litEnv && c->litDiffScale > 1u) ? (float)c->litDiffScale : 1.0f;
			for (int k = 0; k < 3; k++) {
				float a = c->fconst0[k] * ambMul;
				shFloor[k] = a < 0.22f ? 0.22f : a > 0.65f ? 0.65f : a;
			}
		}
		uint32_t floorPack = s3d_pack_rgba(shFloor);
		if (floorPack != curShFloorPack) {
			C3D_TexEnvColor(C3D_GetTexEnv(5), floorPack);
			curShFloorPack = floorPack;
		}
		if (c->vprogShadow2 != *lastProg) {
			C3D_BindProgram(&c->vprogShadow2->prog);
			if (c->vprogShadow2->maxConst <= 93) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 93, 0.15915494f, 2.0f, 4.0f, 0.225f);
				s3dLastVValid[93] = 0;
			}
			if (c->vprogShadow2->maxConst <= 94) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
				s3dLastVValid[94] = 0;
			}
			int maxA0s = c->vprogShadow2->hasRel ? ((int)c->vprogShadow2->maxConst - 1 - (int)c->vprogShadow2->maxRelOff) : 0;
			if (maxA0s < 0) {
				maxA0s = 0;
			}
			float sEye = part != NULL ? part->x : eyeOffset;
			float sConv = part != NULL ? 0.0f : zConv;
			float sFourth = part != NULL ? part->y : 0.0f;
			C3D_FVUnifSet(GPU_VERTEX_SHADER, 95, sEye, -sConv, (float)maxA0s, sFourth);
			*lastProg = c->vprogShadow2;
		}
		int shVcN = ((int)c->vprogShadow2->maxConst < c->vconstCount) ? (int)c->vprogShadow2->maxConst : c->vconstCount;
		for (int r = 0; r < shVcN; r++) {
			const float *fc = &c->vconst[r * 4];
			float sf[4] = {s3d_finite(fc[0]), s3d_finite(fc[1]), s3d_finite(fc[2]), s3d_finite(fc[3])};
			if (!s3dLastVValid[r] || memcmp(&s3dLastVConst[r * 4], sf, 16) != 0) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, r, sf[0], sf[1], sf[2], sf[3]);
				memcpy(&s3dLastVConst[r * 4], sf, 16);
				s3dLastVValid[r] = 1;
			}
		}
		S3DCmd subCmd;
		const S3DCmd *drawC = c;
		if (s3d_shadow_subdiv_quad(c, c->vprogShadow2, false, &subCmd)) {
			drawC = &subCmd;
		}
		if (!*lastAttrValid || *lastAttrMask != drawC->vprogShadow2->attrMask ||
			memcmp(lastVbo, drawC->vbo, sizeof(void *) * S3D_MAX_SLOTS) != 0 ||
			memcmp(lastAttrOff, drawC->attrOff, S3D_MAX_SLOTS) != 0 ||
			memcmp(lastAttrFmt, drawC->attrFmt, S3D_MAX_SLOTS) != 0 ||
			memcmp(lastAttrStride, drawC->attrStride, S3D_MAX_SLOTS) != 0) {
			if (!s3d_setup_attribs(&attr, &buf, drawC, drawC->vprogShadow2->attrMask)) {
				*lastAttrValid = false;
				continue;
			}
			*lastAttrValid = true;
			*lastAttrMask = drawC->vprogShadow2->attrMask;
			memcpy(lastVbo, drawC->vbo, sizeof(void *) * S3D_MAX_SLOTS);
			memcpy(lastAttrOff, drawC->attrOff, S3D_MAX_SLOTS);
			memcpy(lastAttrFmt, drawC->attrFmt, S3D_MAX_SLOTS);
			memcpy(lastAttrStride, drawC->attrStride, S3D_MAX_SLOTS);
		}
		if (drawC->cullFace != curCull) {
			C3D_CullFace(drawC->cullFace == 1 ? GPU_CULL_BACK_CCW : drawC->cullFace == 2 ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE);
			curCull = drawC->cullFace;
		}
		uint8_t cm = (uint8_t)(drawC->colorMask & 0x0F);
		int wantCmp = (drawC->fplan.hasKil && drawC == c) ? (int)GPU_EQUAL : (int)GPU_LEQUAL;
		bool wantBias = (drawC != c);
		if (wantBias != curDepthBias) {
			/* Subdivided large shadow-receiver quads can differ by 1-2 ULPs in 24-bit Z from
			 * the unsubdivided 2-triangle opaque pass depending on near-plane clip orientation. */
			C3D_DepthMap(true, -1.0f, wantBias ? -8.0e-6f : 0.0f);
			curDepthBias = wantBias;
		}
		if (cm != curColorMask || wantCmp != curDepthCmp) {
			C3D_DepthTest(hasDepth, (GPU_TESTFUNC)wantCmp, (GPU_WRITEMASK)cm);
			curColorMask = cm;
			curDepthCmp = wantCmp;
		}
		s3d_emit_draw_ex(drawC, false, false);
		static bool shRecvNoted;
		if (!shRecvNoted) {
			shRecvNoted = true;
			pica_note("Stage3D PICA: shadow receiver active (RGBA8 depth map slot %d, batched 2-tap TEV mask pass)", (int)c->shadowRtt);
		}
	}
	if (curDepthBias) {
		C3D_DepthMap(true, -1.0f, 0.0f);
	}
	if (started) {
		s3d_tex_bind(1, NULL);
		s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
	}
}

/* Anaglyph stereo combine: two distinct RTTs (left eye in fs0, right eye in fs1) combined via screen
 * or additive blend using disjoint RGB channel masks (e.g. red (1,0,0) + cyan (0,1,1) or green (0,1,0)).
 * When the 3DS stereoscopic 3D slider is active, we route fs0 directly to the left hardware eye and fs1
 * directly to the right hardware eye at full colour instead of anaglyph red/cyan tinting, and skip
 * extra synthetic stereo offset on those already-stereo eye RTTs. */
static bool s3d_is_anaglyph_combine(const S3DCmd *c)
{
	if (c == NULL || c->isClear || c->rtIdx != -1 || !c->fplan.hasTex2 || c->fplan.tex2Mul) {
		return false;
	}
	if (c->rttTex[0] < 0 || c->rttTex[1] < 0 || c->rttTex[0] == c->rttTex[1]) {
		return false;
	}
	float r0 = c->fconst0[0], g0 = c->fconst0[1], b0 = c->fconst0[2];
	float r1 = c->fconst1[0], g1 = c->fconst1[1], b1 = c->fconst1[2];
	float sum0 = r0 + g0 + b0, sum1 = r1 + g1 + b1;
	if (sum0 < 0.5f || sum1 < 0.5f || sum0 > 2.5f || sum1 > 2.5f) {
		return false;
	}
	float overlap = r0 * r1 + g0 * g1 + b0 * b1;
	return overlap < 0.05f;
}

static void s3d_replay_target(C3D_FrameBuf *fb, int vpW, int vpH, int8_t matchRt, float eyeOffset, float zConv, const S3DPart *part, int stereoEye)
{
	if (fb == NULL) {
		return;
	}
	const bool hasDepth = matchRt < 0 || s3dRtts[matchRt].depth;
	const bool gpuMap = s3dGpuShadow && matchRt >= 0 && s3dRtts[matchRt].shadow;
	C3D_SetFrameBuf(fb);
	C3D_SetViewport(part != NULL ? (u32)part->viewX : 0, part != NULL ? (u32)part->viewY : 0, (u32)vpW, (u32)vpH);
	s3d_scissor_none(part);
	C3D_DepthMap(true, -1.0f, 0.0f);
	C3D_FragOpMode(GPU_FRAGOPMODE_GL);
	C3D_ColorLogicOp(GPU_LOGICOP_COPY);
	C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
	s3dStencilWasOn = false;
	C3D_LightEnvBind(NULL);
	s3d_lit_env_reset();
	s3dFogCached = false;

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
	int shBatchStart = -1, shBatchEnd = -1;
	bool stStateValid = false;
	uint32_t stDepthKey = 0, stAlphaKey = 0, stBlendKey = 0;
	int stCull = -1;
	C3D_Tex *boundTex0 = NULL, *boundTex1 = NULL, *boundTex2 = NULL;
	uint32_t boundTex0Samp = 0xFFFFFFFFu, boundTex1Samp = 0xFFFFFFFFu, boundTex2Samp = 0xFFFFFFFFu;
	uint32_t lastTevMode = 0;
	uint32_t lastTevEnv0Col = 0;
	uint32_t lastTevEnv1Col = 0;
	bool c92IsDepth = false;
	static AS3_PLAIN uint16_t s3dOrder[4096];
	static AS3_PLAIN uint16_t s3dAddBuf[1024];
	int orderN = 0, addN = 0;
	int sortRunStart = -1;
	bool seenShOpaque = false;
	for (int ci = 0; ci < s3dCmdCount && orderN < (int)(sizeof s3dOrder / sizeof s3dOrder[0]); ci++) {
		const S3DCmd *cc = s3d_cmd_at(ci);
		if (cc->rtIdx != matchRt) {
			continue;
		}
		if (!cc->isClear && cc->idxCount <= 0) {
			continue;
		}
		/* Batch MultiPassMaterial additive hardware-lit passes after the opaque run so
		 * s3d_flush_shadow_masks runs ONCE per eye instead of thrashing on every material. */
		if (matchRt < 0 && seenShOpaque && !cc->isClear && cc->blendDst == 1 && !cc->depthMask &&
			cc->litEnv && !cc->fplan.unpremul && addN < (int)(sizeof s3dAddBuf / sizeof s3dAddBuf[0])) {
			s3dAddBuf[addN++] = (uint16_t)ci;
			continue;
		}
		bool sortableOpaque = (matchRt < 0 && !cc->isClear && cc->blendDst == 0 && cc->depthMask &&
			!s3d_cmd_stencil_active(cc) && cc->scissorWidth < 0 && cc->rttTex[0] < 0 && cc->rttTex[1] < 0 &&
			cc->envBlendTex == NULL);
		if (!sortableOpaque && sortRunStart >= 0) {
			if (orderN - sortRunStart > 1) {
				s3d_sort_run(&s3dOrder[sortRunStart], orderN - sortRunStart, false);
			}
			sortRunStart = -1;
		}
		if (cc->isClear || cc->blendDst != 0) {
			if (addN > 1) {
				s3d_sort_run(s3dAddBuf, addN, false);
			}
			for (int k = 0; k < addN && orderN < (int)(sizeof s3dOrder / sizeof s3dOrder[0]); k++) {
				s3dOrder[orderN++] = s3dAddBuf[k];
			}
			addN = 0;
			seenShOpaque = false;
		}
		if (sortableOpaque && sortRunStart < 0) {
			sortRunStart = orderN;
		}
		if (orderN < (int)(sizeof s3dOrder / sizeof s3dOrder[0])) {
			s3dOrder[orderN++] = (uint16_t)ci;
		}
		if (!cc->isClear && cc->blendDst == 0 && cc->fplan.litShadowMap && cc->shadowRtt >= 0 &&
			(cc->vprogShadow2 != NULL || cc->sh1Pass)) {
			seenShOpaque = true;
		}
	}
	if (sortRunStart >= 0 && orderN - sortRunStart > 1) {
		s3d_sort_run(&s3dOrder[sortRunStart], orderN - sortRunStart, false);
	}
	if (addN > 1) {
		s3d_sort_run(s3dAddBuf, addN, false);
	}
	for (int k = 0; k < addN && orderN < (int)(sizeof s3dOrder / sizeof s3dOrder[0]); k++) {
		s3dOrder[orderN++] = s3dAddBuf[k];
	}
	for (int oi = 0; oi < orderN; oi++) {
		int i = (int)s3dOrder[oi];
		const S3DCmd *c = s3d_cmd_at(i);
		if (shBatchStart >= 0 && (c->isClear || c->blendDst != 0)) {
			if (boundTex2 != NULL) {
				s3d_tex_bind(2, NULL);
				boundTex2 = NULL;
			}
			if (c92IsDepth) {
				s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
				c92IsDepth = false;
			}
			s3d_flush_shadow_masks(fb, vpW, vpH, part, s3dOrder, shBatchStart, shBatchEnd, matchRt, hasDepth, eyeOffset, zConv,
				&lastProg, &lastAttrValid, &lastAttrMask, lastVbo, lastAttrOff, lastAttrFmt, lastAttrStride);
			shBatchStart = shBatchEnd = -1;
			stStateValid = false;
			boundTex0 = boundTex1 = boundTex2 = NULL;
			boundTex0Samp = boundTex1Samp = boundTex2Samp = 0xFFFFFFFFu;
			lastTevMode = 0;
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
			s3dStencilWasOn = false;
			C3D_LightEnvBind(NULL);
			s3d_lit_env_reset();
			s3dFogCached = false;
			scOn = false;
			stStateValid = false;
			lastProg = NULL;
			lastAttrValid = false;
			boundTex0 = boundTex1 = boundTex2 = NULL;
			boundTex0Samp = boundTex1Samp = boundTex2Samp = 0xFFFFFFFFu;
			lastTevMode = 0;
			c92IsDepth = false;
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
				/* C3D_FrameBufClear submits a GX_MemoryFill immediately on the GX queue, whereas
				 * prior draws sit in the current PICA command buffer until split/end. Flush the
				 * command buffer first so clears never race ahead of draws sharing the same color
				 * or depth buffer (e.g. stereo Eye 1, S3DRttCube faces, or reused RTT slots). */
				if (s3dPendingDraws) {
					if (inRender && ++splits >= SPLIT_BUDGET) {
						restart_queue();
						C3D_SetFrameBuf(fb);
						C3D_SetViewport(part != NULL ? (u32)part->viewX : 0, part != NULL ? (u32)part->viewY : 0, (u32)vpW, (u32)vpH);
						s3d_scissor_none(part);
						C3D_DepthMap(true, -1.0f, 0.0f);
						C3D_FragOpMode(GPU_FRAGOPMODE_GL);
						C3D_ColorLogicOp(GPU_LOGICOP_COPY);
						C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
						C3D_LightEnvBind(NULL);
						s3d_lit_env_reset();
						s3dFogCached = false;
						scOn = false;
						stStateValid = false;
						lastProg = NULL;
						lastAttrValid = false;
						boundTex0 = boundTex1 = boundTex2 = NULL;
						boundTex0Samp = boundTex1Samp = boundTex2Samp = 0xFFFFFFFFu;
						lastTevMode = 0;
						c92IsDepth = false;
						memset(s3dLastVValid, 0, sizeof s3dLastVValid);
					} else {
						C3D_FrameSplit(0);
					}
					s3dPendingDraws = false;
				}
				uint32_t clearDepth = (c->clearDepth & 0xFFFFFFu) | (((uint32_t)c->clearStencil & 0xFFu) << 24);
				if (fb->depthFmt == GPU_RB_DEPTH16) {
					clearDepth = c->clearDepth >> 8; /* a texture's depth: the fill takes the low 16 bits (0.5 cleared to 1) */
				}
				/* (a map of the shadow unit: the farthest distance, and no shadow) */
				C3D_FrameBufClear(fb, bits, gpuMap ? 0xFFFFFFFFu : c->clearColor, clearDepth);
			}
			continue;
		}
		if (c->cullFace == 3) {
			continue;
		}
		if ((c->rttTex[0] >= 0 && s3dRtts[c->rttTex[0]].rt == NULL) || (c->rttTex[1] >= 0 && s3dRtts[c->rttTex[1]].rt == NULL)) {
			continue; /* its picture found no room: without one it would be a white area */
		}
		float drawEye = (c->rttTex[0] >= 0 || c->rttTex[1] >= 0) ? 0.0f : eyeOffset;
		float drawConv = (c->rttTex[0] >= 0 || c->rttTex[1] >= 0 || c->isSkybox) ? 0.0f : zConv;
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
				lastAttrValid = false;
				C3D_BindProgram(&c->vprog->prog);
			}
			if (c->vprog->maxConst <= 92 && !s3dLastVValid[92]) {
				s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
				s3dLastVValid[92] = 1;
			}
			if (c->vprog->maxConst <= 93 && !s3dLastVValid[93]) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 93, 0.15915494f, 2.0f, 4.0f, 0.225f);
				s3dLastVValid[93] = 1;
			}
			if (c->vprog->maxConst <= 94 && !s3dLastVValid[94]) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, 94, 0.0f, 1.0f, 0.5f, -1.0f);
				s3dLastVValid[94] = 1;
			}
			int baseVcN = (c->vprog != NULL && (int)c->vprog->maxConst < c->vconstCount) ? (int)c->vprog->maxConst : c->vconstCount;
			if (baseVcN > 92) {
				s3dLastVValid[92] = 0;
				s3dLastVValid[93] = 0;
				s3dLastVValid[94] = 0;
			}
			int maxA0 = c->vprog->hasRel ? ((int)c->vprog->maxConst - 1 - (int)c->vprog->maxRelOff) : 0;
			if (maxA0 < 0) {
				maxA0 = 0;
			}
			C3D_FVUnifSet(GPU_VERTEX_SHADER, 95, s3d_finite(drawEye), s3d_finite(-drawConv), (float)maxA0, s3d_finite(fourth));
			lastProg = c->vprog;
			lastEye = drawEye;
			lastConv = drawConv;
			lastBlur = fourth;
		}
		int baseVcN = (c->vprog != NULL && (int)c->vprog->maxConst < c->vconstCount) ? (int)c->vprog->maxConst : c->vconstCount;
		for (int r = 0; r < baseVcN; r++) {
			const float *fc = &c->vconst[r * 4];
			float sf[4] = {s3d_finite(fc[0]), s3d_finite(fc[1]), s3d_finite(fc[2]), s3d_finite(fc[3])};
			if (!s3dLastVValid[r] || memcmp(&s3dLastVConst[r * 4], sf, 16) != 0) {
				C3D_FVUnifSet(GPU_VERTEX_SHADER, r, sf[0], sf[1], sf[2], sf[3]);
				memcpy(&s3dLastVConst[r * 4], sf, 16);
				s3dLastVValid[r] = 1;
			}
		}

		S3DCmd depthSubCmd;
		const S3DCmd *attrC = c;
		if (c->fplan.depthPack && s3d_shadow_subdiv_quad(c, c->vprog, true, &depthSubCmd)) {
			attrC = &depthSubCmd;
		}
		if (!lastAttrValid || lastAttrMask != c->vprog->attrMask ||
			memcmp(lastVbo, attrC->vbo, sizeof lastVbo) != 0 ||
			memcmp(lastAttrOff, attrC->attrOff, sizeof lastAttrOff) != 0 ||
			memcmp(lastAttrFmt, attrC->attrFmt, sizeof lastAttrFmt) != 0 ||
			memcmp(lastAttrStride, attrC->attrStride, sizeof lastAttrStride) != 0) {
			if (!s3d_setup_attribs(&attr, &buf, attrC, c->vprog->attrMask)) {
				lastAttrValid = false;
				continue;
			}
			lastAttrValid = true;
			lastAttrMask = c->vprog->attrMask;
			memcpy(lastVbo, attrC->vbo, sizeof lastVbo);
			memcpy(lastAttrOff, attrC->attrOff, sizeof lastAttrOff);
			memcpy(lastAttrFmt, attrC->attrFmt, sizeof lastAttrFmt);
			memcpy(lastAttrStride, attrC->attrStride, sizeof lastAttrStride);
		}

		if (c->scissorWidth >= 0) {
			/* Scale logical scissor rect to physical VRAM target pixels (both back buffer and downscaled RTTs). */
			float kx = matchRt < 0 ? (s3dBackW > 0 ? (float)vpW / (float)s3dBackW : 1.0f)
				: (s3dRtts[matchRt].w > 0 ? (float)vpW / (float)s3dRtts[matchRt].w : 1.0f);
			float ky = matchRt < 0 ? (s3dBackH > 0 ? (float)vpH / (float)s3dBackH : 1.0f)
				: (s3dRtts[matchRt].h > 0 ? (float)vpH / (float)s3dRtts[matchRt].h : 1.0f);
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
		bool wantKil = c->fplan.hasKil && !c->fplan.projTex && !c->envReflectBump;
		int kilRef = 0;
		GPU_TESTFUNC kilFunc = GPU_GREATER; /* (kil on another value: alpha 0 goes) */
		if (wantKil && c->fplan.hasKilConst) {
			/* kil takes out alpha - k < 0: alpha k itself stays (flash/stage3d_render.c). The first byte that is not below k;
			   1/1000 of a byte is for a k like 128 / 255, which is a little more than that as a float */
			float kt = c->kilThreshold;
			kilFunc = kt > 1.0f ? GPU_NEVER : GPU_GEQUAL;
			kilRef = kt > 0.0f && kt <= 1.0f ? (int)ceilf(kt * 255.0f - 0.001f) : 0;
			static bool kilNoted;
			if (!kilNoted) {
				kilNoted = true;
				pica_note("Stage3D PICA: alpha cutout threshold from shader constant");
			}
		}
		GPU_WRITEMASK writeMask = (GPU_WRITEMASK)((c->colorMask & 0x0F) | (c->depthMask ? GPU_WRITE_DEPTH : 0));
		uint32_t depthKey = (hasDepth ? (1u << 16) : 0u) | ((uint32_t)(c->depthCompare & 0xFF) << 8) | (uint32_t)writeMask;
		if (!stStateValid || depthKey != stDepthKey) {
			if (hasDepth) {
				C3D_DepthTest(true, s3d_cmp(c->depthCompare), writeMask);
			} else {
				C3D_DepthTest(false, GPU_ALWAYS, (GPU_WRITEMASK)(writeMask & GPU_WRITE_COLOR));
			}
			stDepthKey = depthKey;
		}
		/* Match stage3d_render.c:3172 (y-down CW = area > 0 kept for cull=2/BACK -> GPU_CULL_FRONT_CCW keeps CW). */
		if (!stStateValid || c->cullFace != stCull) {
			C3D_CullFace(c->cullFace == 1 ? GPU_CULL_BACK_CCW : c->cullFace == 2 ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE);
			stCull = c->cullFace;
		}
		uint32_t alphaKey = (wantKil ? 0x10000u | (uint32_t)kilFunc << 8 : 0u) | (uint32_t)(kilRef & 0xFF);
		if (!stStateValid || alphaKey != stAlphaKey) {
			C3D_AlphaTest(wantKil, kilFunc, kilRef);
			stAlphaKey = alphaKey;
		}
		uint32_t blendKey = ((uint32_t)(c->blendSrc & 0xFF) << 8) | (uint32_t)(c->blendDst & 0xFF);
		if (!stStateValid || blendKey != stBlendKey) {
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
				s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst),
				s3d_blend_fac(c->blendSrc), s3d_blend_fac(c->blendDst));
			stBlendKey = blendKey;
		}
		stStateValid = true;

		C3D_Tex *t0 = c->rttTex[0] >= 0 ? (s3dRtts[c->rttTex[0]].rt != NULL ? &s3dRtts[c->rttTex[0]].tex : NULL) : c->tex;
		C3D_Tex *t1 = c->rttTex[1] >= 0 ? (s3dRtts[c->rttTex[1]].rt != NULL ? &s3dRtts[c->rttTex[1]].tex : NULL) : c->tex2;

		if (gpuMap) {
			/* The shadow unit keeps the nearest depth of the position, whatever the program makes of it, where the combiners'
			   green is 0. Its map is this target, and nothing else of the pixel is used. */
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *none = C3D_GetTexEnv(0);
			C3D_TexEnvSrc(none, C3D_Both, GPU_CONSTANT, 0, 0);
			C3D_TexEnvFunc(none, C3D_Both, GPU_REPLACE);
			C3D_TexEnvColor(none, 0);
			C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
			C3D_AlphaTest(false, GPU_ALWAYS, 0);
			C3D_FragOpMode(GPU_FRAGOPMODE_SHADOW);
			s3d_emit_draw(attrC);
			C3D_FragOpMode(GPU_FRAGOPMODE_GL);
			stStateValid = false;
			lastTevMode = 0;
			static bool unitNoted;
			if (!unitNoted) {
				unitNoted = true;
				pica_note("Stage3D PICA: shadow map drawn by the shadow unit (target %d)", (int)matchRt);
			}
			continue;
		}
		if (c92IsDepth && !c->fplan.depthPack) {
			if (c->vprog != NULL && c->vprog->maxConst <= 92) {
				s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
			}
			c92IsDepth = false;
		}
		if (c->fplan.depthPack) {
			/* Shadow depth pass: light z arrives as PRIMARY_COLOR and is stored in RGB. */
			if (boundTex1 != NULL) {
				s3d_tex_bind(1, NULL);
				boundTex1 = NULL;
				boundTex1Samp = 0xFFFFFFFFu;
			}
			if (boundTex2 != NULL) {
				s3d_tex_bind(2, NULL);
				boundTex2 = NULL;
				boundTex2Samp = 0xFFFFFFFFu;
			}
			if (!c92IsDepth && c->vprog != NULL && c->vprog->maxConst <= 92) {
				s3d_set_c92(0.0f, 1.0f, 0.0f);
				c92IsDepth = true;
			}
			if (lastTevMode != 0x100u) {
				for (int st = 0; st < 6; st++) {
					C3D_TexEnvInit(C3D_GetTexEnv(st));
				}
				C3D_TexEnvBufUpdate(C3D_Both, 0);
				C3D_TexEnv *dp0 = C3D_GetTexEnv(0);
				C3D_TexEnvSrc(dp0, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
				C3D_TexEnvFunc(dp0, C3D_Both, GPU_REPLACE);
				lastTevMode = 0x100u;
			}
			s3d_emit_draw(attrC);
			static bool dpNoted;
			if (!dpNoted) {
				dpNoted = true;
				pica_note("Stage3D PICA: shadow depth pass rendered (RGBA8 depth map, target %d)", (int)matchRt);
			}
			continue;
		}

		bool isDefaultLitFast = !c->procTex && !c->fplan.tevChain && !c->fplan.terrainSplat &&
			!c->fplan.zfade && !c->procTex2 && !(c->fplan.hasTex2 && t0 != NULL && t1 != NULL) &&
			t0 != NULL && c->litEnv && !c->fplan.projTex && !c->fplan.brightPass && !c->fplan.blurApprox &&
			!(c->envReflectBump && c->envBlendTex != NULL && c->normalTex != NULL) &&
			c->probeTex == NULL && c->ambientTex == NULL;
		if (isDefaultLitFast) {
			bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
			uint32_t wrapMode = (c->fplan.sampFlags >> 20) & 3u;
			uint32_t samp0Key = (c->cubeRtt >= 0 ? 0x100u : 0u) | (c->rttTex[0] >= 0 ? 0x200u : 0u) |
				(c->fplan.isCube ? 0x400u : 0u) | (lin ? 0x10u : 0u) | wrapMode;
			bool useSh1 = c->sh1Pass && c->shadowRtt >= 0 && c->shadowRtt < S3D_MAX_RTT &&
				s3dRtts[c->shadowRtt].shadow && s3dRtts[c->shadowRtt].rt != NULL;
			const bool unitSh1 = useSh1 && s3dGpuShadow; /* the map on unit 0, the picture on unit 1 */
			const int t0Unit = unitSh1 ? 1 : 0;
			if (unitSh1 && (boundTex0 != &s3dRtts[c->shadowRtt].tex || boundTex0Samp != 0x800u)) {
				C3D_TexShadowParams(false, S3D_SHADOW_BIAS(s3dRtts[c->shadowRtt].texW));
				C3D_TexBind(0, &s3dRtts[c->shadowRtt].tex);
				boundTex0 = &s3dRtts[c->shadowRtt].tex;
				boundTex0Samp = 0x800u;
			}
			if (t0 != (unitSh1 ? boundTex1 : boundTex0) || samp0Key != (unitSh1 ? boundTex1Samp : boundTex0Samp)) {
				if (c->cubeRtt >= 0) {
					C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(t0, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				} else if (c->rttTex[0] < 0 && !c->fplan.isCube && c->fplan.hasTex) {
					C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(t0, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
				}
				C3D_TexBind(t0Unit, t0);
				if (unitSh1) {
					boundTex1 = t0;
					boundTex1Samp = samp0Key;
				} else {
					boundTex0 = t0;
					boundTex0Samp = samp0Key;
				}
			}
			C3D_Tex *wantT1 = unitSh1 ? NULL : useSh1 ? &s3dRtts[c->shadowRtt].tex :
				(c->litBump && c->normalTex != NULL) ? c->normalTex : NULL;
			uint32_t samp1Key = 0;
			if (wantT1 != NULL) {
				if (useSh1) {
					samp1Key = 0x100u;
					if (wantT1 != boundTex1 || samp1Key != boundTex1Samp) {
						C3D_TexBind(1, wantT1);
						boundTex1 = wantT1;
						boundTex1Samp = samp1Key;
					}
				} else {
					bool nlin = ((c->fplan.litNormalSampFlags >> 28) & 0xFu) != 0;
					uint32_t nwm = (c->fplan.litNormalSampFlags >> 20) & 3u;
					samp1Key = (nlin ? 0x10u : 0u) | nwm;
					if (wantT1 != boundTex1 || samp1Key != boundTex1Samp) {
						C3D_TexSetFilter(wantT1, nlin ? GPU_LINEAR : GPU_NEAREST, nlin ? GPU_LINEAR : GPU_NEAREST);
						C3D_TexSetWrap(wantT1, s3d_wrap_u(nwm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
							s3d_wrap_v(nwm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
						C3D_TexBind(1, wantT1);
						boundTex1 = wantT1;
						boundTex1Samp = samp1Key;
					}
					if (c->hasNormalUvOff && c->vprog != NULL && c->vprog->maxConst <= 92) {
						s3d_set_c92(c->normalUvOff[0], c->normalUvOff[1], 0.0f);
					}
				}
			} else if (boundTex1 != NULL && !unitSh1) {
				s3d_tex_bind(1, NULL);
				boundTex1 = NULL;
				boundTex1Samp = 0xFFFFFFFFu;
			}
			C3D_Tex *wantT2 = (c->fplan.litApprox && c->fplan.litAdd && c->specTex != NULL) ? c->specTex : NULL;
			if (wantT2 != NULL) {
				uint32_t samp2Key = (lin ? 0x10u : 0u) | wrapMode;
				static bool specTexNoted;
				if (!specTexNoted) {
					specTexNoted = true;
					pica_note("Stage3D PICA: hardware specularMap active on Unit 2 (TEX2 * FRAGMENT_SECONDARY_COLOR)");
				}
				if (wantT2 != boundTex2 || samp2Key != boundTex2Samp) {
					C3D_TexSetFilter(wantT2, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(wantT2, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
					C3D_TexBind(2, wantT2);
					boundTex2 = wantT2;
					boundTex2Samp = samp2Key;
				}
			} else if (boundTex2 != NULL) {
				s3d_tex_bind(2, NULL);
				boundTex2 = NULL;
				boundTex2Samp = 0xFFFFFFFFu;
			}
			uint32_t tevMode = 1u |
				((c->litDiffScale > 1u ? 1u : 0u) << 1) |
				((c->fplan.litApprox && c->fplan.litAdd) ? (1u << 2) : 0u) |
				(wantT2 != NULL ? (1u << 3) : 0u) |
				((c->litSpecScale >= 4u ? 2u : c->litSpecScale > 1u ? 1u : 0u) << 4) |
				(useSh1 ? (1u << 6) : 0u);
			uint32_t env0Col = s3d_pack_rgba(c->fconst0);
			if (tevMode != lastTevMode) {
				for (int st = 0; st < 6; st++) {
					C3D_TexEnvInit(C3D_GetTexEnv(st));
				}
				C3D_TexEnvBufUpdate(C3D_Both, 0);
				if (useSh1) {
					static bool sh1Noted;
					if (!sh1Noted) {
						sh1Noted = true;
						pica_note("Stage3D PICA: unified 1-pass hardware shadow receiver active (Unit 1 depth map + LightEnv)");
					}
					static const float sh1Bias[4] = {0.020f, 0.020f, 0.020f, 1.0f};
					C3D_TexEnv *s0 = C3D_GetTexEnv(0);
					C3D_TexEnvSrc(s0, C3D_RGB, GPU_PRIMARY_COLOR, GPU_TEXTURE1, 0);
					C3D_TexEnvOpRgb(s0, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_R, 0);
					C3D_TexEnvFunc(s0, C3D_RGB, GPU_SUBTRACT);
					C3D_TexEnvScale(s0, C3D_RGB, GPU_TEVSCALE_4);
					C3D_TexEnvSrc(s0, C3D_Alpha, GPU_TEXTURE0, 0, 0);
					C3D_TexEnvFunc(s0, C3D_Alpha, GPU_REPLACE);
					C3D_TexEnv *s1 = C3D_GetTexEnv(1);
					C3D_TexEnvColor(s1, s3d_pack_rgba(sh1Bias));
					C3D_TexEnvSrc(s1, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(s1, C3D_RGB, GPU_SUBTRACT);
					C3D_TexEnvScale(s1, C3D_RGB, GPU_TEVSCALE_4);
					C3D_TexEnvSrc(s1, C3D_Alpha, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(s1, C3D_Alpha, GPU_REPLACE);
					C3D_TexEnv *s2 = C3D_GetTexEnv(2);
					C3D_TexEnvColor(s2, env0Col);
					C3D_TexEnvSrc(s2, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_PREVIOUS, GPU_CONSTANT);
					C3D_TexEnvOpRgb(s2, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
					C3D_TexEnvFunc(s2, C3D_RGB, GPU_MULTIPLY_ADD);
					if (c->litDiffScale > 1u) {
						C3D_TexEnvScale(s2, C3D_RGB, GPU_TEVSCALE_2);
					}
					C3D_TexEnvSrc(s2, C3D_Alpha, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(s2, C3D_Alpha, GPU_REPLACE);
					if (unitSh1) { /* compared already: the first stage does all of it, and the next two hand it on */
						C3D_TexEnvInit(s0);
						C3D_TexEnvInit(s1);
						C3D_TexEnvInit(s2);
						C3D_TexEnvColor(s0, env0Col);
						C3D_TexEnvSrc(s0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_TEXTURE0, GPU_CONSTANT);
						C3D_TexEnvFunc(s0, C3D_RGB, GPU_MULTIPLY_ADD);
						if (c->litDiffScale > 1u) {
							C3D_TexEnvScale(s0, C3D_RGB, GPU_TEVSCALE_2);
						}
						C3D_TexEnvSrc(s0, C3D_Alpha, GPU_TEXTURE1, 0, 0);
						C3D_TexEnvFunc(s0, C3D_Alpha, GPU_REPLACE);
					}
					C3D_TexEnv *s3 = C3D_GetTexEnv(3);
					C3D_TexEnvSrc(s3, C3D_RGB, GPU_PREVIOUS, unitSh1 ? GPU_TEXTURE1 : GPU_TEXTURE0, 0);
					C3D_TexEnvFunc(s3, C3D_RGB, GPU_MODULATE);
					C3D_TexEnvSrc(s3, C3D_Alpha, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(s3, C3D_Alpha, GPU_REPLACE);
					if (c->fplan.litApprox && c->fplan.litAdd) {
						if (wantT2 != NULL) {
							C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(0, 0, 0, 1));
							C3D_TexEnv *s4 = C3D_GetTexEnv(4);
							C3D_TexEnvSrc(s4, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, GPU_TEXTURE2, 0);
							C3D_TexEnvOpRgb(s4, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_R, 0);
							C3D_TexEnvFunc(s4, C3D_RGB, GPU_MODULATE);
							if (c->litSpecScale > 1u) {
								C3D_TexEnvScale(s4, C3D_RGB, c->litSpecScale >= 4u ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
							}
							C3D_TexEnvSrc(s4, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(s4, C3D_Alpha, GPU_REPLACE);
							C3D_TexEnv *s5 = C3D_GetTexEnv(5);
							C3D_TexEnvSrc(s5, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
							C3D_TexEnvFunc(s5, C3D_RGB, GPU_ADD);
							C3D_TexEnvSrc(s5, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(s5, C3D_Alpha, GPU_REPLACE);
						} else if (c->litSpecScale > 1u) {
							C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(0, 0, 0, 1));
							C3D_TexEnv *s4 = C3D_GetTexEnv(4);
							C3D_TexEnvSrc(s4, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, 0, 0);
							C3D_TexEnvFunc(s4, C3D_RGB, GPU_REPLACE);
							C3D_TexEnvScale(s4, C3D_RGB, c->litSpecScale >= 4u ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
							C3D_TexEnvSrc(s4, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(s4, C3D_Alpha, GPU_REPLACE);
							C3D_TexEnv *s5 = C3D_GetTexEnv(5);
							C3D_TexEnvSrc(s5, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
							C3D_TexEnvFunc(s5, C3D_RGB, GPU_ADD);
							C3D_TexEnvSrc(s5, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(s5, C3D_Alpha, GPU_REPLACE);
						} else {
							C3D_TexEnv *s4 = C3D_GetTexEnv(4);
							C3D_TexEnvSrc(s4, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
							C3D_TexEnvFunc(s4, C3D_RGB, GPU_ADD);
							C3D_TexEnvSrc(s4, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(s4, C3D_Alpha, GPU_REPLACE);
						}
					}
				} else {
					C3D_TexEnv *env0 = C3D_GetTexEnv(0);
					C3D_TexEnvColor(env0, env0Col);
					C3D_TexEnvSrc(env0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(env0, C3D_RGB, GPU_ADD);
					if (c->litDiffScale > 1u) {
						C3D_TexEnvScale(env0, C3D_RGB, GPU_TEVSCALE_2);
					}
					C3D_TexEnvSrc(env0, C3D_Alpha, GPU_CONSTANT, 0, 0);
					C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
					C3D_TexEnv *envL = C3D_GetTexEnv(1);
					C3D_TexEnvSrc(envL, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
					C3D_TexEnvFunc(envL, C3D_RGB, GPU_MODULATE);
					C3D_TexEnvSrc(envL, C3D_Alpha, GPU_TEXTURE0, 0, 0);
					C3D_TexEnvFunc(envL, C3D_Alpha, GPU_REPLACE);
					if (c->fplan.litApprox && c->fplan.litAdd) {
						if (wantT2 != NULL) {
							C3D_TexEnvBufUpdate(C3D_RGB, 1u << 1);
							C3D_TexEnv *envSp = C3D_GetTexEnv(2);
							C3D_TexEnvSrc(envSp, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, GPU_TEXTURE2, 0);
							C3D_TexEnvOpRgb(envSp, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_R, 0);
							C3D_TexEnvFunc(envSp, C3D_RGB, GPU_MODULATE);
							if (c->litSpecScale > 1u) {
								C3D_TexEnvScale(envSp, C3D_RGB, c->litSpecScale >= 4u ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
							}
							C3D_TexEnvSrc(envSp, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(envSp, C3D_Alpha, GPU_REPLACE);
							C3D_TexEnv *envS = C3D_GetTexEnv(3);
							C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
							C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
							C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
						} else if (c->litSpecScale > 1u) {
							C3D_TexEnvBufUpdate(C3D_RGB, 1u << 1);
							C3D_TexEnv *envSp = C3D_GetTexEnv(2);
							C3D_TexEnvSrc(envSp, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, 0, 0);
							C3D_TexEnvFunc(envSp, C3D_RGB, GPU_REPLACE);
							C3D_TexEnvScale(envSp, C3D_RGB, c->litSpecScale >= 4u ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
							C3D_TexEnvSrc(envSp, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(envSp, C3D_Alpha, GPU_REPLACE);
							C3D_TexEnv *envS = C3D_GetTexEnv(3);
							C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
							C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
							C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
						} else {
							C3D_TexEnv *envS = C3D_GetTexEnv(2);
							C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
							C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
							C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
							C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
						}
					}
				}
				lastTevMode = tevMode;
				lastTevEnv0Col = env0Col;
			} else if (env0Col != lastTevEnv0Col) {
				C3D_TexEnvColor(C3D_GetTexEnv(useSh1 && !unitSh1 ? 2 : 0), env0Col);
				lastTevEnv0Col = env0Col;
			}
			s3d_emit_draw(c);
			if (!useSh1 && wantT1 != NULL && c->hasNormalUvOff && c->vprog != NULL && c->vprog->maxConst <= 92) {
				s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
			}
			if (!useSh1 && c->fplan.litShadowMap && c->shadowRtt >= 0 && c->vprogShadow2 != NULL) {
				if (shBatchStart < 0) { shBatchStart = oi; }
				shBatchEnd = oi + 1;
			}
			if (c->envBlendTex != NULL) {
				if (boundTex1 != NULL) {
					s3d_tex_bind(1, NULL);
					boundTex1 = NULL;
					boundTex1Samp = 0xFFFFFFFFu;
				}
				if (boundTex2 != NULL) {
					s3d_tex_bind(2, NULL);
					boundTex2 = NULL;
					boundTex2Samp = 0xFFFFFFFFu;
				}
				s3d_emit_env_blend(c, hasDepth, drawEye, drawConv, fourth, &lastProg);
				stStateValid = false;
				boundTex0 = NULL;
				boundTex0Samp = 0xFFFFFFFFu;
				lastTevMode = 0;
			}
			rttDraws++;
			continue;
		}
		bool isDefaultUnlitTexFast = !c->procTex && !c->fplan.tevChain && !c->fplan.terrainSplat &&
			!c->fplan.zfade && !c->procTex2 && !(c->fplan.hasTex2 && t0 != NULL && t1 != NULL) &&
			t0 != NULL && !c->litEnv && !c->fplan.projTex && !c->fplan.brightPass && !c->fplan.blurApprox;
		if (isDefaultUnlitTexFast) {
			bool lin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
			uint32_t wrapMode = (c->fplan.sampFlags >> 20) & 3u;
			uint32_t samp0Key = (c->cubeRtt >= 0 ? 0x100u : 0u) | (c->rttTex[0] >= 0 ? 0x200u : 0u) |
				(c->fplan.isCube ? 0x400u : 0u) | (lin ? 0x10u : 0u) | wrapMode;
			if (t0 != boundTex0 || samp0Key != boundTex0Samp) {
				if (c->cubeRtt >= 0) {
					C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(t0, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				} else if (c->rttTex[0] < 0 && !c->fplan.isCube && c->fplan.hasTex) {
					C3D_TexSetFilter(t0, lin ? GPU_LINEAR : GPU_NEAREST, lin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(t0, s3d_wrap_u(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(wrapMode) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
				}
				C3D_TexBind(0, t0);
				boundTex0 = t0;
				boundTex0Samp = samp0Key;
			}
			if (boundTex1 != NULL) {
				s3d_tex_bind(1, NULL);
				boundTex1 = NULL;
				boundTex1Samp = 0xFFFFFFFFu;
			}
			if (boundTex2 != NULL) {
				s3d_tex_bind(2, NULL);
				boundTex2 = NULL;
				boundTex2Samp = 0xFFFFFFFFu;
			}
			bool wantAdd = c->fplan.litApprox && c->fplan.litAdd;
			uint32_t tevMode = 0x200u | (c->fplan.hasConstMul ? 1u : 0u) | (wantAdd ? 2u : 0u);
			uint32_t env0Col = c->fplan.hasConstMul ? s3d_pack_rgba(c->fconst0) : 0u;
			uint32_t env1Col = wantAdd ? s3d_pack_rgba(c->fconst1) : 0u;
			if (tevMode != lastTevMode) {
				for (int st = 0; st < 6; st++) {
					C3D_TexEnvInit(C3D_GetTexEnv(st));
				}
				C3D_TexEnvBufUpdate(C3D_Both, 0);
				C3D_TexEnv *env0 = C3D_GetTexEnv(0);
				if (c->fplan.hasConstMul) {
					C3D_TexEnvColor(env0, env0Col);
					C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE0, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(env0, C3D_Both, GPU_MODULATE);
				} else {
					C3D_TexEnvSrc(env0, C3D_Both, GPU_TEXTURE0, 0, 0);
					C3D_TexEnvFunc(env0, C3D_Both, GPU_REPLACE);
				}
				if (wantAdd) {
					static bool litNotedFast;
					if (!litNotedFast) {
						litNotedFast = true;
						pica_note("Stage3D PICA: lit shader approximation (albedo * light + spec tint)");
					}
					C3D_TexEnv *env1 = C3D_GetTexEnv(1);
					C3D_TexEnvColor(env1, env1Col);
					C3D_TexEnvSrc(env1, C3D_Both, GPU_PREVIOUS, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(env1, C3D_Both, GPU_ADD);
				}
				lastTevMode = tevMode;
				lastTevEnv0Col = env0Col;
				lastTevEnv1Col = env1Col;
			} else {
				if (c->fplan.hasConstMul && env0Col != lastTevEnv0Col) {
					C3D_TexEnvColor(C3D_GetTexEnv(0), env0Col);
					lastTevEnv0Col = env0Col;
				}
				if (wantAdd && env1Col != lastTevEnv1Col) {
					C3D_TexEnvColor(C3D_GetTexEnv(1), env1Col);
					lastTevEnv1Col = env1Col;
				}
			}
			s3d_emit_draw(c);
			if (c->fplan.litShadowMap && c->shadowRtt >= 0 && c->vprogShadow2 != NULL) {
				if (shBatchStart < 0) { shBatchStart = oi; }
				shBatchEnd = oi + 1;
			}
			if (c->envBlendTex != NULL) {
				s3d_emit_env_blend(c, hasDepth, drawEye, drawConv, fourth, &lastProg);
				stStateValid = false;
				boundTex0 = NULL;
				boundTex0Samp = 0xFFFFFFFFu;
				lastTevMode = 0;
			}
			rttDraws++;
			continue;
		}
		if (boundTex1 != NULL) {
			s3d_tex_bind(1, NULL);
			boundTex1 = NULL;
			boundTex1Samp = 0xFFFFFFFFu;
		}
		if (boundTex2 != NULL) {
			s3d_tex_bind(2, NULL);
			boundTex2 = NULL;
			boundTex2Samp = 0xFFFFFFFFu;
		}
		boundTex0 = NULL;
		boundTex0Samp = 0xFFFFFFFFu;
		lastTevMode = 0;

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
				s3d_tex_bind(0, t0);
			}
			if (c->fplan.hasTex2 && t1 != NULL) {
				if (c->rttTex[1] < 0) {
					bool lin2 = ((c->fplan.sampFlags2 >> 28) & 0xFu) != 0;
					uint32_t wm2 = (c->fplan.sampFlags2 >> 20) & 3u;
					C3D_TexSetFilter(t1, lin2 ? GPU_LINEAR : GPU_NEAREST, lin2 ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(t1, s3d_wrap_u(wm2) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(wm2) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
				}
				s3d_tex_bind(1, t1);
			}
			for (int st = 0; st < (int)c->fplan.tevStageCount; st++) {
				C3D_TexEnv *env = C3D_GetTexEnv(st);
				uint8_t leaf = c->fplan.tevLeaf[st];
				GPU_TEVSRC lsrc = leaf == 1 ? GPU_TEXTURE0 : leaf == 2 ? GPU_TEXTURE1 : leaf == 3 ? GPU_PRIMARY_COLOR : leaf == 4 ? GPU_PREVIOUS : GPU_CONSTANT;
				if (leaf == 0) {
					C3D_TexEnvColor(env, s3d_pack_rgba(c->tevColor[st]));
				}
				const uint8_t fn = st == 0 ? 0u : c->fplan.tevFunc[st];
				if (fn != 0 && c->fplan.tevScale[st] != 0) {
					C3D_TexEnvScale(env, C3D_Both, c->fplan.tevScale[st] == 1 ? GPU_TEVSCALE_2 : GPU_TEVSCALE_4);
				}
				if (fn == 5) {
					C3D_TexEnvSrc(env, C3D_RGB, lsrc, GPU_PREVIOUS, GPU_PREVIOUS);
					C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR);
					C3D_TexEnvFunc(env, C3D_RGB, GPU_MULTIPLY_ADD);
					C3D_TexEnvSrc(env, C3D_Alpha, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
					continue;
				}
				/* the two operands with one component for all or xyzw (a constant is in order already) */
				static const GPU_TEVOP_RGB rgbOf[4] = {GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_G, GPU_TEVOP_RGB_SRC_B, GPU_TEVOP_RGB_SRC_ALPHA};
				static const GPU_TEVOP_A alphaOf[4] = {GPU_TEVOP_A_SRC_R, GPU_TEVOP_A_SRC_G, GPU_TEVOP_A_SRC_B, GPU_TEVOP_A_SRC_ALPHA};
				const uint8_t swz[2] = {(uint8_t)(c->fplan.tevPrevSwz[st] ^ 0xE4u), leaf == 0 ? 0xE4u : (uint8_t)(c->fplan.tevLeafSwz[st] ^ 0xE4u)};
				const GPU_TEVSRC src[2] = {GPU_PREVIOUS, lsrc};
				const int a = fn == 1 || fn == 2 || fn == 4 ? 0 : 1;
				GPU_TEVOP_RGB rgb[2];
				for (int k = 0; k < 2; k++) {
					rgb[k] = (swz[k] & 0x3Fu) == 0x24u ? GPU_TEVOP_RGB_SRC_COLOR : rgbOf[swz[k] & 3u];
				}
				C3D_TexEnvSrc(env, C3D_Both, src[a], src[1 - a], 0);
				C3D_TexEnvOpRgb(env, rgb[a], rgb[1 - a], GPU_TEVOP_RGB_SRC_COLOR);
				C3D_TexEnvOpAlpha(env, alphaOf[swz[a] >> 6], alphaOf[swz[1 - a] >> 6], GPU_TEVOP_A_SRC_ALPHA);
				C3D_TexEnvFunc(env, C3D_Both, fn == 1 ? GPU_MODULATE : fn == 2 ? GPU_ADD : fn == 3 || fn == 4 ? GPU_SUBTRACT : GPU_REPLACE);
				for (int k = 0; k < 2; k++) { /* what the mask leaves out */
					if ((c->fplan.tevKeeps[st] >> k & 1u) == 0) {
						continue;
					}
					const C3D_TexEnvMode part = k == 0 ? C3D_RGB : C3D_Alpha;
					C3D_TexEnvSrc(env, part, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(env, part, GPU_REPLACE);
					C3D_TexEnvScale(env, part, GPU_TEVSCALE_1);
					if (k == 0) {
						C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
					} else {
						C3D_TexEnvOpAlpha(env, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA);
					}
				}
			}
			s3d_emit_draw(c);
			rttDraws++;
			continue;
		}
		if (c->fplan.terrainSplat && t0 != NULL && t1 != NULL && c->tex3 != NULL) {
			if (c->vprog != NULL && c->vprog->maxConst <= 92) {
				s3d_set_c92(c->splatTile[0], c->splatTile[1], 1.0f);
			}
			C3D_TexSetWrap(t0, GPU_REPEAT, GPU_REPEAT);
			C3D_TexSetWrap(c->tex3, GPU_REPEAT, GPU_REPEAT);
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
			/* stage 1: layer0 * (1 - mask.ch) */
			C3D_TexEnv *e1 = C3D_GetTexEnv(1);
			C3D_TexEnvSrc(e1, C3D_Both, GPU_PREVIOUS, GPU_TEXTURE1, 0);
			C3D_TexEnvOpRgb(e1, GPU_TEVOP_RGB_SRC_COLOR,
				c->fplan.splatMaskComp ? GPU_TEVOP_RGB_ONE_MINUS_SRC_G : GPU_TEVOP_RGB_ONE_MINUS_SRC_R,
				GPU_TEVOP_RGB_SRC_COLOR);
			C3D_TexEnvFunc(e1, C3D_RGB, GPU_MODULATE);
			C3D_TexEnvFunc(e1, C3D_Alpha, GPU_REPLACE);
			/* stage 2: layerN * mask.ch + previous */
			C3D_TexEnv *e2 = C3D_GetTexEnv(2);
			C3D_TexEnvSrc(e2, C3D_RGB, GPU_TEXTURE2, GPU_TEXTURE1, GPU_PREVIOUS);
			C3D_TexEnvOpRgb(e2, GPU_TEVOP_RGB_SRC_COLOR,
				c->fplan.splatMaskComp ? GPU_TEVOP_RGB_SRC_G : GPU_TEVOP_RGB_SRC_R,
				GPU_TEVOP_RGB_SRC_COLOR);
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
			if (c->vprog != NULL && c->vprog->maxConst <= 92) {
				s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
			}
			rttDraws++;
			continue;
		}
		if (c->fplan.zfade) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			bool canFade = c->vprog != NULL && c->vprog->zFade;
			if (canFade && c->vprog->maxConst <= 92) {
				s3d_set_c92(c->zfadeRange[0], c->zfadeRange[1], 0.0f);
			}
			static bool zNoted;
			if (!zNoted) {
				zNoted = true;
				if (canFade) {
					pica_note("Stage3D PICA: depth-fade colour plan (range-mapped v.z -> PRIMARY_COLOR INTERPOLATE)");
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
			if (canFade && c->vprog->maxConst <= 92) {
				s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
			}
			rttDraws++;
			continue;
		}
		if (c->procTex2) {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_Tex *ta = c->rttTex[0] >= 0 ? &s3dRtts[c->rttTex[0]].tex : c->tex;
			s3d_tex_bind(0, ta);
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
			if (stereoEye >= 0 && s3d_is_anaglyph_combine(c)) {
				static bool stereoCombineNoted;
				if (!stereoCombineNoted) {
					stereoCombineNoted = true;
					pica_note("Stage3D PICA: anaglyph stereo combine routed directly to native 3DS left/right eyes");
				}
				C3D_TexEnvBufUpdate(C3D_Both, 0);
				C3D_TexEnvSrc(env0, C3D_Both, stereoEye == 0 ? GPU_TEXTURE0 : GPU_TEXTURE1, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_REPLACE);
				s3d_emit_draw(c);
				rttDraws++;
				continue;
			}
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
				C3D_TexEnvSrc(d0, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(d0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnvBufUpdate(C3D_Both, GPU_TEV_BUFFER_WRITE_CONFIG(1, 0, 0, 0));
				C3D_TexEnv *d1 = C3D_GetTexEnv(1);
				C3D_TexEnvColor(d1, s3d_pack_rgba(cp));
				C3D_TexEnvSrc(d1, C3D_RGB, GPU_TEXTURE1, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(d1, C3D_RGB, GPU_DOT3_RGB);
				C3D_TexEnvSrc(d1, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(d1, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d2 = C3D_GetTexEnv(2);
				C3D_TexEnvColor(d2, s3d_pack_rgba(kv));
				C3D_TexEnvSrc(d2, C3D_RGB, GPU_CONSTANT, GPU_PREVIOUS, 0);
				C3D_TexEnvFunc(d2, C3D_RGB, GPU_SUBTRACT);
				C3D_TexEnvSrc(d2, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(d2, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d3 = C3D_GetTexEnv(3);
				C3D_TexEnvSrc(d3, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
				C3D_TexEnvFunc(d3, C3D_RGB, GPU_ADD);
				C3D_TexEnvSrc(d3, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(d3, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *d4 = C3D_GetTexEnv(4);
				C3D_TexEnvSrc(d4, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
				C3D_TexEnvFunc(d4, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(d4, C3D_Alpha, GPU_CONSTANT, 0, 0);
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
			static C3D_Tex s3dProjTexTmp;
			bool useProjTex = c->fplan.projTex && !c->fplan.isCube;
			if (useProjTex) {
				if (c->vprog != NULL && c->vprog->maxConst <= 92) {
					float sy = c->rttTex[0] >= 0 ? -c->projScale[1] : c->projScale[1];
					s3d_set_c92(c->projScale[0], sy, 0.5f);
				}
				s3dProjTexTmp = *t0;
				s3dProjTexTmp.param = (s3dProjTexTmp.param & ~GPU_TEXTURE_MODE(7)) | GPU_TEXTURE_MODE(GPU_TEX_PROJECTION);
				C3D_TexBind(0, NULL);
				C3D_TexBind(0, &s3dProjTexTmp);
			} else {
				C3D_TexBind(0, t0);
			}
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *env0 = C3D_GetTexEnv(0);
			if (c->fplan.unpremul && !c->litEnv) {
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
				/* Stage 4: sat(rgb * 4T) */
				C3D_TexEnv *e4 = C3D_GetTexEnv(4);
				C3D_TexEnvSrc(e4, C3D_RGB, GPU_TEXTURE0, GPU_PREVIOUS, 0);
				C3D_TexEnvFunc(e4, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvScale(e4, C3D_RGB, GPU_TEVSCALE_4);
				C3D_TexEnvSrc(e4, C3D_Alpha, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(e4, C3D_Alpha, GPU_REPLACE);
				/* Stage 5: apply ParticleColorNode varying colour (PRIMARY_COLOR) when present */
				C3D_TexEnv *e5 = C3D_GetTexEnv(5);
				if (c->fplan.vcolor) {
					C3D_TexEnvSrc(e5, C3D_Both, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
					C3D_TexEnvFunc(e5, C3D_Both, GPU_MODULATE);
				} else {
					C3D_TexEnvSrc(e5, C3D_RGB, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(e5, C3D_RGB, GPU_REPLACE);
					C3D_TexEnvSrc(e5, C3D_Alpha, GPU_TEXTURE0, 0, 0);
					C3D_TexEnvFunc(e5, C3D_Alpha, GPU_REPLACE);
				}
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
				/* Hardware fragment lighting:
				 *   - envReflectBump: unified 1-pass Unit 0 CubeMap reflection + Unit 1 GPU_BUMP_AS_BUMP
				 *     (optionally UV-scrolled via c92.xy) + LightEnv wave modulation & specular glints.
				 *   - probeTex != NULL: LightProbe hardware cubemap irradiance on Unit 0 (TC0/TC0W = N)
				 *     * 2D albedo on Unit 1 (TC1 = v0) + LightEnv specular (GPU_FRAGMENT_SECONDARY_COLOR).
				 *   - ambientTex != NULL: Away3D BasicDiffuseMethod + BasicAmbientMethod exact lerp:
				 *     GPU_INTERPOLATE(albedo, ambientTex, L) + specular (Unit 0=albedo, Unit 1=bump, Unit 2=ambient).
				 *   - default: (L + ambientConst) * albedo + specular. */
				if (c->envReflectBump && c->envBlendTex != NULL && c->normalTex != NULL) {
					static bool erbNoted;
					if (!erbNoted) {
						erbNoted = true;
						pica_note("Stage3D PICA: reflective bump surface active (Unit 0 CubeMap + Unit 1 GPU_BUMP_AS_BUMP + LightEnv, alpha=%.2f)", c->envAlbedoAlpha);
					}
					if (c->hasNormalUvOff && c->vprog != NULL && c->vprog->maxConst <= 92) {
						s3d_set_c92(c->normalUvOff[0], c->normalUvOff[1], 0.0f);
					}
					C3D_TexSetFilter(c->envBlendTex, GPU_LINEAR, GPU_LINEAR);
					C3D_TexSetWrap(c->envBlendTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
					C3D_TexBind(0, c->envBlendTex);
					bool nlin = ((c->fplan.litNormalSampFlags >> 28) & 0xFu) != 0;
					uint32_t nwm = (c->fplan.litNormalSampFlags >> 20) & 3u;
					C3D_TexSetFilter(c->normalTex, nlin ? GPU_LINEAR : GPU_NEAREST, nlin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(c->normalTex, s3d_wrap_u(nwm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(nwm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
					C3D_TexBind(1, c->normalTex);
					static const float waveBase[4] = {0.18f, 0.21f, 0.26f, 1.0f};
					C3D_TexEnvColor(env0, s3d_pack_rgba(waveBase));
					C3D_TexEnvSrc(env0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_CONSTANT, 0);
					C3D_TexEnvFunc(env0, C3D_RGB, GPU_ADD);
					C3D_TexEnvScale(env0, C3D_RGB, GPU_TEVSCALE_2);
					C3D_TexEnvSrc(env0, C3D_Alpha, GPU_CONSTANT, 0, 0);
					C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
					float alphaCol[4] = {1.0f, 1.0f, 1.0f, c->envAlbedoAlpha};
					C3D_TexEnv *envR = C3D_GetTexEnv(1);
					C3D_TexEnvColor(envR, s3d_pack_rgba(alphaCol));
					C3D_TexEnvSrc(envR, C3D_RGB, GPU_TEXTURE0, GPU_PREVIOUS, 0);
					C3D_TexEnvFunc(envR, C3D_RGB, GPU_MODULATE);
					C3D_TexEnvSrc(envR, C3D_Alpha, GPU_CONSTANT, 0, 0);
					C3D_TexEnvFunc(envR, C3D_Alpha, GPU_REPLACE);
					if (c->fplan.litApprox && c->fplan.litAdd) {
						C3D_TexEnv *envS = C3D_GetTexEnv(2);
						C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
						C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
						C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
					}
					s3d_emit_draw(c);
					s3d_tex_bind(1, NULL);
					if (c->hasNormalUvOff && c->vprog != NULL && c->vprog->maxConst <= 92) {
						s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
					}
					rttDraws++;
					continue;
				}
				if (c->probeTex != NULL) {
					static bool probeNoted;
					if (!probeNoted) {
						probeNoted = true;
						pica_note("Stage3D PICA: LightProbe hardware cubemap irradiance (Unit 0 CubeMap * Unit 1 Albedo + LightEnv spec)");
					}
					C3D_TexSetFilter(c->probeTex, GPU_LINEAR, GPU_LINEAR);
					C3D_TexSetWrap(c->probeTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
					C3D_TexBind(0, c->probeTex);
					C3D_TexBind(1, t0);
					C3D_TexEnvSrc(env0, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE1, 0);
					C3D_TexEnvFunc(env0, C3D_RGB, GPU_MODULATE);
					C3D_TexEnvSrc(env0, C3D_Alpha, GPU_TEXTURE1, 0, 0);
					C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
					if (c->fplan.litApprox && c->fplan.litAdd) {
						C3D_TexEnv *envS = C3D_GetTexEnv(1);
						C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
						C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
						C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
					}
					s3d_emit_draw(c);
					s3d_tex_bind(1, NULL);
					if (c->fplan.litShadowMap && c->shadowRtt >= 0 && c->vprogShadow2 != NULL) {
						if (shBatchStart < 0) { shBatchStart = oi; }
						shBatchEnd = oi + 1;
					}
					if (c->envBlendTex != NULL) {
						s3d_emit_env_blend(c, hasDepth, drawEye, drawConv, fourth, &lastProg);
						stStateValid = false;
					}
					rttDraws++;
					continue;
				}
				if (c->litBump && c->normalTex != NULL) {
					if (c->hasNormalUvOff && c->vprog != NULL && c->vprog->maxConst <= 92) {
						s3d_set_c92(c->normalUvOff[0], c->normalUvOff[1], 0.0f);
					}
					bool nlin = ((c->fplan.litNormalSampFlags >> 28) & 0xFu) != 0;
					uint32_t nwm = (c->fplan.litNormalSampFlags >> 20) & 3u;
					C3D_TexSetFilter(c->normalTex, nlin ? GPU_LINEAR : GPU_NEAREST, nlin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(c->normalTex, s3d_wrap_u(nwm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(nwm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
					C3D_TexBind(1, c->normalTex);
				}
				if (c->ambientTex != NULL) {
					static bool ambTexNoted;
					if (!ambTexNoted) {
						ambTexNoted = true;
						pica_note("Stage3D PICA: ambientTexture active on Unit 2 (hardware GPU_INTERPOLATE day/night lerp)");
					}
					bool alin = ((c->fplan.litAmbientSampFlags >> 28) & 0xFu) != 0;
					uint32_t awm = (c->fplan.litAmbientSampFlags >> 20) & 3u;
					C3D_TexSetFilter(c->ambientTex, alin ? GPU_LINEAR : GPU_NEAREST, alin ? GPU_LINEAR : GPU_NEAREST);
					C3D_TexSetWrap(c->ambientTex, s3d_wrap_u(awm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
						s3d_wrap_v(awm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
					C3D_TexBind(2, c->ambientTex);
					int nextA = 1;
					if (c->litDiffScale > 1u) {
						C3D_TexEnvSrc(env0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, 0, 0);
						C3D_TexEnvFunc(env0, C3D_RGB, GPU_REPLACE);
						C3D_TexEnvScale(env0, C3D_RGB, GPU_TEVSCALE_2);
						C3D_TexEnvSrc(env0, C3D_Alpha, GPU_TEXTURE0, 0, 0);
						C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
						C3D_TexEnv *envI = C3D_GetTexEnv(1);
						C3D_TexEnvSrc(envI, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE2, GPU_PREVIOUS);
						C3D_TexEnvFunc(envI, C3D_RGB, GPU_INTERPOLATE);
						C3D_TexEnvSrc(envI, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envI, C3D_Alpha, GPU_REPLACE);
						nextA = 2;
					} else {
						C3D_TexEnvSrc(env0, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE2, GPU_FRAGMENT_PRIMARY_COLOR);
						C3D_TexEnvFunc(env0, C3D_RGB, GPU_INTERPOLATE);
						C3D_TexEnvSrc(env0, C3D_Alpha, GPU_TEXTURE0, 0, 0);
						C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
					}
					if (c->fplan.litApprox && c->fplan.litAdd) {
						C3D_TexEnv *envS = C3D_GetTexEnv(nextA);
						C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
						C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
						C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
					}
					s3d_emit_draw(c);
					s3d_tex_bind(2, NULL);
					if (c->litBump && c->normalTex != NULL) {
						s3d_tex_bind(1, NULL);
					}
					if (c->fplan.litShadowMap && c->shadowRtt >= 0 && c->vprogShadow2 != NULL) {
						if (shBatchStart < 0) { shBatchStart = oi; }
						shBatchEnd = oi + 1;
					}
					if (c->envBlendTex != NULL) {
						s3d_emit_env_blend(c, hasDepth, drawEye, drawConv, fourth, &lastProg);
						stStateValid = false;
					}
					rttDraws++;
					continue;
				}
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_RGB, GPU_ADD);
				if (c->litDiffScale > 1u) {
					C3D_TexEnvScale(env0, C3D_RGB, GPU_TEVSCALE_2);
				}
				C3D_TexEnvSrc(env0, C3D_Alpha, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *envL = C3D_GetTexEnv(1);
				C3D_TexEnvSrc(envL, C3D_RGB, GPU_PREVIOUS, GPU_TEXTURE0, 0);
				C3D_TexEnvFunc(envL, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(envL, C3D_Alpha, GPU_TEXTURE0, 0, 0);
				C3D_TexEnvFunc(envL, C3D_Alpha, GPU_REPLACE);
				if (c->fplan.litApprox && c->fplan.litAdd) {
					if (c->specTex != NULL) {
						static bool specTexNoted;
						if (!specTexNoted) {
							specTexNoted = true;
							pica_note("Stage3D PICA: hardware specularMap active on Unit 2 (TEX2 * FRAGMENT_SECONDARY_COLOR)");
						}
						bool slin = ((c->fplan.sampFlags >> 28) & 0xFu) != 0;
						uint32_t swm = (c->fplan.sampFlags >> 20) & 3u;
						C3D_TexSetFilter(c->specTex, slin ? GPU_LINEAR : GPU_NEAREST, slin ? GPU_LINEAR : GPU_NEAREST);
						C3D_TexSetWrap(c->specTex, s3d_wrap_u(swm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
							s3d_wrap_v(swm) ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
						C3D_TexBind(2, c->specTex);
						C3D_TexEnvBufUpdate(C3D_RGB, 1u << 1);
						C3D_TexEnv *envSp = C3D_GetTexEnv(2);
						C3D_TexEnvSrc(envSp, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, GPU_TEXTURE2, 0);
						C3D_TexEnvOpRgb(envSp, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_R, 0);
						C3D_TexEnvFunc(envSp, C3D_RGB, GPU_MODULATE);
						if (c->litSpecScale > 1u) {
							C3D_TexEnvScale(envSp, C3D_RGB, c->litSpecScale >= 4u ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
						}
						C3D_TexEnvSrc(envSp, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envSp, C3D_Alpha, GPU_REPLACE);
						C3D_TexEnv *envS = C3D_GetTexEnv(3);
						C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
						C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
						C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
					} else if (c->litSpecScale > 1u) {
						C3D_TexEnvBufUpdate(C3D_RGB, 1u << 1);
						C3D_TexEnv *envSp = C3D_GetTexEnv(2);
						C3D_TexEnvSrc(envSp, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, 0, 0);
						C3D_TexEnvFunc(envSp, C3D_RGB, GPU_REPLACE);
						C3D_TexEnvScale(envSp, C3D_RGB, c->litSpecScale >= 4u ? GPU_TEVSCALE_4 : GPU_TEVSCALE_2);
						C3D_TexEnvSrc(envSp, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envSp, C3D_Alpha, GPU_REPLACE);
						C3D_TexEnv *envS = C3D_GetTexEnv(3);
						C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, 0);
						C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
						C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
					} else {
						C3D_TexEnv *envS = C3D_GetTexEnv(2);
						C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
						C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
						C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
						C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
					}
				}
				s3d_emit_draw(c);
				if (c->specTex != NULL) {
					s3d_tex_bind(2, NULL);
				}
				if (c->litBump && c->normalTex != NULL) {
					s3d_tex_bind(1, NULL);
					if (c->hasNormalUvOff && c->vprog != NULL && c->vprog->maxConst <= 92) {
						s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
					}
				}
				if (c->fplan.litShadowMap && c->shadowRtt >= 0 && c->vprogShadow2 != NULL) {
					if (shBatchStart < 0) { shBatchStart = oi; }
					shBatchEnd = oi + 1;
				}
				if (c->envBlendTex != NULL) {
					s3d_emit_env_blend(c, hasDepth, drawEye, drawConv, fourth, &lastProg);
					stStateValid = false;
				}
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
			if (useProjTex) {
				C3D_TexBind(0, NULL);
				if (c->vprog != NULL && c->vprog->maxConst <= 92) {
					s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
				}
			}
			if (c->fplan.litShadowMap && c->shadowRtt >= 0 && c->vprogShadow2 != NULL) {
				if (shBatchStart < 0) { shBatchStart = oi; }
				shBatchEnd = oi + 1;
			}
			if (c->envBlendTex != NULL) {
				s3d_emit_env_blend(c, hasDepth, drawEye, drawConv, fourth, &lastProg);
				stStateValid = false;
			}
			rttDraws++;
			continue;
		} else {
			for (int st = 0; st < 6; st++) {
				C3D_TexEnvInit(C3D_GetTexEnv(st));
			}
			C3D_TexEnvBufUpdate(C3D_Both, 0);
			C3D_TexEnv *env0 = C3D_GetTexEnv(0);
			if (c->litEnv && c->fplan.litMatColorReg != 0xFFu) {
				/* Untextured lit ColorMaterial via C3D_LightEnv: ((diffuse + ambient) * matColor + spec) [* Fresnel]. */
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_RGB, GPU_FRAGMENT_PRIMARY_COLOR, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(env0, C3D_RGB, GPU_ADD);
				if (c->litDiffScale > 1u) {
					C3D_TexEnvScale(env0, C3D_RGB, GPU_TEVSCALE_2);
				}
				C3D_TexEnvSrc(env0, C3D_Alpha, c->fplan.litFresnelDiffuse ? GPU_FRAGMENT_PRIMARY_COLOR : GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Alpha, GPU_REPLACE);
				C3D_TexEnv *envC = C3D_GetTexEnv(1);
				C3D_TexEnvColor(envC, s3d_pack_rgba(c->litMatColor));
				C3D_TexEnvSrc(envC, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
				C3D_TexEnvFunc(envC, C3D_RGB, GPU_MODULATE);
				C3D_TexEnvSrc(envC, C3D_Alpha, c->fplan.litFresnelDiffuse ? GPU_PREVIOUS : GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(envC, C3D_Alpha, GPU_REPLACE);
				int nextSt = 2;
				if (c->fplan.litApprox && c->fplan.litAdd && nextSt < 6) {
					C3D_TexEnv *envS = C3D_GetTexEnv(nextSt++);
					C3D_TexEnvSrc(envS, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
					C3D_TexEnvFunc(envS, C3D_RGB, GPU_ADD);
					C3D_TexEnvSrc(envS, C3D_Alpha, GPU_PREVIOUS, 0, 0);
					C3D_TexEnvFunc(envS, C3D_Alpha, GPU_REPLACE);
				}
				if (c->fplan.litFresnelDiffuse && nextSt < 6) {
					C3D_TexEnv *envF = C3D_GetTexEnv(nextSt++);
					C3D_TexEnvSrc(envF, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS, 0);
					C3D_TexEnvOpRgb(envF, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, 0);
					C3D_TexEnvFunc(envF, C3D_RGB, GPU_MODULATE);
					C3D_TexEnvSrc(envF, C3D_Alpha, GPU_CONSTANT, 0, 0);
					C3D_TexEnvColor(envF, 0xFFFFFFFFu);
					C3D_TexEnvFunc(envF, C3D_Alpha, GPU_REPLACE);
				}
			} else if (c->fplan.litApprox && c->fplan.litMatColorReg != 0xFFu) {
				float flatLit[4];
				for (int k = 0; k < 3; k++) {
					float v = c->litMatColor[k] * c->fconst0[k] + c->fconst1[k];
					flatLit[k] = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
				}
				flatLit[3] = c->litMatColor[3];
				C3D_TexEnvColor(env0, s3d_pack_rgba(flatLit));
				C3D_TexEnvSrc(env0, C3D_Both, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_REPLACE);
			} else {
				C3D_TexEnvColor(env0, s3d_pack_rgba(c->fconst0));
				C3D_TexEnvSrc(env0, C3D_Both, GPU_CONSTANT, 0, 0);
				C3D_TexEnvFunc(env0, C3D_Both, GPU_REPLACE);
			}
		}
		s3d_emit_draw(c);
		rttDraws++;
	}
	if (shBatchStart >= 0) {
		if (boundTex2 != NULL) {
			s3d_tex_bind(2, NULL);
			boundTex2 = NULL;
		}
		s3d_flush_shadow_masks(fb, vpW, vpH, part, s3dOrder, shBatchStart, shBatchEnd, matchRt, hasDepth, eyeOffset, zConv,
			&lastProg, &lastAttrValid, &lastAttrMask, lastVbo, lastAttrOff, lastAttrFmt, lastAttrStride);
	}
	if (c92IsDepth) {
		s3d_set_c92(0.001953125f, 0.001953125f, 0.0f);
		c92IsDepth = false;
	}
	s3d_lit_env_unbind();
	s3d_tex_bind(1, NULL);
	s3d_tex_bind(2, NULL);
	s3d_fog_reset();
	if (matchRt >= 0) {
		(void)rttClears;
		(void)rttDraws;
	}
}

static void s3d_replay_eye(int eye, float eyeOffset, float zConv, int stereoEye)
{
	s3d_replay_target(&s3dTarget[eye]->frameBuf, s3dVpW, s3dVpH, -1, eyeOffset, zConv, NULL, stereoEye);
}

/* PortHooks_bottomStage: the frame's draws once more, into the lower screen's picture at its part and size (sharp: not the top
   screen's smaller picture made larger). A picture that was drawn into a texture first (a filter) keeps that texture's size.
   The lower picture has no depth of its own: it borrows the eyes' (all are drawn one after the other) */
static bool s3dLowerDrawn; /* in this frame */
static bool s3dLowerFromEye; /* in this frame: too large for that, s3d_composite_to_lower shows the left eye's picture */
static void s3d_replay_lower(void)
{
	s3dLowerDrawn = false;
	s3dLowerFromEye = false;
	if (Port_lowerStageSkip3d || Port_lowerStageW <= 0.0f || Port_lowerStageH <= 0.0f || lower.target == NULL || s3dTarget[0] == NULL ||
		lower.target->frameBuf.width != s3dTarget[0]->frameBuf.width || lower.target->frameBuf.height > s3dTarget[0]->frameBuf.height) {
		return;
	}
	float z = 320.0f / Port_lowerStageW;
	float w = (float)s3dBackW * z, h = (float)s3dBackH * z, high = (float)lower.target->frameBuf.height;
	if (w < 1.0f || h < 1.0f) {
		return;
	}
	S3DPart part;
	part.left = (s3dPresentX - Port_lowerStageX) * z;
	part.bottom = high - (s3dPresentY - Port_lowerStageY) * z - h; /* (row 0 of a texture is its lowest) */
	int vpW = (int)(w + 0.5f), vpH = (int)(h + 0.5f);
	part.viewX = part.left > 0.0f ? (int)part.left : 0;
	part.viewY = part.bottom > 0.0f ? (int)part.bottom : 0;
	/* the PICA's window positions have ten bits: what a larger viewport draws at 1024 lands at 0 again, over the picture. The
	   part is then taken from the finished picture, softer (Azahar's viewport wrap, 2026-12-02) */
	if (w > 1024.0f || h > 1024.0f || part.viewX + vpW > 1024 || part.viewY + vpH > 1024) {
		s3dLowerFromEye = true;
		return;
	}
	part.x = 2.0f * (part.left - (float)part.viewX) / (float)vpW;
	part.y = 2.0f * (part.bottom - (float)part.viewY) / (float)vpH;
	part.boxL = 0, part.boxR = 320;
	part.boxT = (int)high, part.boxB = (int)high - 240;
	C3D_FrameBuf kept = lower.target->frameBuf;
	C3D_FrameBufDepth(&lower.target->frameBuf, s3dTarget[0]->frameBuf.depthBuf, GPU_RB_DEPTH24_STENCIL8);
	s3d_replay_target(&lower.target->frameBuf, vpW, vpH, -1, 0.0f, 0.0f, &part, -1);
	lower.target->frameBuf.depthBuf = kept.depthBuf;
	lower.target->frameBuf.depthFmt = kept.depthFmt;
	lower.target->frameBuf.depthMask = kept.depthMask;
	s3dLowerDrawn = true;
}

/* Fast content signature for a shadow RTT pass: when light matrices, draw meshes, and clears
 * match the previous frame, the existing VRAM depth map can be reused without re-rendering. */
static uint64_t s3d_rtt_sig(int8_t rtIdx)
{
	uint64_t h = 14695981039346656037ULL;
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->rtIdx != rtIdx || (!c->isClear && c->idxCount <= 0)) {
			continue;
		}
		h ^= (uint64_t)(c->isClear ? 1u : 2u);
		h *= 1099511628211ULL;
		if (c->isClear) {
			h ^= ((uint64_t)c->clearColor << 32) | (uint64_t)c->clearDepth;
			h *= 1099511628211ULL;
		} else {
			h ^= (uint64_t)(uintptr_t)c->vprog ^ ((uint64_t)(uintptr_t)c->ibo << 7) ^ (uint64_t)c->idxCount;
			h *= 1099511628211ULL;
			for (int s = 0; s < S3D_MAX_SLOTS; s++) {
				if (c->vbo[s] != NULL) {
					h ^= (uint64_t)(uintptr_t)c->vbo[s] ^ (uint64_t)s;
					h *= 1099511628211ULL;
				}
			}
			if (c->vconstCount > 0) {
				h ^= s3d_hash_bytes((const uint8_t *)c->vconst, c->vconstCount * 16);
				h *= 1099511628211ULL;
			}
		}
	}
	return h;
}

/* Renders every sampled/shadow RTT pass in command order. Non-shadow 2D RTTs receive the eye offset and
 * zConv of the stereo eye that is about to sample them (the same VRAM target holds the left picture for
 * the left eye and the right picture for the right eye); shadow maps and reflection cubemaps are world-
 * or light-space (eye independent), so they skip the second eye and cubemaps round-robin 2 faces/frame
 * once all 6 faces have been initialised. */
static void s3d_flush_gpu_pass(void)
{
	if (!s3dPendingDraws) {
		return;
	}
	if (inRender && ++splits >= SPLIT_BUDGET) {
		restart_queue();
	} else {
		C3D_FrameSplit(0);
	}
	s3dPendingDraws = false;
}

static void s3d_replay_rtts(float eyeOffset, float zConv, bool isSecondEye)
{
	bool rttDone[S3D_MAX_RTT] = {false};
	bool cubeAdvanced[S3D_MAX_CUBE_RTT] = {false};
	for (int i = 0; i < s3dCmdCount; i++) {
		int r = s3d_cmd_at(i)->rtIdx;
		if (r >= 0 && !rttDone[r] && s3dRtts[r].used && (s3dRtts[r].sampled || s3dRtts[r].shadow)) {
			rttDone[r] = true;
			if (isSecondEye && (s3dRtts[r].shadow || s3dSlotCube[r] >= 0 || s3dRtts[r].eyeFixed)) {
				continue;
			}
			float ex = (s3dRtts[r].shadow || s3dSlotCube[r] >= 0 || s3dRtts[r].eyeFixed) ? 0.0f : eyeOffset;
			float zx = (s3dRtts[r].shadow || s3dSlotCube[r] >= 0 || s3dRtts[r].eyeFixed) ? 0.0f : zConv;
			if (s3dSlotCube[r] >= 0) {
				int g = s3dSlotCube[r], f = s3dSlotFace[r];
				S3DRttCube *cq = (g >= 0 && g < S3D_MAX_CUBE_RTT) ? &s3dCubeRtts[g] : NULL;
				if (cq != NULL && cq->used && f >= 0 && f < 6) {
					bool needFace = ((cq->initedMask & (1u << f)) == 0);
					if (!needFace) {
						if (!cubeAdvanced[g] && cq->rrFrame != renderFrame) {
							cq->rrCursor = (uint8_t)((cq->rrCursor + 1u) % 6u);
							cq->rrFrame = renderFrame;
							cubeAdvanced[g] = true;
						}
						needFace = ((uint8_t)f == cq->rrCursor);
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
						s3d_replay_target(&cq->faceFb[f], cq->side, cq->side, (int8_t)r, ex, zx, NULL, -1);
						s3d_flush_gpu_pass();
						if (!hasUnflipped) {
							cq->initedMask |= (uint8_t)(1u << f);
						}
					}
				}
			} else if (s3d_ensure_rtt_vram(r)) {
				if (s3dRtts[r].shadow) {
					uint64_t sig = s3d_rtt_sig((int8_t)r);
					if (s3dRtts[r].shadowValid && s3dRtts[r].shadowSig == sig) {
						continue;
					}
					s3d_replay_target(&s3dRtts[r].rt->frameBuf, s3dRtts[r].texW, s3dRtts[r].texH, (int8_t)r, ex, zx, NULL, -1);
					s3d_flush_gpu_pass();
					s3dRtts[r].shadowSig = sig;
					s3dRtts[r].shadowValid = true;
				} else {
					s3d_replay_target(&s3dRtts[r].rt->frameBuf, s3dRtts[r].texW, s3dRtts[r].texH, (int8_t)r, ex, zx, NULL, -1);
					s3d_flush_gpu_pass();
				}
			}
		}
	}
}

/* For CascadeShadowMapper RTTs whose receivers only sample the outermost cascade (S3D_VPROG_SHFULL),
 * drop the unused inner cascade depth draws (cutting depth-pass GPU work by 67-75%) and remap the
 * outermost cascade from its half-size quadrant to the full 512x512 RTT (eliminating cross-quadrant
 * bleeding and giving 16x more shadow texels than a 128x128 quadrant). */
static void s3d_prepare_cascade_shadows(void)
{
	for (int r = 0; r < S3D_MAX_RTT; r++) {
		S3DRtt *se = &s3dRtts[r];
		if (!se->used || !se->shadow) {
			continue;
		}
		if (!se->cascadeAllHalf || se->cascadeDraws == 0) {
			se->prevCascadeActive = false;
			continue;
		}
		bool anyRecv = false, allFull = true;
		for (int i = 0; i < s3dCmdCount; i++) {
			const S3DCmd *c = s3d_cmd_at(i);
			if (!c->isClear && c->rtIdx < 0 && c->fplan.litShadowMap && c->shadowRtt == r &&
				(c->vprogShadow2 != NULL || (c->sh1Pass && c->vprog != NULL))) {
				anyRecv = true;
				uint64_t rFlags = c->sh1Pass ? c->vprog->flags : c->vprogShadow2->flags;
				if ((rFlags & S3D_VPROG_SHFULL) == 0) {
					allFull = false;
					break;
				}
			}
		}
		if (!anyRecv || !allFull) {
			se->prevCascadeActive = false;
			continue;
		}
		int qx = (int)se->cascadeQx;
		int qy = (int)se->cascadeQy;
		float cx = qx != 0 ? 1.0f : -1.0f;
		float cy = qy != 0 ? -1.0f : 1.0f;
		int skipped = 0, remapped = 0;
		for (int i = 0; i < s3dCmdCount; i++) {
			S3DCmd *c = s3d_cmd_at(i);
			if (c->isClear || c->rtIdx != r || !c->fplan.depthPack || c->vconstCount < 4) {
				continue;
			}
			int dqx = (c->scissorX * 2 >= se->w) ? 1 : 0;
			int dqy = (c->scissorY * 2 >= se->h) ? 1 : 0;
			if (dqx != qx || dqy != qy) {
				c->idxCount = 0;
				skipped++;
			} else {
				c->scissorWidth = -1;
				for (int k = 0; k < 4; k++) {
					float r3k = c->vconst[12 + k];
					c->vconst[0 + k] = 2.0f * c->vconst[0 + k] - cx * r3k;
					c->vconst[4 + k] = 2.0f * c->vconst[4 + k] - cy * r3k;
				}
				remapped++;
			}
		}
		if (remapped > 0) {
			se->prevCascadeActive = true;
			se->prevCascadeMaxQ = se->cascadeMaxQ;
			se->prevCascadeW = se->w;
			se->prevCascadeH = se->h;
			static bool casRemapNoted;
			if (!casRemapNoted) {
				casRemapNoted = true;
				pica_note("Stage3D PICA: cascade shadow slot %d remapped to full RTT (q=%d,%d, kept %d / skipped %d inner draws)",
					r, qx, qy, remapped, skipped);
			}
		} else {
			se->prevCascadeActive = false;
		}
	}
}

/* Fold MultiPassMaterial additive hardware-lit passes on the exact same mesh/material into a single
 * PICA200 C3D_LightEnv pass (up to S3D_MAX_LIGHTS=8 lights):
 *   - additive + additive (same mesh/material): always safe, keeps indoor PointLights unshadowed;
 *   - additive -> unshadowed opaque base: eliminates full-mesh additive overdraw cleanly.
 * Never folds unshadowed PointLights into a shadow-mapped base pass (which would darken indoor lights
 * inside the directional shadow mask). */
static void s3d_coalesce_additive_lights(void)
{
	int folded = 0;
	for (int ai = 0; ai < s3dCmdCount; ai++) {
		S3DCmd *add = s3d_cmd_at(ai);
		if (add->rtIdx != -1 || add->isClear || add->idxCount <= 0) {
			continue;
		}
		if ((add->blendSrc != 1 && add->blendSrc != 4) || add->blendDst != 1 || add->depthMask || !add->litEnv || add->fplan.unpremul) {
			continue;
		}
		if (add->vprog == NULL || add->vconstCount < 4 || add->ambientTex != NULL || add->probeTex != NULL ||
			add->envBlendTex != NULL || add->fog || add->scissorWidth >= 0 || s3d_cmd_stencil_active(add)) {
			continue;
		}
		bool addHasPt = false;
		for (int k = 0; k < (int)add->litEnvLights; k++) {
			if (add->litEnvPoint[k]) {
				addHasPt = true;
				break;
			}
		}
		const uint64_t spaceMask = S3D_VPROG_TBN | S3D_VPROG_TANLIT | S3D_VPROG_BUMP;
		uint64_t addSpace = add->vprog->flags & spaceMask;
		for (int bi = ai - 1; bi >= 0; bi--) {
			S3DCmd *base = s3d_cmd_at(bi);
			if (base->rtIdx != -1) {
				continue;
			}
			if (base->isClear) {
				break; /* do not fold across a backbuffer clear */
			}
			if (base->idxCount <= 0 || !base->litEnv || base->fplan.unpremul) {
				continue;
			}
			bool baseOpaque = (base->blendDst == 0 && base->depthMask && !base->fplan.litShadowMap);
			bool baseAdd = ((base->blendSrc == 1 || base->blendSrc == 4) && base->blendDst == 1 && !base->depthMask &&
				base->blendSrc == add->blendSrc);
			if (!baseOpaque && !baseAdd) {
				continue;
			}
			if (base->ibo != add->ibo || base->idxCount != add->idxCount || base->vbo[0] != add->vbo[0]) {
				continue;
			}
			if (base->tex != add->tex || base->normalTex != add->normalTex || base->specTex != add->specTex ||
				base->litBump != add->litBump || base->cullFace != add->cullFace ||
				base->hasNormalUvOff != add->hasNormalUvOff) {
				continue;
			}
			if (base->fplan.litFresnelDiffuse != add->fplan.litFresnelDiffuse ||
				base->fplan.litAdd != add->fplan.litAdd ||
				base->fplan.hasKil != add->fplan.hasKil ||
				base->fplan.litMatColorReg != add->fplan.litMatColorReg ||
				base->kilThreshold != add->kilThreshold ||
				fabsf(base->litEnvGloss - add->litEnvGloss) > 1.0f) {
				continue;
			}
			if (base->vprog == NULL || base->vconstCount < 4 || base->ambientTex != NULL ||
				base->probeTex != NULL || base->envBlendTex != NULL || base->fog ||
				base->scissorWidth >= 0 || s3d_cmd_stencil_active(base)) {
				continue;
			}
			if ((base->vprog->flags & spaceMask) != addSpace) {
				continue;
			}
			if (memcmp(base->vconst, add->vconst, 16u * sizeof(float)) != 0) {
				continue;
			}
			if ((int)base->litEnvLights + (int)add->litEnvLights > S3D_MAX_LIGHTS) {
				continue;
			}
			uint8_t maxDiffSc = base->litDiffScale > add->litDiffScale ? base->litDiffScale : add->litDiffScale;
			uint8_t maxSpecSc = base->litSpecScale > add->litSpecScale ? base->litSpecScale : add->litSpecScale;
			float baseD = (float)base->litDiffScale / (float)maxDiffSc;
			float addD = (float)add->litDiffScale / (float)maxDiffSc;
			float baseS = (float)base->litSpecScale / (float)maxSpecSc;
			float addS = (float)add->litSpecScale / (float)maxSpecSc;
			bool baseSupportsPt = (base->vprog->flags & (S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT)) != 0;
			bool addSupportsPt = (add->vprog->flags & (S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT)) != 0;
			if (!addHasPt || baseSupportsPt) {
				if (baseD != 1.0f || baseS != 1.0f) {
					for (int k = 0; k < (int)base->litEnvLights; k++) {
						for (int c = 0; c < 3; c++) {
							base->litEnvCol[k][c] *= baseD;
							base->litEnvSpec[k][c] *= baseS;
						}
					}
				}
				int dst = (int)base->litEnvLights;
				for (int k = 0; k < (int)add->litEnvLights; k++, dst++) {
					memcpy(base->litEnvDir[dst], add->litEnvDir[k], sizeof base->litEnvDir[dst]);
					for (int c = 0; c < 3; c++) {
						base->litEnvCol[dst][c] = add->litEnvCol[k][c] * addD;
						base->litEnvSpec[dst][c] = add->litEnvSpec[k][c] * addS;
					}
					base->litEnvCol[dst][3] = add->litEnvCol[k][3];
					base->litEnvSpec[dst][3] = add->litEnvSpec[k][3];
					base->litEnvPoint[dst] = add->litEnvPoint[k];
					base->litEnvRadius[dst] = add->litEnvRadius[k];
					base->litEnvFallOff[dst] = add->litEnvFallOff[k];
				}
				base->litEnvLights = (uint8_t)dst;
				base->litDiffScale = maxDiffSc;
				base->litSpecScale = maxSpecSc;
				for (int c = 0; c < 3; c++) {
					float v = base->fconst0[c] * baseD + add->fconst0[c] * addD;
					base->fconst0[c] = v > 1.0f ? 1.0f : v;
				}
				add->idxCount = 0;
				folded++;
				break;
			}
			if (addSupportsPt) {
				bool baseHasPt = false;
				for (int k = 0; k < (int)base->litEnvLights; k++) {
					if (base->litEnvPoint[k]) {
						baseHasPt = true;
						break;
					}
				}
				if (baseHasPt) {
					continue;
				}
				if (addD != 1.0f || addS != 1.0f) {
					for (int k = 0; k < (int)add->litEnvLights; k++) {
						for (int c = 0; c < 3; c++) {
							add->litEnvCol[k][c] *= addD;
							add->litEnvSpec[k][c] *= addS;
						}
					}
				}
				int dst = (int)add->litEnvLights;
				for (int k = 0; k < (int)base->litEnvLights; k++, dst++) {
					memcpy(add->litEnvDir[dst], base->litEnvDir[k], sizeof add->litEnvDir[dst]);
					for (int c = 0; c < 3; c++) {
						add->litEnvCol[dst][c] = base->litEnvCol[k][c] * baseD;
						add->litEnvSpec[dst][c] = base->litEnvSpec[k][c] * baseS;
					}
					add->litEnvCol[dst][3] = base->litEnvCol[k][3];
					add->litEnvSpec[dst][3] = base->litEnvSpec[k][3];
					add->litEnvPoint[dst] = false;
					add->litEnvRadius[dst] = 0.0f;
					add->litEnvFallOff[dst] = 0.0f;
				}
				add->litEnvLights = (uint8_t)dst;
				add->litDiffScale = maxDiffSc;
				add->litSpecScale = maxSpecSc;
				add->blendSrc = base->blendSrc;
				add->blendDst = base->blendDst;
				add->depthMask = base->depthMask;
				add->depthCompare = base->depthCompare;
				add->colorMask = base->colorMask;
				for (int c = 0; c < 3; c++) {
					float v = base->fconst0[c] * baseD + add->fconst0[c] * addD;
					add->fconst0[c] = v > 1.0f ? 1.0f : v;
				}
				add->fconst0[3] = base->fconst0[3];
				base->idxCount = 0;
				folded++;
				break;
			}
		}
	}
	if (folded > 0) {
		static bool foldNoted;
		if (!foldNoted) {
			foldNoted = true;
			pica_note("Stage3D PICA: coalesced %d multi-pass additive lit draw(s) into single-pass LightEnv", folded);
		}
	}
}

/* Fold MultiPassMaterial depth-fade fog passes (EffectPass/FogMethod, blend ONE/ONE_MINUS_SRC_COLOR
 * or SRC_ALPHA/ONE_MINUS_SRC_ALPHA with near-black base colour) into PICA200's free hardware GPU_FOG
 * unit on the matching opaque base pass, eliminating a full-scene geometry overdraw pass per eye. */
static void s3d_fold_zfade_fog(void)
{
	int folded = 0;
	for (int zi = 0; zi < s3dCmdCount; zi++) {
		S3DCmd *zf = s3d_cmd_at(zi);
		if (zf->rtIdx != -1 || zf->isClear || zf->idxCount <= 0 || !zf->fplan.zfade || zf->depthMask) {
			continue;
		}
		if (!((zf->blendSrc == 1 && zf->blendDst == 3) || (zf->blendSrc == 4 && zf->blendDst == 5))) {
			continue;
		}
		if (zf->zfadeBase[0] > 0.02f || zf->zfadeBase[1] > 0.02f || zf->zfadeBase[2] > 0.02f ||
			!(zf->zfadeRange[1] > 0.0f) || zf->vconstCount < 4) {
			continue;
		}
		if (zf->scissorWidth >= 0 || s3d_cmd_stencil_active(zf)) {
			continue;
		}
		for (int bi = zi - 1; bi >= 0; bi--) {
			S3DCmd *base = s3d_cmd_at(bi);
			if (base->rtIdx != -1) {
				continue;
			}
			if (base->isClear) {
				break;
			}
			if (base->idxCount <= 0 || base->blendDst != 0 || !base->depthMask || base->fog || base->vconstCount < 4) {
				continue;
			}
			if (base->ibo != zf->ibo || base->idxCount != zf->idxCount || base->vbo[0] != zf->vbo[0]) {
				continue;
			}
			if (memcmp(base->vconst, zf->vconst, 16u * sizeof(float)) != 0) {
				continue;
			}
			base->fog = true;
			base->fogColor[0] = zf->zfadeTarget[0];
			base->fogColor[1] = zf->zfadeTarget[1];
			base->fogColor[2] = zf->zfadeTarget[2];
			base->fogColor[3] = 1.0f;
			base->fogMin = zf->zfadeRange[0];
			base->fogInvRange = zf->zfadeRange[1];
			zf->idxCount = 0;
			folded++;
			break;
		}
	}
	if (folded > 0) {
		static bool zfFoldNoted;
		if (!zfFoldNoted) {
			zfFoldNoted = true;
			pica_note("Stage3D PICA: folded %d MultiPass zfade fog draw(s) into hardware GPU_FOG", folded);
		}
	}
}

static void s3d_replay_frame(void)
{
	s3d_free_retired();
	s3dComposited[0] = false;
	s3dComposited[1] = false;
	s3dLowerDrawn = false;
	s3dLowerFromEye = false;
	s3dPendingDraws = false;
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
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->rtIdx == -1 && !c->isClear && c->depthMask && c->depthCompare != AGAL_CMP_ALWAYS && c->vconstCount >= 4) {
			s3dHas3dDepth = true;
			break;
		}
	}
	s3d_prepare_cascade_shadows();
	s3d_coalesce_additive_lights();
	s3d_fold_zfade_fog();
	s3d_remap_extreme_fog_near();
	int eyeTris = 0;
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->rtIdx == -1 && !c->isClear && c->idxCount > 0) {
			eyeTris += c->idxCount / 3;
		}
	}
	if (eyeTris > 30000) {
		s3dHeavyScene = true;
	} else if (eyeTris < 15000) {
		s3dHeavyScene = false;
	}
	s3d_update_backbuffer(s3dBackW, s3dBackH, Port_sceneScale);
	/* with a shape both eyes' pictures are made from one (s3d_composite_to_scene) */
	for (int r = 0; r < S3D_MAX_RTT; r++) {
		s3dRtts[r].eyeFixed = false;
	}
	bool stereoOn = Port_stereo && Stereo_maxShift > 0 && Port_stage3dShape() == NULL && s3d_ensure_target_eye(1, s3dBackW, s3dBackH);
	if (stereoOn) {
		bool anyAnaglyph = false;
		for (int i = 0; i < s3dCmdCount; i++) {
			const S3DCmd *c = s3d_cmd_at(i);
			if (s3d_is_anaglyph_combine(c)) {
				s3dRtts[c->rttTex[0]].eyeFixed = true;
				s3dRtts[c->rttTex[1]].eyeFixed = true;
				anyAnaglyph = true;
			}
		}
		/* Estimate convergence distance from the first depth-writing draw's MVP translation W. */
		float zConv = 600.0f;
		bool foundDepth = false;
		bool anyDepth = false;
		for (int i = 0; i < s3dCmdCount; i++) {
			const S3DCmd *c = s3d_cmd_at(i);
			if (c->rtIdx == -1 && !c->isClear && c->depthMask && c->vconstCount >= 4) {
				anyDepth = true;
				if (c->vconst[15] >= 1.0f && c->vconst[15] <= 10000.0f) {
					zConv = c->vconst[15];
					foundDepth = true;
					break;
				}
			}
		}
		if (!foundDepth && anyDepth) {
			foundDepth = true;
		}
		float sep = foundDepth ? (((float)Stereo_maxShift / 400.0f) * 1.5f) : 0.0f;
		if (sep <= 1e-6f && !anyAnaglyph) {
			stereoOn = false;
			s3d_replay_rtts(0.0f, 0.0f, false);
			s3d_replay_eye(0, 0.0f, 0.0f, -1);
		} else {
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
			s3d_replay_eye(0, -sep, zConv, 0);
			s3d_replay_rtts(sep, zConv, true);
			s3d_replay_eye(1, sep, zConv, 1);
		}
	} else {
		s3d_replay_rtts(0.0f, 0.0f, false);
		s3d_replay_eye(0, 0.0f, 0.0f, -1);
	}
	s3dRightDrawn = stereoOn;
	/* Flush eye 0/1 depth writes before lower.target borrows and clears s3dTarget[0]->frameBuf.depthBuf. */
	if (Port_lowerStageW > 0.0f && Port_lowerStageH > 0.0f && !Port_lowerStageSkip3d) {
		s3d_flush_gpu_pass();
	}
	s3d_replay_lower();
	/* Flush the Stage3D PICA command batch before switching back to citro2d so VRAM
	 * color/depth writebacks finish cleanly before s3dTargetTex is sampled in 2D. */
	s3d_flush_gpu_pass();

	/* Restore Citro2D GPU state cleanly before play() draws the 2D display list.
	 * C2D_Prepare() does NOT unbind C3D_LightEnv, disable texture units 1/2, or reset
	 * TEV stages 4..5; leaving any of those active during 2D citro2d draws hangs real PICA200. */
	C3D_LightEnvBind(NULL);
	s3d_lit_env_reset();
	s3d_fog_reset();
	s3d_tex_bind(0, NULL);
	s3d_tex_bind(1, NULL);
	s3d_tex_bind(2, NULL);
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
	currentBlend = -1;
	boundTex = NULL;
	for (int r = 0; r < S3D_MAX_RTT; r++) {
		s3dRtts[r].sampled = false;
	}
	s3dCmdCount = 0;
	s3d_opaque_reset();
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

/* the finished picture's part on the lower screen, z screen pixels for a stage pixel (s3dLowerFromEye) */
static void s3d_composite_to_lower(float z)
{
	if (!s3dPresentVisible || s3dBackW <= 0 || s3dBackH <= 0) {
		return;
	}
	C3D_Tex *tex = &s3dTargetTex[0];
	Tex3DS_SubTexture sub = {(u16)s3dVpW, (u16)s3dVpH, 0.0f, (float)s3dVpH / (float)tex->height, (float)s3dVpW / (float)tex->width, 0.0f};
	C2D_Image img = {tex, &sub};
	blend(GPUBLEND_REPLACE);
	C3D_TexBind(0, tex);
	C2D_DrawImageAt(img, (s3dPresentX - Port_lowerStageX) * z, (s3dPresentY - Port_lowerStageY) * z, 0.5f, NULL,
		(float)s3dBackW * z / (float)s3dVpW, (float)s3dBackH * z / (float)s3dVpH);
	C2D_Flush();
	run.on = false;
	boundTex = tex;
	blend(GPUBLEND_NORMAL);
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

/* Releases GPU caches (linear VBO/IBO, swizzled textures, VRAM RTTs/targets) when AS3 code calls
 * dispose() on a VertexBuffer3D, IndexBuffer3D, Texture, CubeTexture, or Context3D. */
static void s3d_hw_dispose(const void *key, int32_t kind)
{
	if (kind == 0 && key != NULL) {
		uintptr_t k = (uintptr_t)key;
		for (int i = 0; i < S3D_MAX_BUFS; i++) {
			S3DBuf *b = &s3dBufs[i];
			if (b->used && b->key == k) {
				s3d_retire(b->data);
				if (b->alt != NULL) {
					s3d_retire(b->alt);
				}
				memset(b, 0, sizeof *b);
				for (int m = 0; m < S3D_BUF_MAP; m++) {
					if (s3dBufMap[m] == (uint16_t)(i + 1)) {
						s3dBufMap[m] = 0;
					}
				}
			}
		}
	} else if (kind == 1 && key != NULL) {
		uintptr_t k = (uintptr_t)key;
		for (int i = 0; i < s3dTexTop; i++) {
			S3DTex *e = &s3dTexCache[i];
			if (e->used && e->key == k) {
				s3d_retire_tex(&e->tex);
				memset(e, 0, sizeof *e);
			}
		}
		int r = s3d_find_rtt(k);
		if (r >= 0) {
			bool inQueue = false;
			for (int i = 0; i < s3dCmdCount; i++) {
				const S3DCmd *c = s3d_cmd_at(i);
				if (c->rtIdx == r || c->rttTex[0] == r || c->rttTex[1] == r || c->shadowRtt == r) {
					inQueue = true;
					break;
				}
			}
			if (!inQueue) {
				if (s3dSlotCube[r] >= 0) {
					int g = s3dSlotCube[r];
					if (g >= 0 && g < S3D_MAX_CUBE_RTT && s3dCubeRtts[g].used) {
						C3D_FrameSync();
						for (int j = 0; j < S3D_MAX_RTT; j++) {
							if (s3dSlotCube[j] == g) {
								s3dSlotCube[j] = -1;
								s3dSlotFace[j] = -1;
							}
						}
						if (s3dCubeRtts[g].depthBuf != NULL) {
							vramFree(s3dCubeRtts[g].depthBuf);
						}
						C3D_TexDelete(&s3dCubeRtts[g].tex);
						memset(&s3dCubeRtts[g], 0, sizeof s3dCubeRtts[g]);
					}
				}
				if (s3dRtts[r].rt != NULL) {
					C3D_FrameSync();
					C3D_RenderTargetDelete(s3dRtts[r].rt);
					C3D_TexDelete(&s3dRtts[r].tex);
				}
				memset(&s3dRtts[r], 0, sizeof s3dRtts[r]);
			}
		}
	} else if (kind == 3) {
		C3D_FrameSync();
		s3dCmdCount = 0;
		s3dHasFrame = false;
		s3dBackKey = 0;
		for (int i = 0; i < S3D_MAX_BUFS; i++) {
			if (s3dBufs[i].used) {
				if (s3dBufs[i].data != NULL) {
					linearFree(s3dBufs[i].data);
				}
				if (s3dBufs[i].alt != NULL) {
					linearFree(s3dBufs[i].alt);
				}
				memset(&s3dBufs[i], 0, sizeof s3dBufs[i]);
			}
		}
		memset(s3dBufMap, 0, sizeof s3dBufMap);
		for (int i = 0; i < s3dTexTop; i++) {
			if (s3dTexCache[i].used) {
				C3D_TexDelete(&s3dTexCache[i].tex);
				memset(&s3dTexCache[i], 0, sizeof s3dTexCache[i]);
			}
		}
		for (int g = 0; g < S3D_MAX_CUBE_RTT; g++) {
			if (s3dCubeRtts[g].used) {
				if (s3dCubeRtts[g].depthBuf != NULL) {
					vramFree(s3dCubeRtts[g].depthBuf);
				}
				C3D_TexDelete(&s3dCubeRtts[g].tex);
				memset(&s3dCubeRtts[g], 0, sizeof s3dCubeRtts[g]);
			}
		}
		for (int r = 0; r < S3D_MAX_RTT; r++) {
			s3dSlotCube[r] = -1;
			s3dSlotFace[r] = -1;
			if (s3dRtts[r].rt != NULL) {
				C3D_RenderTargetDelete(s3dRtts[r].rt);
				C3D_TexDelete(&s3dRtts[r].tex);
			}
			memset(&s3dRtts[r], 0, sizeof s3dRtts[r]);
		}
		for (int e = 0; e < 2; e++) {
			if (s3dTarget[e] != NULL) {
				if (e == 1) {
					s3dTarget[1]->frameBuf.depthBuf = NULL;
				}
				C3D_RenderTargetDelete(s3dTarget[e]);
				C3D_TexDelete(&s3dTargetTex[e]);
				s3dTarget[e] = NULL;
				memset(&s3dTargetTex[e], 0, sizeof s3dTargetTex[e]);
			}
			s3dTargetFailed[e] = false;
		}
		s3dTargetW = 512;
		s3dTargetH = 256;
		s3dHas3dDepth = false;
		s3dHiResFailed = false;
		for (int i = 0; i < S3D_MAX_RETIRED; i++) {
			if (s3dRetired[i] != NULL) {
				linearFree(s3dRetired[i]);
				s3dRetired[i] = NULL;
			}
		}
		for (int i = 0; i < S3D_MAX_RETIRED_TEX; i++) {
			if (s3dRetiredTexUsed[i]) {
				C3D_TexDelete(&s3dRetiredTex[i]);
				s3dRetiredTexUsed[i] = false;
			}
		}
	}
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
	AS3_SKIP_ROOT_ONCE(s3dRetiredTex);
	Stage3D_hwClearHook = s3d_hw_clear;
	Stage3D_hwDrawHook = s3d_hw_draw;
	Stage3D_hwHasBackBufferHook = s3d_hw_has_backbuffer;
	Stage3D_hwPresentHook = s3d_hw_present;
	Stage3D_hwReadBackHook = s3d_hw_readback;
	Stage3D_hwDisposeHook = s3d_hw_dispose;
}
