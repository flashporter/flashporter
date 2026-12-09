/* Stage3D software reference: the AGAL interpreter and the triangle rasterizer behind the AS3
 * classes of tools/as2c/lib/flash/display3D (Stage3D, Context3D, Program3D...). The AS3 side keeps
 * the whole context state in its own objects; a function here works for one draw call and keeps
 * nothing: no pointer to a collected block is held between two calls.
 *
 * The programs are the bytecode AGALMiniAssembler makes at run time (header 0xA0/0xA1, 24 to 32
 * bytes an instruction), never GLSL. Every AGAL v1/v2 opcode of the assembler is executed:
 * mov, add, sub, mul, div, rcp, min, max, frc, sqt, rsq, pow, log, exp, nrm, sin, cos, crs,
 * dp3, dp4, abs, neg, sat, m33, m44, m34, ddx, ddy, ife/ine/ifg/ifl/els/eif, kil, tex, sge,
 * slt, sgn, seq and sne; an opcode it does not know is logged once and skipped.
 */
#ifndef FLASHPORTER_STAGE3D_H
#define FLASHPORTER_STAGE3D_H
#include "flash.h"

/* The AGAL opcode numbers (AGALMiniAssembler's OPMAP): the CPU executor
 * (stage3d_render.c) and a platform's shader mapping (the PICA plan,
 * platform/3ds/gpu.c) read the same ones. */
enum {
	AGAL_MOV = 0, AGAL_ADD, AGAL_SUB, AGAL_MUL, AGAL_DIV, AGAL_RCP, AGAL_MIN, AGAL_MAX, AGAL_FRC,
	AGAL_SQT, AGAL_RSQ, AGAL_POW, AGAL_LOG, AGAL_EXP, AGAL_NRM, AGAL_SIN, AGAL_COS, AGAL_CRS,
	AGAL_DP3, AGAL_DP4, AGAL_ABS, AGAL_NEG, AGAL_SAT, AGAL_M33, AGAL_M44, AGAL_M34,
	AGAL_DDX, AGAL_DDY, AGAL_IFE, AGAL_INE, AGAL_IFG, AGAL_IFL, AGAL_ELS, AGAL_EIF,
	AGAL_KIL = 39, AGAL_TEX = 40, AGAL_SGE, AGAL_SLT, AGAL_SGN, AGAL_SEQ, AGAL_SNE
};

/* Context3D.clear: the whole target a colour (components 0..1), as Flash does for an opaque buffer */
void Stage3DRender_clear(BitmapData *target, Number red, Number green, Number blue, Number alpha);

/* register types of a decoded AGAL register (AGALMiniAssembler's REGMAP) */
enum { AGAL_REG_ATTRIBUTE, AGAL_REG_CONSTANT, AGAL_REG_TEMP, AGAL_REG_OUTPUT, AGAL_REG_VARYING,
	AGAL_REG_SAMPLER, AGAL_REG_DEPTH };

/* one decoded AGAL instruction, as a platform's PICA writer reads it */
typedef struct {
	uint32_t opcode;  /* the AGAL opcode number (the enum above) */
	uint8_t dstType, dstIndex, dstMask;   /* dstMask: bit i = component i */
	uint8_t srcType[2], srcIndex[2], srcSwizzle[2]; /* swizzle: component i at bits 2i */
	bool srcNegate[2];
} Stage3DAgalInstr;

/* The platform's AGAL -> PICA writer (platform/3ds/gpu.c): a vertex program is
 * handed over instruction by instruction between a begin and an end (where the
 * shader binary is written and reported).  NULL: no PICA path. */
extern void (*Stage3D_picaBeginHook)(void);
extern void (*Stage3D_picaInstrHook)(const Stage3DAgalInstr *instr);
extern void (*Stage3D_picaEndHook)(void);

/* Context3D.present: the platform composites the back buffer into the stage picture at (x, y), the
 * Stage3D's place (Flash draws the 3D content behind the display list).  NULL: no stage (the
 * picture is read back with drawToBitmapData only). */
extern void (*Stage3D_presentHook)(BitmapData *backBuffer, Number x, Number y);
void Stage3DRender_present(BitmapData *backBuffer, Number x, Number y);

/* Context3D.drawTriangles: the index buffer's triangles (firstIndex, triangleCount; -1 = to its end)
 * drawn into target with the AGAL programs:
 *   attributeBuffers/Offsets/Formats/Strides  the va registers (a Vector.<Number> each, or null)
 *   vertexConstants/fragmentConstants         the vc / fc registers, 4 numbers a register
 *   textures                                 the fs samplers (a BitmapData each, or null)
 *   blendSource/blendDestination             Context3DBlendFactor as the AS3 side numbers them
 *   cullFace                                 0 none, 1 front, 2 back, 3 front and back
 *   scissorX/Y/Width/Height                   the scissor rectangle, Width < 0 = none
 */
void Stage3DRender_drawTriangles(BitmapData *target,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures,
	As3List *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight);

#endif
