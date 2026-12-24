/* AGAL -> PICA200 vertex shader instruction encoding.
 *
 * Grounded in 3dbrew's "GPU/Shader Instruction Set": format 1 (register
 * operations), format 1u (unary), the operand descriptor (destination mask,
 * source negation bits and component selectors) and the register numbering.
 * The PICA200's fragment stage is fixed-function, so only vertex programs
 * encode; a fragment AGAL program runs on the CPU reference.
 *
 * Pure C (stdint / stdbool) so the 3DS build (gpu.c) and a host self-check can
 * include it.  The AGAL opcode numbers are flash/stage3d.h's (AGAL_MOV = 0...).
 */
#ifndef FLASHPORTER_PICA_H
#define FLASHPORTER_PICA_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* PICA vertex shader registers (3dbrew "Registers"):
 *   DST: o0-o15 = 0x00-0x0F, r0-r15 = 0x10-0x1F
 *   SRC: v0-v15 = 0x00-0x0F, r0-r15 = 0x10-0x1F, c0-c95 = 0x20-0x7F */
#define PICA_SRC_VERTEX_ATTR(n) ((uint8_t)(n))             /* v<n> */
#define PICA_SRC_TEMP(n) ((uint8_t)(0x10 + (n)))            /* r<n> */
#define PICA_SRC_CONSTANT(n) ((uint8_t)(0x20 + (n)))        /* c<n> */
#define PICA_DST_OUTPUT(n) ((uint8_t)(n))                   /* o<n> */
#define PICA_DST_TEMP(n) ((uint8_t)(0x10 + (n)))            /* r<n> */

/* A component selector: component i of the source is `sel[i]` (0 x, 1 y,
 * 2 z, 3 w), at bits 6-7, 4-5, 2-3, 0-1 (3dbrew "Component selector"). */
#define PICA_SWIZZLE(x, y, z, w) ((uint8_t)(((x) << 6) | ((y) << 4) | ((z) << 2) | (w)))

/* One AGAL instruction, its registers already named as PICA ones. */
typedef struct {
	uint32_t agal;    /* the AGAL opcode number (stage3d.h) */
	uint8_t dst;      /* PICA destination register */
	uint8_t dstMask;  /* write mask: bit 3 x, 2 y, 1 z, 0 w */
	uint8_t src1;     /* PICA first source */
	uint8_t src1Swz;  /* PICA_SWIZZLE(...) */
	bool src1Neg;     /* negate the first source */
	uint8_t src2;     /* PICA second source (the binary opcodes) */
	uint8_t src2Swz;
	bool src2Neg;
	uint8_t idx;      /* PICA address register index for SRC1: 0=none, 1=a0.x, 2=a0.y, 3=aL */
} PicaOp;

#define PICA_AGAL_MOVA 0x90u

/* The opcode word and the operand descriptor (3dbrew formats 1 / 1u; the
 * opcode word's DESC field is the descriptor's id in the table, the caller
 * assigns it).  False: no single PICA instruction for that AGAL opcode (a
 * sequence, or the CPU reference). */
static inline bool Pica_encode(const PicaOp *op, uint32_t descId, uint32_t *word, uint32_t *descriptor)
{
	uint32_t opcode;
	int format; /* 1: two sources; 0: unary */
	bool negate1 = op->src1Neg, negate2 = op->src2Neg;
	switch (op->agal) {
	case 0:  opcode = 0x13; format = 0; break; /* mov -> MOV */
	case 1:  opcode = 0x00; format = 1; break; /* add -> ADD */
	case 2:  opcode = 0x00; format = 1; negate2 = !negate2; break; /* sub -> ADD with SRC2 negated */
	case 3:  opcode = 0x08; format = 1; break; /* mul -> MUL */
	case 5:  opcode = 0x0E; format = 0; break; /* rcp -> RCP */
	case 6:  opcode = 0x0D; format = 1; break; /* min -> MIN */
	case 7:  opcode = 0x0C; format = 1; break; /* max -> MAX */
	case 10: opcode = 0x0F; format = 0; break; /* rsq -> RSQ */
	case 12: opcode = 0x06; format = 0; break; /* log -> LG2 */
	case 13: opcode = 0x05; format = 0; break; /* exp -> EX2 */
	case 18: opcode = 0x01; format = 1; break; /* dp3 -> DP3 */
	case 19: opcode = 0x02; format = 1; break; /* dp4 -> DP4 */
	case 21: opcode = 0x13; format = 0; negate1 = !negate1; break; /* neg -> MOV with SRC1 negated */
	case 41: opcode = 0x09; format = 1; break; /* sge -> SGE */
	case 42: opcode = 0x0A; format = 1; break; /* slt -> SLT */
	case 46: opcode = 0x0B; format = 0; break; /* flr -> FLR (PICA internal helper, verified with picasso) */
	case PICA_AGAL_MOVA: opcode = 0x12; format = 0; break; /* mova -> MOVA (sets a0.x/a0.y; never emit two consecutively) */
	default: return false;
	}
	/* the operand descriptor: mask, selectors and negation bits (unary format 1u leaves src2 bits 0, matching picasso) */
	*descriptor = (uint32_t)(op->dstMask & 0xF) |
		(negate1 ? 1u << 4 : 0) | ((uint32_t)op->src1Swz << 5) |
		(format == 1 ? ((negate2 ? 1u << 13 : 0) | ((uint32_t)op->src2Swz << 14)) : 0);
	if (format == 1 && op->src2 >= 0x20) {
		return false; /* SRC2 is 5 bits: a temporary or input register, never a constant (a commutative op can swap) */
	}
	uint32_t w = (descId & 0x7F) | (opcode << 26) | ((uint32_t)(op->dst & 0x1F) << 21);
	if (format == 1) {
		w |= (uint32_t)(op->src1 & 0x7F) << 12; /* SRC1: 7 bits at 0xC */
		w |= (uint32_t)(op->src2 & 0x1F) << 7;  /* SRC2: 5 bits at 0x7 */
		w |= (uint32_t)(op->idx & 3u) << 19;    /* IDX: 2 bits at 0x13 (a0.x=1, a0.y=2, aL=3) */
	} else {
		w |= (uint32_t)(op->src1 & 0x7F) << 12; /* 1u: SRC1 is the 7-bit field */
		w |= (uint32_t)(op->idx & 3u) << 19;    /* IDX: 2 bits at 0x13 */
	}
	*word = w;
	return true;
}

/* One vertex shader program: its instruction words and the operand descriptor
 * table they index (the DESC field is a descriptor's word offset). */
#define PICA_MAX_CODE 384
#define PICA_MAX_DESC 128

typedef struct {
	uint32_t code[PICA_MAX_CODE];
	uint32_t desc[PICA_MAX_DESC];
	int codeCount, descCount;
	/* the open if blocks: the instruction to patch when els / eif comes, and
	   whether it is the els's own jump (to the eif) or the if's (to els/eif) */
	struct { int at; bool else_part; } branch[16];
	int branchCount;
} PicaProgram;

static inline void Pica_programInit(PicaProgram *p)
{
	p->codeCount = 0;
	p->descCount = 0;
	p->branchCount = 0;
}

/* Encodes one AGAL instruction into the program: the descriptor goes into the
 * table (shared when the same one is there) and its id into the instruction's
 * DESC field.  False: no direct PICA instruction (the CPU reference draws it),
 * or the program is full. */
static inline bool Pica_programAdd(PicaProgram *p, const PicaOp *op)
{
	uint32_t word, desc;
	if (p->codeCount >= PICA_MAX_CODE || !Pica_encode(op, 0, &word, &desc)) {
		return false;
	}
	int id = -1; /* the DESC field is the descriptor index (verified with picasso: 0, 1, 2...) */
	for (int i = 0; i < p->descCount; i++) {
		if (p->desc[i] == desc) {
			id = i;
			break;
		}
	}
	if (id < 0) {
		if (p->descCount >= PICA_MAX_DESC) {
			return false;
		}
		id = p->descCount;
		p->desc[p->descCount++] = desc;
	}
	Pica_encode(op, (uint32_t)id, &word, &desc);
	p->code[p->codeCount++] = word;
	return true;
}

/* Appends the PICA END instruction (0x88000000, verified with picasso). */
static inline bool Pica_programEnd(PicaProgram *p)
{
	if (p->codeCount >= PICA_MAX_CODE) {
		return false;
	}
	p->code[p->codeCount++] = 0x88000000u;
	return true;
}

/* ---- the branches (PICA format 2: 8 bits NUM, 12 DST, 2 CONDOP, REFY, REFX, 6 opcode) ---- */

#define PICA_OP_JMPC 0x2Cu

/* appends a JMPC word (target patched later) and returns its index */
static inline int pica_jmpc(PicaProgram *p, bool refx)
{
	if (p->codeCount >= PICA_MAX_CODE) {
		return -1;
	}
	/* CONDOP 2 = the X reference only; REFX 1: jump when cmp.x is 1 */
	p->code[p->codeCount] = (2u << 22) | (refx ? 1u << 25 : 0) | (PICA_OP_JMPC << 26);
	return p->codeCount++;
}

/* sets a JMPC's DST (the target instruction, in words) */
static inline void pica_patch(PicaProgram *p, int at, int target)
{
	if (at >= 0 && at < p->codeCount) {
		p->code[at] = (p->code[at] & ~(0xFFFu << 10)) | ((uint32_t)target << 10);
	}
}

/* if (src1 <op> src2): CMP (the x and y operators), then JMPC to the else or
 * the end. op: 0 eq, 1 ne, 2 lt, 3 le, 4 gt, 5 ge (PICA's CMPX/CMPY numbers). */
static inline bool Pica_programIf(PicaProgram *p, int op, uint8_t src1, uint8_t src2,
	uint8_t swz1, uint8_t swz2)
{
	if (p->codeCount + 2 > PICA_MAX_CODE || p->branchCount >= 16 || op < 0 || op > 5 || src2 >= 0x20) {
		return false;
	}
	uint32_t desc = 0xFu | ((uint32_t)swz1 << 5) | ((uint32_t)swz2 << 14);
	int id = -1;
	for (int i = 0; i < p->descCount; i++) {
		if (p->desc[i] == desc) {
			id = i;
			break;
		}
	}
	if (id < 0) {
		if (p->descCount >= PICA_MAX_DESC) {
			return false;
		}
		id = p->descCount;
		p->desc[p->descCount++] = desc;
	}
	/* format 1c: DESC (word offset in the operand descriptor table),
	   SRC2, SRC1, IDX, 3 CMPY, 3 CMPX, 5 opcode (CMP is 0x2E and 0x2F of six bits: the lowest is CMPX's) */
	p->code[p->codeCount++] = (uint32_t)id | ((uint32_t)(src2 & 0x1F) << 7) | ((uint32_t)(src1 & 0x7F) << 12) |
		((uint32_t)op << 21) | ((uint32_t)op << 24) | (0x17u << 27);
	int jump = pica_jmpc(p, false); /* REFX 0: jump to the else part when the comparison is false */
	if (jump < 0) {
		return false;
	}
	p->branch[p->branchCount].at = jump;
	p->branch[p->branchCount].else_part = false;
	p->branchCount++;
	return true;
}

/* els: the if's jump comes here; a jump of its own goes past the else part */
static inline bool Pica_programEls(PicaProgram *p)
{
	if (p->branchCount < 1 || p->branch[p->branchCount - 1].else_part) {
		return false;
	}
	/* the if's jump lands on the else's own JMPC (with cmp.x 0 it falls through to the else part) */
	pica_patch(p, p->branch[p->branchCount - 1].at, p->codeCount);
	int jump = pica_jmpc(p, true); /* cmp.x is 1 here: the then part ran */
	if (jump < 0) {
		return false;
	}
	/* the else's jump takes the if's place on the stack, so eif closes both. Pushing a second entry
	   left the if open: the next eif moved its jump again */
	p->branch[p->branchCount - 1].at = jump;
	p->branch[p->branchCount - 1].else_part = true;
	return true;
}

/* eif: the open jump lands here */
static inline bool Pica_programEif(PicaProgram *p)
{
	if (p->branchCount < 1) {
		return false;
	}
	p->branchCount--;
	pica_patch(p, p->branch[p->branchCount].at, p->codeCount);
	return true;
}

/* The DVLE's tables: a uniform (AGAL name -> PICA constant register) and an
 * output (PICA output register + mask -> a semantic: 0 position, 2 color,
 * 3 texcoord0, 4 texcoord0 w, 5 texcoord1, 6 texcoord2, 8 view). */
typedef struct { const char *name; uint8_t reg; } PicaUniform;
typedef struct { uint8_t type; uint8_t reg; uint8_t mask; } PicaOutput;
#define PICA_MAX_UNIFORMS 16
#define PICA_MAX_OUTPUTS 8

/* The whole shader: the program and its tables. */
typedef struct {
	PicaProgram program;
	PicaUniform uniforms[PICA_MAX_UNIFORMS];
	int uniformCount;
	PicaOutput outputs[PICA_MAX_OUTPUTS];
	int outputCount;
	uint16_t inputMask;
} PicaShader;

static inline void Pica_shaderInit(PicaShader *s)
{
	Pica_programInit(&s->program);
	s->uniformCount = 0;
	s->outputCount = 0;
	s->inputMask = 0;
}

/* The shader binary (DVLB) in libctru's layout (source/gpu/shbin.c): header
 * [magic, entry count, entry offsets...], the DVLP [code offset, code size,
 * descriptor offset, descriptor count], the code words and descriptor pairs,
 * then the DVLE: its header, the uniform table (a symbol offset per entry), the
 * symbol table (the names) and the output table.  Returns the size in bytes, 0
 * when `size` is too small. */
static inline uint32_t pica_write(const PicaProgram *p, const PicaUniform *uniforms, int uniformCount,
	const PicaOutput *outputs, int outputCount, uint16_t inputMask, void *out, uint32_t size)
{
	uint32_t symbolBytes = 0;
	for (int i = 0; i < uniformCount; i++) {
		symbolBytes += (uint32_t)strlen(uniforms[i].name) + 1;
	}
	symbolBytes = (symbolBytes + 3) & ~3u;
	uint32_t dvleWords = 16 + (uint32_t)uniformCount * 2 + symbolBytes / 4 + (uint32_t)outputCount * 2;
	uint32_t words = 13 + (uint32_t)p->codeCount + (uint32_t)p->descCount * 2 + dvleWords;
	if (out == NULL || size < words * 4) {
		return 0;
	}
	uint32_t *w = out;
	memset(w, 0, (size_t)words * 4);
	w[0] = 0x424C5644u; /* "DVLB" */
	w[1] = 1;           /* one entry */
	uint32_t dvlp = 3, codeAt = 13;
	uint32_t descAt = codeAt + (uint32_t)p->codeCount;
	uint32_t dvleAt = descAt + (uint32_t)p->descCount * 2;
	w[2] = dvleAt * 4; /* the DVLE's offset, bytes from the start */
	uint32_t *d = &w[dvlp];
	d[0] = 0x504C5644u; /* "DVLP" */
	d[1] = 0;
	d[2] = (codeAt - dvlp) * 4; /* code offset, bytes from DVLP (0x28, matching picasso) */
	d[3] = (uint32_t)p->codeCount; /* code size in words: libctru's shaderProgramUse uploads this many words */
	d[4] = (descAt - dvlp) * 4; /* operand descriptor offset */
	d[5] = (uint32_t)p->descCount;
	d[6] = (dvleAt - dvlp) * 4; /* symOffset (matches picasso) */
	for (int i = 0; i < p->codeCount; i++) {
		w[codeAt + i] = p->code[i];
	}
	for (int i = 0; i < p->descCount; i++) {
		w[descAt + i * 2] = p->desc[i]; /* a descriptor pair: the descriptor, then 0 */
	}
	uint32_t *e = &w[dvleAt];
	uint32_t outmapMask = 0;
	for (int i = 0; i < outputCount; i++) {
		outmapMask |= 1u << outputs[i].reg;
	}
	e[0] = 0x454C5644u;           /* "DVLE" */
	e[1] = 0x00001002u;           /* vertex shader entry (bits 16-23 = 0), no merged outmaps */
	e[2] = 0;                     /* mainOffset */
	e[3] = (uint32_t)p->codeCount; /* endmainOffset */
	e[4] = (outmapMask << 16) | (uint32_t)(inputMask != 0 ? inputMask : 0xFFFFu); /* outmapMask + inputMask (matches picasso) */
	/* the tables, in words from the DVLE start: const (none), uniform, symbols, output */
	uint32_t uniformAt = 16;
	uint32_t symbolAt = uniformAt + (uint32_t)uniformCount * 2;
	uint32_t outputAt = symbolAt + symbolBytes / 4;
	e[6] = 16 * 4;
	e[7] = 0;
	e[8] = outputAt * 4;          /* labelTableOffset (matches picasso) */
	e[9] = 0;
	e[12] = uniformAt * 4;
	e[13] = (uint32_t)uniformCount;
	e[14] = symbolAt * 4;
	e[15] = symbolBytes;
	e[10] = outputAt * 4;
	e[11] = (uint32_t)outputCount;
	uint32_t symbolOffset = 0;
	char *symbols = (char *)&e[symbolAt];
	for (int i = 0; i < uniformCount; i++) {
		/* DVLE_uniformEntry_s: symbol offset, start register (+0x10 as libctru reads it), end */
		uint32_t *u = &e[uniformAt + i * 2];
		u[0] = symbolOffset;
		u[1] = (uint32_t)(uniforms[i].reg + 0x10) | ((uint32_t)(uniforms[i].reg + 0x10) << 16);
		size_t n = strlen(uniforms[i].name) + 1;
		memcpy(symbols + symbolOffset, uniforms[i].name, n);
		symbolOffset += (uint32_t)n;
	}
	for (int i = 0; i < outputCount; i++) {
		/* DVLE_outEntry_s: type, register id, mask, 3 unknown bytes */
		uint32_t *o = &e[outputAt + i * 2];
		o[0] = outputs[i].type | ((uint32_t)outputs[i].reg << 16);
		o[1] = outputs[i].mask;
	}
	return words * 4;
}

static inline uint32_t Pica_writeDvlb(const PicaProgram *p, void *out, uint32_t size)
{
	return pica_write(p, NULL, 0, NULL, 0, 0xFFFFu, out, size);
}

static inline uint32_t Pica_writeShader(const PicaShader *s, void *out, uint32_t size)
{
	return pica_write(&s->program, s->uniforms, s->uniformCount, s->outputs, s->outputCount, s->inputMask, out, size);
}

/* The encoder's own checks against the documented layouts (a few hand-decoded
 * instructions): 0 = every one right. */
static inline int Pica_selfCheck(void)
{
	int failures = 0;
	uint32_t word, desc;
	/* mov r0, v0: MOV (0x13, 1u), .xyzw, DST r0 = 0x10, SRC1 v0 = 0 */
	PicaOp mov = {0, PICA_DST_TEMP(0), 0xF, PICA_SRC_VERTEX_ATTR(0), PICA_SWIZZLE(0, 1, 2, 3), false, 0, 0, false};
	if (!Pica_encode(&mov, 0, &word, &desc) || word != 0x4E000000u || desc != 0x0000036Fu) {
		failures++;
	}
	/* add r1, r2, r3: ADD (0x00, 1), DST r1 = 0x11, SRC1 r2 = 0x12, SRC2 r3 = 0x13 */
	PicaOp add = {1, PICA_DST_TEMP(1), 0xF, PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 1, 2, 3), false,
		PICA_SRC_TEMP(3), PICA_SWIZZLE(0, 1, 2, 3), false};
	if (!Pica_encode(&add, 0, &word, &desc) || word != 0x02212980u || desc != 0x0006C36Fu) {
		failures++;
	}
	/* mul o0, c0, r0: MUL (0x08, 1), DST o0 = 0, SRC1 c0 = 0x20, SRC2 r0 = 0x10 */
	PicaOp mul = {3, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_CONSTANT(0), PICA_SWIZZLE(0, 1, 2, 3), false,
		PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 1, 2, 3), false};
	if (!Pica_encode(&mul, 0, &word, &desc) || word != 0x20020800u || desc != 0x0006C36Fu) {
		failures++;
	}
	/* the same with the constant in SRC2: not encodable (SRC2 is 5 bits) */
	PicaOp bad = {3, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 1, 2, 3), false,
		PICA_SRC_CONSTANT(0), PICA_SWIZZLE(0, 1, 2, 3), false};
	if (Pica_encode(&bad, 0, &word, &desc)) {
		failures++;
	}
	/* sub r0.xy, r1, r2: ADD with SRC2 negated, mask xy = 0x3 */
	PicaOp sub = {2, PICA_DST_TEMP(0), 0x3, PICA_SRC_TEMP(1), PICA_SWIZZLE(0, 1, 2, 3), false,
		PICA_SRC_TEMP(2), PICA_SWIZZLE(0, 1, 2, 3), false};
	if (!Pica_encode(&sub, 0, &word, &desc) || (desc & (1u << 13)) == 0 || (desc & 0xF) != 0x3) {
		failures++;
	}
	/* an opcode with no single PICA instruction */
	PicaOp frc = {8, PICA_DST_TEMP(0), 0xF, PICA_SRC_TEMP(0), PICA_SWIZZLE(0, 1, 2, 3), false, 0, 0, false};
	if (Pica_encode(&frc, 0, &word, &desc)) {
		failures++;
	}
	/* a program: one descriptor shared by two equal instructions, then a new one */
	PicaProgram prog;
	Pica_programInit(&prog);
	PicaOp mov2 = mov;
	PicaOp addop = add;
	if (!Pica_programAdd(&prog, &mov) || !Pica_programAdd(&prog, &mov2) || !Pica_programAdd(&prog, &addop)) {
		failures++;
	} else if (prog.codeCount != 3 || prog.descCount != 2 ||
	           (prog.code[0] & 0x7F) != 0 || (prog.code[1] & 0x7F) != 0 || (prog.code[2] & 0x7F) != 1 ||
	           prog.desc[0] != 0x0000036Fu || prog.desc[1] != 0x0006C36Fu) {
		failures++;
	}
	if (Pica_programAdd(&prog, &frc)) {
		failures++; /* not encodable: nothing added */
	}
	/* the DVLB round trip: write the program and read it as libctru's shbin.c does */
	uint32_t shbin[128];
	uint32_t bytes = Pica_writeDvlb(&prog, shbin, sizeof shbin);
	const uint32_t *dvlp = &shbin[2 + shbin[1]];
	const uint32_t *code = &dvlp[dvlp[2] / 4];
	const uint32_t *descs = &dvlp[dvlp[4] / 4];
	const uint32_t *dvle = (const uint32_t *)((const char *)shbin + shbin[2]);
	if (bytes == 0 || dvlp[3] != (uint32_t)prog.codeCount || /* words, as libctru reads it */ dvlp[5] != (uint32_t)prog.descCount ||
	    code[0] != prog.code[0] || code[1] != prog.code[1] || code[2] != prog.code[2] ||
	    descs[0] != prog.desc[0] || descs[2] != prog.desc[1] ||
	    dvle[2] != 0 || dvle[3] != (uint32_t)prog.codeCount ||
	    Pica_writeDvlb(&prog, shbin, 8) != 0) {
		failures++;
	}
	/* if / els / eif: CMP, JMPC to the els, mov, JMPC to the end, mov */
	Pica_programInit(&prog);
	if (!Pica_programIf(&prog, 0, PICA_SRC_TEMP(0), PICA_SRC_TEMP(1), 0x1B, 0x1B) ||
	    !Pica_programAdd(&prog, &mov) || !Pica_programEls(&prog) ||
	    !Pica_programAdd(&prog, &addop) || !Pica_programEif(&prog)) {
		failures++;
	} else if (prog.codeCount != 5 || prog.branchCount != 0 || /* eif closed the if and the els */
	           (prog.code[0] >> 27) != 0x17u ||                    /* CMP */
	           ((prog.code[1] >> 10) & 0xFFF) != 3 ||              /* if's JMPC -> els */
	           (prog.code[1] >> 26) != PICA_OP_JMPC ||
	           ((prog.code[3] >> 10) & 0xFFF) != 5) {              /* els's JMPC -> end */
		failures++;
	}
	/* the DVLE tables: a uniform name -> register and an output semantic survive the write */
	PicaShader shader;
	Pica_shaderInit(&shader);
	Pica_programAdd(&shader.program, &mov);
	shader.uniforms[shader.uniformCount].name = "viewProj";
	shader.uniforms[shader.uniformCount].reg = 0;
	shader.uniformCount++;
	shader.outputs[shader.outputCount].type = 0; /* position */
	shader.outputs[shader.outputCount].reg = 0;
	shader.outputs[shader.outputCount].mask = 0xF;
	shader.outputCount++;
	if (Pica_writeShader(&shader, shbin, sizeof shbin) == 0) {
		failures++;
	} else {
		const uint32_t *entry = (const uint32_t *)((const char *)shbin + shbin[2]);
		const uint32_t *uni = (const uint32_t *)((const char *)entry + entry[12]);
		const char *symbols = (const char *)entry + entry[14];
		const uint32_t *outp = (const uint32_t *)((const char *)entry + entry[10]);
		if (entry[13] != 1 || entry[11] != 1 || uni[0] != 0 || (uni[1] & 0xFFFF) != 0x10 ||
		    strcmp(symbols, "viewProj") != 0 || outp[0] != 0 || (outp[1] & 0xF) != 0xF) {
			failures++;
		}
	}
	return failures;
}

#endif
