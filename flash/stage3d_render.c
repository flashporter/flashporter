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

typedef struct AgalProgram {
	AgalInstr *code;
	int count;
} AgalProgram;

typedef struct AgalRegisters {
	bool vertex;
	AgalValue input[AGAL_MAX_SLOTS];  /* va (vertex) */
	AgalValue *constants;             /* vc (vertex) or fc (fragment), 4 numbers a register */
	AgalValue temps[AGAL_MAX_SLOTS];   /* vt / ft */
	AgalValue output[AGAL_MAX_SLOTS];  /* vo / fo (output[0] = op / oc) */
	AgalValue varying[AGAL_MAX_SLOTS]; /* vi: written by the vertex program, read by the fragment one */
	const BitmapData *textures[AGAL_MAX_SLOTS];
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

static AgalProgram agal_decode(As3Bytes *bytes)
{
	AgalProgram p = {NULL, 0};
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
	return p;
}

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
	int32_t index = op->index;
	if (op->relative) {
		AgalValue *rel = agal_reg(r, op->relRegType, 0);
		if (rel != NULL) {
			index += (int32_t)rel->v[op->relComponent & 3] + op->relOffset;
		}
	}
	return index;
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

static void agal_texel(const BitmapData *texture, int x, int y, bool wrapU, bool wrapV, float out[4])
{
	if (wrapU) {
		x %= texture->width;
		if (x < 0) {
			x += texture->width;
		}
	} else {
		if (x < 0) {
			x = 0;
		}
		if (x >= texture->width) {
			x = texture->width - 1;
		}
	}
	if (wrapV) {
		y %= texture->height;
		if (y < 0) {
			y += texture->height;
		}
	} else {
		if (y < 0) {
			y = 0;
		}
		if (y >= texture->height) {
			y = texture->height - 1;
		}
	}
	uint32_t argb = texture->pixels[y * texture->width + x];
	out[0] = (float)((argb >> 16) & 255u) / 255.0f;
	out[1] = (float)((argb >> 8) & 255u) / 255.0f;
	out[2] = (float)(argb & 255u) / 255.0f;
	out[3] = (float)((argb >> 24) & 255u) / 255.0f;
}

static void agal_sample(const BitmapData *texture, float u, float v, uint32_t flags, float out[4])
{
	out[0] = out[1] = out[2] = out[3] = 0;
	if (texture == NULL || texture->pixels == NULL || texture->width < 1 || texture->height < 1) {
		return;
	}
	/* repeat mode: 0 clamp, 1 repeat both, 2 clamp u / repeat v, 3 repeat u / clamp v */
	uint32_t repeatMode = (flags >> 20) & 3u;
	bool wrapU = repeatMode == 1 || repeatMode == 3;
	bool wrapV = repeatMode == 1 || repeatMode == 2;
	bool linear = ((flags >> 28) & 0xFu) != 0; /* nearest is 0 */
	if (wrapU) {
		u -= floorf(u);
	} else {
		u = u < 0 ? 0 : u > 1 ? 1 : u;
	}
	if (wrapV) {
		v -= floorf(v);
	} else {
		v = v < 0 ? 0 : v > 1 ? 1 : v;
	}
	float x = u * texture->width - 0.5f, y = v * texture->height - 0.5f;
	if (!linear) {
		agal_texel(texture, (int)floorf(x + 0.5f), (int)floorf(y + 0.5f), wrapU, wrapV, out);
		return;
	}
	int x0 = (int)floorf(x), y0 = (int)floorf(y);
	float fx = x - x0, fy = y - y0;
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

/* one instruction; false = the fragment is discarded (kil) */
static bool agal_execOne(AgalRegisters *r, const AgalInstr *in)
{
	float a[4], b[4], d[4];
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
			switch (in->opcode) {
			case AGAL_ADD: d[i] = a[i] + b[i]; break;
			case AGAL_SUB: d[i] = a[i] - b[i]; break;
			case AGAL_MUL: d[i] = a[i] * b[i]; break;
			case AGAL_DIV: d[i] = a[i] / b[i]; break;
			case AGAL_MIN: d[i] = a[i] < b[i] ? a[i] : b[i]; break;
			case AGAL_POW: d[i] = powf(a[i], b[i]); break;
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
			switch (in->opcode) {
			case AGAL_FRC: d[i] = a[i] - floorf(a[i]); break;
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
		float len = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
		for (int i = 0; i < 4; i++) {
			d[i] = i < 3 ? (len == 0 ? a[i] : a[i] / len) : a[i];
		}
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
		const BitmapData *texture = sampler >= 0 && sampler < AGAL_MAX_SLOTS ? r->textures[sampler] : NULL;
		agal_sample(texture, a[0], a[1], in->source[1].samplerFlags, d);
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

static void stage3d_constants(AgalValue constants[AGAL_MAX_CONSTANTS], As3List *source)
{
	for (int i = 0; i < AGAL_MAX_CONSTANTS; i++) {
		for (int k = 0; k < 4; k++) {
			int at = i * 4 + k;
			constants[i].v[k] = source != NULL && at < (int32_t)source->length ? (float)any_to_num(List_get(source, at)) : 0;
		}
	}
}

static void stage3d_attribute(AgalRegisters *r, As3List *buffers, As3List *offsets, As3List *formats,
	As3List *strides, int vertex)
{
	for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
		/* an attribute that is not set: (0, 0, 0, 1), and the components its format leaves out keep it */
		for (int k = 0; k < 4; k++) {
			r->input[i].v[k] = k == 3 ? 1 : 0;
		}
		As3List *buffer = any_to_obj(List_get(buffers, i));
		if (buffer == NULL) {
			continue;
		}
		int components = (int)any_to_num(List_get(formats, i));
		int offset = (int)any_to_num(List_get(offsets, i));
		int stride = (int)any_to_num(List_get(strides, i));
		components = components < 1 ? 1 : components > 4 ? 4 : components;
		for (int k = 0; k < components; k++) {
			int32_t at = vertex * stride + offset + k;
			if (at >= 0 && at < (int32_t)buffer->length) {
				r->input[i].v[k] = (float)any_to_num(List_get(buffer, at));
			}
		}
	}
}

static void unpack_argb(uint32_t argb, float out[4])
{
	out[0] = (float)((argb >> 16) & 255u) / 255.0f;
	out[1] = (float)((argb >> 8) & 255u) / 255.0f;
	out[2] = (float)(argb & 255u) / 255.0f;
	out[3] = (float)((argb >> 24) & 255u) / 255.0f;
}

static uint32_t pack_argb(const float c[4])
{
	uint32_t out[4];
	for (int i = 0; i < 4; i++) {
		float v = c[i] * 255.0f + 0.5f;
		v = v < 0 ? 0 : v > 255 ? 255 : v;
		out[i] = (uint32_t)v;
	}
	return (out[3] << 24) | (out[0] << 16) | (out[1] << 8) | out[2];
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

void (*Stage3D_presentHook)(BitmapData *backBuffer, Number x, Number y);

void Stage3DRender_present(BitmapData *backBuffer, Number x, Number y)
{
	if (backBuffer != NULL && Stage3D_presentHook != NULL) {
		Stage3D_presentHook(backBuffer, x, y);
	}
}

void Stage3DRender_clear(BitmapData *target, Number red, Number green, Number blue, Number alpha)
{
	if (target == NULL) {
		return;
	}
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(target);
	BITMAP_WRITTEN(target);
	float c[4] = {(float)red, (float)green, (float)blue, target->transparent ? (float)alpha : 1.0f};
	uint32_t argb = pack_argb(c);
	uint32_t *pixels = target->pixels;
	for (int i = 0; i < target->width * target->height; i++) {
		pixels[i] = argb;
	}
	target->solid = true;
	target->solidColor = argb;
}

void Stage3DRender_drawTriangles(BitmapData *target,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures,
	As3List *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight)
{
	if (target == NULL || vertexProgram == NULL || fragmentProgram == NULL || indices == NULL) {
		return;
	}
	AgalProgram vertex = agal_decode(vertexProgram);
	AgalProgram fragment = agal_decode(fragmentProgram);
	if (vertex.code == NULL || fragment.code == NULL) {
		free(vertex.code);
		free(fragment.code);
		return;
	}
	if (Stage3D_picaInstrHook != NULL) {
		/* the platform's AGAL -> PICA writer sees the vertex program */
		if (Stage3D_picaBeginHook != NULL) {
			Stage3D_picaBeginHook();
		}
		for (int i = 0; i < vertex.count; i++) {
			const AgalInstr *in = &vertex.code[i];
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
	uint32_t *pixels = target->pixels;
	int width = target->width, height = target->height;

	/* the texture pixels are read now: made plain, and their pending colour transform applied */
	for (int i = 0; textures != NULL && i < AGAL_MAX_SLOTS; i++) {
		BitmapData *texture = any_to_obj(List_get(textures, i));
		if (texture != NULL) {
			BITMAP_READ(texture);
			BITMAP_SETTLE(texture);
			BitmapData_pixelsNow(texture);
		}
	}

	AgalValue vertexConstantsFixed[AGAL_MAX_CONSTANTS], fragmentConstantsFixed[AGAL_MAX_CONSTANTS];
	stage3d_constants(vertexConstantsFixed, vertexConstants);
	stage3d_constants(fragmentConstantsFixed, fragmentConstants);

	int count = triangleCount < 0 ? ((int)indices->length - firstIndex) / 3 : triangleCount;
	for (int tri = 0; tri < count; tri++) {
		float vertexClip[3][4];
		AgalValue vertexVarying[3][AGAL_MAX_SLOTS];
		bool finite = true;
		int insideCount = 0;
		memset(vertexVarying, 0, sizeof vertexVarying);
		for (int v = 0; v < 3; v++) {
			int32_t at = firstIndex + tri * 3 + v;
			int vertexIndex = at >= 0 && at < (int32_t)indices->length ? (int)any_to_num(List_get(indices, at)) : 0;
			AgalRegisters regs;
			memset(&regs, 0, sizeof regs);
			regs.vertex = true;
			regs.constants = vertexConstantsFixed;
			stage3d_attribute(&regs, attributeBuffers, attributeOffsets, attributeFormats, attributeStrides, vertexIndex);
			agal_run(&vertex, &regs, NULL, 0, -1, false);
			for (int k = 0; k < 4; k++) {
				vertexClip[v][k] = regs.output[0].v[k];
			}
			memcpy(vertexVarying[v], regs.varying, sizeof vertexVarying[v]);
			if (!isfinite(vertexClip[v][0]) || !isfinite(vertexClip[v][1]) ||
				!isfinite(vertexClip[v][2]) || !isfinite(vertexClip[v][3])) {
				finite = false;
			}
			if (vertexClip[v][3] >= 1e-6f) {
				insideCount++;
			}
		}
		if (!finite || insideCount == 0) {
			continue;
		}
		/* clip against the near plane w = 1e-6 in homogeneous clip space: a triangle crossing it becomes one
		   triangle or a quad (the far/left/right sides are cut by the pixel bounds below) */
		float polyClip[4][4];
		AgalValue polyVarying[4][AGAL_MAX_SLOTS];
		int polyCount = 0;
		for (int v = 0; v < 3; v++) {
			int a = v, b = (v + 1) % 3;
			bool ina = vertexClip[a][3] >= 1e-6f, inb = vertexClip[b][3] >= 1e-6f;
			if (ina) {
				memcpy(polyClip[polyCount], vertexClip[a], sizeof polyClip[polyCount]);
				memcpy(polyVarying[polyCount], vertexVarying[a], sizeof polyVarying[polyCount]);
				polyCount++;
			}
			if (ina != inb) {
				float t = (1e-6f - vertexClip[a][3]) / (vertexClip[b][3] - vertexClip[a][3]);
				if (t < 0) {
					t = 0;
				}
				if (t > 1) {
					t = 1;
				}
				for (int k = 0; k < 4; k++) {
					polyClip[polyCount][k] = vertexClip[a][k] + t * (vertexClip[b][k] - vertexClip[a][k]);
				}
				for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
					for (int k = 0; k < 4; k++) {
						polyVarying[polyCount][i].v[k] = vertexVarying[a][i].v[k] + t * (vertexVarying[b][i].v[k] - vertexVarying[a][i].v[k]);
					}
				}
				polyCount++;
			}
		}
		int parts = polyCount == 3 ? 1 : polyCount == 4 ? 2 : 0;
		for (int part = 0; part < parts; part++) {
			float clip[3][4];
			AgalValue varying[3][AGAL_MAX_SLOTS];
			static const int corners[2][3] = {{0, 1, 2}, {0, 2, 3}};
			for (int v = 0; v < 3; v++) {
				int at = corners[part][v];
				memcpy(clip[v], polyClip[at], sizeof clip[v]);
				memcpy(varying[v], polyVarying[at], sizeof varying[v]);
			}
			float sx[3], sy[3], invW[3];
			for (int v = 0; v < 3; v++) {
				invW[v] = 1.0f / clip[v][3];
				float nx = clip[v][0] * invW[v], ny = clip[v][1] * invW[v];
				sx[v] = (nx * 0.5f + 0.5f) * (float)width;
				sy[v] = (0.5f - ny * 0.5f) * (float)height;
			}
			float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
			if (area == 0) {
				continue;
			}
			/* front faces are the clockwise ones in the screen's y-down coordinates (positive area) */
			if ((cullFace == 1 && area > 0) || (cullFace == 2 && area < 0) || cullFace == 3) {
				continue;
			}
			float invArea = 1.0f / area;
			float minX = sx[0] < sx[1] ? (sx[0] < sx[2] ? sx[0] : sx[2]) : (sx[1] < sx[2] ? sx[1] : sx[2]);
			float maxX = sx[0] > sx[1] ? (sx[0] > sx[2] ? sx[0] : sx[2]) : (sx[1] > sx[2] ? sx[1] : sx[2]);
			float minY = sy[0] < sy[1] ? (sy[0] < sy[2] ? sy[0] : sy[2]) : (sy[1] < sy[2] ? sy[1] : sy[2]);
			float maxY = sy[0] > sy[1] ? (sy[0] > sy[2] ? sy[0] : sy[2]) : (sy[1] > sy[2] ? sy[1] : sy[2]);
			if (!isfinite(minX) || !isfinite(maxX) || !isfinite(minY) || !isfinite(maxY)) {
				continue;
			}
			if (minX < -1.0f) {
				minX = -1.0f;
			}
			if (maxX > (float)width + 1.0f) {
				maxX = (float)width + 1.0f;
			}
			if (minY < -1.0f) {
				minY = -1.0f;
			}
			if (maxY > (float)height + 1.0f) {
				maxY = (float)height + 1.0f;
			}
			int x0 = (int)floorf(minX);
			int x1 = (int)ceilf(maxX);
			int y0 = (int)floorf(minY);
			int y1 = (int)ceilf(maxY);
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
			for (int y = y0; y < y1; y++) {
				for (int x = x0; x < x1; x++) {
					float px = (float)x + 0.5f, py = (float)y + 0.5f;
					float w0 = ((sx[2] - sx[1]) * (py - sy[1]) - (sy[2] - sy[1]) * (px - sx[1])) * invArea;
					float w1 = ((sx[0] - sx[2]) * (py - sy[2]) - (sy[0] - sy[2]) * (px - sx[2])) * invArea;
					float w2 = 1.0f - w0 - w1;
					if (w0 < 0 || w1 < 0 || w2 < 0) {
						continue;
					}
					if (w0 * invW[0] + w1 * invW[1] + w2 * invW[2] == 0) {
						continue; /* the perspective sum, as before the quad */
					}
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
						float q0 = qw0 * invW[0], q1 = qw1 * invW[1], q2 = qw2 * invW[2];
						float qsum = q0 + q1 + q2;
						if (qsum == 0) {
							q0 = q1 = q2 = 1.0f / 3.0f;
						} else {
							q0 /= qsum, q1 /= qsum, q2 /= qsum;
						}
						memset(&lanes[q], 0, sizeof lanes[q]);
						lanes[q].vertex = false;
						lanes[q].constants = fragmentConstantsFixed;
						for (int i = 0; i < AGAL_MAX_SLOTS; i++) {
							for (int k = 0; k < 4; k++) {
								lanes[q].varying[i].v[k] = varying[0][i].v[k] * q0 + varying[1][i].v[k] * q1 + varying[2][i].v[k] * q2;
							}
							lanes[q].textures[i] = textures != NULL ? any_to_obj(List_get(textures, i)) : NULL;
						}
					}
					int lane = ((y & 1) << 1) | (x & 1);
					if (!agal_run(&fragment, &lanes[lane], &quad, lane, -1, false)) {
						continue;
					}
					uint32_t *pixel = &pixels[y * width + x];
					float dst[4], src[4], sf[4], df[4];
					unpack_argb(*pixel, dst);
					if (!target->transparent) {
						dst[3] = 1.0f;
					}
					for (int i = 0; i < 4; i++) {
						src[i] = lanes[lane].output[0].v[i];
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
					*pixel = pack_argb(out);
				}
			}
		}
	}
	free(vertex.code);
	free(fragment.code);
}
