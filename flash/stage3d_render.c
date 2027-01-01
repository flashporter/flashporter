/* Stage3D software reference: AGAL decoding and execution, the triangle rasterizer, texture
 * sampling and the blend of a fragment into the back buffer (flash/stage3d.h).
 *
 * AGAL bytecode as AGALMiniAssembler writes it (the game's own assembler, tools/as2c/lib/
 * flash/utils/AGALMiniAssembler.as): a 7-byte header (0xA0, version, 0xA1, program type), then
 * for every instruction the 4-byte opcode, a 4-byte destination (index, write mask, register
 * type), 8 bytes a source register (index, relative offset, swizzle, register type, index
 * register type, index select) - a sampler's last 6 bytes are bias, 0 and its state - and zero
 * padding up to a 20-byte register area, so every instruction is 24 bytes.
 */
#include "stage3d.h"
#include "../as3/as3rt.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define AGAL_HAS_SSE 1
#else
#define AGAL_HAS_SSE 0
#endif

enum { AGAL_MAX_CONSTANTS = 128, AGAL_MAX_SLOTS = 8 };

/* the AGAL opcode numbers are in stage3d.h (the PICA plan reads them too) */

/* the platform's PICA writer (stage3d.h): a 3DS build sets them */
void (*Stage3D_picaBeginHook)(void);
void (*Stage3D_picaInstrHook)(const Stage3DAgalInstr *instr);
void (*Stage3D_picaEndHook)(void);

/* blend factors: the numbers the AS3 side gives Context3DBlendFactor */
enum { AGAL_BLEND_ZERO, AGAL_BLEND_ONE, AGAL_BLEND_SOURCE_COLOR, AGAL_BLEND_ONE_MINUS_SOURCE_COLOR,
	AGAL_BLEND_SOURCE_ALPHA, AGAL_BLEND_ONE_MINUS_SOURCE_ALPHA, AGAL_BLEND_DESTINATION_ALPHA,
	AGAL_BLEND_ONE_MINUS_DESTINATION_ALPHA, AGAL_BLEND_DESTINATION_COLOR, AGAL_BLEND_ONE_MINUS_DESTINATION_COLOR };

typedef struct AgalValue {
	float v[4];
} AgalValue;

typedef struct AgalOperand {
	int32_t index;
	uint8_t swizzleMask; /* a source: the swizzle, two bits a component; the destination: the write mask */
	uint8_t regType;
	uint8_t relRegType;
	uint8_t relComponent;
	int32_t relOffset;
	bool relative;
	bool sampler;
	uint32_t samplerFlags;
} AgalOperand;

typedef struct AgalInstr {
	uint32_t opcode;
	bool hasDest;
	AgalOperand dest;
	AgalOperand source[2];
} AgalInstr;

/* Flat register file layout for pre-compiled micro-ops (L1-resident: 160 vec4s = 2560 bytes). */
enum {
	AGAL_RF_TEMP = 0,
	AGAL_RF_OUT = 8,
	AGAL_RF_VARYING = 16,
	AGAL_RF_INPUT = 24,
	AGAL_RF_CONST = 32,
	AGAL_RF_TOTAL = 160
};

/* Specialized micro-op codes for flat direct-indexed execution. */
enum {
	UOP_MOV_MASK = 0, UOP_MOV_XYZ, UOP_MOV_XYZW,
	UOP_ADD_MASK, UOP_ADD_XYZ, UOP_ADD_XYZW,
	UOP_SUB_MASK, UOP_SUB_XYZ, UOP_SUB_XYZW,
	UOP_MUL_MASK, UOP_MUL_XYZ, UOP_MUL_XYZW,
	UOP_DIV_MASK, UOP_MIN_MASK, UOP_MAX_MASK,
	UOP_POW_1, UOP_POW_MASK,
	UOP_SGE_MASK, UOP_SLT_MASK, UOP_SEQ_MASK, UOP_SNE_MASK, UOP_SGN_MASK,
	UOP_DP3_1, UOP_DP3_MASK, UOP_DP4_MASK, UOP_CRS_MASK,
	UOP_SAT_1, UOP_SAT_XYZ, UOP_SAT_MASK,
	UOP_NEG_MASK, UOP_ABS_MASK, UOP_FRC_MASK,
	UOP_RCP_MASK, UOP_SQT_MASK, UOP_RSQ_MASK,
	UOP_LOG_MASK, UOP_EXP_MASK, UOP_SIN_MASK, UOP_COS_MASK,
	UOP_NRM_XYZ, UOP_NRM_MASK,
	UOP_M33_XYZ, UOP_M34_XYZ, UOP_M44_XYZW,
	UOP_TEX2D_LIN_WRAP, UOP_TEX2D_LIN_CLAMP, UOP_TEX2D_NEAR_WRAP, UOP_TEX2D_NEAR_CLAMP, UOP_TEX2D_GEN, UOP_TEX_CUBE,
	UOP_KIL
};

typedef struct AgalUOp {
	uint8_t op;
	uint8_t dstMask;
	uint8_t sampler;
	uint8_t dstComp; /* 0..3 when dstMask has a single bit */
	uint16_t dstf;   /* float offset into rf[AGAL_RF_TOTAL * 4] */
	uint16_t src1f;  /* base float offset for matrix ops */
	uint16_t s0f[4]; /* direct float offsets for source 0 components */
	uint16_t s1f[4]; /* direct float offsets for source 1 components */
	uint32_t sampFlags;
} AgalUOp;

typedef struct AgalTexInfo {
	const uint32_t *pixels;
	int w, h;
	int wm1, hm1;
	bool pow2;
} AgalTexInfo;

typedef struct AgalProgram {
	AgalInstr *code;
	AgalUOp *uops;
	int count;
	uint64_t hash; /* AGAL bytecode hash (agal_cached) */
	bool usesDeriv;
	bool hasKil;
	bool hasFlow;
	bool canUOp;
	bool tempNeedsZero;
	uint8_t maxVarying;
	uint8_t maxTemp;
	uint8_t maxConst;
	uint8_t attrMask;
	uint8_t texMask;
	bool picaReported;
} AgalProgram;

typedef struct AgalRegisters {
	bool vertex;
	AgalValue input[AGAL_MAX_SLOTS];  /* va (vertex) */
	AgalValue *constants;             /* vc (vertex) or fc (fragment), 4 numbers a register */
	AgalValue temps[AGAL_MAX_SLOTS];   /* vt / ft */
	AgalValue output[AGAL_MAX_SLOTS];  /* vo / fo (output[0] = op / oc) */
	AgalValue varying[AGAL_MAX_SLOTS]; /* vi: written by the vertex program, read by the fragment one */
	const BitmapData *textures[AGAL_MAX_SLOTS];
	const BitmapData *const (*cubeFaces)[6];
} AgalRegisters;

/* the four invocations of a 2x2 pixel quad: ddx / ddy are the difference to the
 * neighbour lane (the fragment stage runs per pixel, the quad gives the entries) */
typedef struct AgalQuad {
	AgalRegisters *lane[4];
} AgalQuad;

/* ---- bytecode ---------------------------------------------------------------------------- */

static int agal_byte(As3Bytes *b, int at)
{
	return (uint8_t)As3Bytes_get(b, at);
}

static int16_t agal_short(As3Bytes *b, int at)
{
	return (int16_t)(agal_byte(b, at) | (agal_byte(b, at + 1) << 8));
}

static uint32_t agal_int(As3Bytes *b, int at)
{
	return (uint32_t)agal_byte(b, at) | ((uint32_t)agal_byte(b, at + 1) << 8) |
		((uint32_t)agal_byte(b, at + 2) << 16) | ((uint32_t)agal_byte(b, at + 3) << 24);
}

static bool agal_hasDest(uint32_t opcode)
{
	switch (opcode) {
	case AGAL_IFE:
	case AGAL_INE:
	case AGAL_IFG:
	case AGAL_IFL:
	case AGAL_ELS:
	case AGAL_EIF:
	case AGAL_KIL:
		return false;
	default:
		return true;
	}
}

static bool agal_known(uint32_t opcode)
{
	switch (opcode) {
	case AGAL_MOV: case AGAL_ADD: case AGAL_SUB: case AGAL_MUL: case AGAL_DIV: case AGAL_RCP:
	case AGAL_MIN: case AGAL_MAX: case AGAL_FRC: case AGAL_SQT: case AGAL_RSQ: case AGAL_POW:
	case AGAL_LOG: case AGAL_EXP: case AGAL_NRM: case AGAL_SIN: case AGAL_COS: case AGAL_CRS:
	case AGAL_DP3: case AGAL_DP4: case AGAL_ABS: case AGAL_NEG: case AGAL_SAT: case AGAL_M33:
	case AGAL_M44: case AGAL_M34: case AGAL_DDX: case AGAL_DDY: case AGAL_IFE: case AGAL_INE:
	case AGAL_IFG: case AGAL_IFL: case AGAL_ELS: case AGAL_EIF: case AGAL_KIL: case AGAL_TEX:
	case AGAL_SGE: case AGAL_SLT: case AGAL_SGN: case AGAL_SEQ: case AGAL_SNE:
		return true;
	default:
		return false;
	}
}

/* how many registers the assembler writes for an opcode (its OPMAP numRegister) */
static int agal_operands(uint32_t opcode)
{
	switch (opcode) {
	case AGAL_ELS:
	case AGAL_EIF:
		return 0;
	case AGAL_KIL:
		return 1;
	case AGAL_MOV: case AGAL_RCP: case AGAL_FRC: case AGAL_SQT: case AGAL_RSQ: case AGAL_LOG:
	case AGAL_EXP: case AGAL_NRM: case AGAL_SIN: case AGAL_COS: case AGAL_ABS: case AGAL_NEG:
	case AGAL_SAT: case AGAL_DDX: case AGAL_DDY: case AGAL_IFE: case AGAL_INE: case AGAL_IFG:
	case AGAL_IFL: case AGAL_SGN:
		return 2;
	default:
		return 3;
	}
}

static void agal_operand(As3Bytes *b, int *at, AgalOperand *op, bool dest, bool sampler)
{
	memset(op, 0, sizeof *op);
	op->index = agal_short(b, *at);
	*at += 2;
	if (dest) {
		/* the destination is 4 bytes: index, write mask, register type */
		op->swizzleMask = (uint8_t)agal_byte(b, *at);
		*at += 1;
		op->regType = (uint8_t)agal_byte(b, *at);
		*at += 1;
		return;
	}
	if (sampler) {
		/* index, bias, a zero byte, then the sampler state (dimension, special, repeat, mipmap,
		   filter: the shifts AGALMiniAssembler uses) */
		op->sampler = true;
		op->samplerFlags = agal_int(b, *at + 2);
		*at += 6;
		return;
	}
	op->relOffset = agal_byte(b, *at);
	*at += 1;
	op->swizzleMask = (uint8_t)agal_byte(b, *at);
	*at += 1;
	op->regType = (uint8_t)agal_byte(b, *at);
	*at += 1;
	op->relRegType = (uint8_t)agal_byte(b, *at);
	*at += 1;
	uint16_t select = (uint16_t)(agal_byte(b, *at) | (agal_byte(b, *at + 1) << 8));
	*at += 2;
	op->relative = (select & 0x8000u) != 0;
	op->relComponent = (uint8_t)(select & 3u);
}

static void agal_grow(AgalProgram *p, int *capacity)
{
	*capacity *= 2;
	AgalInstr *bigger = realloc(p->code, sizeof(AgalInstr) * (size_t)*capacity);
	if (bigger == NULL) {
		free(p->code);
		p->code = NULL;
		p->count = 0;
		return;
	}
	p->code = bigger;
}

static void agal_analyze_op(AgalProgram *p, const AgalOperand *op, int span)
{
	if (op->sampler) {
		if (op->index >= 0 && op->index < AGAL_MAX_SLOTS) {
			p->texMask |= (uint8_t)(1u << op->index);
		}
		return;
	}
	if (op->relative) {
		if (op->relRegType == AGAL_REG_VARYING) {
			p->maxVarying = AGAL_MAX_SLOTS;
		} else if (op->relRegType == AGAL_REG_TEMP) {
			p->maxTemp = AGAL_MAX_SLOTS;
		} else if (op->relRegType == AGAL_REG_CONSTANT) {
			p->maxConst = AGAL_MAX_CONSTANTS;
		} else if (op->relRegType == AGAL_REG_ATTRIBUTE) {
			p->attrMask = 0xFFu;
		}
		if (op->regType == AGAL_REG_VARYING) {
			p->maxVarying = AGAL_MAX_SLOTS;
		} else if (op->regType == AGAL_REG_TEMP) {
			p->maxTemp = AGAL_MAX_SLOTS;
		} else if (op->regType == AGAL_REG_CONSTANT) {
			p->maxConst = AGAL_MAX_CONSTANTS;
		} else if (op->regType == AGAL_REG_ATTRIBUTE) {
			p->attrMask = 0xFFu;
		}
		return;
	}
	int end = op->index + span;
	if (end < 0) {
		return;
	}
	switch (op->regType) {
	case AGAL_REG_VARYING:
		if (end > AGAL_MAX_SLOTS) {
			end = AGAL_MAX_SLOTS;
		}
		if (end > p->maxVarying) {
			p->maxVarying = (uint8_t)end;
		}
		break;
	case AGAL_REG_TEMP:
		if (end > AGAL_MAX_SLOTS) {
			end = AGAL_MAX_SLOTS;
		}
		if (end > p->maxTemp) {
			p->maxTemp = (uint8_t)end;
		}
		break;
	case AGAL_REG_CONSTANT:
		if (end > AGAL_MAX_CONSTANTS) {
			end = AGAL_MAX_CONSTANTS;
		}
		if (end > p->maxConst) {
			p->maxConst = (uint8_t)end;
		}
		break;
	case AGAL_REG_ATTRIBUTE:
		for (int i = op->index; i < end && i < AGAL_MAX_SLOTS; i++) {
			if (i >= 0) {
				p->attrMask |= (uint8_t)(1u << i);
			}
		}
		break;
	case AGAL_REG_SAMPLER:
		if (op->index >= 0 && op->index < AGAL_MAX_SLOTS) {
			p->texMask |= (uint8_t)(1u << op->index);
		}
		break;
	default:
		break;
	}
}

static int agal_rf_slot(uint8_t type, int32_t index)
{
	if (index < 0) {
		return -1;
	}
	switch (type) {
	case AGAL_REG_TEMP: return index < AGAL_MAX_SLOTS ? AGAL_RF_TEMP + index : -1;
	case AGAL_REG_OUTPUT: return index < AGAL_MAX_SLOTS ? AGAL_RF_OUT + index : -1;
	case AGAL_REG_VARYING: return index < AGAL_MAX_SLOTS ? AGAL_RF_VARYING + index : -1;
	case AGAL_REG_ATTRIBUTE: return index < AGAL_MAX_SLOTS ? AGAL_RF_INPUT + index : -1;
	case AGAL_REG_CONSTANT: return index < AGAL_MAX_CONSTANTS ? AGAL_RF_CONST + index : -1;
	case AGAL_REG_DEPTH: return index == 0 ? AGAL_RF_OUT + AGAL_MAX_SLOTS - 1 : -1;
	default: return -1;
	}
}

static uint8_t agal_single_comp(uint8_t mask)
{
	switch (mask) {
	case 1u: return 0;
	case 2u: return 1;
	case 4u: return 2;
	case 8u: return 3;
	default: return 0xFFu;
	}
}

static void agal_compile_uops(AgalProgram *p)
{
	p->uops = NULL;
	p->canUOp = false;
	p->tempNeedsZero = true;
	if (p->hasFlow || p->count <= 0) {
		return;
	}
	uint32_t defMask[AGAL_MAX_SLOTS];
	memset(defMask, 0, sizeof defMask);
	bool needsZero = false;
	AgalUOp *uops = malloc(sizeof(AgalUOp) * (size_t)p->count);
	if (uops == NULL) {
		return;
	}
	for (int i = 0; i < p->count; i++) {
		const AgalInstr *in = &p->code[i];
		AgalUOp *u = &uops[i];
		memset(u, 0, sizeof *u);
		uint8_t mask = in->dest.swizzleMask;
		u->dstMask = mask;
		u->dstComp = agal_single_comp(mask);
		if (in->dest.relative || in->source[0].relative || in->source[1].relative) {
			free(uops);
			return;
		}
		int operands = agal_operands(in->opcode);
		if (operands >= 1) {
			int dslot = agal_rf_slot(in->dest.regType, in->dest.index);
			if (dslot < 0) {
				free(uops);
				return;
			}
			u->dstf = (uint16_t)(dslot * 4);
			if (in->opcode == AGAL_KIL) {
				for (int k = 0; k < 4; k++) {
					u->s0f[k] = (uint16_t)(dslot * 4 + ((in->dest.swizzleMask >> (k * 2)) & 3u));
				}
			}
		}
		if (operands >= 2) {
			int s0 = agal_rf_slot(in->source[0].regType, in->source[0].index);
			if (s0 < 0) {
				free(uops);
				return;
			}
			for (int k = 0; k < 4; k++) {
				u->s0f[k] = (uint16_t)(s0 * 4 + ((in->source[0].swizzleMask >> (k * 2)) & 3u));
			}
		}
		if (operands >= 3) {
			if (in->opcode == AGAL_TEX) {
				if (in->source[1].index < 0 || in->source[1].index >= AGAL_MAX_SLOTS) {
					free(uops);
					return;
				}
				u->sampler = (uint8_t)in->source[1].index;
				u->sampFlags = in->source[1].samplerFlags;
			} else {
				int s1 = agal_rf_slot(in->source[1].regType, in->source[1].index);
				if (s1 < 0) {
					free(uops);
					return;
				}
				int span = in->opcode == AGAL_M44 ? 4 : (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) ? 3 : 1;
				if (agal_rf_slot(in->source[1].regType, in->source[1].index + span - 1) < 0) {
					free(uops);
					return;
				}
				u->src1f = (uint16_t)(s1 * 4);
				for (int k = 0; k < 4; k++) {
					u->s1f[k] = (uint16_t)(s1 * 4 + ((in->source[1].swizzleMask >> (k * 2)) & 3u));
				}
			}
		}
		switch (in->opcode) {
		case AGAL_MOV: u->op = mask == 15u ? UOP_MOV_XYZW : mask == 7u ? UOP_MOV_XYZ : UOP_MOV_MASK; break;
		case AGAL_ADD: u->op = mask == 15u ? UOP_ADD_XYZW : mask == 7u ? UOP_ADD_XYZ : UOP_ADD_MASK; break;
		case AGAL_SUB: u->op = mask == 15u ? UOP_SUB_XYZW : mask == 7u ? UOP_SUB_XYZ : UOP_SUB_MASK; break;
		case AGAL_MUL: u->op = mask == 15u ? UOP_MUL_XYZW : mask == 7u ? UOP_MUL_XYZ : UOP_MUL_MASK; break;
		case AGAL_DIV: u->op = UOP_DIV_MASK; break;
		case AGAL_MIN: u->op = UOP_MIN_MASK; break;
		case AGAL_MAX: u->op = UOP_MAX_MASK; break;
		case AGAL_POW: u->op = u->dstComp < 4 ? UOP_POW_1 : UOP_POW_MASK; break;
		case AGAL_SGE: u->op = UOP_SGE_MASK; break;
		case AGAL_SLT: u->op = UOP_SLT_MASK; break;
		case AGAL_SEQ: u->op = UOP_SEQ_MASK; break;
		case AGAL_SNE: u->op = UOP_SNE_MASK; break;
		case AGAL_SGN: u->op = UOP_SGN_MASK; break;
		case AGAL_DP3: u->op = u->dstComp < 4 ? UOP_DP3_1 : UOP_DP3_MASK; break;
		case AGAL_DP4: u->op = UOP_DP4_MASK; break;
		case AGAL_CRS: u->op = UOP_CRS_MASK; break;
		case AGAL_SAT: u->op = u->dstComp < 4 ? UOP_SAT_1 : mask == 7u ? UOP_SAT_XYZ : UOP_SAT_MASK; break;
		case AGAL_NEG: u->op = UOP_NEG_MASK; break;
		case AGAL_ABS: u->op = UOP_ABS_MASK; break;
		case AGAL_FRC: u->op = UOP_FRC_MASK; break;
		case AGAL_RCP: u->op = UOP_RCP_MASK; break;
		case AGAL_SQT: u->op = UOP_SQT_MASK; break;
		case AGAL_RSQ: u->op = UOP_RSQ_MASK; break;
		case AGAL_LOG: u->op = UOP_LOG_MASK; break;
		case AGAL_EXP: u->op = UOP_EXP_MASK; break;
		case AGAL_SIN: u->op = UOP_SIN_MASK; break;
		case AGAL_COS: u->op = UOP_COS_MASK; break;
		case AGAL_NRM: u->op = mask == 7u ? UOP_NRM_XYZ : UOP_NRM_MASK; break;
		case AGAL_M33:
			if (mask != 7u) {
				free(uops);
				return;
			}
			u->op = UOP_M33_XYZ;
			break;
		case AGAL_M34:
			if (mask != 7u) {
				free(uops);
				return;
			}
			u->op = UOP_M34_XYZ;
			break;
		case AGAL_M44:
			if (mask != 15u) {
				free(uops);
				return;
			}
			u->op = UOP_M44_XYZW;
			break;
		case AGAL_KIL: u->op = UOP_KIL; break;
		case AGAL_TEX: {
			uint32_t dim = (u->sampFlags >> 12) & 0xFu;
			uint32_t rep = (u->sampFlags >> 20) & 3u;
			bool lin = ((u->sampFlags >> 28) & 0xFu) != 0;
			if (dim == 1u) {
				u->op = UOP_TEX_CUBE;
			} else if (lin && rep == 1u && mask == 15u) {
				u->op = UOP_TEX2D_LIN_WRAP;
			} else if (lin && rep == 0u && mask == 15u) {
				u->op = UOP_TEX2D_LIN_CLAMP;
			} else if (!lin && rep == 1u && mask == 15u) {
				u->op = UOP_TEX2D_NEAR_WRAP;
			} else if (!lin && rep == 0u && mask == 15u) {
				u->op = UOP_TEX2D_NEAR_CLAMP;
			} else {
				u->op = UOP_TEX2D_GEN;
			}
			break;
		}
		default:
			free(uops);
			return;
		}
		if (in->opcode == AGAL_KIL && in->dest.regType == AGAL_REG_TEMP && in->dest.index < AGAL_MAX_SLOTS) {
			uint32_t used = 0;
			for (int k = 0; k < 4; k++) {
				used |= 1u << ((in->dest.swizzleMask >> (k * 2)) & 3u);
			}
			if ((used & ~defMask[in->dest.index]) != 0) {
				needsZero = true;
			}
		}
		for (int s = 0; s < 2; s++) {
			if (operands >= s + 2 && !(in->opcode == AGAL_TEX && s == 1)) {
				const AgalOperand *so = &in->source[s];
				if (so->regType == AGAL_REG_TEMP) {
					int span = (s == 1) ? (in->opcode == AGAL_M44 ? 4 : (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) ? 3 : 1) : 1;
					if (span == 1 && so->index < AGAL_MAX_SLOTS) {
						uint32_t used = 0;
						for (int k = 0; k < 4; k++) {
							used |= 1u << ((so->swizzleMask >> (k * 2)) & 3u);
						}
						if ((used & ~defMask[so->index]) != 0) {
							needsZero = true;
						}
					} else {
						for (int r = 0; r < span; r++) {
							if (so->index + r < AGAL_MAX_SLOTS && defMask[so->index + r] != 15u) {
								needsZero = true;
							}
						}
					}
				}
			}
		}
		if (operands >= 1 && in->opcode != AGAL_KIL && in->dest.regType == AGAL_REG_TEMP && in->dest.index < AGAL_MAX_SLOTS) {
			defMask[in->dest.index] |= mask;
		}
	}
	p->uops = uops;
	p->canUOp = true;
	p->tempNeedsZero = needsZero;
}

static void agal_analyze(AgalProgram *p)
{
	p->usesDeriv = false;
	p->hasKil = false;
	p->hasFlow = false;
	p->maxVarying = 0;
	p->maxTemp = 0;
	p->maxConst = 0;
	p->attrMask = 0;
	p->texMask = 0;
	for (int i = 0; i < p->count; i++) {
		const AgalInstr *in = &p->code[i];
		if (in->opcode == AGAL_DDX || in->opcode == AGAL_DDY) {
			p->usesDeriv = true;
			p->hasFlow = true;
		}
		if (in->opcode >= AGAL_IFE && in->opcode <= AGAL_EIF) {
			p->hasFlow = true;
		}
		if (in->opcode == AGAL_KIL) {
			p->hasKil = true;
		}
		int operands = agal_operands(in->opcode);
		if (operands >= 1) {
			agal_analyze_op(p, &in->dest, 1);
		}
		for (int k = 1; k < operands; k++) {
			int span = 1;
			if (k == 2) {
				if (in->opcode == AGAL_M44) {
					span = 4;
				} else if (in->opcode == AGAL_M33 || in->opcode == AGAL_M34) {
					span = 3;
				}
			}
			agal_analyze_op(p, &in->source[k - 1], span);
		}
	}
}

static AgalProgram agal_decode(As3Bytes *bytes)
{
	AgalProgram p = {0};
	if (bytes == NULL || bytes->length < 7) {
		return p;
	}
	if (agal_byte(bytes, 0) != 0xA0 || agal_byte(bytes, 5) != 0xA1) {
		return p;
	}
	int capacity = 16;
	p.code = malloc(sizeof(AgalInstr) * (size_t)capacity);
	if (p.code == NULL) {
		return p;
	}
	int at = 7;
	while (at + 4 <= (int)bytes->length) {
		AgalInstr in;
		memset(&in, 0, sizeof in);
		in.opcode = agal_int(bytes, at);
		if ((in.opcode > AGAL_EIF && in.opcode < AGAL_KIL) || in.opcode > AGAL_SNE) {
			/* not an opcode of this AGAL: the stream cannot be followed any further */
			as3_report("Stage3D: unknown AGAL opcode %u, the rest of the program is skipped", (unsigned)in.opcode);
			break;
		}
		at += 4;
		int operands = agal_operands(in.opcode);
		in.hasDest = agal_hasDest(in.opcode);
		int registerBytes = 0;
		if (operands >= 1) {
			if (in.hasDest) {
				agal_operand(bytes, &at, &in.dest, true, false);
				registerBytes += 4;
			} else {
				at += 4; /* the assembler writes a zero word before a first register that is a source */
				agal_operand(bytes, &at, &in.dest, false, false);
				registerBytes += 12;
			}
		}
		for (int i = 1; i < operands; i++) {
			bool sampler = in.opcode == AGAL_TEX && i == operands - 1;
			agal_operand(bytes, &at, &in.source[i - 1], false, sampler);
			registerBytes += 8;
		}
		/* the register area is padded to 20 bytes (the assembler's 160-bit block) */
		if (registerBytes < 20) {
			at += 20 - registerBytes;
		}
		if (!agal_known(in.opcode)) {
			as3_report("Stage3D: unknown AGAL opcode %u skipped", (unsigned)in.opcode);
		}
		if (p.count == capacity) {
			agal_grow(&p, &capacity);
			if (p.code == NULL) {
				return p;
			}
		}
		p.code[p.count++] = in;
	}
	agal_analyze(&p);
	agal_compile_uops(&p);
	return p;
}

/* Decoded AGAL program cache: holds only non-GC malloc copies of bytecode + decoded code. */
enum { AGAL_CACHE_SIZE = 16 };
typedef struct AgalCacheEntry {
	uint8_t *raw;
	uint32_t len;
	uint64_t hash;
	uint32_t stamp;
	AgalProgram prog;
} AgalCacheEntry;

static AgalCacheEntry g_agalCache[AGAL_CACHE_SIZE];
static uint32_t g_agalStamp = 1;

static uint64_t agal_hash_bytes(const uint8_t *data, uint32_t len)
{
	uint64_t h = 1469598103934665603ULL;
	for (uint32_t i = 0; i < len; i++) {
		h ^= data[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static const AgalProgram *agal_cached(As3Bytes *bytes)
{
	if (bytes == NULL || bytes->length < 7) {
		return NULL;
	}
	uint32_t len = bytes->length;
	uint8_t stackBuf[512];
	uint8_t *raw = NULL;
	bool ownTmp = false;
	if (bytes->pages == NULL && bytes->data != NULL) {
		raw = (uint8_t *)bytes->data;
	} else {
		if (len <= sizeof stackBuf) {
			raw = stackBuf;
		} else {
			raw = malloc(len);
			if (raw == NULL) {
				return NULL;
			}
			ownTmp = true;
		}
		As3Bytes_copyOut(bytes, 0, raw, len);
	}
	uint64_t hash = agal_hash_bytes(raw, len);
	int victim = 0;
	uint32_t oldest = g_agalCache[0].stamp;
	for (int i = 0; i < AGAL_CACHE_SIZE; i++) {
		AgalCacheEntry *e = &g_agalCache[i];
		if (e->raw != NULL && e->len == len && e->hash == hash && memcmp(e->raw, raw, len) == 0) {
			e->stamp = ++g_agalStamp;
			if (ownTmp) {
				free(raw);
			}
			return &e->prog;
		}
		if (e->raw == NULL) {
			victim = i;
			oldest = 0;
		} else if (oldest != 0 && e->stamp < oldest) {
			oldest = e->stamp;
			victim = i;
		}
	}
	AgalProgram decoded = agal_decode(bytes);
	if (decoded.code == NULL) {
		if (ownTmp) {
			free(raw);
		}
		return NULL;
	}
	uint8_t *copy = malloc(len);
	if (copy == NULL) {
		free(decoded.code);
		if (ownTmp) {
			free(raw);
		}
		return NULL;
	}
	memcpy(copy, raw, len);
	if (ownTmp) {
		free(raw);
	}
	AgalCacheEntry *slot = &g_agalCache[victim];
	free(slot->raw);
	free(slot->prog.code);
	free(slot->prog.uops);
	slot->raw = copy;
	slot->len = len;
	slot->hash = hash;
	slot->stamp = ++g_agalStamp;
	decoded.hash = hash;
	slot->prog = decoded;
	return &slot->prog;
}

#ifndef __3DS__
/* Data-driven Stage3D fragment shader inventory for the PC reference player:
 * FLASHPORTER_STAGE3D_INVENTORY=<file> appends one line per unique fragment bytecode:
 *   F <hash16> <instructions> <texMask> <hasKil> <usesDeriv> <opcode>...
 * tools/stage3d_frag_inventory.py summarizes it. Not compiled into the 3DS build. */
static FILE *s3dInvFile;
static bool s3dInvReady;
static uint64_t s3dInvSeen[1024];
static int s3dInvSeenCount;
/* STAGE3D_TRACE=<first>:<count>: the draws of the reference player with these numbers on stderr: target, triangles, blend,
 * textures, first constants, then the corners of the first two triangles (pixels, first two varyings). */
static bool s3d_traced(void)
{
	static int first = -1, last = -1, at = 0;
	if (first < 0) {
		const char *s = getenv("STAGE3D_TRACE");
		first = s != NULL ? atoi(s) : 0;
		const char *n = s != NULL ? strchr(s, ':') : NULL;
		last = s == NULL ? 0 : first + (n != NULL ? atoi(n + 1) : 20);
	}
	if (last == 0) {
		return false;
	}
	int now = at++;
	if (now < first || now >= last) {
		return false;
	}
	fprintf(stderr, "stage3d draw %d:", now);
	return true;
}

/* the mean colour of a picture as text: is there anything in it? */
static void s3d_mean(char *out, size_t size, const uint32_t *px, int n)
{
	if (px == NULL || n <= 0) {
		snprintf(out, size, "NONE");
		return;
	}
	uint64_t sum[4] = {0, 0, 0, 0};
	for (int i = 0; i < n; i++) {
		for (int k = 0; k < 4; k++) {
			sum[k] += (px[i] >> (k * 8)) & 255u;
		}
	}
	snprintf(out, size, "a%d r%d g%d b%d", (int)(sum[3] / (uint64_t)n), (int)(sum[2] / (uint64_t)n),
		(int)(sum[1] / (uint64_t)n), (int)(sum[0] / (uint64_t)n));
}

static void s3d_inventory_fragment(const AgalProgram *p)
{
	if (p == NULL || p->hash == 0) {
		return;
	}
	if (!s3dInvReady) {
		s3dInvReady = true;
		const char *path = getenv("FLASHPORTER_STAGE3D_INVENTORY");
		if (path != NULL && path[0] != 0) {
			s3dInvFile = fopen(path, "a");
		}
	}
	if (s3dInvFile == NULL) {
		return;
	}
	for (int i = 0; i < s3dInvSeenCount; i++) {
		if (s3dInvSeen[i] == p->hash) {
			return;
		}
	}
	if (s3dInvSeenCount < 1024) {
		s3dInvSeen[s3dInvSeenCount++] = p->hash;
	}
	fprintf(s3dInvFile, "F %016llx %d %u %d %d", (unsigned long long)p->hash, p->count,
		(unsigned)p->texMask, p->hasKil ? 1 : 0, p->usesDeriv ? 1 : 0);
	for (int i = 0; i < p->count; i++) {
		fprintf(s3dInvFile, " %u", (unsigned)p->code[i].opcode);
	}
	fprintf(s3dInvFile, "\n");
	for (int i = 0; i < p->count; i++) {
		const AgalInstr *x = &p->code[i];
		fprintf(s3dInvFile, "D %016llx %d %u %d %d %u %d %u %d %u %u %u %u", (unsigned long long)p->hash, i,
			(unsigned)x->opcode, x->dest.regType, (int)x->dest.index, (unsigned)x->dest.swizzleMask,
			x->source[0].regType, (int)x->source[0].index, (unsigned)x->source[0].swizzleMask,
			x->source[1].regType, (int)x->source[1].index, (unsigned)x->source[1].swizzleMask,
			(unsigned)x->source[1].samplerFlags);
		fprintf(s3dInvFile, "\n");
	}
	fprintf(s3dInvFile, "E %016llx\n", (unsigned long long)p->hash);
	fflush(s3dInvFile);
}
#endif

/* ---- registers and execution --------------------------------------------------------------- */

static AgalValue *agal_reg(AgalRegisters *r, uint8_t type, int32_t index)
{
	if (index < 0) {
		return NULL;
	}
	switch (type) {
	case AGAL_REG_ATTRIBUTE:
		return r->vertex && index < AGAL_MAX_SLOTS ? &r->input[index] : NULL;
	case AGAL_REG_CONSTANT:
		return index < AGAL_MAX_CONSTANTS ? &r->constants[index] : NULL;
	case AGAL_REG_TEMP:
		return index < AGAL_MAX_SLOTS ? &r->temps[index] : NULL;
	case AGAL_REG_OUTPUT:
		return index < AGAL_MAX_SLOTS ? &r->output[index] : NULL;
	case AGAL_REG_VARYING:
		return index < AGAL_MAX_SLOTS ? &r->varying[index] : NULL;
	case AGAL_REG_DEPTH:
		return index == 0 ? &r->output[AGAL_MAX_SLOTS - 1] : NULL;
	default:
		return NULL;
	}
}

static int32_t agal_index(AgalRegisters *r, const AgalOperand *op)
{
	if (op->relative) {
		AgalValue *rel = agal_reg(r, op->relRegType, op->index);
		if (rel != NULL) {
			return (int32_t)rel->v[op->relComponent & 3] + op->relOffset;
		}
		return op->relOffset;
	}
	return op->index;
}

static void agal_read(AgalRegisters *r, const AgalOperand *op, float out[4])
{
	out[0] = out[1] = out[2] = out[3] = 0;
	if (op->regType == AGAL_REG_SAMPLER) {
		return;
	}
	AgalValue *reg = agal_reg(r, op->regType, agal_index(r, op));
	if (reg == NULL) {
		return;
	}
	for (int i = 0; i < 4; i++) {
		out[i] = reg->v[(op->swizzleMask >> (i * 2)) & 3];
	}
}

static void agal_write(AgalRegisters *r, const AgalOperand *op, const float value[4])
{
	AgalValue *reg = agal_reg(r, op->regType, op->index);
	if (reg == NULL) {
		return;
	}
	for (int i = 0; i < 4; i++) {
		if ((op->swizzleMask & (1u << i)) != 0) {
			reg->v[i] = value[i];
		}
	}
}

static inline void agal_texel(const BitmapData *texture, int x, int y, bool wrapU, bool wrapV, float out[4])
{
	int w = texture->width, h = texture->height;
	if (wrapU) {
		if ((w & (w - 1)) == 0) {
			x &= w - 1;
		} else {
			x %= w;
			if (x < 0) {
				x += w;
			}
		}
	} else {
		if (x < 0) {
			x = 0;
		}
		if (x >= w) {
			x = w - 1;
		}
	}
	if (wrapV) {
		if ((h & (h - 1)) == 0) {
			y &= h - 1;
		} else {
			y %= h;
			if (y < 0) {
				y += h;
			}
		}
	} else {
		if (y < 0) {
			y = 0;
		}
		if (y >= h) {
			y = h - 1;
		}
	}
	static const float inv255 = 1.0f / 255.0f;
	uint32_t argb = texture->pixels[y * w + x];
	out[0] = (float)((argb >> 16) & 255u) * inv255;
	out[1] = (float)((argb >> 8) & 255u) * inv255;
	out[2] = (float)(argb & 255u) * inv255;
	out[3] = (float)((argb >> 24) & 255u) * inv255;
}

static inline void agal_unpack_norm(uint32_t argb, float out[4])
{
	static const float inv255 = 1.0f / 255.0f;
	out[0] = (float)((argb >> 16) & 255u) * inv255;
	out[1] = (float)((argb >> 8) & 255u) * inv255;
	out[2] = (float)(argb & 255u) * inv255;
	out[3] = (float)((argb >> 24) & 255u) * inv255;
}

static inline float agal_fast_floor(float x)
{
	int i = (int)x;
	return (float)(i - (x < (float)i));
}

static void agal_sample(const BitmapData *texture, float u, float v, uint32_t flags, float out[4])
{
	out[0] = out[1] = out[2] = out[3] = 0;
	if (texture == NULL || texture->pixels == NULL || texture->width < 1 || texture->height < 1) {
		return;
	}
	int w = texture->width, h = texture->height;
	/* repeat mode: 0 clamp, 1 repeat both, 2 clamp u / repeat v, 3 repeat u / clamp v */
	uint32_t repeatMode = (flags >> 20) & 3u;
	bool wrapU = repeatMode == 1 || repeatMode == 3;
	bool wrapV = repeatMode == 1 || repeatMode == 2;
	bool linear = ((flags >> 28) & 0xFu) != 0; /* nearest is 0 */
	if (wrapU) {
		u -= agal_fast_floor(u);
	} else {
		u = u < 0 ? 0 : u > 1 ? 1 : u;
	}
	if (wrapV) {
		v -= agal_fast_floor(v);
	} else {
		v = v < 0 ? 0 : v > 1 ? 1 : v;
	}
	float x = u * (float)w - 0.5f, y = v * (float)h - 0.5f;
	if (!linear) {
		agal_texel(texture, (int)agal_fast_floor(x + 0.5f), (int)agal_fast_floor(y + 0.5f), wrapU, wrapV, out);
		return;
	}
	int ix = (int)(x * 256.0f);
	int iy = (int)(y * 256.0f);
	int x0 = ix >> 8, y0 = iy >> 8;
	if (x >= 0.0f && y >= 0.0f && (unsigned)x0 < (unsigned)(w - 1) && (unsigned)y0 < (unsigned)(h - 1)) {
		/* Fixed-point integer bilinear blend on interior pixels (no wrap or float conversion per tap). */
		uint32_t fx = (uint32_t)(ix & 255);
		uint32_t fy = (uint32_t)(iy & 255);
		uint32_t ifx = 256u - fx;
		uint32_t ify = 256u - fy;
		uint32_t w00 = ifx * ify;
		uint32_t w10 = fx * ify;
		uint32_t w01 = ifx * fy;
		uint32_t w11 = fx * fy;
		const uint32_t *row0 = texture->pixels + y0 * w + x0;
		const uint32_t *row1 = row0 + w;
		uint32_t p00 = row0[0], p10 = row0[1], p01 = row1[0], p11 = row1[1];
		static const float inv = 1.0f / (255.0f * 65536.0f);
		out[0] = (float)(((p00 >> 16) & 255u) * w00 + ((p10 >> 16) & 255u) * w10 +
			((p01 >> 16) & 255u) * w01 + ((p11 >> 16) & 255u) * w11) * inv;
		out[1] = (float)(((p00 >> 8) & 255u) * w00 + ((p10 >> 8) & 255u) * w10 +
			((p01 >> 8) & 255u) * w01 + ((p11 >> 8) & 255u) * w11) * inv;
		out[2] = (float)((p00 & 255u) * w00 + (p10 & 255u) * w10 +
			(p01 & 255u) * w01 + (p11 & 255u) * w11) * inv;
		out[3] = (float)(((p00 >> 24) & 255u) * w00 + ((p10 >> 24) & 255u) * w10 +
			((p01 >> 24) & 255u) * w01 + ((p11 >> 24) & 255u) * w11) * inv;
		return;
	}
	x0 = (int)agal_fast_floor(x);
	y0 = (int)agal_fast_floor(y);
	float fx = x - (float)x0, fy = y - (float)y0;
	float c00[4], c10[4], c01[4], c11[4];
	agal_texel(texture, x0, y0, wrapU, wrapV, c00);
	agal_texel(texture, x0 + 1, y0, wrapU, wrapV, c10);
	agal_texel(texture, x0, y0 + 1, wrapU, wrapV, c01);
	agal_texel(texture, x0 + 1, y0 + 1, wrapU, wrapV, c11);
	for (int i = 0; i < 4; i++) {
		float top = c00[i] + (c10[i] - c00[i]) * fx;
		float bottom = c01[i] + (c11[i] - c01[i]) * fx;
		out[i] = top + (bottom - top) * fy;
	}
}

static inline void agal_sample_near_fast(const AgalTexInfo *ti, float u, float v, bool wrapU, bool wrapV, float out[4]);
static inline void agal_sample_lin_fast(const AgalTexInfo *ti, float u, float v, bool wrapU, bool wrapV, float out[4]);

static void agal_sample_cube(const BitmapData *const faces[6], float x, float y, float z, uint32_t flags, float out[4])
{
	float ax = fabsf(x), ay = fabsf(y), az = fabsf(z);
	int face = 0;
	float sc = 0.0f, tc = 0.0f, ma = 0.0f;
	if (ax >= ay && ax >= az) {
		ma = ax;
		if (x >= 0.0f) {
			face = 0;
			sc = -z;
			tc = -y;
		} else {
			face = 1;
			sc = z;
			tc = -y;
		}
	} else if (ay >= ax && ay >= az) {
		ma = ay;
		if (y >= 0.0f) {
			face = 2;
			sc = x;
			tc = z;
		} else {
			face = 3;
			sc = x;
			tc = -z;
		}
	} else {
		ma = az;
		if (z >= 0.0f) {
			face = 4;
			sc = x;
			tc = -y;
		} else {
			face = 5;
			sc = -x;
			tc = -y;
		}
	}
	if (ma == 0.0f) {
		out[0] = out[1] = out[2] = out[3] = 0.0f;
		return;
	}
	float invMa = 0.5f / ma;
	float u = sc * invMa + 0.5f;
	float v = tc * invMa + 0.5f;
	/* Cube faces always clamp at edges. Use fast sampler directly without agal_sample overhead. */
	uint32_t repeatMode = 0;
	bool linear = ((flags >> 28) & 0xFu) != 0;
	const BitmapData *tex = faces[face];
	if (tex == NULL || tex->pixels == NULL || tex->width < 1 || tex->height < 1) {
		out[0] = out[1] = out[2] = out[3] = 0.0f;
		return;
	}
	AgalTexInfo ti;
	ti.pixels = tex->pixels;
	ti.w = tex->width;
	ti.h = tex->height;
	ti.wm1 = tex->width - 1;
	ti.hm1 = tex->height - 1;
	ti.pow2 = (tex->width & ti.wm1) == 0 && (tex->height & ti.hm1) == 0;
	(void)repeatMode;
	if (linear) {
		agal_sample_lin_fast(&ti, u, v, false, false, out);
	} else {
		agal_sample_near_fast(&ti, u, v, false, false, out);
	}
}

static inline float agal_fast_log2(float x)
{
	uint32_t xi;
	memcpy(&xi, &x, sizeof xi);
	float e = (float)((int32_t)((xi >> 23) & 0xFFu) - 127);
	xi = (xi & 0x007FFFFFu) | 0x3F800000u;
	float m;
	memcpy(&m, &xi, sizeof m);
	float t = (m - 1.0f) / (m + 1.0f);
	float t2 = t * t;
	return e + 2.88539004f * t * (1.0f + t2 * (0.33333334f + t2 * 0.2f));
}

static inline float agal_fast_exp2(float x)
{
	if (x < -126.0f) {
		return 0.0f;
	}
	if (x > 127.0f) {
		return 3.4e38f;
	}
	int32_t ix = (int32_t)x;
	int32_t i = ix - (x < (float)ix);
	float f = x - (float)i;
	float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * 0.01112220f)));
	uint32_t ei = (uint32_t)(i + 127) << 23;
	float e;
	memcpy(&e, &ei, sizeof e);
	return e * p;
}

static inline float agal_pow_scalar(float a, float b)
{
	if (b == 1.0f) {
		return a;
	}
	if (b == 0.0f || a == 1.0f) {
		return 1.0f;
	}
	if (a <= 0.0f) {
		if (a == 0.0f && b > 0.0f) {
			return 0.0f;
		}
		return powf(a, b);
	}
	return agal_fast_exp2(b * agal_fast_log2(a));
}

static inline float agal_fast_rsqrt(float x)
{
#if AGAL_HAS_SSE
	__m128 v = _mm_set_ss(x);
	__m128 r = _mm_rsqrt_ss(v);
	/* 1 Newton-Raphson step: ~22 bits of accuracy. */
	float rf = _mm_cvtss_f32(r);
	return rf * (1.5f - 0.5f * x * rf * rf);
#else
	return 1.0f / sqrtf(x);
#endif
}

static inline void agal_sample_near_fast(const AgalTexInfo *ti, float u, float v, bool wrapU, bool wrapV, float out[4])
{
	const uint32_t *pix = ti->pixels;
	if (pix == NULL) {
		out[0] = out[1] = out[2] = out[3] = 0.0f;
		return;
	}
	if (wrapU) {
		u -= agal_fast_floor(u);
	} else {
		u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
	}
	if (wrapV) {
		v -= agal_fast_floor(v);
	} else {
		v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
	}
	int w = ti->w, h = ti->h;
	int sx = (int)agal_fast_floor(u * (float)w);
	int sy = (int)agal_fast_floor(v * (float)h);
	if (wrapU) {
		if (ti->pow2) {
			sx &= ti->wm1;
		} else {
			sx %= w; if (sx < 0) { sx += w; }
		}
	} else {
		if (sx < 0) { sx = 0; } if (sx > ti->wm1) { sx = ti->wm1; }
	}
	if (wrapV) {
		if (ti->pow2) {
			sy &= ti->hm1;
		} else {
			sy %= h; if (sy < 0) { sy += h; }
		}
	} else {
		if (sy < 0) { sy = 0; } if (sy > ti->hm1) { sy = ti->hm1; }
	}
	agal_unpack_norm(pix[sy * w + sx], out);
}

static inline void agal_sample_lin_fast(const AgalTexInfo *ti, float u, float v, bool wrapU, bool wrapV, float out[4])
{
	const uint32_t *pix = ti->pixels;
	if (pix == NULL) {
		out[0] = out[1] = out[2] = out[3] = 0.0f;
		return;
	}
	if (wrapU) {
		u -= agal_fast_floor(u);
	} else {
		u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
	}
	if (wrapV) {
		v -= agal_fast_floor(v);
	} else {
		v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
	}
	int w = ti->w, h = ti->h;
	float x = u * (float)w - 0.5f;
	float y = v * (float)h - 0.5f;
	int ix = (int)(x * 256.0f);
	int iy = (int)(y * 256.0f);
	int x0 = ix >> 8;
	int y0 = iy >> 8;
	uint32_t fx = (uint32_t)(ix & 255);
	uint32_t fy = (uint32_t)(iy & 255);
	uint32_t p00, p10, p01, p11;
	if (x >= 0.0f && y >= 0.0f && (unsigned)x0 < (unsigned)ti->wm1 && (unsigned)y0 < (unsigned)ti->hm1) {
		const uint32_t *row0 = pix + y0 * w + x0;
		const uint32_t *row1 = row0 + w;
		p00 = row0[0];
		p10 = row0[1];
		p01 = row1[0];
		p11 = row1[1];
	} else {
		int sx0 = (int)agal_fast_floor(x);
		int sy0 = (int)agal_fast_floor(y);
		fx = (uint32_t)((x - (float)sx0) * 256.0f);
		fy = (uint32_t)((y - (float)sy0) * 256.0f);
		int sx1 = sx0 + 1;
		int sy1 = sy0 + 1;
		if (wrapU) {
			if (ti->pow2) {
				sx0 &= ti->wm1;
				sx1 &= ti->wm1;
			} else {
				sx0 %= w; if (sx0 < 0) { sx0 += w; }
				sx1 %= w; if (sx1 < 0) { sx1 += w; }
			}
		} else {
			if (sx0 < 0) { sx0 = 0; } if (sx0 > ti->wm1) { sx0 = ti->wm1; }
			if (sx1 < 0) { sx1 = 0; } if (sx1 > ti->wm1) { sx1 = ti->wm1; }
		}
		if (wrapV) {
			if (ti->pow2) {
				sy0 &= ti->hm1;
				sy1 &= ti->hm1;
			} else {
				sy0 %= h; if (sy0 < 0) { sy0 += h; }
				sy1 %= h; if (sy1 < 0) { sy1 += h; }
			}
		} else {
			if (sy0 < 0) { sy0 = 0; } if (sy0 > ti->hm1) { sy0 = ti->hm1; }
			if (sy1 < 0) { sy1 = 0; } if (sy1 > ti->hm1) { sy1 = ti->hm1; }
		}
		p00 = pix[sy0 * w + sx0];
		p10 = pix[sy0 * w + sx1];
		p01 = pix[sy1 * w + sx0];
		p11 = pix[sy1 * w + sx1];
	}
	uint32_t ifx = 256u - fx;
	uint32_t ify = 256u - fy;
	uint32_t w00 = ifx * ify;
	uint32_t w10 = fx * ify;
	uint32_t w01 = ifx * fy;
	uint32_t w11 = fx * fy;
	static const float inv = 1.0f / (255.0f * 65536.0f);
	out[0] = (float)(((p00 >> 16) & 255u) * w00 + ((p10 >> 16) & 255u) * w10 +
		((p01 >> 16) & 255u) * w01 + ((p11 >> 16) & 255u) * w11) * inv;
	out[1] = (float)(((p00 >> 8) & 255u) * w00 + ((p10 >> 8) & 255u) * w10 +
		((p01 >> 8) & 255u) * w01 + ((p11 >> 8) & 255u) * w11) * inv;
	out[2] = (float)((p00 & 255u) * w00 + (p10 & 255u) * w10 +
		(p01 & 255u) * w01 + (p11 & 255u) * w11) * inv;
	out[3] = (float)(((p00 >> 24) & 255u) * w00 + ((p10 >> 24) & 255u) * w10 +
		((p01 >> 24) & 255u) * w01 + ((p11 >> 24) & 255u) * w11) * inv;
}

/* Fast flat micro-op executor: specialized opcodes, direct float offsets, no wasted gathers. */
static bool agal_run_uops(const AgalProgram *p, float rf[AGAL_RF_TOTAL * 4],
	const AgalTexInfo texInfo[AGAL_MAX_SLOTS],
	const BitmapData *const textures[AGAL_MAX_SLOTS],
	const BitmapData *const (*cubeFaces)[6])
{
	const AgalUOp *uops = p->uops;
	int count = p->count;
	for (int i = 0; i < count; i++) {
		const AgalUOp *u = &uops[i];
		float *dst = rf + u->dstf;
		uint8_t mask = u->dstMask;
		switch (u->op) {
		case UOP_MOV_XYZW: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]], a3 = rf[u->s0f[3]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_MOV_XYZ: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_MOV_MASK: {
			float a0 = (mask & 1u) ? rf[u->s0f[0]] : 0.0f;
			float a1 = (mask & 2u) ? rf[u->s0f[1]] : 0.0f;
			float a2 = (mask & 4u) ? rf[u->s0f[2]] : 0.0f;
			float a3 = (mask & 8u) ? rf[u->s0f[3]] : 0.0f;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_ADD_XYZW: {
			float a0 = rf[u->s0f[0]] + rf[u->s1f[0]];
			float a1 = rf[u->s0f[1]] + rf[u->s1f[1]];
			float a2 = rf[u->s0f[2]] + rf[u->s1f[2]];
			float a3 = rf[u->s0f[3]] + rf[u->s1f[3]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_ADD_XYZ: {
			float a0 = rf[u->s0f[0]] + rf[u->s1f[0]];
			float a1 = rf[u->s0f[1]] + rf[u->s1f[1]];
			float a2 = rf[u->s0f[2]] + rf[u->s1f[2]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_ADD_MASK: {
			float a0 = (mask & 1u) ? rf[u->s0f[0]] + rf[u->s1f[0]] : 0.0f;
			float a1 = (mask & 2u) ? rf[u->s0f[1]] + rf[u->s1f[1]] : 0.0f;
			float a2 = (mask & 4u) ? rf[u->s0f[2]] + rf[u->s1f[2]] : 0.0f;
			float a3 = (mask & 8u) ? rf[u->s0f[3]] + rf[u->s1f[3]] : 0.0f;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_SUB_XYZW: {
			float a0 = rf[u->s0f[0]] - rf[u->s1f[0]];
			float a1 = rf[u->s0f[1]] - rf[u->s1f[1]];
			float a2 = rf[u->s0f[2]] - rf[u->s1f[2]];
			float a3 = rf[u->s0f[3]] - rf[u->s1f[3]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_SUB_XYZ: {
			float a0 = rf[u->s0f[0]] - rf[u->s1f[0]];
			float a1 = rf[u->s0f[1]] - rf[u->s1f[1]];
			float a2 = rf[u->s0f[2]] - rf[u->s1f[2]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_SUB_MASK: {
			float a0 = (mask & 1u) ? rf[u->s0f[0]] - rf[u->s1f[0]] : 0.0f;
			float a1 = (mask & 2u) ? rf[u->s0f[1]] - rf[u->s1f[1]] : 0.0f;
			float a2 = (mask & 4u) ? rf[u->s0f[2]] - rf[u->s1f[2]] : 0.0f;
			float a3 = (mask & 8u) ? rf[u->s0f[3]] - rf[u->s1f[3]] : 0.0f;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_MUL_XYZW: {
			float a0 = rf[u->s0f[0]] * rf[u->s1f[0]];
			float a1 = rf[u->s0f[1]] * rf[u->s1f[1]];
			float a2 = rf[u->s0f[2]] * rf[u->s1f[2]];
			float a3 = rf[u->s0f[3]] * rf[u->s1f[3]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_MUL_XYZ: {
			float a0 = rf[u->s0f[0]] * rf[u->s1f[0]];
			float a1 = rf[u->s0f[1]] * rf[u->s1f[1]];
			float a2 = rf[u->s0f[2]] * rf[u->s1f[2]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_MUL_MASK: {
			float a0 = (mask & 1u) ? rf[u->s0f[0]] * rf[u->s1f[0]] : 0.0f;
			float a1 = (mask & 2u) ? rf[u->s0f[1]] * rf[u->s1f[1]] : 0.0f;
			float a2 = (mask & 4u) ? rf[u->s0f[2]] * rf[u->s1f[2]] : 0.0f;
			float a3 = (mask & 8u) ? rf[u->s0f[3]] * rf[u->s1f[3]] : 0.0f;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_DIV_MASK: {
			float a0 = (mask & 1u) ? rf[u->s0f[0]] / rf[u->s1f[0]] : 0.0f;
			float a1 = (mask & 2u) ? rf[u->s0f[1]] / rf[u->s1f[1]] : 0.0f;
			float a2 = (mask & 4u) ? rf[u->s0f[2]] / rf[u->s1f[2]] : 0.0f;
			float a3 = (mask & 8u) ? rf[u->s0f[3]] / rf[u->s1f[3]] : 0.0f;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_MIN_MASK: {
			if ((mask & 1u) != 0) { float x = rf[u->s0f[0]], y = rf[u->s1f[0]]; dst[0] = x < y ? x : y; }
			if ((mask & 2u) != 0) { float x = rf[u->s0f[1]], y = rf[u->s1f[1]]; dst[1] = x < y ? x : y; }
			if ((mask & 4u) != 0) { float x = rf[u->s0f[2]], y = rf[u->s1f[2]]; dst[2] = x < y ? x : y; }
			if ((mask & 8u) != 0) { float x = rf[u->s0f[3]], y = rf[u->s1f[3]]; dst[3] = x < y ? x : y; }
			break;
		}
		case UOP_MAX_MASK: {
			if ((mask & 1u) != 0) { float x = rf[u->s0f[0]], y = rf[u->s1f[0]]; dst[0] = x > y ? x : y; }
			if ((mask & 2u) != 0) { float x = rf[u->s0f[1]], y = rf[u->s1f[1]]; dst[1] = x > y ? x : y; }
			if ((mask & 4u) != 0) { float x = rf[u->s0f[2]], y = rf[u->s1f[2]]; dst[2] = x > y ? x : y; }
			if ((mask & 8u) != 0) { float x = rf[u->s0f[3]], y = rf[u->s1f[3]]; dst[3] = x > y ? x : y; }
			break;
		}
		case UOP_POW_1: {
			uint8_t c = u->dstComp;
			dst[c] = agal_pow_scalar(rf[u->s0f[c]], rf[u->s1f[c]]);
			break;
		}
		case UOP_POW_MASK: {
			float a0 = (mask & 1u) ? agal_pow_scalar(rf[u->s0f[0]], rf[u->s1f[0]]) : 0.0f;
			float a1 = (mask & 2u) ? agal_pow_scalar(rf[u->s0f[1]], rf[u->s1f[1]]) : 0.0f;
			float a2 = (mask & 4u) ? agal_pow_scalar(rf[u->s0f[2]], rf[u->s1f[2]]) : 0.0f;
			float a3 = (mask & 8u) ? agal_pow_scalar(rf[u->s0f[3]], rf[u->s1f[3]]) : 0.0f;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_SGE_MASK:
			if ((mask & 1u) != 0) { dst[0] = rf[u->s0f[0]] >= rf[u->s1f[0]] ? 1.0f : 0.0f; }
			if ((mask & 2u) != 0) { dst[1] = rf[u->s0f[1]] >= rf[u->s1f[1]] ? 1.0f : 0.0f; }
			if ((mask & 4u) != 0) { dst[2] = rf[u->s0f[2]] >= rf[u->s1f[2]] ? 1.0f : 0.0f; }
			if ((mask & 8u) != 0) { dst[3] = rf[u->s0f[3]] >= rf[u->s1f[3]] ? 1.0f : 0.0f; }
			break;
		case UOP_SLT_MASK:
			if ((mask & 1u) != 0) { dst[0] = rf[u->s0f[0]] < rf[u->s1f[0]] ? 1.0f : 0.0f; }
			if ((mask & 2u) != 0) { dst[1] = rf[u->s0f[1]] < rf[u->s1f[1]] ? 1.0f : 0.0f; }
			if ((mask & 4u) != 0) { dst[2] = rf[u->s0f[2]] < rf[u->s1f[2]] ? 1.0f : 0.0f; }
			if ((mask & 8u) != 0) { dst[3] = rf[u->s0f[3]] < rf[u->s1f[3]] ? 1.0f : 0.0f; }
			break;
		case UOP_SEQ_MASK:
			if ((mask & 1u) != 0) { dst[0] = rf[u->s0f[0]] == rf[u->s1f[0]] ? 1.0f : 0.0f; }
			if ((mask & 2u) != 0) { dst[1] = rf[u->s0f[1]] == rf[u->s1f[1]] ? 1.0f : 0.0f; }
			if ((mask & 4u) != 0) { dst[2] = rf[u->s0f[2]] == rf[u->s1f[2]] ? 1.0f : 0.0f; }
			if ((mask & 8u) != 0) { dst[3] = rf[u->s0f[3]] == rf[u->s1f[3]] ? 1.0f : 0.0f; }
			break;
		case UOP_SNE_MASK:
			if ((mask & 1u) != 0) { dst[0] = rf[u->s0f[0]] != rf[u->s1f[0]] ? 1.0f : 0.0f; }
			if ((mask & 2u) != 0) { dst[1] = rf[u->s0f[1]] != rf[u->s1f[1]] ? 1.0f : 0.0f; }
			if ((mask & 4u) != 0) { dst[2] = rf[u->s0f[2]] != rf[u->s1f[2]] ? 1.0f : 0.0f; }
			if ((mask & 8u) != 0) { dst[3] = rf[u->s0f[3]] != rf[u->s1f[3]] ? 1.0f : 0.0f; }
			break;
		case UOP_SGN_MASK:
			if ((mask & 1u) != 0) { float x = rf[u->s0f[0]]; dst[0] = x > 0 ? 1.0f : x < 0 ? -1.0f : 0.0f; }
			if ((mask & 2u) != 0) { float x = rf[u->s0f[1]]; dst[1] = x > 0 ? 1.0f : x < 0 ? -1.0f : 0.0f; }
			if ((mask & 4u) != 0) { float x = rf[u->s0f[2]]; dst[2] = x > 0 ? 1.0f : x < 0 ? -1.0f : 0.0f; }
			if ((mask & 8u) != 0) { float x = rf[u->s0f[3]]; dst[3] = x > 0 ? 1.0f : x < 0 ? -1.0f : 0.0f; }
			break;
		case UOP_DP3_1: {
			dst[u->dstComp] = rf[u->s0f[0]] * rf[u->s1f[0]] + rf[u->s0f[1]] * rf[u->s1f[1]] + rf[u->s0f[2]] * rf[u->s1f[2]];
			break;
		}
		case UOP_DP3_MASK: {
			float v = rf[u->s0f[0]] * rf[u->s1f[0]] + rf[u->s0f[1]] * rf[u->s1f[1]] + rf[u->s0f[2]] * rf[u->s1f[2]];
			if ((mask & 1u) != 0) { dst[0] = v; }
			if ((mask & 2u) != 0) { dst[1] = v; }
			if ((mask & 4u) != 0) { dst[2] = v; }
			if ((mask & 8u) != 0) { dst[3] = v; }
			break;
		}
		case UOP_DP4_MASK: {
			float v = rf[u->s0f[0]] * rf[u->s1f[0]] + rf[u->s0f[1]] * rf[u->s1f[1]] +
				rf[u->s0f[2]] * rf[u->s1f[2]] + rf[u->s0f[3]] * rf[u->s1f[3]];
			if ((mask & 1u) != 0) { dst[0] = v; }
			if ((mask & 2u) != 0) { dst[1] = v; }
			if ((mask & 4u) != 0) { dst[2] = v; }
			if ((mask & 8u) != 0) { dst[3] = v; }
			break;
		}
		case UOP_CRS_MASK: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			float b0 = rf[u->s1f[0]], b1 = rf[u->s1f[1]], b2 = rf[u->s1f[2]];
			if ((mask & 1u) != 0) { dst[0] = a1 * b2 - a2 * b1; }
			if ((mask & 2u) != 0) { dst[1] = a2 * b0 - a0 * b2; }
			if ((mask & 4u) != 0) { dst[2] = a0 * b1 - a1 * b0; }
			if ((mask & 8u) != 0) { dst[3] = 1.0f; }
			break;
		}
		case UOP_SAT_1: {
			uint8_t c = u->dstComp;
			float x = rf[u->s0f[c]];
			dst[c] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
			break;
		}
		case UOP_SAT_XYZ: {
			float x = rf[u->s0f[0]], y = rf[u->s0f[1]], z = rf[u->s0f[2]];
			dst[0] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
			dst[1] = y < 0.0f ? 0.0f : y > 1.0f ? 1.0f : y;
			dst[2] = z < 0.0f ? 0.0f : z > 1.0f ? 1.0f : z;
			break;
		}
		case UOP_SAT_MASK:
			if ((mask & 1u) != 0) { float x = rf[u->s0f[0]]; dst[0] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
			if ((mask & 2u) != 0) { float x = rf[u->s0f[1]]; dst[1] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
			if ((mask & 4u) != 0) { float x = rf[u->s0f[2]]; dst[2] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
			if ((mask & 8u) != 0) { float x = rf[u->s0f[3]]; dst[3] = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
			break;
		case UOP_NEG_MASK:
			if ((mask & 1u) != 0) { dst[0] = -rf[u->s0f[0]]; }
			if ((mask & 2u) != 0) { dst[1] = -rf[u->s0f[1]]; }
			if ((mask & 4u) != 0) { dst[2] = -rf[u->s0f[2]]; }
			if ((mask & 8u) != 0) { dst[3] = -rf[u->s0f[3]]; }
			break;
		case UOP_ABS_MASK:
			if ((mask & 1u) != 0) { dst[0] = fabsf(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = fabsf(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = fabsf(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = fabsf(rf[u->s0f[3]]); }
			break;
		case UOP_FRC_MASK:
			if ((mask & 1u) != 0) { float x = rf[u->s0f[0]]; dst[0] = x - agal_fast_floor(x); }
			if ((mask & 2u) != 0) { float x = rf[u->s0f[1]]; dst[1] = x - agal_fast_floor(x); }
			if ((mask & 4u) != 0) { float x = rf[u->s0f[2]]; dst[2] = x - agal_fast_floor(x); }
			if ((mask & 8u) != 0) { float x = rf[u->s0f[3]]; dst[3] = x - agal_fast_floor(x); }
			break;
		case UOP_RCP_MASK:
			if ((mask & 1u) != 0) { dst[0] = 1.0f / rf[u->s0f[0]]; }
			if ((mask & 2u) != 0) { dst[1] = 1.0f / rf[u->s0f[1]]; }
			if ((mask & 4u) != 0) { dst[2] = 1.0f / rf[u->s0f[2]]; }
			if ((mask & 8u) != 0) { dst[3] = 1.0f / rf[u->s0f[3]]; }
			break;
		case UOP_SQT_MASK:
			if ((mask & 1u) != 0) { dst[0] = sqrtf(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = sqrtf(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = sqrtf(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = sqrtf(rf[u->s0f[3]]); }
			break;
		case UOP_RSQ_MASK:
			if ((mask & 1u) != 0) { dst[0] = agal_fast_rsqrt(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = agal_fast_rsqrt(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = agal_fast_rsqrt(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = agal_fast_rsqrt(rf[u->s0f[3]]); }
			break;
		case UOP_LOG_MASK:
			if ((mask & 1u) != 0) { dst[0] = log2f(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = log2f(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = log2f(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = log2f(rf[u->s0f[3]]); }
			break;
		case UOP_EXP_MASK:
			if ((mask & 1u) != 0) { dst[0] = exp2f(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = exp2f(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = exp2f(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = exp2f(rf[u->s0f[3]]); }
			break;
		case UOP_SIN_MASK:
			if ((mask & 1u) != 0) { dst[0] = sinf(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = sinf(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = sinf(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = sinf(rf[u->s0f[3]]); }
			break;
		case UOP_COS_MASK:
			if ((mask & 1u) != 0) { dst[0] = cosf(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = cosf(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = cosf(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = cosf(rf[u->s0f[3]]); }
			break;
		case UOP_NRM_XYZ: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			float lenSq = a0 * a0 + a1 * a1 + a2 * a2;
			float invLen = lenSq == 0.0f ? 1.0f : agal_fast_rsqrt(lenSq);
			dst[0] = a0 * invLen;
			dst[1] = a1 * invLen;
			dst[2] = a2 * invLen;
			break;
		}
		case UOP_NRM_MASK: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			float lenSq = a0 * a0 + a1 * a1 + a2 * a2;
			float invLen = lenSq == 0.0f ? 1.0f : agal_fast_rsqrt(lenSq);
			if ((mask & 1u) != 0) { dst[0] = a0 * invLen; }
			if ((mask & 2u) != 0) { dst[1] = a1 * invLen; }
			if ((mask & 4u) != 0) { dst[2] = a2 * invLen; }
			if ((mask & 8u) != 0) { dst[3] = rf[u->s0f[3]]; }
			break;
		}
		case UOP_M33_XYZ: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			const float *m = rf + u->src1f;
			dst[0] = m[0] * a0 + m[1] * a1 + m[2] * a2;
			dst[1] = m[4] * a0 + m[5] * a1 + m[6] * a2;
			dst[2] = m[8] * a0 + m[9] * a1 + m[10] * a2;
			break;
		}
		case UOP_M34_XYZ: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]], a3 = rf[u->s0f[3]];
			const float *m = rf + u->src1f;
			dst[0] = m[0] * a0 + m[1] * a1 + m[2] * a2 + m[3] * a3;
			dst[1] = m[4] * a0 + m[5] * a1 + m[6] * a2 + m[7] * a3;
			dst[2] = m[8] * a0 + m[9] * a1 + m[10] * a2 + m[11] * a3;
			break;
		}
		case UOP_M44_XYZW: {
			float a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]], a3 = rf[u->s0f[3]];
			const float *m = rf + u->src1f;
			dst[0] = m[0] * a0 + m[1] * a1 + m[2] * a2 + m[3] * a3;
			dst[1] = m[4] * a0 + m[5] * a1 + m[6] * a2 + m[7] * a3;
			dst[2] = m[8] * a0 + m[9] * a1 + m[10] * a2 + m[11] * a3;
			dst[3] = m[12] * a0 + m[13] * a1 + m[14] * a2 + m[15] * a3;
			break;
		}
		case UOP_TEX2D_LIN_WRAP:
			agal_sample_lin_fast(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], true, true, dst);
			break;
		case UOP_TEX2D_LIN_CLAMP:
			agal_sample_lin_fast(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], false, false, dst);
			break;
		case UOP_TEX2D_NEAR_WRAP:
			agal_sample_near_fast(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], true, true, dst);
			break;
		case UOP_TEX2D_NEAR_CLAMP:
			agal_sample_near_fast(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], false, false, dst);
			break;
		case UOP_TEX2D_GEN: {
			float d[4];
			uint32_t rep = (u->sampFlags >> 20) & 3u;
			bool lin = ((u->sampFlags >> 28) & 0xFu) != 0;
			bool wrapU = rep == 1u || rep == 3u;
			bool wrapV = rep == 1u || rep == 2u;
			if (lin) {
				agal_sample_lin_fast(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], wrapU, wrapV, d);
			} else {
				agal_sample_near_fast(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], wrapU, wrapV, d);
			}
			if ((mask & 1u) != 0) { dst[0] = d[0]; }
			if ((mask & 2u) != 0) { dst[1] = d[1]; }
			if ((mask & 4u) != 0) { dst[2] = d[2]; }
			if ((mask & 8u) != 0) { dst[3] = d[3]; }
			break;
		}
		case UOP_TEX_CUBE: {
			float d[4];
			if (cubeFaces != NULL) {
				agal_sample_cube(cubeFaces[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], rf[u->s0f[2]], u->sampFlags, d);
			} else {
				agal_sample(textures[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]], u->sampFlags, d);
			}
			if ((mask & 1u) != 0) { dst[0] = d[0]; }
			if ((mask & 2u) != 0) { dst[1] = d[1]; }
			if ((mask & 4u) != 0) { dst[2] = d[2]; }
			if ((mask & 8u) != 0) { dst[3] = d[3]; }
			break;
		}
		case UOP_KIL:
			if (rf[u->s0f[0]] < 0.0f || rf[u->s0f[1]] < 0.0f || rf[u->s0f[2]] < 0.0f || rf[u->s0f[3]] < 0.0f) {
				return false;
			}
			break;
		default:
			break;
		}
	}
	return true;
}


/* one instruction; false = the fragment is discarded (kil) */
static bool agal_execOne(AgalRegisters *r, const AgalInstr *in)
{
	float a[4], b[4], d[4];
	uint8_t mask = in->dest.swizzleMask;
	switch (in->opcode) {
	case AGAL_MOV:
		agal_read(r, &in->source[0], a);
		agal_write(r, &in->dest, a);
		break;
	case AGAL_ADD:
	case AGAL_SUB:
	case AGAL_MUL:
	case AGAL_DIV:
	case AGAL_MIN:
	case AGAL_MAX:
	case AGAL_POW:
	case AGAL_SGE:
	case AGAL_SLT:
	case AGAL_SEQ:
	case AGAL_SNE:
		agal_read(r, &in->source[0], a);
		agal_read(r, &in->source[1], b);
		for (int i = 0; i < 4; i++) {
			if ((mask & (1u << i)) == 0) {
				continue;
			}
			switch (in->opcode) {
			case AGAL_ADD: d[i] = a[i] + b[i]; break;
			case AGAL_SUB: d[i] = a[i] - b[i]; break;
			case AGAL_MUL: d[i] = a[i] * b[i]; break;
			case AGAL_DIV: d[i] = a[i] / b[i]; break;
			case AGAL_MIN: d[i] = a[i] < b[i] ? a[i] : b[i]; break;
			case AGAL_POW: d[i] = agal_pow_scalar(a[i], b[i]); break;
			case AGAL_SGE: d[i] = a[i] >= b[i] ? 1 : 0; break;
			case AGAL_SLT: d[i] = a[i] < b[i] ? 1 : 0; break;
			case AGAL_SEQ: d[i] = a[i] == b[i] ? 1 : 0; break;
			case AGAL_SNE: d[i] = a[i] != b[i] ? 1 : 0; break;
			default: d[i] = a[i] > b[i] ? a[i] : b[i]; break;
			}
		}
		agal_write(r, &in->dest, d);
		break;
	case AGAL_CRS:
		agal_read(r, &in->source[0], a);
		agal_read(r, &in->source[1], b);
		d[0] = a[1] * b[2] - a[2] * b[1];
		d[1] = a[2] * b[0] - a[0] * b[2];
		d[2] = a[0] * b[1] - a[1] * b[0];
		d[3] = 1;
		agal_write(r, &in->dest, d);
		break;
	case AGAL_DP3:
	case AGAL_DP4:
		agal_read(r, &in->source[0], a);
		agal_read(r, &in->source[1], b);
		/* a dot product is one number in every component (the write mask keeps what AGAL allows) */
		d[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + (in->opcode == AGAL_DP4 ? a[3] * b[3] : 0);
		d[1] = d[2] = d[3] = d[0];
		agal_write(r, &in->dest, d);
		break;
	case AGAL_FRC:
	case AGAL_ABS:
	case AGAL_NEG:
	case AGAL_SAT:
	case AGAL_RCP:
	case AGAL_SQT:
	case AGAL_RSQ:
	case AGAL_LOG:
	case AGAL_EXP:
	case AGAL_SIN:
	case AGAL_COS:
	case AGAL_SGN:
		agal_read(r, &in->source[0], a);
		for (int i = 0; i < 4; i++) {
			if ((mask & (1u << i)) == 0) {
				continue;
			}
			switch (in->opcode) {
			case AGAL_FRC: d[i] = a[i] - agal_fast_floor(a[i]); break;
			case AGAL_ABS: d[i] = fabsf(a[i]); break;
			case AGAL_NEG: d[i] = -a[i]; break;
			case AGAL_RCP: d[i] = 1.0f / a[i]; break;
			case AGAL_SQT: d[i] = sqrtf(a[i]); break;
			case AGAL_RSQ: d[i] = 1.0f / sqrtf(a[i]); break;
			case AGAL_LOG: d[i] = log2f(a[i]); break;
			case AGAL_EXP: d[i] = exp2f(a[i]); break;
			case AGAL_SIN: d[i] = sinf(a[i]); break;
			case AGAL_COS: d[i] = cosf(a[i]); break;
			case AGAL_SAT: d[i] = a[i] < 0 ? 0 : a[i] > 1 ? 1 : a[i]; break;
			default: d[i] = a[i] > 0 ? 1 : a[i] < 0 ? -1 : 0; break; /* sgn */
			}
		}
		agal_write(r, &in->dest, d);
		break;
	case AGAL_NRM: {
		agal_read(r, &in->source[0], a);
		float lenSq = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
		if (lenSq == 0.0f) {
			d[0] = a[0];
			d[1] = a[1];
			d[2] = a[2];
		} else {
			float invLen = 1.0f / sqrtf(lenSq);
			d[0] = a[0] * invLen;
			d[1] = a[1] * invLen;
			d[2] = a[2] * invLen;
		}
		d[3] = a[3];
		agal_write(r, &in->dest, d);
		break;
	}
	case AGAL_M33:
	case AGAL_M34:
	case AGAL_M44: {
		agal_read(r, &in->source[0], a);
		int32_t base = agal_index(r, &in->source[1]);
		int rows = in->opcode == AGAL_M44 ? 4 : 3;
		for (int row = 0; row < rows; row++) {
			if ((mask & (1u << row)) == 0) {
				continue;
			}
			AgalValue *m = agal_reg(r, in->source[1].regType, base + row);
			d[row] = m == NULL ? 0 : m->v[0] * a[0] + m->v[1] * a[1] + m->v[2] * a[2] +
				(in->opcode == AGAL_M33 ? 0 : m->v[3] * a[3]);
		}
		if (rows < 4) {
			d[3] = 1; /* m33 / m34 give 3 components; AGAL masks the destination to .xyz, so w is never written */
		}
		agal_write(r, &in->dest, d);
		break;
	}
	case AGAL_TEX: {
		agal_read(r, &in->source[0], a);
		int32_t sampler = in->source[1].index;
		uint32_t flags = in->source[1].samplerFlags;
		uint32_t dim = (flags >> 12) & 0xFu;
		if (dim == 1 && sampler >= 0 && sampler < AGAL_MAX_SLOTS && r->cubeFaces != NULL) {
			agal_sample_cube(r->cubeFaces[sampler], a[0], a[1], a[2], flags, d);
		} else {
			const BitmapData *texture = sampler >= 0 && sampler < AGAL_MAX_SLOTS ? r->textures[sampler] : NULL;
			agal_sample(texture, a[0], a[1], flags, d);
		}
		agal_write(r, &in->dest, d);
		break;
	}
	case AGAL_KIL:
		agal_read(r, &in->dest, a);
		if (a[0] < 0 || a[1] < 0 || a[2] < 0 || a[3] < 0) {
			return false;
		}
		break;
	default:
		break; /* an unknown opcode was logged when the program was decoded */
	}
	return true;
}

#if AGAL_HAS_SSE
static inline __m128 agal_fast_log2_ps(__m128 x)
{
	__m128i xi = _mm_castps_si128(x);
	__m128i expBits = _mm_sub_epi32(_mm_srli_epi32(xi, 23), _mm_set1_epi32(127));
	__m128 e = _mm_cvtepi32_ps(expBits);
	__m128 m = _mm_castsi128_ps(_mm_or_si128(_mm_and_si128(xi, _mm_set1_epi32(0x007FFFFF)), _mm_set1_epi32(0x3F800000)));
	__m128 one = _mm_set1_ps(1.0f);
	__m128 t = _mm_div_ps(_mm_sub_ps(m, one), _mm_add_ps(m, one));
	__m128 t2 = _mm_mul_ps(t, t);
	__m128 poly = _mm_add_ps(one, _mm_mul_ps(t2, _mm_add_ps(_mm_set1_ps(0.33333334f), _mm_mul_ps(t2, _mm_set1_ps(0.2f)))));
	return _mm_add_ps(e, _mm_mul_ps(_mm_set1_ps(2.88539004f), _mm_mul_ps(t, poly)));
}

static inline __m128 agal_fast_exp2_ps(__m128 x)
{
	x = _mm_max_ps(x, _mm_set1_ps(-126.0f));
	x = _mm_min_ps(x, _mm_set1_ps(126.0f));
	__m128i ix = _mm_cvttps_epi32(x);
	__m128 fx = _mm_cvtepi32_ps(ix);
	__m128 neg = _mm_cmplt_ps(x, fx);
	ix = _mm_sub_epi32(ix, _mm_and_si128(_mm_castps_si128(neg), _mm_set1_epi32(1)));
	__m128 f = _mm_sub_ps(x, _mm_cvtepi32_ps(ix));
	__m128 p = _mm_set1_ps(0.01112220f);
	p = _mm_add_ps(_mm_set1_ps(0.05550411f), _mm_mul_ps(f, p));
	p = _mm_add_ps(_mm_set1_ps(0.24022651f), _mm_mul_ps(f, p));
	p = _mm_add_ps(_mm_set1_ps(0.69314718f), _mm_mul_ps(f, p));
	p = _mm_add_ps(_mm_set1_ps(1.0f), _mm_mul_ps(f, p));
	__m128 e = _mm_castsi128_ps(_mm_slli_epi32(_mm_add_epi32(ix, _mm_set1_epi32(127)), 23));
	return _mm_mul_ps(e, p);
}

static inline __m128 agal_pow_ps(__m128 a, __m128 b)
{
	__m128 zero = _mm_setzero_ps();
	__m128 one = _mm_set1_ps(1.0f);
	__m128 pos = _mm_cmpgt_ps(a, zero);
	__m128 safeA = _mm_max_ps(a, _mm_set1_ps(1e-20f));
	__m128 res = agal_fast_exp2_ps(_mm_mul_ps(b, agal_fast_log2_ps(safeA)));
	res = _mm_and_ps(pos, res);
	/* b == 0 -> 1.0 */
	__m128 bZero = _mm_cmpeq_ps(b, zero);
	res = _mm_or_ps(_mm_and_ps(bZero, one), _mm_andnot_ps(bZero, res));
	/* a == 1.0 -> 1.0 */
	__m128 aOne = _mm_cmpeq_ps(a, one);
	res = _mm_or_ps(_mm_and_ps(aOne, one), _mm_andnot_ps(aOne, res));
	/* b == 1.0 -> a */
	__m128 bOne = _mm_cmpeq_ps(b, one);
	res = _mm_or_ps(_mm_and_ps(bOne, a), _mm_andnot_ps(bOne, res));
	return res;
}

static inline __m128 agal_rsqrt_ps(__m128 x)
{
	__m128 r = _mm_rsqrt_ps(x);
	return _mm_mul_ps(r, _mm_sub_ps(_mm_set1_ps(1.5f), _mm_mul_ps(_mm_set1_ps(0.5f), _mm_mul_ps(x, _mm_mul_ps(r, r)))));
}

static inline __m128 agal_floor_ps(__m128 x)
{
	__m128 t = _mm_cvtepi32_ps(_mm_cvttps_epi32(x));
	__m128 adj = _mm_and_ps(_mm_cmplt_ps(x, t), _mm_set1_ps(1.0f));
	return _mm_sub_ps(t, adj);
}

/* 4-wide SSE2 bilinear sampler: keeps all 4 lanes in registers for interior and power-of-2 wrapped texels. */
static inline void agal_sample_lin_4_sse(const AgalTexInfo *ti, __m128 u, __m128 v,
	bool wrap, int alive, __m128 dst[4])
{
	const uint32_t *pix = ti->pixels;
	if (pix == NULL) {
		__m128 z = _mm_setzero_ps();
		dst[0] = z; dst[1] = z; dst[2] = z; dst[3] = z;
		return;
	}
	__m128 zero = _mm_setzero_ps();
	__m128 one = _mm_set1_ps(1.0f);
	__m128 half = _mm_set1_ps(0.5f);
	int w = ti->w, h = ti->h;
	if (wrap) {
		u = _mm_sub_ps(u, agal_floor_ps(u));
		v = _mm_sub_ps(v, agal_floor_ps(v));
	} else {
		u = _mm_min_ps(_mm_max_ps(u, zero), one);
		v = _mm_min_ps(_mm_max_ps(v, zero), one);
	}
	__m128 x = _mm_sub_ps(_mm_mul_ps(u, _mm_set1_ps((float)w)), half);
	__m128 y = _mm_sub_ps(_mm_mul_ps(v, _mm_set1_ps((float)h)), half);
	__m128 maxX = _mm_set1_ps((float)(ti->wm1));
	__m128 maxY = _mm_set1_ps((float)(ti->hm1));
	__m128 insideMask = _mm_and_ps(
		_mm_and_ps(_mm_cmpge_ps(x, zero), _mm_cmplt_ps(x, maxX)),
		_mm_and_ps(_mm_cmpge_ps(y, zero), _mm_cmplt_ps(y, maxY)));
	int inBits = _mm_movemask_ps(insideMask);
	bool allIn = (inBits & alive) == alive;
	if (allIn || (wrap && ti->pow2)) {
		__m128i x0v, y0v;
		__m128 fx, fy;
		int x0a[4], y0a[4];
		uint32_t t00[4], t10[4], t01[4], t11[4];
		__m128i mask255 = _mm_set1_epi32(255);
		if (allIn) {
			__m128 scale256 = _mm_set1_ps(256.0f);
			__m128i ix = _mm_cvttps_epi32(_mm_mul_ps(x, scale256));
			__m128i iy = _mm_cvttps_epi32(_mm_mul_ps(y, scale256));
			x0v = _mm_srli_epi32(ix, 8);
			y0v = _mm_srli_epi32(iy, 8);
			fx = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(ix, mask255)), _mm_set1_ps(1.0f / 256.0f));
			fy = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(iy, mask255)), _mm_set1_ps(1.0f / 256.0f));
			_mm_storeu_si128((__m128i *)x0a, x0v);
			_mm_storeu_si128((__m128i *)y0a, y0v);
			for (int l = 0; l < 4; l++) {
				if ((alive & (1 << l)) == 0) { /* taken away by `kil`: it may lie outside (T_Stage3DKilled) */
					t00[l] = t10[l] = t01[l] = t11[l] = 0u;
					continue;
				}
				const uint32_t *row0 = pix + y0a[l] * w + x0a[l];
				const uint32_t *row1 = row0 + w;
				t00[l] = row0[0]; t10[l] = row0[1];
				t01[l] = row1[0]; t11[l] = row1[1];
			}
		} else {
			__m128 x0f = agal_floor_ps(x);
			__m128 y0f = agal_floor_ps(y);
			fx = _mm_sub_ps(x, x0f);
			fy = _mm_sub_ps(y, y0f);
			x0v = _mm_cvttps_epi32(x0f);
			y0v = _mm_cvttps_epi32(y0f);
			__m128i wm1v = _mm_set1_epi32(ti->wm1);
			__m128i hm1v = _mm_set1_epi32(ti->hm1);
			__m128i onei = _mm_set1_epi32(1);
			int x1a[4], y1a[4];
			_mm_storeu_si128((__m128i *)x0a, _mm_and_si128(x0v, wm1v));
			_mm_storeu_si128((__m128i *)y0a, _mm_and_si128(y0v, hm1v));
			_mm_storeu_si128((__m128i *)x1a, _mm_and_si128(_mm_add_epi32(x0v, onei), wm1v));
			_mm_storeu_si128((__m128i *)y1a, _mm_and_si128(_mm_add_epi32(y0v, onei), hm1v));
			for (int l = 0; l < 4; l++) {
				const uint32_t *row0 = pix + y0a[l] * w;
				const uint32_t *row1 = pix + y1a[l] * w;
				t00[l] = row0[x0a[l]]; t10[l] = row0[x1a[l]];
				t01[l] = row1[x0a[l]]; t11[l] = row1[x1a[l]];
			}
		}
		__m128i p00 = _mm_loadu_si128((const __m128i *)t00);
		__m128i p10 = _mm_loadu_si128((const __m128i *)t10);
		__m128i p01 = _mm_loadu_si128((const __m128i *)t01);
		__m128i p11 = _mm_loadu_si128((const __m128i *)t11);
		__m128 ifx = _mm_sub_ps(one, fx);
		__m128 ify = _mm_sub_ps(one, fy);
		__m128 w00 = _mm_mul_ps(ifx, ify);
		__m128 w10 = _mm_mul_ps(fx, ify);
		__m128 w01 = _mm_mul_ps(ifx, fy);
		__m128 w11 = _mm_mul_ps(fx, fy);
		__m128 inv255 = _mm_set1_ps(1.0f / 255.0f);
		/* R (bits 16..23) */
		dst[0] = _mm_mul_ps(_mm_add_ps(
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p00, 16), mask255)), w00),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p10, 16), mask255)), w10)),
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p01, 16), mask255)), w01),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p11, 16), mask255)), w11))), inv255);
		/* G (bits 8..15) */
		dst[1] = _mm_mul_ps(_mm_add_ps(
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p00, 8), mask255)), w00),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p10, 8), mask255)), w10)),
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p01, 8), mask255)), w01),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p11, 8), mask255)), w11))), inv255);
		/* B (bits 0..7) */
		dst[2] = _mm_mul_ps(_mm_add_ps(
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(p00, mask255)), w00),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(p10, mask255)), w10)),
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(p01, mask255)), w01),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(p11, mask255)), w11))), inv255);
		/* A (bits 24..31) */
		dst[3] = _mm_mul_ps(_mm_add_ps(
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(p00, 24)), w00),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(p10, 24)), w10)),
			_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(p01, 24)), w01),
				_mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(p11, 24)), w11))), inv255);
		return;
	}
	float us[4], vs[4], r[4], g[4], b[4], a[4];
	_mm_storeu_ps(us, u);
	_mm_storeu_ps(vs, v);
	for (int l = 0; l < 4; l++) {
		if ((alive & (1 << l)) != 0) {
			float d[4];
			agal_sample_lin_fast(ti, us[l], vs[l], wrap, wrap, d);
			r[l] = d[0]; g[l] = d[1]; b[l] = d[2]; a[l] = d[3];
		} else {
			r[l] = g[l] = b[l] = a[l] = 0.0f;
		}
	}
	dst[0] = _mm_loadu_ps(r);
	dst[1] = _mm_loadu_ps(g);
	dst[2] = _mm_loadu_ps(b);
	dst[3] = _mm_loadu_ps(a);
}

/* 4-wide SSE2 nearest sampler: avoids scalar store/reload on power-of-2 and clamped textures. */
static inline void agal_sample_near_4_sse(const AgalTexInfo *ti, __m128 u, __m128 v,
	bool wrap, int alive, __m128 dst[4])
{
	const uint32_t *pix = ti->pixels;
	if (pix == NULL) {
		__m128 z = _mm_setzero_ps();
		dst[0] = z; dst[1] = z; dst[2] = z; dst[3] = z;
		return;
	}
	__m128 zero = _mm_setzero_ps();
	__m128 one = _mm_set1_ps(1.0f);
	int w = ti->w, h = ti->h;
	if (wrap) {
		u = _mm_sub_ps(u, agal_floor_ps(u));
		v = _mm_sub_ps(v, agal_floor_ps(v));
	} else {
		u = _mm_min_ps(_mm_max_ps(u, zero), one);
		v = _mm_min_ps(_mm_max_ps(v, zero), one);
	}
	__m128i sxv = _mm_cvttps_epi32(agal_floor_ps(_mm_mul_ps(u, _mm_set1_ps((float)w))));
	__m128i syv = _mm_cvttps_epi32(agal_floor_ps(_mm_mul_ps(v, _mm_set1_ps((float)h))));
	int sxa[4], sya[4];
	_mm_storeu_si128((__m128i *)sxa, sxv);
	_mm_storeu_si128((__m128i *)sya, syv);
	uint32_t t[4];
	if (wrap && ti->pow2) {
		int wm1 = ti->wm1, hm1 = ti->hm1;
		for (int l = 0; l < 4; l++) {
			t[l] = (alive & (1 << l)) != 0 ? pix[(sya[l] & hm1) * w + (sxa[l] & wm1)] : 0u;
		}
	} else if (!wrap) {
		int wm1 = ti->wm1, hm1 = ti->hm1;
		for (int l = 0; l < 4; l++) {
			int sx = sxa[l] < 0 ? 0 : sxa[l] > wm1 ? wm1 : sxa[l];
			int sy = sya[l] < 0 ? 0 : sya[l] > hm1 ? hm1 : sya[l];
			t[l] = (alive & (1 << l)) != 0 ? pix[sy * w + sx] : 0u;
		}
	} else {
		for (int l = 0; l < 4; l++) {
			int sx = sxa[l] % w; if (sx < 0) { sx += w; }
			int sy = sya[l] % h; if (sy < 0) { sy += h; }
			t[l] = (alive & (1 << l)) != 0 ? pix[sy * w + sx] : 0u;
		}
	}
	__m128i p = _mm_loadu_si128((const __m128i *)t);
	__m128i mask255 = _mm_set1_epi32(255);
	__m128 inv255 = _mm_set1_ps(1.0f / 255.0f);
	dst[0] = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p, 16), mask255)), inv255);
	dst[1] = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p, 8), mask255)), inv255);
	dst[2] = _mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(p, mask255)), inv255);
	dst[3] = _mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(p, 24)), inv255);
}

/* 4-wide SSE2 SoA micro-op executor: shades up to 4 pixels simultaneously in one dispatch loop. */
static int agal_run_uops_4(const AgalProgram *p, __m128 rf[AGAL_RF_TOTAL * 4],
	int alive, const AgalTexInfo texInfo[AGAL_MAX_SLOTS],
	const BitmapData *const textures[AGAL_MAX_SLOTS],
	const BitmapData *const (*cubeFaces)[6])
{
	const AgalUOp *uops = p->uops;
	int count = p->count;
	__m128 zero = _mm_setzero_ps();
	__m128 one = _mm_set1_ps(1.0f);
	for (int i = 0; i < count; i++) {
		const AgalUOp *u = &uops[i];
		__m128 *dst = rf + u->dstf;
		uint8_t mask = u->dstMask;
		switch (u->op) {
		case UOP_MOV_XYZW: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]], a3 = rf[u->s0f[3]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_MOV_XYZ: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_MOV_MASK: {
			__m128 a0 = (mask & 1u) ? rf[u->s0f[0]] : zero;
			__m128 a1 = (mask & 2u) ? rf[u->s0f[1]] : zero;
			__m128 a2 = (mask & 4u) ? rf[u->s0f[2]] : zero;
			__m128 a3 = (mask & 8u) ? rf[u->s0f[3]] : zero;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_ADD_XYZW: {
			__m128 a0 = _mm_add_ps(rf[u->s0f[0]], rf[u->s1f[0]]);
			__m128 a1 = _mm_add_ps(rf[u->s0f[1]], rf[u->s1f[1]]);
			__m128 a2 = _mm_add_ps(rf[u->s0f[2]], rf[u->s1f[2]]);
			__m128 a3 = _mm_add_ps(rf[u->s0f[3]], rf[u->s1f[3]]);
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_ADD_XYZ: {
			__m128 a0 = _mm_add_ps(rf[u->s0f[0]], rf[u->s1f[0]]);
			__m128 a1 = _mm_add_ps(rf[u->s0f[1]], rf[u->s1f[1]]);
			__m128 a2 = _mm_add_ps(rf[u->s0f[2]], rf[u->s1f[2]]);
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_ADD_MASK: {
			__m128 a0 = (mask & 1u) ? _mm_add_ps(rf[u->s0f[0]], rf[u->s1f[0]]) : zero;
			__m128 a1 = (mask & 2u) ? _mm_add_ps(rf[u->s0f[1]], rf[u->s1f[1]]) : zero;
			__m128 a2 = (mask & 4u) ? _mm_add_ps(rf[u->s0f[2]], rf[u->s1f[2]]) : zero;
			__m128 a3 = (mask & 8u) ? _mm_add_ps(rf[u->s0f[3]], rf[u->s1f[3]]) : zero;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_SUB_XYZW: {
			__m128 a0 = _mm_sub_ps(rf[u->s0f[0]], rf[u->s1f[0]]);
			__m128 a1 = _mm_sub_ps(rf[u->s0f[1]], rf[u->s1f[1]]);
			__m128 a2 = _mm_sub_ps(rf[u->s0f[2]], rf[u->s1f[2]]);
			__m128 a3 = _mm_sub_ps(rf[u->s0f[3]], rf[u->s1f[3]]);
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_SUB_XYZ: {
			__m128 a0 = _mm_sub_ps(rf[u->s0f[0]], rf[u->s1f[0]]);
			__m128 a1 = _mm_sub_ps(rf[u->s0f[1]], rf[u->s1f[1]]);
			__m128 a2 = _mm_sub_ps(rf[u->s0f[2]], rf[u->s1f[2]]);
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_SUB_MASK: {
			__m128 a0 = (mask & 1u) ? _mm_sub_ps(rf[u->s0f[0]], rf[u->s1f[0]]) : zero;
			__m128 a1 = (mask & 2u) ? _mm_sub_ps(rf[u->s0f[1]], rf[u->s1f[1]]) : zero;
			__m128 a2 = (mask & 4u) ? _mm_sub_ps(rf[u->s0f[2]], rf[u->s1f[2]]) : zero;
			__m128 a3 = (mask & 8u) ? _mm_sub_ps(rf[u->s0f[3]], rf[u->s1f[3]]) : zero;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_MUL_XYZW: {
			__m128 a0 = _mm_mul_ps(rf[u->s0f[0]], rf[u->s1f[0]]);
			__m128 a1 = _mm_mul_ps(rf[u->s0f[1]], rf[u->s1f[1]]);
			__m128 a2 = _mm_mul_ps(rf[u->s0f[2]], rf[u->s1f[2]]);
			__m128 a3 = _mm_mul_ps(rf[u->s0f[3]], rf[u->s1f[3]]);
			dst[0] = a0; dst[1] = a1; dst[2] = a2; dst[3] = a3;
			break;
		}
		case UOP_MUL_XYZ: {
			__m128 a0 = _mm_mul_ps(rf[u->s0f[0]], rf[u->s1f[0]]);
			__m128 a1 = _mm_mul_ps(rf[u->s0f[1]], rf[u->s1f[1]]);
			__m128 a2 = _mm_mul_ps(rf[u->s0f[2]], rf[u->s1f[2]]);
			dst[0] = a0; dst[1] = a1; dst[2] = a2;
			break;
		}
		case UOP_MUL_MASK: {
			__m128 a0 = (mask & 1u) ? _mm_mul_ps(rf[u->s0f[0]], rf[u->s1f[0]]) : zero;
			__m128 a1 = (mask & 2u) ? _mm_mul_ps(rf[u->s0f[1]], rf[u->s1f[1]]) : zero;
			__m128 a2 = (mask & 4u) ? _mm_mul_ps(rf[u->s0f[2]], rf[u->s1f[2]]) : zero;
			__m128 a3 = (mask & 8u) ? _mm_mul_ps(rf[u->s0f[3]], rf[u->s1f[3]]) : zero;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_DIV_MASK: {
			__m128 a0 = (mask & 1u) ? _mm_div_ps(rf[u->s0f[0]], rf[u->s1f[0]]) : zero;
			__m128 a1 = (mask & 2u) ? _mm_div_ps(rf[u->s0f[1]], rf[u->s1f[1]]) : zero;
			__m128 a2 = (mask & 4u) ? _mm_div_ps(rf[u->s0f[2]], rf[u->s1f[2]]) : zero;
			__m128 a3 = (mask & 8u) ? _mm_div_ps(rf[u->s0f[3]], rf[u->s1f[3]]) : zero;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_MIN_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_min_ps(rf[u->s0f[0]], rf[u->s1f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = _mm_min_ps(rf[u->s0f[1]], rf[u->s1f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = _mm_min_ps(rf[u->s0f[2]], rf[u->s1f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = _mm_min_ps(rf[u->s0f[3]], rf[u->s1f[3]]); }
			break;
		case UOP_MAX_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_max_ps(rf[u->s0f[0]], rf[u->s1f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = _mm_max_ps(rf[u->s0f[1]], rf[u->s1f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = _mm_max_ps(rf[u->s0f[2]], rf[u->s1f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = _mm_max_ps(rf[u->s0f[3]], rf[u->s1f[3]]); }
			break;
		case UOP_POW_1: {
			uint8_t c = u->dstComp;
			dst[c] = agal_pow_ps(rf[u->s0f[c]], rf[u->s1f[c]]);
			break;
		}
		case UOP_POW_MASK: {
			__m128 a0 = (mask & 1u) ? agal_pow_ps(rf[u->s0f[0]], rf[u->s1f[0]]) : zero;
			__m128 a1 = (mask & 2u) ? agal_pow_ps(rf[u->s0f[1]], rf[u->s1f[1]]) : zero;
			__m128 a2 = (mask & 4u) ? agal_pow_ps(rf[u->s0f[2]], rf[u->s1f[2]]) : zero;
			__m128 a3 = (mask & 8u) ? agal_pow_ps(rf[u->s0f[3]], rf[u->s1f[3]]) : zero;
			if ((mask & 1u) != 0) { dst[0] = a0; }
			if ((mask & 2u) != 0) { dst[1] = a1; }
			if ((mask & 4u) != 0) { dst[2] = a2; }
			if ((mask & 8u) != 0) { dst[3] = a3; }
			break;
		}
		case UOP_SGE_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_and_ps(_mm_cmpge_ps(rf[u->s0f[0]], rf[u->s1f[0]]), one); }
			if ((mask & 2u) != 0) { dst[1] = _mm_and_ps(_mm_cmpge_ps(rf[u->s0f[1]], rf[u->s1f[1]]), one); }
			if ((mask & 4u) != 0) { dst[2] = _mm_and_ps(_mm_cmpge_ps(rf[u->s0f[2]], rf[u->s1f[2]]), one); }
			if ((mask & 8u) != 0) { dst[3] = _mm_and_ps(_mm_cmpge_ps(rf[u->s0f[3]], rf[u->s1f[3]]), one); }
			break;
		case UOP_SLT_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_and_ps(_mm_cmplt_ps(rf[u->s0f[0]], rf[u->s1f[0]]), one); }
			if ((mask & 2u) != 0) { dst[1] = _mm_and_ps(_mm_cmplt_ps(rf[u->s0f[1]], rf[u->s1f[1]]), one); }
			if ((mask & 4u) != 0) { dst[2] = _mm_and_ps(_mm_cmplt_ps(rf[u->s0f[2]], rf[u->s1f[2]]), one); }
			if ((mask & 8u) != 0) { dst[3] = _mm_and_ps(_mm_cmplt_ps(rf[u->s0f[3]], rf[u->s1f[3]]), one); }
			break;
		case UOP_SEQ_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_and_ps(_mm_cmpeq_ps(rf[u->s0f[0]], rf[u->s1f[0]]), one); }
			if ((mask & 2u) != 0) { dst[1] = _mm_and_ps(_mm_cmpeq_ps(rf[u->s0f[1]], rf[u->s1f[1]]), one); }
			if ((mask & 4u) != 0) { dst[2] = _mm_and_ps(_mm_cmpeq_ps(rf[u->s0f[2]], rf[u->s1f[2]]), one); }
			if ((mask & 8u) != 0) { dst[3] = _mm_and_ps(_mm_cmpeq_ps(rf[u->s0f[3]], rf[u->s1f[3]]), one); }
			break;
		case UOP_SNE_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_and_ps(_mm_cmpneq_ps(rf[u->s0f[0]], rf[u->s1f[0]]), one); }
			if ((mask & 2u) != 0) { dst[1] = _mm_and_ps(_mm_cmpneq_ps(rf[u->s0f[1]], rf[u->s1f[1]]), one); }
			if ((mask & 4u) != 0) { dst[2] = _mm_and_ps(_mm_cmpneq_ps(rf[u->s0f[2]], rf[u->s1f[2]]), one); }
			if ((mask & 8u) != 0) { dst[3] = _mm_and_ps(_mm_cmpneq_ps(rf[u->s0f[3]], rf[u->s1f[3]]), one); }
			break;
		case UOP_SGN_MASK:
			for (int c = 0; c < 4; c++) {
				if ((mask & (1u << c)) != 0) {
					__m128 x = rf[u->s0f[c]];
					__m128 pos = _mm_and_ps(_mm_cmpgt_ps(x, zero), one);
					__m128 neg = _mm_and_ps(_mm_cmplt_ps(x, zero), _mm_set1_ps(-1.0f));
					dst[c] = _mm_or_ps(pos, neg);
				}
			}
			break;
		case UOP_DP3_1:
			dst[u->dstComp] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(rf[u->s0f[0]], rf[u->s1f[0]]),
				_mm_mul_ps(rf[u->s0f[1]], rf[u->s1f[1]])), _mm_mul_ps(rf[u->s0f[2]], rf[u->s1f[2]]));
			break;
		case UOP_DP3_MASK: {
			__m128 v = _mm_add_ps(_mm_add_ps(_mm_mul_ps(rf[u->s0f[0]], rf[u->s1f[0]]),
				_mm_mul_ps(rf[u->s0f[1]], rf[u->s1f[1]])), _mm_mul_ps(rf[u->s0f[2]], rf[u->s1f[2]]));
			if ((mask & 1u) != 0) { dst[0] = v; }
			if ((mask & 2u) != 0) { dst[1] = v; }
			if ((mask & 4u) != 0) { dst[2] = v; }
			if ((mask & 8u) != 0) { dst[3] = v; }
			break;
		}
		case UOP_DP4_MASK: {
			__m128 v = _mm_add_ps(
				_mm_add_ps(_mm_mul_ps(rf[u->s0f[0]], rf[u->s1f[0]]), _mm_mul_ps(rf[u->s0f[1]], rf[u->s1f[1]])),
				_mm_add_ps(_mm_mul_ps(rf[u->s0f[2]], rf[u->s1f[2]]), _mm_mul_ps(rf[u->s0f[3]], rf[u->s1f[3]])));
			if ((mask & 1u) != 0) { dst[0] = v; }
			if ((mask & 2u) != 0) { dst[1] = v; }
			if ((mask & 4u) != 0) { dst[2] = v; }
			if ((mask & 8u) != 0) { dst[3] = v; }
			break;
		}
		case UOP_CRS_MASK: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			__m128 b0 = rf[u->s1f[0]], b1 = rf[u->s1f[1]], b2 = rf[u->s1f[2]];
			if ((mask & 1u) != 0) { dst[0] = _mm_sub_ps(_mm_mul_ps(a1, b2), _mm_mul_ps(a2, b1)); }
			if ((mask & 2u) != 0) { dst[1] = _mm_sub_ps(_mm_mul_ps(a2, b0), _mm_mul_ps(a0, b2)); }
			if ((mask & 4u) != 0) { dst[2] = _mm_sub_ps(_mm_mul_ps(a0, b1), _mm_mul_ps(a1, b0)); }
			if ((mask & 8u) != 0) { dst[3] = one; }
			break;
		}
		case UOP_SAT_1: {
			uint8_t c = u->dstComp;
			dst[c] = _mm_min_ps(_mm_max_ps(rf[u->s0f[c]], zero), one);
			break;
		}
		case UOP_SAT_XYZ: {
			dst[0] = _mm_min_ps(_mm_max_ps(rf[u->s0f[0]], zero), one);
			dst[1] = _mm_min_ps(_mm_max_ps(rf[u->s0f[1]], zero), one);
			dst[2] = _mm_min_ps(_mm_max_ps(rf[u->s0f[2]], zero), one);
			break;
		}
		case UOP_SAT_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_min_ps(_mm_max_ps(rf[u->s0f[0]], zero), one); }
			if ((mask & 2u) != 0) { dst[1] = _mm_min_ps(_mm_max_ps(rf[u->s0f[1]], zero), one); }
			if ((mask & 4u) != 0) { dst[2] = _mm_min_ps(_mm_max_ps(rf[u->s0f[2]], zero), one); }
			if ((mask & 8u) != 0) { dst[3] = _mm_min_ps(_mm_max_ps(rf[u->s0f[3]], zero), one); }
			break;
		case UOP_NEG_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_sub_ps(zero, rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = _mm_sub_ps(zero, rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = _mm_sub_ps(zero, rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = _mm_sub_ps(zero, rf[u->s0f[3]]); }
			break;
		case UOP_ABS_MASK: {
			__m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
			if ((mask & 1u) != 0) { dst[0] = _mm_and_ps(rf[u->s0f[0]], absMask); }
			if ((mask & 2u) != 0) { dst[1] = _mm_and_ps(rf[u->s0f[1]], absMask); }
			if ((mask & 4u) != 0) { dst[2] = _mm_and_ps(rf[u->s0f[2]], absMask); }
			if ((mask & 8u) != 0) { dst[3] = _mm_and_ps(rf[u->s0f[3]], absMask); }
			break;
		}
		case UOP_FRC_MASK:
			if ((mask & 1u) != 0) { __m128 x = rf[u->s0f[0]]; dst[0] = _mm_sub_ps(x, agal_floor_ps(x)); }
			if ((mask & 2u) != 0) { __m128 x = rf[u->s0f[1]]; dst[1] = _mm_sub_ps(x, agal_floor_ps(x)); }
			if ((mask & 4u) != 0) { __m128 x = rf[u->s0f[2]]; dst[2] = _mm_sub_ps(x, agal_floor_ps(x)); }
			if ((mask & 8u) != 0) { __m128 x = rf[u->s0f[3]]; dst[3] = _mm_sub_ps(x, agal_floor_ps(x)); }
			break;
		case UOP_RCP_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_div_ps(one, rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = _mm_div_ps(one, rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = _mm_div_ps(one, rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = _mm_div_ps(one, rf[u->s0f[3]]); }
			break;
		case UOP_SQT_MASK:
			if ((mask & 1u) != 0) { dst[0] = _mm_sqrt_ps(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = _mm_sqrt_ps(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = _mm_sqrt_ps(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = _mm_sqrt_ps(rf[u->s0f[3]]); }
			break;
		case UOP_RSQ_MASK:
			if ((mask & 1u) != 0) { dst[0] = agal_rsqrt_ps(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = agal_rsqrt_ps(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = agal_rsqrt_ps(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = agal_rsqrt_ps(rf[u->s0f[3]]); }
			break;
		case UOP_LOG_MASK:
			if ((mask & 1u) != 0) { dst[0] = agal_fast_log2_ps(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = agal_fast_log2_ps(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = agal_fast_log2_ps(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = agal_fast_log2_ps(rf[u->s0f[3]]); }
			break;
		case UOP_EXP_MASK:
			if ((mask & 1u) != 0) { dst[0] = agal_fast_exp2_ps(rf[u->s0f[0]]); }
			if ((mask & 2u) != 0) { dst[1] = agal_fast_exp2_ps(rf[u->s0f[1]]); }
			if ((mask & 4u) != 0) { dst[2] = agal_fast_exp2_ps(rf[u->s0f[2]]); }
			if ((mask & 8u) != 0) { dst[3] = agal_fast_exp2_ps(rf[u->s0f[3]]); }
			break;
		case UOP_SIN_MASK:
		case UOP_COS_MASK:
			for (int c = 0; c < 4; c++) {
				if ((mask & (1u << c)) != 0) {
					float x[4];
					_mm_storeu_ps(x, rf[u->s0f[c]]);
					for (int l = 0; l < 4; l++) {
						x[l] = u->op == UOP_SIN_MASK ? sinf(x[l]) : cosf(x[l]);
					}
					dst[c] = _mm_loadu_ps(x);
				}
			}
			break;
		case UOP_NRM_XYZ: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			__m128 lenSq = _mm_add_ps(_mm_add_ps(_mm_mul_ps(a0, a0), _mm_mul_ps(a1, a1)), _mm_mul_ps(a2, a2));
			__m128 nz = _mm_cmpneq_ps(lenSq, zero);
			__m128 inv = agal_rsqrt_ps(_mm_max_ps(lenSq, _mm_set1_ps(1e-20f)));
			inv = _mm_or_ps(_mm_and_ps(nz, inv), _mm_andnot_ps(nz, one));
			dst[0] = _mm_mul_ps(a0, inv);
			dst[1] = _mm_mul_ps(a1, inv);
			dst[2] = _mm_mul_ps(a2, inv);
			break;
		}
		case UOP_NRM_MASK: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			__m128 lenSq = _mm_add_ps(_mm_add_ps(_mm_mul_ps(a0, a0), _mm_mul_ps(a1, a1)), _mm_mul_ps(a2, a2));
			__m128 nz = _mm_cmpneq_ps(lenSq, zero);
			__m128 inv = agal_rsqrt_ps(_mm_max_ps(lenSq, _mm_set1_ps(1e-20f)));
			inv = _mm_or_ps(_mm_and_ps(nz, inv), _mm_andnot_ps(nz, one));
			if ((mask & 1u) != 0) { dst[0] = _mm_mul_ps(a0, inv); }
			if ((mask & 2u) != 0) { dst[1] = _mm_mul_ps(a1, inv); }
			if ((mask & 4u) != 0) { dst[2] = _mm_mul_ps(a2, inv); }
			if ((mask & 8u) != 0) { dst[3] = rf[u->s0f[3]]; }
			break;
		}
		case UOP_M33_XYZ: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]];
			const __m128 *m = rf + u->src1f;
			dst[0] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[0], a0), _mm_mul_ps(m[1], a1)), _mm_mul_ps(m[2], a2));
			dst[1] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[4], a0), _mm_mul_ps(m[5], a1)), _mm_mul_ps(m[6], a2));
			dst[2] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[8], a0), _mm_mul_ps(m[9], a1)), _mm_mul_ps(m[10], a2));
			break;
		}
		case UOP_M34_XYZ: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]], a3 = rf[u->s0f[3]];
			const __m128 *m = rf + u->src1f;
			dst[0] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[0], a0), _mm_mul_ps(m[1], a1)), _mm_add_ps(_mm_mul_ps(m[2], a2), _mm_mul_ps(m[3], a3)));
			dst[1] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[4], a0), _mm_mul_ps(m[5], a1)), _mm_add_ps(_mm_mul_ps(m[6], a2), _mm_mul_ps(m[7], a3)));
			dst[2] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[8], a0), _mm_mul_ps(m[9], a1)), _mm_add_ps(_mm_mul_ps(m[10], a2), _mm_mul_ps(m[11], a3)));
			break;
		}
		case UOP_M44_XYZW: {
			__m128 a0 = rf[u->s0f[0]], a1 = rf[u->s0f[1]], a2 = rf[u->s0f[2]], a3 = rf[u->s0f[3]];
			const __m128 *m = rf + u->src1f;
			dst[0] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[0], a0), _mm_mul_ps(m[1], a1)), _mm_add_ps(_mm_mul_ps(m[2], a2), _mm_mul_ps(m[3], a3)));
			dst[1] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[4], a0), _mm_mul_ps(m[5], a1)), _mm_add_ps(_mm_mul_ps(m[6], a2), _mm_mul_ps(m[7], a3)));
			dst[2] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[8], a0), _mm_mul_ps(m[9], a1)), _mm_add_ps(_mm_mul_ps(m[10], a2), _mm_mul_ps(m[11], a3)));
			dst[3] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[12], a0), _mm_mul_ps(m[13], a1)), _mm_add_ps(_mm_mul_ps(m[14], a2), _mm_mul_ps(m[15], a3)));
			break;
		}
		case UOP_TEX2D_LIN_WRAP:
		case UOP_TEX2D_LIN_CLAMP:
			agal_sample_lin_4_sse(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]],
				u->op == UOP_TEX2D_LIN_WRAP, alive, dst);
			break;
		case UOP_TEX2D_NEAR_WRAP:
		case UOP_TEX2D_NEAR_CLAMP:
			agal_sample_near_4_sse(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]],
				u->op == UOP_TEX2D_NEAR_WRAP, alive, dst);
			break;
		case UOP_TEX2D_GEN: {
			uint32_t rep = (u->sampFlags >> 20) & 3u;
			bool lin = ((u->sampFlags >> 28) & 0xFu) != 0;
			if (rep <= 1u) {
				__m128 out4[4];
				if (lin) {
					agal_sample_lin_4_sse(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]],
						rep == 1u, alive, out4);
				} else {
					agal_sample_near_4_sse(&texInfo[u->sampler], rf[u->s0f[0]], rf[u->s0f[1]],
						rep == 1u, alive, out4);
				}
				if ((mask & 1u) != 0) { dst[0] = out4[0]; }
				if ((mask & 2u) != 0) { dst[1] = out4[1]; }
				if ((mask & 4u) != 0) { dst[2] = out4[2]; }
				if ((mask & 8u) != 0) { dst[3] = out4[3]; }
				break;
			}
			float xs[4], ys[4], r[4], g[4], b[4], a[4];
			_mm_storeu_ps(xs, rf[u->s0f[0]]);
			_mm_storeu_ps(ys, rf[u->s0f[1]]);
			bool wrapU = rep == 1u || rep == 3u;
			bool wrapV = rep == 1u || rep == 2u;
			for (int l = 0; l < 4; l++) {
				if ((alive & (1 << l)) != 0) {
					float d[4];
					if (lin) {
						agal_sample_lin_fast(&texInfo[u->sampler], xs[l], ys[l], wrapU, wrapV, d);
					} else {
						agal_sample_near_fast(&texInfo[u->sampler], xs[l], ys[l], wrapU, wrapV, d);
					}
					r[l] = d[0]; g[l] = d[1]; b[l] = d[2]; a[l] = d[3];
				} else {
					r[l] = g[l] = b[l] = a[l] = 0.0f;
				}
			}
			if ((mask & 1u) != 0) { dst[0] = _mm_loadu_ps(r); }
			if ((mask & 2u) != 0) { dst[1] = _mm_loadu_ps(g); }
			if ((mask & 4u) != 0) { dst[2] = _mm_loadu_ps(b); }
			if ((mask & 8u) != 0) { dst[3] = _mm_loadu_ps(a); }
			break;
		}
		case UOP_TEX_CUBE: {
			float xs[4], ys[4], zs[4], r[4], g[4], b[4], a[4];
			_mm_storeu_ps(xs, rf[u->s0f[0]]);
			_mm_storeu_ps(ys, rf[u->s0f[1]]);
			_mm_storeu_ps(zs, rf[u->s0f[2]]);
			for (int l = 0; l < 4; l++) {
				if ((alive & (1 << l)) != 0) {
					float d[4];
					if (cubeFaces != NULL) {
						agal_sample_cube(cubeFaces[u->sampler], xs[l], ys[l], zs[l], u->sampFlags, d);
					} else {
						agal_sample(textures[u->sampler], xs[l], ys[l], u->sampFlags, d);
					}
					r[l] = d[0]; g[l] = d[1]; b[l] = d[2]; a[l] = d[3];
				} else {
					r[l] = g[l] = b[l] = a[l] = 0.0f;
				}
			}
			if ((mask & 1u) != 0) { dst[0] = _mm_loadu_ps(r); }
			if ((mask & 2u) != 0) { dst[1] = _mm_loadu_ps(g); }
			if ((mask & 4u) != 0) { dst[2] = _mm_loadu_ps(b); }
			if ((mask & 8u) != 0) { dst[3] = _mm_loadu_ps(a); }
			break;
		}
		case UOP_KIL: {
			__m128 neg = _mm_or_ps(
				_mm_or_ps(_mm_cmplt_ps(rf[u->s0f[0]], zero), _mm_cmplt_ps(rf[u->s0f[1]], zero)),
				_mm_or_ps(_mm_cmplt_ps(rf[u->s0f[2]], zero), _mm_cmplt_ps(rf[u->s0f[3]], zero)));
			int dead = _mm_movemask_ps(neg);
			alive &= ~dead;
			if (alive == 0) {
				return 0;
			}
			break;
		}
		default:
			break;
		}
	}
	return alive;
}
#endif

/* an if opcode's condition: its first operand is in the dest field (no dest), the second in
 * source[0]; a component-wise comparison, held for every component (ine: any different) */
static bool agal_cond(AgalRegisters *r, const AgalInstr *in)
{
	float a[4], b[4];
	agal_read(r, &in->dest, a);
	agal_read(r, &in->source[0], b);
	bool equal = true, different = false, greater = true, less = true;
	for (int i = 0; i < 4; i++) {
		equal = equal && a[i] == b[i];
		different = different || a[i] != b[i];
		greater = greater && a[i] > b[i];
		less = less && a[i] < b[i];
	}
	switch (in->opcode) {
	case AGAL_IFE: return equal;
	case AGAL_INE: return different;
	case AGAL_IFG: return greater;
	case AGAL_IFL: return less;
	default: return false;
	}
}

/* the end of a skipped block: the matching els (to_else: its else part runs) or eif */
static int agal_skip(int at, const AgalProgram *p, bool to_else)
{
	int nest = 1;
	for (at++; at < p->count; at++) {
		uint32_t op = p->code[at].opcode;
		if (op >= AGAL_IFE && op <= AGAL_IFL) {
			nest++;
		} else if (op == AGAL_EIF) {
			if (--nest == 0) {
				return at;
			}
		} else if (op == AGAL_ELS && to_else && nest == 1) {
			return at;
		}
	}
	return p->count;
}

/* Runs the program on one lane.  quad: the four lanes' entry registers, for
 * ddx / ddy (the difference to the neighbour lane: the neighbour's value at the
 * same instruction is found by replaying its prefix).  stop: an instruction
 * index to stop before (-1: the whole program), used by that replay; replay
 * says the run is a replay (a derivative in it is 0, no second replay).
 * True: the program ended, or the replay reached `stop`. */
static bool agal_run(const AgalProgram *p, AgalRegisters *r, AgalQuad *quad, int lane, int stop, bool replay)
{
	if (!p->hasFlow && stop < 0) {
		const AgalInstr *code = p->code;
		int count = p->count;
		for (int i = 0; i < count; i++) {
			if (!agal_execOne(r, &code[i])) {
				return false;
			}
		}
		return true;
	}
	/* one entry per open if: true while its then part is the one running */
	bool then_part[16];
	int nest = 0;
	for (int i = 0; i < p->count; i++) {
		const AgalInstr *in = &p->code[i];
		if (stop >= 0 && i == stop) {
			return true; /* the replay reached the instruction */
		}
		if (in->opcode >= AGAL_IFE && in->opcode <= AGAL_IFL) {
			bool taken = agal_cond(r, in);
			if (nest < 16) {
				then_part[nest++] = taken;
			}
			if (!taken) {
				/* the condition failed: to the else part, or past the block */
				i = agal_skip(i, p, true) - 1;
			}
			continue;
		}
		if (in->opcode == AGAL_ELS) {
			if (nest > 0 && then_part[nest - 1]) {
				/* the then part ran: past the else part (its eif pops) */
				i = agal_skip(i, p, false) - 1;
			}
			continue;
		}
		if (in->opcode == AGAL_EIF) {
			if (nest > 0) {
				nest--;
			}
			continue;
		}
		if (in->opcode == AGAL_DDX || in->opcode == AGAL_DDY) {
			float a[4], d[4] = {0, 0, 0, 0};
			agal_read(r, &in->source[0], a);
			if (!replay && quad != NULL) {
				int other = in->opcode == AGAL_DDX ? (lane ^ 1) : (lane ^ 2);
				int odd = in->opcode == AGAL_DDX ? (lane & 1) : ((lane >> 1) & 1);
				AgalRegisters copy = *quad->lane[other];
				if (agal_run(p, &copy, quad, other, i, true)) {
					float b[4];
					agal_read(&copy, &in->source[0], b);
					for (int k = 0; k < 4; k++) {
						/* the quad's left/top lane: next - this; the other: this - previous */
						d[k] = odd ? a[k] - b[k] : b[k] - a[k];
					}
				}
			}
			agal_write(r, &in->dest, d);
			continue;
		}
		if (!agal_execOne(r, in)) {
			return false;
		}
	}
	return stop < 0;
}

/* ---- the draw ----------------------------------------------------------------------------- */

static inline float list_num_fast(const As3List *l, int32_t i)
{
	if (l == NULL || (uint32_t)i >= l->length) {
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
	return (float)any_to_num(list_item(l, (uint32_t)i));
}

static inline uint32_t float_to_bits(float f)
{
	uint32_t u;
	memcpy(&u, &f, sizeof u);
	return u;
}

static inline float bits_to_float(uint32_t u)
{
	float f;
	memcpy(&f, &u, sizeof f);
	return f;
}

static inline bool depth_passes(float z, float ref, int32_t mode)
{
	switch (mode) {
	case AGAL_CMP_ALWAYS: return true;
	case AGAL_CMP_NEVER: return false;
	case AGAL_CMP_LESS: return z < ref;
	case AGAL_CMP_LESS_EQUAL: return z <= ref;
	case AGAL_CMP_EQUAL: return z == ref;
	case AGAL_CMP_GREATER_EQUAL: return z >= ref;
	case AGAL_CMP_GREATER: return z > ref;
	case AGAL_CMP_NOT_EQUAL: return z != ref;
	default: return z < ref;
	}
}

/* Stencil buffer pixels keep the 8-bit value in the low byte of a BitmapData pixel. */
static inline bool stencil_passes(int32_t mode, int32_t ref, int32_t readMask, uint32_t oldStencil)
{
	int32_t a = ref & readMask & 255;
	int32_t b = (int32_t)(oldStencil & 255u) & readMask;
	switch (mode) {
	case AGAL_CMP_ALWAYS: return true;
	case AGAL_CMP_NEVER: return false;
	case AGAL_CMP_LESS: return a < b;
	case AGAL_CMP_LESS_EQUAL: return a <= b;
	case AGAL_CMP_EQUAL: return a == b;
	case AGAL_CMP_GREATER_EQUAL: return a >= b;
	case AGAL_CMP_GREATER: return a > b;
	case AGAL_CMP_NOT_EQUAL: return a != b;
	default: return false;
	}
}

static inline uint32_t stencil_apply(int32_t action, uint32_t oldStencil, int32_t ref, int32_t writeMask)
{
	uint32_t v = oldStencil & 255u;
	uint32_t nv;
	switch (action) {
	case AGAL_STENCIL_ZERO: nv = 0; break;
	case AGAL_STENCIL_SET: nv = (uint32_t)ref & 255u; break;
	case AGAL_STENCIL_INVERT: nv = (~v) & 255u; break;
	case AGAL_STENCIL_INCREMENT_SATURATE: nv = v >= 255u ? 255u : v + 1u; break;
	case AGAL_STENCIL_DECREMENT_SATURATE: nv = v == 0u ? 0u : v - 1u; break;
	case AGAL_STENCIL_INCREMENT_WRAP: nv = (v + 1u) & 255u; break;
	case AGAL_STENCIL_DECREMENT_WRAP: nv = (v - 1u) & 255u; break;
	default: nv = v; break;
	}
	uint32_t mask = (uint32_t)writeMask & 255u;
	return (v & ~mask) | (nv & mask);
}

static void stage3d_constants(AgalValue constants[AGAL_MAX_CONSTANTS], As3List *source, int count)
{
	if (count > AGAL_MAX_CONSTANTS) {
		count = AGAL_MAX_CONSTANTS;
	}
	if (source == NULL) {
		for (int i = 0; i < count; i++) {
			constants[i].v[0] = constants[i].v[1] = constants[i].v[2] = constants[i].v[3] = 0.0f;
		}
		return;
	}
	for (int i = 0; i < count; i++) {
		int base = i * 4;
		for (int k = 0; k < 4; k++) {
			constants[i].v[k] = list_num_fast(source, base + k);
		}
	}
}

static inline bool s3d_is_bytes(const void *p)
{
	return p != NULL && ((const As3Object *)p)->klass == &As3Bytes_class;
}

static void stage3d_attribute(AgalRegisters *r, void *const attrBuf[AGAL_MAX_SLOTS],
	const int attrOff[AGAL_MAX_SLOTS], const int attrFmt[AGAL_MAX_SLOTS],
	const int attrStride[AGAL_MAX_SLOTS], uint8_t attrMask, int vertex)
{
	for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
		if ((attrMask & (1u << i)) == 0) {
			continue;
		}
		/* an attribute that is not set: (0, 0, 0, 1), and the components its format leaves out keep it */
		r->input[i].v[0] = 0.0f;
		r->input[i].v[1] = 0.0f;
		r->input[i].v[2] = 0.0f;
		r->input[i].v[3] = 1.0f;
		void *bufObj = attrBuf[i];
		if (bufObj == NULL) {
			continue;
		}
		int components = attrFmt[i];
		int base = vertex * attrStride[i] + attrOff[i];
		if (s3d_is_bytes(bufObj)) {
			As3Bytes *bb = (As3Bytes *)bufObj;
			if (components == 5) {
				if (base >= 0 && (uint32_t)(base + 1) * 4u <= bb->length) {
					unsigned char packed[4];
					As3Bytes_copyOut(bb, (uint32_t)base * 4u, packed, 4u);
					for (int k = 0; k < 4; k++) {
						r->input[i].v[k] = (float)packed[k] * (1.0f / 255.0f);
					}
				}
				continue;
			}
			if (base >= 0 && (uint32_t)(base + components) * 4u <= bb->length) {
				As3Bytes_copyOut(bb, (uint32_t)base * 4u, r->input[i].v, (uint32_t)components * 4u);
			}
			continue;
		}
		if (components == 5) {
			continue;
		}
		As3List *buffer = (As3List *)bufObj;
		for (int k = 0; k < components; k++) {
			int32_t at = base + k;
			if (at >= 0 && at < (int32_t)buffer->length) {
				r->input[i].v[k] = list_num_fast(buffer, at);
			}
		}
	}
}

static inline void unpack_argb(uint32_t argb, float out[4])
{
	static const float inv255 = 1.0f / 255.0f;
	out[0] = (float)((argb >> 16) & 255u) * inv255;
	out[1] = (float)((argb >> 8) & 255u) * inv255;
	out[2] = (float)(argb & 255u) * inv255;
	out[3] = (float)((argb >> 24) & 255u) * inv255;
}

static inline uint32_t pack_argb(const float c[4])
{
	uint32_t out[4];
	for (int i = 0; i < 4; i++) {
		float v = c[i] * 255.0f + 0.5f;
		v = v < 0 ? 0 : v > 255 ? 255 : v;
		out[i] = (uint32_t)v;
	}
	return (out[3] << 24) | (out[0] << 16) | (out[1] << 8) | out[2];
}

static uint32_t pack_argb_masked(const float c[4], uint32_t existing, int32_t colorMask)
{
	uint32_t r = (existing >> 16) & 255u;
	uint32_t g = (existing >> 8) & 255u;
	uint32_t b = existing & 255u;
	uint32_t a = (existing >> 24) & 255u;
	if ((colorMask & 1) != 0) {
		float v = c[0] * 255.0f + 0.5f;
		r = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
	if ((colorMask & 2) != 0) {
		float v = c[1] * 255.0f + 0.5f;
		g = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
	if ((colorMask & 4) != 0) {
		float v = c[2] * 255.0f + 0.5f;
		b = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
	if ((colorMask & 8) != 0) {
		float v = c[3] * 255.0f + 0.5f;
		a = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
	return (a << 24) | (r << 16) | (g << 8) | b;
}

static void blend_factor(int factor, const float src[4], const float dst[4], float out[4])
{
	switch (factor) {
	case AGAL_BLEND_ZERO:
		out[0] = out[1] = out[2] = out[3] = 0;
		break;
	case AGAL_BLEND_ONE:
		out[0] = out[1] = out[2] = out[3] = 1;
		break;
	case AGAL_BLEND_SOURCE_COLOR:
		for (int i = 0; i < 4; i++) {
			out[i] = src[i];
		}
		break;
	case AGAL_BLEND_ONE_MINUS_SOURCE_COLOR:
		for (int i = 0; i < 4; i++) {
			out[i] = 1 - src[i];
		}
		break;
	case AGAL_BLEND_SOURCE_ALPHA:
		out[0] = out[1] = out[2] = out[3] = src[3];
		break;
	case AGAL_BLEND_ONE_MINUS_SOURCE_ALPHA:
		out[0] = out[1] = out[2] = out[3] = 1 - src[3];
		break;
	case AGAL_BLEND_DESTINATION_ALPHA:
		out[0] = out[1] = out[2] = out[3] = dst[3];
		break;
	case AGAL_BLEND_ONE_MINUS_DESTINATION_ALPHA:
		out[0] = out[1] = out[2] = out[3] = 1 - dst[3];
		break;
	case AGAL_BLEND_DESTINATION_COLOR:
		for (int i = 0; i < 4; i++) {
			out[i] = dst[i];
		}
		break;
	default:
		for (int i = 0; i < 4; i++) {
			out[i] = 1 - dst[i];
		}
		break;
	}
}

void (*Stage3D_presentHook)(BitmapData *backBuffer, Number x, Number y, bool visible);
void (*Stage3D_presentSlotHook)(BitmapData *backBuffer, Number x, Number y, bool visible, int32_t slot);
void (*Stage3D_hwPresentHook)(BitmapData *backBuffer, Number x, Number y, bool visible);
bool (*Stage3D_hwClearHook)(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask);
bool (*Stage3D_hwDrawHook)(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures, As3List *cubeFaces,
	void *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight,
	int32_t stencilFrontCompare, int32_t stencilFrontPass, int32_t stencilFrontDepthFail, int32_t stencilFrontStencilFail,
	int32_t stencilBackCompare, int32_t stencilBackPass, int32_t stencilBackDepthFail, int32_t stencilBackStencilFail,
	int32_t stencilRef, int32_t stencilReadMask, int32_t stencilWriteMask);
bool (*Stage3D_hwHasBackBufferHook)(const BitmapData *backBuffer);
bool (*Stage3D_hwReadBackHook)(BitmapData *backBuffer, BitmapData *destination);
void (*Stage3D_hwDisposeHook)(const void *key, int32_t kind);

void Stage3DRender_disposeResource(void *key, int32_t kind)
{
	if (Stage3D_hwDisposeHook != NULL) {
		Stage3D_hwDisposeHook(key, kind);
	}
}

static void stage3d_present_impl(BitmapData *backBuffer, Number x, Number y, bool visible, int32_t slot)
{
	if (backBuffer == NULL) {
		return;
	}
	if (Stage3D_presentSlotHook != NULL) {
		Stage3D_presentSlotHook(backBuffer, x, y, visible, slot);
	} else if (Stage3D_presentHook != NULL) {
		Stage3D_presentHook(backBuffer, x, y, visible);
	}
	if (slot == 0 && Stage3D_hwPresentHook != NULL) {
		Stage3D_hwPresentHook(backBuffer, x, y, visible);
	}
}

void Stage3DRender_present(BitmapData *backBuffer, Number x, Number y)
{
	stage3d_present_impl(backBuffer, x, y, true, 0);
}

void Stage3DRender_presentSlot(BitmapData *backBuffer, Number x, Number y, bool visible, int32_t slot)
{
	stage3d_present_impl(backBuffer, x, y, visible, slot);
}

bool Stage3DRender_isHardware(void)
{
	return Stage3D_hwClearHook != NULL;
}

bool Stage3DRender_drawToBitmapData(BitmapData *backBuffer, BitmapData *destination)
{
	if (backBuffer == NULL || destination == NULL) {
		return false;
	}
	if (Stage3D_hwReadBackHook != NULL && Stage3D_hwReadBackHook(backBuffer, destination)) {
		return true;
	}
	return false;
}

static inline float stage3d_half_to_float(uint16_t h)
{
	uint32_t s = (uint32_t)(h >> 15) & 1u;
	uint32_t e = (uint32_t)(h >> 10) & 31u;
	uint32_t m = (uint32_t)h & 1023u;
	uint32_t f;
	if (e == 0u) {
		if (m == 0u) {
			f = s << 31;
		} else {
			e = 1u;
			while ((m & 1024u) == 0u) {
				m <<= 1;
				e--;
			}
			m &= 1023u;
			f = (s << 31) | ((e + 112u) << 23) | (m << 13);
		}
	} else if (e == 31u) {
		f = (s << 31) | 0x7F800000u | (m << 13);
	} else {
		f = (s << 31) | ((e + 112u) << 23) | (m << 13);
	}
	float out;
	memcpy(&out, &f, sizeof out);
	return out;
}

static inline uint32_t stage3d_quant8(float v)
{
	if (!(v > 0.0f)) {
		return 0;
	}
	if (v >= 1.0f) {
		return 255;
	}
	return (uint32_t)(v * 255.0f + 0.5f);
}

void Stage3DRender_atfUnsupported(int32_t format)
{
	static uint32_t seen;
	if (format >= 0 && format < 32) {
		uint32_t bit = 1u << format;
		if ((seen & bit) != 0u) {
			return;
		}
		seen |= bit;
	}
	if (format == 2 || format == 4) {
		as3_report("Stage3D: ATF format %d is JPEG-XR+LZMA; not decoded, texture left unrendered", (int)format);
	} else if (format == 5 || format == 13) {
		as3_report("Stage3D: ATF compressedAlpha format %d has no ETC1 alpha plane decoder; texture left unrendered", (int)format);
	} else if (format == 16) {
		as3_report("Stage3D: compressed ATF cubemap is not decoded; CubeTexture side left unrendered");
	} else {
		as3_report("Stage3D: unsupported ATF texture format %d; texture left unrendered", (int)format);
	}
}

static void s3d_etc1_decode_plane(const uint8_t *blocks, int width, int height, uint32_t *px, int alphaOnly)
{
	int bw = (width + 3) >> 2, bh = (height + 3) >> 2;
	static const int modifier[8][4] = {
		{-8, -2, 2, 8}, {-17, -5, 5, 17}, {-29, -9, 9, 29}, {-42, -13, 13, 42},
		{-60, -18, 18, 60}, {-80, -24, 24, 80}, {-106, -33, 33, 106}, {-183, -47, 47, 183}
	};
	static const int map[4] = {2, 3, 1, 0};
	for (int by = 0; by < bh; by++) {
		for (int bx = 0; bx < bw; bx++) {
			const uint8_t *q = blocks + ((size_t)by * (size_t)bw + (size_t)bx) * 8u;
			uint32_t hi = ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) | ((uint32_t)q[2] << 8) | q[3];
			uint32_t lo = ((uint32_t)q[4] << 24) | ((uint32_t)q[5] << 16) | ((uint32_t)q[6] << 8) | q[7];
			int diff = (int)(hi & 2u);
			int flip = (int)(hi & 1u);
			int r1, g1, b1, r2, g2, b2;
			if (diff) {
				int r = (int)((hi >> 27) & 31u), g = (int)((hi >> 19) & 31u), b = (int)((hi >> 11) & 31u);
				int dr = (int)((hi >> 24) & 7u), dg = (int)((hi >> 16) & 7u), db = (int)((hi >> 8) & 7u);
				if (dr & 4) { dr -= 8; }
				if (dg & 4) { dg -= 8; }
				if (db & 4) { db -= 8; }
				r1 = r; g1 = g; b1 = b;
				r2 = r + dr; if (r2 < 0) { r2 = 0; } if (r2 > 31) { r2 = 31; }
				g2 = g + dg; if (g2 < 0) { g2 = 0; } if (g2 > 31) { g2 = 31; }
				b2 = b + db; if (b2 < 0) { b2 = 0; } if (b2 > 31) { b2 = 31; }
			} else {
				r1 = (int)((hi >> 28) & 15u); g1 = (int)((hi >> 20) & 15u); b1 = (int)((hi >> 12) & 15u);
				r2 = (int)((hi >> 24) & 15u); g2 = (int)((hi >> 16) & 15u); b2 = (int)((hi >> 8) & 15u);
			}
			int t1 = (int)((hi >> 5) & 7u), t2 = (int)((hi >> 2) & 7u);
			uint32_t msb = lo >> 16, lsb = lo & 0xFFFFu;
			int base[2][3];
			if (diff) {
				base[0][0] = (r1 << 3) | (r1 >> 2); base[0][1] = (g1 << 3) | (g1 >> 2); base[0][2] = (b1 << 3) | (b1 >> 2);
				base[1][0] = (r2 << 3) | (r2 >> 2); base[1][1] = (g2 << 3) | (g2 >> 2); base[1][2] = (b2 << 3) | (b2 >> 2);
			} else {
				base[0][0] = (r1 << 4) | r1; base[0][1] = (g1 << 4) | g1; base[0][2] = (b1 << 4) | b1;
				base[1][0] = (r2 << 4) | r2; base[1][1] = (g2 << 4) | g2; base[1][2] = (b2 << 4) | b2;
			}
			for (int y = 0; y < 4; y++) {
				int py = (by << 2) + y;
				if (py >= height) {
					continue;
				}
				for (int x = 0; x < 4; x++) {
					int pxx = (bx << 2) + x;
					if (pxx >= width) {
						continue;
					}
					int sub = flip ? (y >= 2 ? 1 : 0) : (x >= 2 ? 1 : 0);
					int tab = sub ? t2 : t1;
					int li = x * 4 + y;
					int index = (int)(((msb >> li) & 1u) << 1) | (int)((lsb >> li) & 1u);
					int m = modifier[tab][map[index]];
					int rr = base[sub][0] + m; if (rr < 0) { rr = 0; } if (rr > 255) { rr = 255; }
					int gg = base[sub][1] + m; if (gg < 0) { gg = 0; } if (gg > 255) { gg = 255; }
					int bb = base[sub][2] + m; if (bb < 0) { bb = 0; } if (bb > 255) { bb = 255; }
					size_t o = (size_t)py * (size_t)width + (size_t)pxx;
					if (alphaOnly) {
						int aa = (rr + gg + bb) / 3;
						px[o] = (px[o] & 0x00FFFFFFu) | ((uint32_t)aa << 24);
					} else {
						px[o] = 0xFF000000u | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
					}
				}
			}
		}
	}
}

static size_t s3d_etc1_bytes(int w, int h)
{
	return (size_t)((w + 3) >> 2) * (size_t)((h + 3) >> 2) * 8u;
}

/* BitmapData_etcRead: the first level's pixels */
static void s3d_etc1_read(const BitmapData *bd, uint32_t *px)
{
	s3d_etc1_decode_plane(bd->etc, bd->width, bd->height, px, 0);
	if (bd->etcAlpha) {
		s3d_etc1_decode_plane(bd->etc + s3d_etc1_bytes(bd->width, bd->height), bd->width, bd->height, px, 1);
	}
}

/* The blocks are kept as they are (2026-12-22, Samorost 1): the 3DS's GPU reads ETC1 itself, at 1 byte a pixel instead of
 * 4 in the heap and 4 more in the linear heap, and nothing is decoded; who needs the pixels has them made then. */
static BitmapData *s3d_etc1_texture(int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset, bool alpha)
{
	if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || data == NULL || byteOffset < 0) {
		return NULL;
	}
	size_t need = s3d_etc1_bytes(width, height) * (alpha ? 2u : 1u);
	if ((uint64_t)byteOffset + need > (uint64_t)data->length) {
		return NULL;
	}
	size_t room = 0; /* the smaller levels come one by one (Stage3DRender_addETC1Level) */
	for (int w = width >> 1, h = height >> 1; w >= 8 && h >= 8; w >>= 1, h >>= 1) {
		room += s3d_etc1_bytes(w, h) * (alpha ? 2u : 1u);
	}
	BitmapData *bd = BitmapData_new(width, height, true, 0);
	if (bd == NULL) {
		return NULL;
	}
	uint8_t *blocks = as3_alloc_atomic(need + room);
	As3Bytes_copyOut(data, (uint32_t)byteOffset, blocks, (uint32_t)need);
	BITMAP_WRITTEN(bd);
	bd->solid = false;
	BitmapData_etcRead = s3d_etc1_read;
	bool now = bd->pixels != NULL; /* made at once: a program without lazy pixels (the translator's tests) */
	bd->pixels = NULL;
	bd->etcAlpha = alpha;
	bd->etcLevels = 1;
	as3_store_ptr(&bd->etc, blocks);
	if (now) {
		BitmapData_pixelsNow(bd);
	}
	return bd;
}

BitmapData *Stage3DRender_textureFromETC1(int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset)
{
	return s3d_etc1_texture(width, height, data, byteOffset, false);
}

/* ATF compressedAlpha format 5 stores an ETC1 colour block stream followed by an ETC1 alpha
 * plane of the same size (grayscale ETC1; alpha = average of its decoded RGB). */
BitmapData *Stage3DRender_textureFromETC1Alpha(int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset)
{
	return s3d_etc1_texture(width, height, data, byteOffset, true);
}

void Stage3DRender_addETC1Level(BitmapData *picture, int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset, int32_t length)
{
	if (picture == NULL || picture->etc == NULL || data == NULL || byteOffset < 0 || width < 8 || height < 8 ||
		width != picture->width >> picture->etcLevels || height != picture->height >> picture->etcLevels) {
		return;
	}
	size_t planes = picture->etcAlpha ? 2u : 1u, need = s3d_etc1_bytes(width, height) * planes, at = 0;
	if (length < 0 || (size_t)length < need || (uint64_t)byteOffset + need > (uint64_t)data->length) {
		return;
	}
	for (int i = 0; i < picture->etcLevels; i++) {
		at += s3d_etc1_bytes(picture->width >> i, picture->height >> i) * planes;
	}
	As3Bytes_copyOut(data, (uint32_t)byteOffset, picture->etc + at, (uint32_t)need);
	picture->etcLevels++;
}

static inline uint32_t premultiplied(uint32_t p)
{
	uint32_t a = p >> 24;
	if (a == 255u) {
		return p;
	}
	uint32_t r = ((p >> 16 & 255u) * a + 127u) / 255u, g = ((p >> 8 & 255u) * a + 127u) / 255u, b = ((p & 255u) * a + 127u) / 255u;
	return a << 24 | r << 16 | g << 8 | b;
}

void Stage3DRender_texturePremultiply(BitmapData *picture)
{
	if (picture == NULL || !picture->transparent || picture->width <= 0 || picture->height <= 0) {
		return;
	}
	BITMAP_READ(picture);
	BITMAP_SETTLE(picture);
	BITMAP_PIXELS(picture);
	if (picture->pixels == NULL) {
		return;
	}
	size_t n = (size_t)picture->width * (size_t)picture->height, first = 0;
	while (first < n && premultiplied(picture->pixels[first]) == picture->pixels[first]) {
		first++;
	}
	if (first == n) {
		return; /* (nothing half transparent: it keeps sharing its pixels) */
	}
	BITMAP_WRITTEN(picture);
	picture->solid = false;
	for (size_t i = first; i < n; i++) {
		picture->pixels[i] = premultiplied(picture->pixels[i]);
	}
}

void Stage3DRender_textureUpdate(BitmapData *dst, const BitmapData *src)
{
	if (dst == NULL || src == NULL || dst == src || dst->width != src->width || dst->height != src->height ||
		dst->width <= 0 || dst->height <= 0) {
		return;
	}
	BitmapData *s = (BitmapData *)src;
	BITMAP_READ(src);
	BITMAP_SETTLE(s);
	BITMAP_PIXELS(s);
	BITMAP_SETTLE(dst);
	BITMAP_PIXELS(dst);
	if (dst->pack.never == false) {
		dst->pack.never = true; /* a dynamic texture is not packed while uploaded */
	}
	dst->solid = false;
	uint32_t *dp = dst->pixels;
	const uint32_t *sp = s->pixels;
	if (dp == NULL || sp == NULL) {
		return;
	}
	int w = dst->width, h = dst->height;
	int minx = w, miny = h, maxx = -1, maxy = -1;
	bool alpha = dst->transparent;
	for (int y = 0; y < h; y++) {
		const uint32_t *sr = sp + (size_t)y * (size_t)w;
		uint32_t *dr = dp + (size_t)y * (size_t)w;
		for (int x = 0; x < w; x++) {
			uint32_t p = alpha ? premultiplied(sr[x]) : sr[x];
			if (dr[x] != p) {
				dr[x] = p;
				if (x < minx) { minx = x; }
				if (x + 1 > maxx) { maxx = x + 1; }
				if (y < miny) { miny = y; }
				if (y + 1 > maxy) { maxy = y + 1; }
			}
		}
	}
	if (maxx > minx && maxy > miny) {
		dst->texDirtyX = minx;
		dst->texDirtyY = miny;
		dst->texDirtyW = maxx - minx;
		dst->texDirtyH = maxy - miny;
		dst->texDirtyValid = true;
		BITMAP_WRITTEN(dst);
	} else {
		dst->texDirtyValid = false;
	}
}

void Stage3DRender_setTextureMeta(BitmapData *picture, int32_t format, bool mipmap)
{
	if (picture == NULL) {
		return;
	}
	picture->stage3dFormat = (uint8_t)(format < 0 ? 0 : format > 2 ? 0 : format);
	if (mipmap) {
		picture->stage3dMipmap = true;
	}
}

BitmapData *Stage3DRender_textureFromByteArray(int32_t width, int32_t height, int32_t format,
	const As3Bytes *data, int32_t byteOffset)
{
	if (width <= 0 || height <= 0 || data == NULL || byteOffset < 0) {
		return NULL;
	}
	size_t bpp;
	if (format == 0) {
		bpp = 4; /* BGRA */
	} else if (format == 1 || format == 2) {
		bpp = 2; /* BGR_PACKED 5:6:5, BGRA_PACKED 4:4:4:4 */
	} else if (format == 5) {
		bpp = 8; /* RGBA_HALF_FLOAT */
	} else {
		return NULL;
	}
	uint64_t bytes64 = (uint64_t)width * (uint64_t)height * (uint64_t)bpp;
	if ((uint64_t)byteOffset + bytes64 > (uint64_t)data->length || bytes64 > 64u * 1024u * 1024u) {
		return NULL;
	}
	size_t bytes = (size_t)bytes64;
	BitmapData *bd = BitmapData_new(width, height, true, 0);
	if (bd == NULL) {
		return NULL;
	}
	BITMAP_SETTLE(bd);
	BITMAP_PIXELS(bd);
	BITMAP_WRITTEN(bd);
	bd->solid = false;
	uint32_t *px = bd->pixels;
	if (px == NULL) {
		return NULL;
	}
	if (format == 0) {
		/* Flash BGRA bytes (B,G,R,A) are the little-endian bytes of 0xAARRGGBB. */
		As3Bytes_copyOut(data, (uint32_t)byteOffset, px, (uint32_t)bytes);
		return bd;
	}
	uint8_t *tmp = (uint8_t *)malloc(bytes);
	if (tmp == NULL) {
		return NULL;
	}
	As3Bytes_copyOut(data, (uint32_t)byteOffset, tmp, (uint32_t)bytes);
	size_t count = (size_t)width * (size_t)height;
	for (size_t i = 0; i < count; i++) {
		if (format == 1) {
			uint16_t v = (uint16_t)(tmp[i * 2] | ((uint16_t)tmp[i * 2 + 1] << 8));
			uint32_t r5 = (v >> 11) & 31u, g6 = (v >> 5) & 63u, b5 = v & 31u;
			uint32_t r = (r5 << 3) | (r5 >> 2);
			uint32_t g = (g6 << 2) | (g6 >> 4);
			uint32_t b = (b5 << 3) | (b5 >> 2);
			px[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
		} else if (format == 2) {
			uint16_t v = (uint16_t)(tmp[i * 2] | ((uint16_t)tmp[i * 2 + 1] << 8));
			uint32_t b = (v & 15u) * 17u, g = ((v >> 4) & 15u) * 17u;
			uint32_t r = ((v >> 8) & 15u) * 17u, a = ((v >> 12) & 15u) * 17u;
			px[i] = (a << 24) | (r << 16) | (g << 8) | b;
		} else {
			const uint8_t *s = tmp + i * 8;
			uint16_t h0 = (uint16_t)(s[0] | ((uint16_t)s[1] << 8));
			uint16_t h1 = (uint16_t)(s[2] | ((uint16_t)s[3] << 8));
			uint16_t h2 = (uint16_t)(s[4] | ((uint16_t)s[5] << 8));
			uint16_t h3 = (uint16_t)(s[6] | ((uint16_t)s[7] << 8));
			uint32_t r = stage3d_quant8(stage3d_half_to_float(h0));
			uint32_t g = stage3d_quant8(stage3d_half_to_float(h1));
			uint32_t b = stage3d_quant8(stage3d_half_to_float(h2));
			uint32_t a = stage3d_quant8(stage3d_half_to_float(h3));
			px[i] = (a << 24) | (r << 16) | (g << 8) | b;
		}
	}
	free(tmp);
	return bd;
}

/* Incremented on every Stage3D buffer upload, and kept for the buffer it went to: the PICA buffer cache does not look at the
 * contents again while nothing was written into them (see s3d_buf_known). */
uint32_t Stage3D_bufferGen = 1, Stage3D_bufferFilled[STAGE3D_BUFFER_PLACES];
uint8_t Stage3D_bufferDynamic[STAGE3D_BUFFER_PLACES];

static void stage3d_buffer_filled(const void *buffer)
{
	Stage3D_bufferFilled[Stage3D_bufferPlace(buffer)] = ++Stage3D_bufferGen;
}

void Stage3DRender_bufferMade(As3Bytes *buffer, bool dynamic)
{
	stage3d_buffer_filled(buffer); /* (its address may have been another's) */
	Stage3D_bufferDynamic[Stage3D_bufferPlace(buffer)] = dynamic;
}

void Stage3DRender_copyFloats(As3Bytes *dst, int32_t dstAt, As3List *src, int32_t count)
{
	stage3d_buffer_filled(dst);
	if (dst == NULL || src == NULL || count <= 0 || dstAt < 0) {
		return;
	}
	uint32_t byteAt = (uint32_t)dstAt * 4u;
	uint32_t avail = dst->length > byteAt ? (dst->length - byteAt) / 4u : 0u;
	if ((uint32_t)count > avail) {
		count = (int32_t)avail;
	}
	if ((uint32_t)count > src->length) {
		count = (int32_t)src->length;
	}
	if (src->compact == 5 && src->items != NULL) {
		if (dst->pages == NULL && dst->data != NULL) {
			memcpy(dst->data + byteAt, src->items, (size_t)count * sizeof(float));
		} else {
			As3Bytes_copyIn(dst, byteAt, src->items, (uint32_t)count * sizeof(float));
		}
		return;
	}
	const double *srcD = (src->compact == 2 && src->items != NULL) ? (const double *)(const void *)src->items : NULL;
	if (dst->pages == NULL && dst->data != NULL && srcD != NULL) {
		float *out = (float *)(void *)(dst->data + byteAt);
		int32_t i = 0;
		/* 4-wide unrolled double->float conversion (dynamic 200x200 water vertices widen to double). */
		for (; i + 3 < count; i += 4) {
			out[i] = (float)srcD[i];
			out[i + 1] = (float)srcD[i + 1];
			out[i + 2] = (float)srcD[i + 2];
			out[i + 3] = (float)srcD[i + 3];
		}
		for (; i < count; i++) {
			out[i] = (float)srcD[i];
		}
		return;
	}
	float tmp[256];
	int32_t done = 0;
	while (done < count) {
		int32_t chunk = count - done;
		if (chunk > 256) {
			chunk = 256;
		}
		if (srcD != NULL) {
			for (int32_t i = 0; i < chunk; i++) {
				tmp[i] = (float)srcD[done + i];
			}
		} else {
			for (int32_t i = 0; i < chunk; i++) {
				tmp[i] = list_num_fast(src, done + i);
			}
		}
		As3Bytes_copyIn(dst, byteAt + (uint32_t)done * 4u, tmp, (uint32_t)chunk * 4u);
		done += chunk;
	}
}

void Stage3DRender_copyFloatBytes(As3Bytes *dst, int32_t dstAt, As3Bytes *src, uint32_t byteOffset, int32_t count)
{
	stage3d_buffer_filled(dst);
	if (dst == NULL || src == NULL || count <= 0 || dstAt < 0) {
		return;
	}
	uint32_t dstByte = (uint32_t)dstAt * 4u;
	uint32_t availDst = dst->length > dstByte ? (dst->length - dstByte) / 4u : 0u;
	uint32_t availSrc = src->length > byteOffset ? (src->length - byteOffset) / 4u : 0u;
	if ((uint32_t)count > availDst) {
		count = (int32_t)availDst;
	}
	if ((uint32_t)count > availSrc) {
		count = (int32_t)availSrc;
	}
	/* Dynamic vertex upload from a ByteArray (uploadFromByteArray): both sides are plain flat
	 * buffers in the common case, so one memmove replaces 256-float chunked copyOut/copyIn. */
	if (dst->pages == NULL && dst->data != NULL && src->pages == NULL && src->data != NULL) {
		memmove(dst->data + dstByte, src->data + byteOffset, (size_t)count * 4u);
		return;
	}
	uint8_t tmp[1024];
	int32_t done = 0;
	while (done < count) {
		int32_t chunk = count - done;
		if (chunk > 256) {
			chunk = 256;
		}
		uint32_t bytes = (uint32_t)chunk * 4u;
		As3Bytes_copyOut(src, byteOffset + (uint32_t)done * 4u, tmp, bytes);
		As3Bytes_copyIn(dst, dstByte + (uint32_t)done * 4u, tmp, bytes);
		done += chunk;
	}
}

void Stage3DRender_copyIndices(As3Bytes *dst, int32_t dstAt, As3List *src, int32_t count)
{
	stage3d_buffer_filled(dst);
	if (dst == NULL || src == NULL || count <= 0 || dstAt < 0) {
		return;
	}
	uint32_t byteAt = (uint32_t)dstAt * 2u;
	uint32_t avail = dst->length > byteAt ? (dst->length - byteAt) / 2u : 0u;
	if ((uint32_t)count > avail) {
		count = (int32_t)avail;
	}
	if ((uint32_t)count > src->length) {
		count = (int32_t)src->length;
	}
	if (dst->pages == NULL && dst->data != NULL && src->items != NULL && (src->compact == 3 || src->compact == 4)) {
		uint16_t *out = (uint16_t *)(void *)(dst->data + byteAt);
		const uint32_t *srcU = (const uint32_t *)(const void *)src->items;
		for (int32_t i = 0; i < count; i++) {
			uint32_t v = srcU[i];
			out[i] = v < 65536u ? (uint16_t)v : 0u;
		}
		return;
	}
	uint16_t tmp[256];
	int32_t done = 0;
	const uint32_t *srcU = ((src->compact == 3 || src->compact == 4) && src->items != NULL) ? (const uint32_t *)(const void *)src->items : NULL;
	while (done < count) {
		int32_t chunk = count - done;
		if (chunk > 256) {
			chunk = 256;
		}
		if (srcU != NULL) {
			for (int32_t i = 0; i < chunk; i++) {
				uint32_t v = srcU[done + i];
				tmp[i] = v < 65536u ? (uint16_t)v : 0u;
			}
		} else {
			for (int32_t i = 0; i < chunk; i++) {
				int v = (int)list_num_fast(src, done + i);
				tmp[i] = (v >= 0 && v < 65536) ? (uint16_t)v : 0u;
			}
		}
		As3Bytes_copyIn(dst, byteAt + (uint32_t)done * 2u, tmp, (uint32_t)chunk * 2u);
		done += chunk;
	}
}

/* IndexBuffer3D.uploadFromByteArray: vertex numbers of 16 bits, low byte first, whatever the ByteArray's endian */
void Stage3DRender_copyIndexBytes(As3Bytes *dst, int32_t dstAt, As3Bytes *src, uint32_t byteOffset, int32_t count)
{
	stage3d_buffer_filled(dst);
	if (dst == NULL || src == NULL || count <= 0 || dstAt < 0) {
		return;
	}
	uint32_t dstByte = (uint32_t)dstAt * 2u;
	uint32_t availDst = dst->length > dstByte ? (dst->length - dstByte) / 2u : 0u;
	uint32_t availSrc = src->length > byteOffset ? (src->length - byteOffset) / 2u : 0u;
	if ((uint32_t)count > availDst) {
		count = (int32_t)availDst;
	}
	if ((uint32_t)count > availSrc) {
		count = (int32_t)availSrc;
	}
	uint8_t tmp[512];
	uint32_t bytes = (uint32_t)count * 2u;
	for (uint32_t done = 0; done < bytes; done += sizeof tmp) {
		uint32_t part = bytes - done < sizeof tmp ? bytes - done : (uint32_t)sizeof tmp;
		As3Bytes_copyOut(src, byteOffset + done, tmp, part);
		As3Bytes_copyIn(dst, dstByte + done, tmp, part);
	}
}

void Stage3DRender_copyNumbers(As3List *dst, int32_t dstAt, As3List *src, int32_t count)
{
	stage3d_buffer_filled(dst);
	if (dst == NULL || src == NULL || count <= 0 || dstAt < 0) {
		return;
	}
	if (dst->compact == 5 && src->compact == 5 &&
		(uint32_t)dstAt <= dst->length && (uint32_t)count <= dst->length - (uint32_t)dstAt &&
		(uint32_t)count <= src->length && dst->items != NULL && src->items != NULL) {
		memcpy((float *)(void *)dst->items + dstAt, (const float *)(const void *)src->items, (size_t)count * sizeof(float));
		return;
	}
	if (dst->compact == 2 && src->compact == 2 &&
		(uint32_t)dstAt <= dst->length && (uint32_t)count <= dst->length - (uint32_t)dstAt &&
		(uint32_t)count <= src->length && dst->items != NULL && src->items != NULL) {
		memcpy((double *)(void *)dst->items + dstAt, (const double *)(const void *)src->items, (size_t)count * sizeof(double));
		return;
	}
	if (!dst->compact && !src->compact &&
		(uint32_t)dstAt <= dst->length && (uint32_t)count <= dst->length - (uint32_t)dstAt &&
		(uint32_t)count <= src->length && dst->items != NULL && src->items != NULL) {
		AnyBox *d = dst->items + dstAt;
		const AnyBox *s = src->items;
		bool allNum = true;
		for (int32_t i = 0; i < count; i++) {
			if ((s[i].v >> 51) == 0) {
				allNum = false;
				break;
			}
		}
		if (allNum) {
			/* All elements are boxed Numbers (no GC pointers): bulk copy without write barriers. */
			memcpy(d, s, (size_t)count * sizeof(AnyBox));
			return;
		}
		for (int32_t i = 0; i < count; i++) {
			if ((s[i].v >> 51) != 0) {
				d[i] = s[i];
			} else {
				List_set(dst, dstAt + i, any_num(any_to_num(list_item(src, i))));
			}
		}
		return;
	}
	for (int32_t i = 0; i < count; i++) {
		List_set(dst, dstAt + i, any_num(any_to_num(List_get(src, i))));
	}
}

/* Context3D.setProgramConstantsFromVector / Matrix3D copies: dst[dstAt + i] = src[i] for i < count, slots past
 * either vector's length skipped (Flash's silent clamp). The AS3 loops were serial element-by-element copies
 * (List_getNum/List_setNum inlined); compact Vector.<Number> pairs (2 = double, 5 = float) copy in bulk. */
void Stage3DRender_copyConstants(As3List *dst, int32_t dstAt, As3List *src, int32_t count)
{
	if (dst == NULL || src == NULL || dstAt < 0 || count <= 0 || (uint32_t)dstAt >= dst->length) {
		return;
	}
	if (count > (int32_t)(dst->length - (uint32_t)dstAt)) {
		count = (int32_t)(dst->length - (uint32_t)dstAt);
	}
	if ((uint32_t)count > src->length) {
		count = (int32_t)src->length;
	}
	if (count <= 0) {
		return;
	}
	if (dst->source == NULL && dst->items != NULL && src->items != NULL) {
		if (dst->compact == 2 && src->compact == 2) {
			memcpy((double *)(void *)dst->items + dstAt, src->items, (size_t)count * sizeof(double));
			return;
		}
		if (dst->compact == 5 && src->compact == 5) {
			memcpy((float *)(void *)dst->items + dstAt, src->items, (size_t)count * sizeof(float));
			return;
		}
		if (dst->compact == 2 && src->compact == 5) {
			double *d = (double *)(void *)dst->items + dstAt;
			const float *s = (const float *)(const void *)src->items;
			for (int32_t i = 0; i < count; i++) {
				d[i] = (double)s[i];
			}
			return;
		}
		if (dst->compact == 5 && src->compact == 2) {
			/* only values that are exactly float32 stay in the float vector: anything else makes List_setNum
			 * widen the vector to doubles (the store must not lose bits the way a plain cast would) */
			float *d = (float *)(void *)dst->items + dstAt;
			const double *s = (const double *)(const void *)src->items;
			int32_t i = 0;
			for (; i < count; i++) {
				if (!list_f32_of(s[i], &d[i])) {
					break;
				}
			}
			if (i == count) {
				return;
			}
		}
	}
	for (int32_t i = 0; i < count; i++) {
		/* List_getNum, not list_num_fast (float): constants are doubles and must keep every bit */
		List_setNum(dst, dstAt + i, List_getNum(src, i));
	}
}

/* Matrix3D.copyRawDataTo: the 16 numbers of a matrix (src is its 16-slot Vector.<Number>) into
 * dst[dstAt..dstAt+15]; transpose swaps rows and columns (Away3D uploads its vertex constants that way).
 * The caller checks that dst has room for the 16 slots. */
void Stage3DRender_copyMatrixTo(As3List *dst, int32_t dstAt, As3List *src, bool transpose)
{
	if (dst == NULL || src == NULL || dstAt < 0 || src->length < 16u || (uint32_t)dstAt > dst->length ||
		dst->length - (uint32_t)dstAt < 16u) {
		return;
	}
	if (dst->source == NULL && dst->items != NULL && src->items != NULL &&
		(dst->compact == 2 || dst->compact == 5) && (src->compact == 2 || src->compact == 5)) {
		const bool f64src = src->compact == 2;
		const bool f64dst = dst->compact == 2;
		for (int32_t i = 0; i < 16; i++) {
			int32_t si = transpose ? ((i & 3) * 4 + (i >> 2)) : i;
			double n = f64src ? ((const double *)(const void *)src->items)[si] : (double)((const float *)(const void *)src->items)[si];
			if (f64dst) {
				((double *)(void *)dst->items)[dstAt + i] = n;
			} else {
				float f;
				if (!list_f32_of(n, &f)) {
					/* the value needs a double: List_setNum widens the destination vector, as the store does */
					for (int32_t k = i; k < 16; k++) {
						int32_t sk = transpose ? ((k & 3) * 4 + (k >> 2)) : k;
						double nk = f64src ? ((const double *)(const void *)src->items)[sk] : (double)((const float *)(const void *)src->items)[sk];
						List_setNum(dst, dstAt + k, nk);
					}
					return;
				}
				((float *)(void *)dst->items)[dstAt + i] = f;
			}
		}
		return;
	}
	for (int32_t i = 0; i < 16; i++) {
		int32_t si = transpose ? ((i & 3) * 4 + (i >> 2)) : i;
		List_setNum(dst, dstAt + i, List_getNum(src, si));
	}
}

/* Matrix3D.append/prepend: out = a * b, column-major 4x4 (out[c*4+r] = sum_k a[k*4+r] * b[c*4+k]).
 * out may be the same vector as a or b (both are read into locals first). */
void Stage3DRender_mulMatrix(As3List *out, As3List *a, As3List *b)
{
	if (out == NULL || a == NULL || b == NULL || out->length < 16u || a->length < 16u || b->length < 16u) {
		return;
	}
	if (out->source != NULL || out->items == NULL || a->items == NULL || b->items == NULL ||
		(out->compact != 2 && out->compact != 5) || (a->compact != 2 && a->compact != 5) ||
		(b->compact != 2 && b->compact != 5)) {
		for (int32_t i = 0; i < 16; i++) {
			int32_t c = i / 4, r = i - c * 4;
			Number v = 0;
			for (int32_t k = 0; k < 4; k++) {
				v += List_getNum(a, k * 4 + r) * List_getNum(b, c * 4 + k);
			}
			List_setNum(out, i, v);
		}
		return;
	}
	double av[16], bv[16];
	for (int32_t i = 0; i < 16; i++) {
		av[i] = a->compact == 2 ? ((const double *)(const void *)a->items)[i] : (double)((const float *)(const void *)a->items)[i];
		bv[i] = b->compact == 2 ? ((const double *)(const void *)b->items)[i] : (double)((const float *)(const void *)b->items)[i];
	}
	int32_t i = 0;
	if (out->compact == 2) {
		double *o = (double *)(void *)out->items;
		for (; i < 16; i++) {
			int32_t c = i / 4, r = i - c * 4;
			o[i] = av[r] * bv[c * 4] + av[4 + r] * bv[c * 4 + 1] + av[8 + r] * bv[c * 4 + 2] + av[12 + r] * bv[c * 4 + 3];
		}
		return;
	}
	float *fo = (float *)(void *)out->items;
	for (; i < 16; i++) {
		int32_t c = i / 4, r = i - c * 4;
		double v = av[r] * bv[c * 4] + av[4 + r] * bv[c * 4 + 1] + av[8 + r] * bv[c * 4 + 2] + av[12 + r] * bv[c * 4 + 3];
		float f;
		if (!list_f32_of(v, &f)) {
			break;
		}
		fo[i] = f;
	}
	for (; i < 16; i++) {
		int32_t c = i / 4, r = i - c * 4;
		Number v = av[r] * bv[c * 4] + av[4 + r] * bv[c * 4 + 1] + av[8 + r] * bv[c * 4 + 2] + av[12 + r] * bv[c * 4 + 3];
		List_setNum(out, i, v);
	}
}

/* Matrix3D.invert: false when |determinant| < 1e-12 (the matrix stays); otherwise m becomes its inverse.
 * The cofactor expressions keep the exact left-to-right double operation order of the AS3 source. */
bool Stage3DRender_invertMatrix(As3List *m)
{
	if (m == NULL || m->length < 16u) {
		return false;
	}
	double a[16];
	const bool direct = m->source == NULL && m->items != NULL && (m->compact == 2 || m->compact == 5);
	if (direct) {
		for (int32_t i = 0; i < 16; i++) {
			a[i] = m->compact == 2 ? ((const double *)(const void *)m->items)[i] : (double)((const float *)(const void *)m->items)[i];
		}
	} else {
		for (int32_t i = 0; i < 16; i++) {
			a[i] = List_getNum(m, i);
		}
	}
	const double d0 = (a[0] * a[5] - a[4] * a[1]) * (a[10] * a[15] - a[14] * a[11]) -
		(a[0] * a[9] - a[8] * a[1]) * (a[6] * a[15] - a[14] * a[7]) +
		(a[0] * a[13] - a[12] * a[1]) * (a[6] * a[11] - a[10] * a[7]) +
		(a[4] * a[9] - a[8] * a[5]) * (a[2] * a[15] - a[14] * a[3]) -
		(a[4] * a[13] - a[12] * a[5]) * (a[2] * a[11] - a[10] * a[3]) +
		(a[8] * a[13] - a[12] * a[9]) * (a[2] * a[7] - a[6] * a[3]);
	if (fabs(d0) < 1e-12) {
		return false;
	}
	double inv[16];
	inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
	inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
	inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
	inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
	inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
	inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
	inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
	inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
	inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
	inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
	inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
	inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
	inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
	inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
	inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
	inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
	const double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
	if (direct && m->compact == 2) {
		double *o = (double *)(void *)m->items;
		for (int32_t i = 0; i < 16; i++) {
			o[i] = inv[i] / det;
		}
		return true;
	}
	int32_t i = 0;
	if (direct) {
		float *fo = (float *)(void *)m->items;
		for (; i < 16; i++) {
			double v = inv[i] / det;
			float f;
			if (!list_f32_of(v, &f)) {
				break;
			}
			fo[i] = f;
		}
	}
	for (; i < 16; i++) {
		List_setNum(m, i, inv[i] / det);
	}
	return true;
}

static void s3d_render_clear(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask, bool useHooks)
{
	if (target == NULL) {
		return;
	}
	if (useHooks && Stage3D_hwClearHook != NULL && Stage3D_hwClearHook(target, depthTarget, stencilTarget,
		red, green, blue, alpha, depth, stencil, mask)) {
		return;
	}
	if ((mask & AGAL_CLEAR_COLOR) != 0) {
		BITMAP_SETTLE(target);
		BITMAP_PIXELS(target);
		BITMAP_WRITTEN(target);
		float c[4] = {(float)red, (float)green, (float)blue, target->transparent ? (float)alpha : 1.0f};
		uint32_t argb = pack_argb(c);
		BitmapData_fillSpan(target->pixels, argb, target->width * target->height);
		target->solid = true;
		target->solidColor = argb;
	}
	if (depthTarget != NULL && (mask & AGAL_CLEAR_DEPTH) != 0) {
		depthTarget->pack.never = true;
		BITMAP_SETTLE(depthTarget);
		BITMAP_PIXELS(depthTarget);
		depthTarget->solid = false;
		uint32_t dbits = float_to_bits((float)depth);
		BitmapData_fillSpan(depthTarget->pixels, dbits, depthTarget->width * depthTarget->height);
	}
	if (stencilTarget != NULL && (mask & AGAL_CLEAR_STENCIL) != 0 &&
		stencilTarget->width == target->width && stencilTarget->height == target->height) {
		stencilTarget->pack.never = true;
		BITMAP_SETTLE(stencilTarget);
		BITMAP_PIXELS(stencilTarget);
		stencilTarget->solid = false;
		uint32_t sbits = (uint32_t)(stencil < 0 ? 0 : stencil > 255 ? 255 : stencil);
		BitmapData_fillSpan(stencilTarget->pixels, sbits, stencilTarget->width * stencilTarget->height);
	}
}

void Stage3DRender_clear(BitmapData *target, BitmapData *depthTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, uint32_t mask)
{
	s3d_render_clear(target, depthTarget, NULL, red, green, blue, alpha, depth, 0, mask, true);
}

void Stage3DRender_clearStencil(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask)
{
	s3d_render_clear(target, depthTarget, stencilTarget, red, green, blue, alpha, depth, stencil, mask, true);
}

void Stage3DRender_clearStencilSoftware(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask)
{
	s3d_render_clear(target, depthTarget, stencilTarget, red, green, blue, alpha, depth, stencil, mask, false);
}

static void s3d_render_draw(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures, As3List *cubeFaces,
	void *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight,
	int32_t stencilFrontCompare, int32_t stencilFrontPass, int32_t stencilFrontDepthFail, int32_t stencilFrontStencilFail,
	int32_t stencilBackCompare, int32_t stencilBackPass, int32_t stencilBackDepthFail, int32_t stencilBackStencilFail,
	int32_t stencilRef, int32_t stencilReadMask, int32_t stencilWriteMask, bool useHooks)
{
	if (target == NULL || vertexProgram == NULL || fragmentProgram == NULL || indices == NULL) {
		return;
	}
	if (useHooks && Stage3D_hwDrawHook != NULL && Stage3D_hwDrawHook(target, depthTarget, stencilTarget,
		vertexProgram, fragmentProgram,
		attributeBuffers, attributeOffsets, attributeFormats, attributeStrides,
		vertexConstants, fragmentConstants, textures, cubeFaces,
		indices, firstIndex, triangleCount,
		blendSource, blendDestination, cullFace,
		depthMask, depthCompare, colorMask,
		scissorX, scissorY, scissorWidth, scissorHeight,
		stencilFrontCompare, stencilFrontPass, stencilFrontDepthFail, stencilFrontStencilFail,
		stencilBackCompare, stencilBackPass, stencilBackDepthFail, stencilBackStencilFail,
		stencilRef, stencilReadMask, stencilWriteMask)) {
		return;
	}
	const AgalProgram *vertex = agal_cached(vertexProgram);
	const AgalProgram *fragment = agal_cached(fragmentProgram);
	if (vertex == NULL || fragment == NULL || vertex->code == NULL || fragment->code == NULL) {
		return;
	}
#ifndef __3DS__
	s3d_inventory_fragment(fragment);
#endif
	if (Stage3D_picaInstrHook != NULL && !vertex->picaReported) {
		((AgalProgram *)vertex)->picaReported = true;
		/* the platform's AGAL -> PICA writer sees each distinct vertex program once */
		if (Stage3D_picaBeginHook != NULL) {
			Stage3D_picaBeginHook();
		}
		for (int i = 0; i < vertex->count; i++) {
			const AgalInstr *in = &vertex->code[i];
			Stage3DAgalInstr out;
			memset(&out, 0, sizeof out);
			out.opcode = in->opcode;
			out.dstType = in->dest.regType;
			out.dstIndex = (uint8_t)in->dest.index;
			out.dstMask = in->dest.swizzleMask;
			for (int k = 0; k < 2; k++) {
				out.srcType[k] = in->source[k].regType;
				out.srcIndex[k] = (uint8_t)in->source[k].index;
				out.srcSwizzle[k] = in->source[k].swizzleMask;
			}
			Stage3D_picaInstrHook(&out);
		}
		if (Stage3D_picaEndHook != NULL) {
			Stage3D_picaEndHook();
		}
	}
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(target);
	BITMAP_WRITTEN(target);
	target->solid = false;
	target->rowsGen = 0;
	uint32_t *pixels = target->pixels;
	int width = target->width, height = target->height;
	uint32_t *depthPixels = NULL;
	if (depthTarget != NULL && depthTarget->width == width && depthTarget->height == height) {
		depthTarget->pack.never = true;
		BITMAP_SETTLE(depthTarget);
		BITMAP_PIXELS(depthTarget);
		depthTarget->solid = false;
		depthPixels = depthTarget->pixels;
	}
	uint32_t *stencilPixels = NULL;
	if (stencilTarget != NULL && stencilTarget->width == width && stencilTarget->height == height) {
		stencilTarget->pack.never = true;
		BITMAP_SETTLE(stencilTarget);
		BITMAP_PIXELS(stencilTarget);
		stencilTarget->solid = false;
		stencilPixels = stencilTarget->pixels;
	}
	const bool stencilEnabled = stencilPixels != NULL &&
		(stencilFrontCompare != AGAL_CMP_ALWAYS || stencilFrontPass != AGAL_STENCIL_KEEP ||
		stencilFrontDepthFail != AGAL_STENCIL_KEEP || stencilFrontStencilFail != AGAL_STENCIL_KEEP ||
		stencilBackCompare != AGAL_CMP_ALWAYS || stencilBackPass != AGAL_STENCIL_KEEP ||
		stencilBackDepthFail != AGAL_STENCIL_KEEP || stencilBackStencilFail != AGAL_STENCIL_KEEP);

	/* Cache textures, cube faces, attributes, and constants once outside the triangle loop. */
	const BitmapData *texArr[AGAL_MAX_SLOTS];
	AgalTexInfo texInfo[AGAL_MAX_SLOTS];
	const BitmapData *cubeArr[AGAL_MAX_SLOTS][6];
	bool hasCube = false;
	for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
		texArr[i] = NULL;
		memset(&texInfo[i], 0, sizeof texInfo[i]);
		for (int f = 0; f < 6; f++) {
			cubeArr[i][f] = NULL;
		}
		if ((fragment->texMask & (1u << i)) == 0) {
			continue;
		}
		if (cubeFaces != NULL) {
			bool anyFace = false;
			for (int f = 0; f < 6; f++) {
				int idx = i * 6 + f;
				if (idx < (int)cubeFaces->length) {
					BitmapData *face = any_to_obj(List_get(cubeFaces, idx));
					if (face != NULL) {
						BITMAP_READ(face);
						BITMAP_SETTLE(face);
						BitmapData_pixelsNow(face);
						cubeArr[i][f] = face;
						anyFace = true;
					}
				}
			}
			if (anyFace) {
				hasCube = true;
			}
		}
		if (textures != NULL) {
			BitmapData *texture = any_to_obj(List_get(textures, i));
			if (texture != NULL) {
				BITMAP_READ(texture);
				BITMAP_SETTLE(texture);
				BitmapData_pixelsNow(texture);
				if (texture->pixels != NULL && texture->width >= 1 && texture->height >= 1) {
					texInfo[i].pixels = texture->pixels;
					texInfo[i].w = texture->width;
					texInfo[i].h = texture->height;
					texInfo[i].wm1 = texture->width - 1;
					texInfo[i].hm1 = texture->height - 1;
					texInfo[i].pow2 = (texture->width & (texture->width - 1)) == 0 &&
						(texture->height & (texture->height - 1)) == 0;
				}
			}
			texArr[i] = texture;
		}
	}

	void *attrBuf[AGAL_MAX_SLOTS];
	int attrOff[AGAL_MAX_SLOTS], attrFmt[AGAL_MAX_SLOTS], attrStride[AGAL_MAX_SLOTS];
	for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
		attrBuf[i] = NULL;
		attrOff[i] = 0;
		attrFmt[i] = 0;
		attrStride[i] = 0;
		if (attributeBuffers != NULL && (vertex->attrMask & (1u << i)) != 0) {
			void *buf = any_to_obj(List_get(attributeBuffers, i));
			if (buf != NULL) {
				int fmt = (int)any_to_num(List_get(attributeFormats, i));
				attrBuf[i] = buf;
				attrOff[i] = (int)any_to_num(List_get(attributeOffsets, i));
				attrFmt[i] = fmt < 1 ? 1 : fmt > 5 ? 5 : fmt;
				attrStride[i] = (int)any_to_num(List_get(attributeStrides, i));
			}
		}
	}

	AgalValue vertexConstantsFixed[AGAL_MAX_CONSTANTS], fragmentConstantsFixed[AGAL_MAX_CONSTANTS];
	stage3d_constants(vertexConstantsFixed, vertexConstants, vertex->maxConst);
	stage3d_constants(fragmentConstantsFixed, fragmentConstants, fragment->maxConst);

	int numVarying = fragment->maxVarying;
	if (numVarying > AGAL_MAX_SLOTS) {
		numVarying = AGAL_MAX_SLOTS;
	}
	int maxVertTemp = vertex->maxTemp;
	int maxFragTemp = fragment->maxTemp;
	bool opaqueFast = blendSource == AGAL_BLEND_ONE && blendDestination == AGAL_BLEND_ZERO && colorMask == 15;
	bool useQuad = fragment->usesDeriv;

	/* Reusable single-lane fragment register bank when ddx/ddy are unused. */
	AgalRegisters fragRegs;
	float fragRF[AGAL_RF_TOTAL * 4];
	bool fragUOp = !useQuad && fragment->canUOp;
#if AGAL_HAS_SSE
	__m128 fragRF4[AGAL_RF_TOTAL * 4];
#endif
	if (fragUOp) {
		memset(fragRF, 0, sizeof fragRF);
		if (fragment->maxConst > 0) {
			memcpy(&fragRF[AGAL_RF_CONST * 4], fragmentConstantsFixed, sizeof(AgalValue) * (size_t)fragment->maxConst);
		}
#if AGAL_HAS_SSE
		memset(fragRF4, 0, sizeof fragRF4);
		for (int c = 0; c < fragment->maxConst * 4; c++) {
			fragRF4[AGAL_RF_CONST * 4 + c] = _mm_set1_ps(fragRF[AGAL_RF_CONST * 4 + c]);
		}
#endif
	} else if (!useQuad) {
		memset(&fragRegs, 0, sizeof fragRegs);
		fragRegs.vertex = false;
		fragRegs.constants = fragmentConstantsFixed;
		memcpy((void *)fragRegs.textures, (const void *)texArr, sizeof texArr);
		fragRegs.cubeFaces = hasCube ? cubeArr : NULL;
	}

	/* Per-draw direct-mapped vertex shader cache (indexed meshes reuse vertices ~4-6x). */
	enum { STAGE3D_VCACHE_SIZE = 64 };
	typedef struct VertexCacheEntry {
		int32_t index;
		bool finite;
		float clip[4];
		AgalValue varying[AGAL_MAX_SLOTS];
	} VertexCacheEntry;
	VertexCacheEntry vcache[STAGE3D_VCACHE_SIZE];
	uint64_t vcacheValid = 0;

	AgalRegisters vregs;
	memset(&vregs, 0, sizeof vregs);
	vregs.vertex = true;
	vregs.constants = vertexConstantsFixed;

	bool vertUOp = vertex->canUOp;
	float vertRF[AGAL_RF_TOTAL * 4];
	if (vertUOp) {
		memset(vertRF, 0, sizeof vertRF);
		if (vertex->maxConst > 0) {
			memcpy(&vertRF[AGAL_RF_CONST * 4], vertexConstantsFixed, sizeof(AgalValue) * (size_t)vertex->maxConst);
		}
	}

#ifndef __3DS__
	bool traced = s3d_traced();
	if (traced) {
		fprintf(stderr, " target %dx%d, triangles %d from %d, blend %d %d, cull %d, mask %d, stencil %d, programs %d %d\n",
			width, height, (int)triangleCount, (int)firstIndex, (int)blendSource, (int)blendDestination, (int)cullFace,
			(int)colorMask, stencilEnabled ? 1 : 0, vertex->count, fragment->count);
		for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
			if ((vertex->attrMask & (1u << i)) != 0) {
				fprintf(stderr, "  attribute %d: %s format %d offset %d stride %d\n", i, attrBuf[i] != NULL ? "buffer" : "NONE",
					attrFmt[i], attrOff[i], attrStride[i]);
			}
			if ((fragment->texMask & (1u << i)) != 0) {
				char mean[32];
				s3d_mean(mean, sizeof mean, texInfo[i].pixels, texInfo[i].w * texInfo[i].h);
				fprintf(stderr, "  texture %d: %dx%d mean %s\n", i, texInfo[i].w, texInfo[i].h, mean);
			}
		}
		for (int i = 0; i < vertex->maxConst && i < 6; i++) {
			const float *v = vertexConstantsFixed[i].v;
			fprintf(stderr, "  vc%d %g %g %g %g\n", i, v[0], v[1], v[2], v[3]);
		}
		for (int i = 0; i < fragment->maxConst && i < 4; i++) {
			const float *v = fragmentConstantsFixed[i].v;
			fprintf(stderr, "  fc%d %g %g %g %g\n", i, v[0], v[1], v[2], v[3]);
		}
	}
#endif
	bool idxBytes = s3d_is_bytes(indices);
	int32_t idxLen = idxBytes ? (int32_t)(((As3Bytes *)indices)->length / 2u) : (int32_t)((As3List *)indices)->length;
	int count = triangleCount < 0 ? (idxLen - firstIndex) / 3 : triangleCount;
	for (int tri = 0; tri < count; tri++) {
		const VertexCacheEntry *vce[3];
		uint32_t cslots[3];
		bool finite = true;
		int insideCount = 0;
		for (int v = 0; v < 3; v++) {
			int32_t at = firstIndex + tri * 3 + v;
			int vertexIndex = 0;
			if (at >= 0 && at < idxLen) {
				if (idxBytes) {
					uint16_t u16 = 0;
					As3Bytes_copyOut((As3Bytes *)indices, (uint32_t)at * 2u, &u16, 2u);
					vertexIndex = (int)u16;
				} else {
					vertexIndex = (int)list_num_fast((As3List *)indices, at);
				}
			}
			uint32_t cslot = ((uint32_t)vertexIndex) & (STAGE3D_VCACHE_SIZE - 1);
			uint64_t cbit = (uint64_t)1u << cslot;
			VertexCacheEntry *ce = &vcache[cslot];
			if ((vcacheValid & cbit) == 0 || ce->index != vertexIndex) {
				if (vertUOp) {
					if (vertex->tempNeedsZero) {
						for (int i = 0; i < maxVertTemp * 4; i++) {
							vertRF[AGAL_RF_TEMP * 4 + i] = 0.0f;
						}
					}
					vertRF[AGAL_RF_OUT * 4 + 0] = 0.0f;
					vertRF[AGAL_RF_OUT * 4 + 1] = 0.0f;
					vertRF[AGAL_RF_OUT * 4 + 2] = 0.0f;
					vertRF[AGAL_RF_OUT * 4 + 3] = 1.0f;
					if (numVarying > 0) {
						memset(&vertRF[AGAL_RF_VARYING * 4], 0, sizeof(AgalValue) * (size_t)numVarying);
					}
					for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
						if ((vertex->attrMask & (1u << i)) == 0) {
							continue;
						}
						float *inV = &vertRF[(AGAL_RF_INPUT + i) * 4];
						inV[0] = 0.0f; inV[1] = 0.0f; inV[2] = 0.0f; inV[3] = 1.0f;
						void *bufObj = attrBuf[i];
						if (bufObj == NULL) {
							continue;
						}
						int components = attrFmt[i];
						int base = vertexIndex * attrStride[i] + attrOff[i];
						if (s3d_is_bytes(bufObj)) {
							As3Bytes *bb = (As3Bytes *)bufObj;
							if (components == 5) {
								if (base >= 0 && (uint32_t)(base + 1) * 4u <= bb->length) {
									unsigned char packed[4];
									As3Bytes_copyOut(bb, (uint32_t)base * 4u, packed, 4u);
									for (int k = 0; k < 4; k++) {
										inV[k] = (float)packed[k] * (1.0f / 255.0f);
									}
								}
								continue;
							}
							if (base >= 0 && (uint32_t)(base + components) * 4u <= bb->length) {
								As3Bytes_copyOut(bb, (uint32_t)base * 4u, inV, (uint32_t)components * 4u);
							}
							continue;
						}
						if (components == 5) {
							continue;
						}
						As3List *buffer = (As3List *)bufObj;
						if (buffer->compact == 2 && base >= 0 && base + components <= (int32_t)buffer->length) {
							const double *d = (const double *)(const void *)buffer->items + base;
							for (int k = 0; k < components; k++) {
								inV[k] = (float)d[k];
							}
						} else if (buffer->compact == 5 && base >= 0 && base + components <= (int32_t)buffer->length) {
							memcpy(inV, (const float *)(const void *)buffer->items + base, (size_t)components * sizeof(float));
						} else if (!buffer->compact && base >= 0 && base + components <= (int32_t)buffer->length) {
							const AnyBox *items = buffer->items + base;
							for (int k = 0; k < components; k++) {
								uint64_t bv = items[k].v;
								if (bv >> 51) {
									uint64_t bits = bv ^ ANYBOX_FLIP;
									Number n;
									memcpy(&n, &bits, sizeof bits);
									inV[k] = (float)n;
								} else {
									inV[k] = list_num_fast(buffer, base + k);
								}
							}
						} else {
							for (int k = 0; k < components; k++) {
								int32_t bi = base + k;
								if (bi >= 0 && bi < (int32_t)buffer->length) {
									inV[k] = list_num_fast(buffer, bi);
								}
							}
						}
					}
					agal_run_uops(vertex, vertRF, texInfo, texArr, hasCube ? cubeArr : NULL);
					vcacheValid |= cbit;
					ce->index = vertexIndex;
					for (int k = 0; k < 4; k++) {
						ce->clip[k] = vertRF[AGAL_RF_OUT * 4 + k];
					}
					if (numVarying > 0) {
						memcpy(ce->varying, &vertRF[AGAL_RF_VARYING * 4], sizeof(AgalValue) * (size_t)numVarying);
					}
				} else {
					if (maxVertTemp > 0) {
						memset(vregs.temps, 0, sizeof(AgalValue) * (size_t)maxVertTemp);
					}
					vregs.output[0].v[0] = vregs.output[0].v[1] = vregs.output[0].v[2] = 0.0f;
					vregs.output[0].v[3] = 1.0f;
					if (numVarying > 0) {
						memset(vregs.varying, 0, sizeof(AgalValue) * (size_t)numVarying);
					}
					stage3d_attribute(&vregs, attrBuf, attrOff, attrFmt, attrStride, vertex->attrMask, vertexIndex);
					agal_run(vertex, &vregs, NULL, 0, -1, false);
					vcacheValid |= cbit;
					ce->index = vertexIndex;
					for (int k = 0; k < 4; k++) {
						ce->clip[k] = vregs.output[0].v[k];
					}
					if (numVarying > 0) {
						memcpy(ce->varying, vregs.varying, sizeof(AgalValue) * (size_t)numVarying);
					}
				}
				ce->finite = isfinite(ce->clip[0]) && isfinite(ce->clip[1]) &&
					isfinite(ce->clip[2]) && isfinite(ce->clip[3]);
			}
			vce[v] = ce;
			cslots[v] = cslot;
			if (!ce->finite) {
				finite = false;
			}
			if (ce->clip[3] >= 0.01f) {
				insideCount++;
			}
		}
#ifndef __3DS__
		if (traced && tri < 2) {
			for (int v = 0; v < 3; v++) {
				const float *c = vce[v]->clip;
				fprintf(stderr, "  corner %d of %d: clip %g %g %g %g", v, (int)vce[v]->index, c[0], c[1], c[2], c[3]);
				for (int i = 0; i < numVarying && i < 2; i++) {
					const float *x = vce[v]->varying[i].v;
					fprintf(stderr, "  v%d %g %g %g %g", i, x[0], x[1], x[2], x[3]);
				}
				fprintf(stderr, "\n");
			}
		}
#endif
		if (!finite || insideCount == 0) {
			continue;
		}
		/* clip against the near plane w = 0.01 in homogeneous clip space: a triangle crossing it becomes one
		   triangle or a quad (the far/left/right sides are cut by the pixel bounds below) */
		float polyClip[4][4];
		AgalValue polyVarying[4][AGAL_MAX_SLOTS];
		int polyCount = 0;
		bool fastTri = false;
		static const float nearW = 0.01f;
		if (insideCount == 3) {
			/* Zero-copy fast path: all 3 vertices are inside nearW and occupy distinct cache slots. */
			if (cslots[0] != cslots[1] && cslots[0] != cslots[2] && cslots[1] != cslots[2]) {
				fastTri = true;
				polyCount = 3;
			} else {
				for (int v = 0; v < 3; v++) {
					memcpy(polyClip[v], vce[v]->clip, sizeof polyClip[v]);
					if (numVarying > 0) {
						memcpy(polyVarying[v], vce[v]->varying, sizeof(AgalValue) * (size_t)numVarying);
					}
				}
				polyCount = 3;
			}
		} else {
			for (int v = 0; v < 3; v++) {
				int a = v, b = (v + 1) % 3;
				bool ina = vce[a]->clip[3] >= nearW, inb = vce[b]->clip[3] >= nearW;
				if (ina) {
					memcpy(polyClip[polyCount], vce[a]->clip, sizeof polyClip[polyCount]);
					if (numVarying > 0) {
						memcpy(polyVarying[polyCount], vce[a]->varying, sizeof(AgalValue) * (size_t)numVarying);
					}
					polyCount++;
				}
				if (ina != inb) {
					float t = (nearW - vce[a]->clip[3]) / (vce[b]->clip[3] - vce[a]->clip[3]);
					if (t < 0) {
						t = 0;
					}
					if (t > 1) {
						t = 1;
					}
					for (int k = 0; k < 4; k++) {
						polyClip[polyCount][k] = vce[a]->clip[k] + t * (vce[b]->clip[k] - vce[a]->clip[k]);
					}
					for (int i = 0; i < numVarying; i++) {
						for (int k = 0; k < 4; k++) {
							polyVarying[polyCount][i].v[k] = vce[a]->varying[i].v[k] + t * (vce[b]->varying[i].v[k] - vce[a]->varying[i].v[k]);
						}
					}
					polyCount++;
				}
			}
		}
		int parts = polyCount == 3 ? 1 : polyCount == 4 ? 2 : 0;
		for (int part = 0; part < parts; part++) {
			const float *clip[3];
			const AgalValue *varying[3];
			if (fastTri) {
				clip[0] = vce[0]->clip; clip[1] = vce[1]->clip; clip[2] = vce[2]->clip;
				varying[0] = vce[0]->varying; varying[1] = vce[1]->varying; varying[2] = vce[2]->varying;
			} else {
				static const int corners[2][3] = {{0, 1, 2}, {0, 2, 3}};
				for (int v = 0; v < 3; v++) {
					int at = corners[part][v];
					clip[v] = polyClip[at];
					varying[v] = polyVarying[at];
				}
			}
			double sx[3], sy[3];
			float invW[3], zndc[3];
			for (int v = 0; v < 3; v++) {
				double iw = 1.0 / (double)clip[v][3];
				invW[v] = (float)iw;
				double nx = (double)clip[v][0] * iw, ny = (double)clip[v][1] * iw;
				sx[v] = (nx * 0.5 + 0.5) * (double)width;
				sy[v] = (0.5 - ny * 0.5) * (double)height;
				zndc[v] = (float)((double)clip[v][2] * iw);
				if (zndc[v] < 0.0f) {
					zndc[v] = 0.0f;
				}
				if (zndc[v] > 1.0f) {
					zndc[v] = 1.0f;
				}
			}
			double area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
			if (area == 0.0) {
				continue;
			}
			/* front faces are the clockwise ones in the screen's y-down coordinates (positive area) */
			if ((cullFace == 1 && area > 0.0) || (cullFace == 2 && area < 0.0) || cullFace == 3) {
				continue;
			}
			/* Front faces are the clockwise ones (positive area in the y-down picture): pick
			 * the stencil state of this triangle's face. */
			const bool triFront = area > 0.0;
			const int32_t stCmp = triFront ? stencilFrontCompare : stencilBackCompare;
			const int32_t stPass = triFront ? stencilFrontPass : stencilBackPass;
			const int32_t stDFail = triFront ? stencilFrontDepthFail : stencilBackDepthFail;
			const int32_t stSFail = triFront ? stencilFrontStencilFail : stencilBackStencilFail;
			double minX = sx[0] < sx[1] ? (sx[0] < sx[2] ? sx[0] : sx[2]) : (sx[1] < sx[2] ? sx[1] : sx[2]);
			double maxX = sx[0] > sx[1] ? (sx[0] > sx[2] ? sx[0] : sx[2]) : (sx[1] > sx[2] ? sx[1] : sx[2]);
			double minY = sy[0] < sy[1] ? (sy[0] < sy[2] ? sy[0] : sy[2]) : (sy[1] < sy[2] ? sy[1] : sy[2]);
			double maxY = sy[0] > sy[1] ? (sy[0] > sy[2] ? sy[0] : sy[2]) : (sy[1] > sy[2] ? sy[1] : sy[2]);
			if (!isfinite(minX) || !isfinite(maxX) || !isfinite(minY) || !isfinite(maxY)) {
				continue;
			}
			if (maxX < 0.0 || minX >= (double)width || maxY < 0.0 || minY >= (double)height) {
				continue;
			}
			double invArea = 1.0 / area;
			if (minX < -1.0) {
				minX = -1.0;
			}
			if (maxX > (double)width + 1.0) {
				maxX = (double)width + 1.0;
			}
			if (minY < -1.0) {
				minY = -1.0;
			}
			if (maxY > (double)height + 1.0) {
				maxY = (double)height + 1.0;
			}
			int x0 = (int)floor(minX);
			int x1 = (int)ceil(maxX);
			int y0 = (int)floor(minY);
			int y1 = (int)ceil(maxY);
			if (scissorWidth >= 0) {
				x0 = x0 > scissorX ? x0 : scissorX;
				y0 = y0 > scissorY ? y0 : scissorY;
				x1 = x1 < scissorX + scissorWidth ? x1 : scissorX + scissorWidth;
				y1 = y1 < scissorY + scissorHeight ? y1 : scissorY + scissorHeight;
			}
			if (x0 < 0) {
				x0 = 0;
			}
			if (y0 < 0) {
				y0 = 0;
			}
			if (x1 > width) {
				x1 = width;
			}
			if (y1 > height) {
				y1 = height;
			}
			if (x0 >= x1 || y0 >= y1) {
				continue;
			}
			/* Incremental edge deltas in double precision so huge clipped skybox triangles stay exact. */
			double dw0dx_d = -(sy[2] - sy[1]) * invArea;
			double dw0dy_d = (sx[2] - sx[1]) * invArea;
			double dw1dx_d = -(sy[0] - sy[2]) * invArea;
			double dw1dy_d = (sx[0] - sx[2]) * invArea;
			double startX = (double)x0 + 0.5;
			double startY = (double)y0 + 0.5;
			double rowW0_d = ((sx[2] - sx[1]) * (startY - sy[1]) - (sy[2] - sy[1]) * (startX - sx[1])) * invArea;
			double rowW1_d = ((sx[0] - sx[2]) * (startY - sy[2]) - (sy[0] - sy[2]) * (startX - sx[2])) * invArea;
			double dzdx_d = dw0dx_d * ((double)zndc[0] - (double)zndc[2]) + dw1dx_d * ((double)zndc[1] - (double)zndc[2]);
			double dq0dx_d = dw0dx_d * (double)invW[0];
			double dq1dx_d = dw1dx_d * (double)invW[1];
			double dq2dx_d = (-dw0dx_d - dw1dx_d) * (double)invW[2];

			for (int y = y0; y < y1; y++, rowW0_d += dw0dy_d, rowW1_d += dw1dy_d) {
				double w0 = rowW0_d;
				double w1 = rowW1_d;
				double w2_0 = 1.0 - w0 - w1;
				double z_d = w0 * (double)zndc[0] + w1 * (double)zndc[1] + w2_0 * (double)zndc[2];
				double q0_d = w0 * (double)invW[0];
				double q1_d = w1 * (double)invW[1];
				double q2_d = w2_0 * (double)invW[2];
				int rowIdx = y * width;
				bool entered = false;
#if AGAL_HAS_SSE
				if (fragUOp) {
					int bidx[4];
					float bf0[4], bf1[4], bf2[4], bz[4];
					int bn = 0;
					for (int x = x0; x <= x1; x++) {
						bool flush = false;
						if (x < x1) {
							double w2 = 1.0 - w0 - w1;
							if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) {
								if (entered) {
									flush = true;
									x = x1; /* leave scanline after flushing */
								}
							} else {
								entered = true;
								float q0 = (float)q0_d, q1 = (float)q1_d, q2 = (float)q2_d;
								float qsum = q0 + q1 + q2;
								if (qsum != 0.0f) {
									float z = (float)z_d;
									int idx = rowIdx + x;
									bool spass = !stencilEnabled ||
										stencil_passes(stCmp, stencilRef, stencilReadMask, stencilPixels[idx]);
									bool dpass = depthPixels == NULL ||
										depth_passes(z, bits_to_float(depthPixels[idx]), depthCompare);
									if (!spass) {
										if (stencilEnabled) {
											stencilPixels[idx] = stencil_apply(stSFail, stencilPixels[idx], stencilRef, stencilWriteMask);
										}
									} else if (!dpass) {
										if (stencilEnabled) {
											stencilPixels[idx] = stencil_apply(stDFail, stencilPixels[idx], stencilRef, stencilWriteMask);
										}
									} else {
										float invQ = 1.0f / qsum;
										bidx[bn] = idx;
										bf0[bn] = q0 * invQ;
										bf1[bn] = q1 * invQ;
										bf2[bn] = q2 * invQ;
										bz[bn] = z;
										bn++;
										if (bn == 4) {
											flush = true;
										}
									}
								}
							}
							w0 += dw0dx_d;
							w1 += dw1dx_d;
							z_d += dzdx_d;
							q0_d += dq0dx_d;
							q1_d += dq1dx_d;
							q2_d += dq2dx_d;
						} else {
							flush = true;
						}
						if (flush && bn > 0) {
							if (bn == 1) {
								float f0 = bf0[0], f1 = bf1[0], f2 = bf2[0];
								if (fragment->tempNeedsZero) {
									for (int i = 0; i < maxFragTemp * 4; i++) {
										fragRF[AGAL_RF_TEMP * 4 + i] = 0.0f;
									}
								}
								for (int i = 0; i < numVarying; i++) {
									float *vd = &fragRF[(AGAL_RF_VARYING + i) * 4];
									const float *v0 = varying[0][i].v;
									const float *v1 = varying[1][i].v;
									const float *v2 = varying[2][i].v;
									vd[0] = v0[0] * f0 + v1[0] * f1 + v2[0] * f2;
									vd[1] = v0[1] * f0 + v1[1] * f1 + v2[1] * f2;
									vd[2] = v0[2] * f0 + v1[2] * f1 + v2[2] * f2;
									vd[3] = v0[3] * f0 + v1[3] * f1 + v2[3] * f2;
								}
								if (agal_run_uops(fragment, fragRF, texInfo, texArr, hasCube ? cubeArr : NULL)) {
									int idx = bidx[0];
									if (stencilEnabled) {
										stencilPixels[idx] = stencil_apply(stPass, stencilPixels[idx], stencilRef, stencilWriteMask);
									}
									if (depthPixels != NULL && depthMask) {
										depthPixels[idx] = float_to_bits(bz[0]);
									}
									if (colorMask != 0) {
										const float *oc = &fragRF[AGAL_RF_OUT * 4];
										uint32_t *pixel = &pixels[idx];
										if (opaqueFast) {
											float src[4] = {oc[0], oc[1], oc[2], target->transparent ? oc[3] : 1.0f};
											*pixel = pack_argb(src);
										} else {
											float dst[4], src[4], sf[4], df[4], out[4];
											unpack_argb(*pixel, dst);
											if (!target->transparent) { dst[3] = 1.0f; }
											for (int k = 0; k < 4; k++) { src[k] = oc[k]; }
											blend_factor(blendSource, src, dst, sf);
											blend_factor(blendDestination, src, dst, df);
											for (int k = 0; k < 4; k++) { out[k] = src[k] * sf[k] + dst[k] * df[k]; }
											if (!target->transparent) { out[3] = 1.0f; }
											*pixel = colorMask == 15 ? pack_argb(out) : pack_argb_masked(out, *pixel, colorMask);
										}
									}
								}
							} else {
								int origBn = bn;
								int reqMask = (1 << origBn) - 1;
								while (bn < 4) {
									bf0[bn] = bf0[0]; bf1[bn] = bf1[0]; bf2[bn] = bf2[0];
									bidx[bn] = bidx[0]; bz[bn] = bz[0];
									bn++;
								}
								__m128 vf0 = _mm_loadu_ps(bf0);
								__m128 vf1 = _mm_loadu_ps(bf1);
								__m128 vf2 = _mm_loadu_ps(bf2);
								if (fragment->tempNeedsZero) {
									__m128 zvec = _mm_setzero_ps();
									for (int i = 0; i < maxFragTemp * 4; i++) {
										fragRF4[AGAL_RF_TEMP * 4 + i] = zvec;
									}
								}
								for (int i = 0; i < numVarying; i++) {
									__m128 *vd = &fragRF4[(AGAL_RF_VARYING + i) * 4];
									const float *v0 = varying[0][i].v;
									const float *v1 = varying[1][i].v;
									const float *v2 = varying[2][i].v;
									for (int k = 0; k < 4; k++) {
										vd[k] = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(v0[k]), vf0),
											_mm_mul_ps(_mm_set1_ps(v1[k]), vf1)), _mm_mul_ps(_mm_set1_ps(v2[k]), vf2));
									}
								}
								int alive = agal_run_uops_4(fragment, fragRF4, reqMask, texInfo, texArr, hasCube ? cubeArr : NULL);
								if (alive != 0) {
									if (opaqueFast && depthPixels != NULL && depthMask) {
										__m128 c255 = _mm_set1_ps(255.0f);
										__m128 cHalf = _mm_set1_ps(0.5f);
										__m128 cZero = _mm_setzero_ps();
										__m128i ri = _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(_mm_add_ps(_mm_mul_ps(fragRF4[AGAL_RF_OUT * 4 + 0], c255), cHalf), cZero), c255));
										__m128i gi = _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(_mm_add_ps(_mm_mul_ps(fragRF4[AGAL_RF_OUT * 4 + 1], c255), cHalf), cZero), c255));
										__m128i bi = _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(_mm_add_ps(_mm_mul_ps(fragRF4[AGAL_RF_OUT * 4 + 2], c255), cHalf), cZero), c255));
										__m128i ai = target->transparent
											? _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(_mm_add_ps(_mm_mul_ps(fragRF4[AGAL_RF_OUT * 4 + 3], c255), cHalf), cZero), c255))
											: _mm_set1_epi32(255);
										__m128i argb = _mm_or_si128(
											_mm_or_si128(_mm_slli_epi32(ai, 24), _mm_slli_epi32(ri, 16)),
											_mm_or_si128(_mm_slli_epi32(gi, 8), bi));
										uint32_t px4[4];
										_mm_storeu_si128((__m128i *)px4, argb);
										if (alive == 15 && origBn == 4) {
											if (stencilEnabled) {
												stencilPixels[bidx[0]] = stencil_apply(stPass, stencilPixels[bidx[0]], stencilRef, stencilWriteMask);
												stencilPixels[bidx[1]] = stencil_apply(stPass, stencilPixels[bidx[1]], stencilRef, stencilWriteMask);
												stencilPixels[bidx[2]] = stencil_apply(stPass, stencilPixels[bidx[2]], stencilRef, stencilWriteMask);
												stencilPixels[bidx[3]] = stencil_apply(stPass, stencilPixels[bidx[3]], stencilRef, stencilWriteMask);
											}
											depthPixels[bidx[0]] = float_to_bits(bz[0]);
											depthPixels[bidx[1]] = float_to_bits(bz[1]);
											depthPixels[bidx[2]] = float_to_bits(bz[2]);
											depthPixels[bidx[3]] = float_to_bits(bz[3]);
											pixels[bidx[0]] = px4[0];
											pixels[bidx[1]] = px4[1];
											pixels[bidx[2]] = px4[2];
											pixels[bidx[3]] = px4[3];
										} else {
											for (int l = 0; l < origBn; l++) {
												if ((alive & (1 << l)) != 0) {
													int idx = bidx[l];
													if (stencilEnabled) {
														stencilPixels[idx] = stencil_apply(stPass, stencilPixels[idx], stencilRef, stencilWriteMask);
													}
													depthPixels[idx] = float_to_bits(bz[l]);
													pixels[idx] = px4[l];
												}
											}
										}
									} else {
										float rr[4], gg[4], bb[4], aa[4];
										_mm_storeu_ps(rr, fragRF4[AGAL_RF_OUT * 4 + 0]);
										_mm_storeu_ps(gg, fragRF4[AGAL_RF_OUT * 4 + 1]);
										_mm_storeu_ps(bb, fragRF4[AGAL_RF_OUT * 4 + 2]);
										_mm_storeu_ps(aa, fragRF4[AGAL_RF_OUT * 4 + 3]);
										for (int l = 0; l < origBn; l++) {
											if ((alive & (1 << l)) == 0) {
												continue;
											}
											int idx = bidx[l];
											if (stencilEnabled) {
												stencilPixels[idx] = stencil_apply(stPass, stencilPixels[idx], stencilRef, stencilWriteMask);
											}
											if (depthPixels != NULL && depthMask) {
												depthPixels[idx] = float_to_bits(bz[l]);
											}
											if (colorMask == 0) {
												continue;
											}
											uint32_t *pixel = &pixels[idx];
											if (opaqueFast) {
												float src[4] = {rr[l], gg[l], bb[l], target->transparent ? aa[l] : 1.0f};
												*pixel = pack_argb(src);
											} else {
												float dst[4], src[4] = {rr[l], gg[l], bb[l], aa[l]}, sf[4], df[4], out[4];
												unpack_argb(*pixel, dst);
												if (!target->transparent) { dst[3] = 1.0f; }
												blend_factor(blendSource, src, dst, sf);
												blend_factor(blendDestination, src, dst, df);
												for (int k = 0; k < 4; k++) { out[k] = src[k] * sf[k] + dst[k] * df[k]; }
												if (!target->transparent) { out[3] = 1.0f; }
												*pixel = colorMask == 15 ? pack_argb(out) : pack_argb_masked(out, *pixel, colorMask);
											}
										}
									}
								}
							}
							bn = 0;
						}
					}
					continue;
				}
#endif
				for (int x = x0; x < x1; x++, w0 += dw0dx_d, w1 += dw1dx_d, z_d += dzdx_d, q0_d += dq0dx_d, q1_d += dq1dx_d, q2_d += dq2dx_d) {
					double w2 = 1.0 - w0 - w1;
					if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) {
						if (entered) {
							break;
						}
						continue;
					}
					entered = true;
					float q0 = (float)q0_d, q1 = (float)q1_d, q2 = (float)q2_d;
					float qsum = q0 + q1 + q2;
					if (qsum == 0) {
						continue;
					}
					float z = (float)z_d;
					int idx = rowIdx + x;
					if (stencilEnabled && !stencil_passes(stCmp, stencilRef, stencilReadMask, stencilPixels[idx])) {
						stencilPixels[idx] = stencil_apply(stSFail, stencilPixels[idx], stencilRef, stencilWriteMask);
						continue;
					}
					if (depthPixels != NULL && !depth_passes(z, bits_to_float(depthPixels[idx]), depthCompare)) {
						if (stencilEnabled) {
							stencilPixels[idx] = stencil_apply(stDFail, stencilPixels[idx], stencilRef, stencilWriteMask);
						}
						continue;
					}
					const float *outColor = NULL;
					float laneColor[4]; /* the quad's colour: its registers end with their block */
					if (fragUOp) {
						float invQ = 1.0f / qsum;
						float f0 = q0 * invQ, f1 = q1 * invQ, f2 = q2 * invQ;
						for (int i = 0; i < maxFragTemp * 4; i++) {
							fragRF[AGAL_RF_TEMP * 4 + i] = 0.0f;
						}
						for (int i = 0; i < numVarying; i++) {
							float *vd = &fragRF[(AGAL_RF_VARYING + i) * 4];
							const float *v0 = varying[0][i].v;
							const float *v1 = varying[1][i].v;
							const float *v2 = varying[2][i].v;
							vd[0] = v0[0] * f0 + v1[0] * f1 + v2[0] * f2;
							vd[1] = v0[1] * f0 + v1[1] * f1 + v2[1] * f2;
							vd[2] = v0[2] * f0 + v1[2] * f1 + v2[2] * f2;
							vd[3] = v0[3] * f0 + v1[3] * f1 + v2[3] * f2;
						}
						if (!agal_run_uops(fragment, fragRF, texInfo, texArr, hasCube ? cubeArr : NULL)) {
							continue;
						}
						outColor = &fragRF[AGAL_RF_OUT * 4];
					} else if (!useQuad) {
						float invQ = 1.0f / qsum;
						float f0 = q0 * invQ, f1 = q1 * invQ, f2 = q2 * invQ;
						if (maxFragTemp > 0) {
							memset(fragRegs.temps, 0, sizeof(AgalValue) * (size_t)maxFragTemp);
						}
						for (int i = 0; i < numVarying; i++) {
							for (int k = 0; k < 4; k++) {
								fragRegs.varying[i].v[k] = varying[0][i].v[k] * f0 + varying[1][i].v[k] * f1 + varying[2][i].v[k] * f2;
							}
						}
						if (!agal_run(fragment, &fragRegs, NULL, 0, -1, false)) {
							continue;
						}
						outColor = fragRegs.output[0].v;
					} else {
						/* the 2x2 quad of this pixel: its four lanes' entry registers (the neighbours
						   too, extrapolated: ddx / ddy compare them), then the program on this lane */
						AgalRegisters lanes[4];
						AgalQuad quad = {{&lanes[0], &lanes[1], &lanes[2], &lanes[3]}};
						int baseX = x & ~1, baseY = y & ~1;
						for (int q = 0; q < 4; q++) {
							float qx = (float)(baseX + (q & 1)) + 0.5f, qy = (float)(baseY + (q >> 1)) + 0.5f;
							float qw0 = ((sx[2] - sx[1]) * (qy - sy[1]) - (sy[2] - sy[1]) * (qx - sx[1])) * invArea;
							float qw1 = ((sx[0] - sx[2]) * (qy - sy[2]) - (sy[0] - sy[2]) * (qx - sx[2])) * invArea;
							float qw2 = 1.0f - qw0 - qw1;
							float pq0 = qw0 * invW[0], pq1 = qw1 * invW[1], pq2 = qw2 * invW[2];
							float pqsum = pq0 + pq1 + pq2;
							if (pqsum == 0) {
								pq0 = pq1 = pq2 = 1.0f / 3.0f;
							} else {
								float invPQ = 1.0f / pqsum;
								pq0 *= invPQ;
								pq1 *= invPQ;
								pq2 *= invPQ;
							}
							memset(&lanes[q], 0, sizeof lanes[q]);
							lanes[q].vertex = false;
							lanes[q].constants = fragmentConstantsFixed;
							for (int i = 0; i < numVarying; i++) {
								for (int k = 0; k < 4; k++) {
									lanes[q].varying[i].v[k] = varying[0][i].v[k] * pq0 + varying[1][i].v[k] * pq1 + varying[2][i].v[k] * pq2;
								}
							}
							memcpy((void *)lanes[q].textures, (const void *)texArr, sizeof texArr);
							lanes[q].cubeFaces = hasCube ? cubeArr : NULL;
						}
						int lane = ((y & 1) << 1) | (x & 1);
						if (!agal_run(fragment, &lanes[lane], &quad, lane, -1, false)) {
							continue;
						}
						memcpy(laneColor, lanes[lane].output[0].v, sizeof laneColor);
						outColor = laneColor;
					}
					if (stencilEnabled) {
						stencilPixels[idx] = stencil_apply(stPass, stencilPixels[idx], stencilRef, stencilWriteMask);
					}
					if (depthPixels != NULL && depthMask) {
						depthPixels[idx] = float_to_bits(z);
					}
					if (colorMask == 0) {
						continue;
					}
					uint32_t *pixel = &pixels[idx];
					if (opaqueFast) {
						float src[4] = {outColor[0], outColor[1], outColor[2], target->transparent ? outColor[3] : 1.0f};
						*pixel = pack_argb(src);
						continue;
					}
					float dst[4], src[4], sf[4], df[4];
					unpack_argb(*pixel, dst);
					if (!target->transparent) {
						dst[3] = 1.0f;
					}
					for (int i = 0; i < 4; i++) {
						src[i] = outColor[i];
					}
					blend_factor(blendSource, src, dst, sf);
					blend_factor(blendDestination, src, dst, df);
					float out[4];
					for (int i = 0; i < 4; i++) {
						out[i] = src[i] * sf[i] + dst[i] * df[i];
					}
					if (!target->transparent) {
						out[3] = 1.0f;
					}
					if (colorMask == 15) {
						*pixel = pack_argb(out);
					} else {
						*pixel = pack_argb_masked(out, *pixel, colorMask);
					}
				}
			}
		}
	}
#ifndef __3DS__
	if (traced) {
		char mean[32];
		s3d_mean(mean, sizeof mean, pixels, width * height);
		fprintf(stderr, "  target after it: mean %s\n", mean);
	}
#endif
}

/* The old entry points: no stencil buffer, stencil test always/keep (all defaults). */
void Stage3DRender_drawTriangles(BitmapData *target, BitmapData *depthTarget,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures, As3List *cubeFaces,
	void *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight)
{
	s3d_render_draw(target, depthTarget, NULL, vertexProgram, fragmentProgram,
		attributeBuffers, attributeOffsets, attributeFormats, attributeStrides,
		vertexConstants, fragmentConstants, textures, cubeFaces,
		indices, firstIndex, triangleCount,
		blendSource, blendDestination, cullFace,
		depthMask, depthCompare, colorMask,
		scissorX, scissorY, scissorWidth, scissorHeight,
		AGAL_CMP_ALWAYS, AGAL_STENCIL_KEEP, AGAL_STENCIL_KEEP, AGAL_STENCIL_KEEP,
		AGAL_CMP_ALWAYS, AGAL_STENCIL_KEEP, AGAL_STENCIL_KEEP, AGAL_STENCIL_KEEP,
		0, 255, 255, true);
}

void Stage3DRender_drawTrianglesStencil(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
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
	s3d_render_draw(target, depthTarget, stencilTarget, vertexProgram, fragmentProgram,
		attributeBuffers, attributeOffsets, attributeFormats, attributeStrides,
		vertexConstants, fragmentConstants, textures, cubeFaces,
		indices, firstIndex, triangleCount,
		blendSource, blendDestination, cullFace,
		depthMask, depthCompare, colorMask,
		scissorX, scissorY, scissorWidth, scissorHeight,
		stencilFrontCompare, stencilFrontPass, stencilFrontDepthFail, stencilFrontStencilFail,
		stencilBackCompare, stencilBackPass, stencilBackDepthFail, stencilBackStencilFail,
		stencilRef, stencilReadMask, stencilWriteMask, true);
}

void Stage3DRender_drawTrianglesStencilSoftware(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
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
	s3d_render_draw(target, depthTarget, stencilTarget, vertexProgram, fragmentProgram,
		attributeBuffers, attributeOffsets, attributeFormats, attributeStrides,
		vertexConstants, fragmentConstants, textures, cubeFaces,
		indices, firstIndex, triangleCount,
		blendSource, blendDestination, cullFace,
		depthMask, depthCompare, colorMask,
		scissorX, scissorY, scissorWidth, scissorHeight,
		stencilFrontCompare, stencilFrontPass, stencilFrontDepthFail, stencilFrontStencilFail,
		stencilBackCompare, stencilBackPass, stencilBackDepthFail, stencilBackStencilFail,
		stencilRef, stencilReadMask, stencilWriteMask, false);
}
