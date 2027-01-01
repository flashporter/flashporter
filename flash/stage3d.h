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

/* Context3DCompareMode numbers (the AS3 side maps the strings here) */
enum {
	AGAL_CMP_ALWAYS = 0, AGAL_CMP_NEVER, AGAL_CMP_LESS, AGAL_CMP_LESS_EQUAL,
	AGAL_CMP_EQUAL, AGAL_CMP_GREATER_EQUAL, AGAL_CMP_GREATER, AGAL_CMP_NOT_EQUAL
};

/* Context3DClearMask bits */
enum { AGAL_CLEAR_COLOR = 1, AGAL_CLEAR_DEPTH = 2, AGAL_CLEAR_STENCIL = 4 };

/* Context3DStencilAction numbers (the AS3 side maps the strings here) */
enum {
	AGAL_STENCIL_KEEP = 0, AGAL_STENCIL_ZERO, AGAL_STENCIL_SET, AGAL_STENCIL_INVERT,
	AGAL_STENCIL_INCREMENT_SATURATE, AGAL_STENCIL_DECREMENT_SATURATE,
	AGAL_STENCIL_INCREMENT_WRAP, AGAL_STENCIL_DECREMENT_WRAP
};

/* Context3D.clear: clears colour (components 0..1), depth and/or stencil target according to mask
 * (the old signature keeps its meaning: no stencil target, stencil value 0) */
void Stage3DRender_clear(BitmapData *target, BitmapData *depthTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, uint32_t mask);
/* Context3D.clear with the stencil value (0..255) and the stencil BitmapData (NULL on hardware) */
void Stage3DRender_clearStencil(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask);
/* Same without the hardware backend hooks: the secondary contexts' CPU fallback on the 3DS. */
void Stage3DRender_clearStencilSoftware(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask);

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

/* Optional hardware backend hooks (platform/3ds/stage3d_pica.inc). When non-NULL and returning true,
 * the CPU software rasterizer (stage3d_render.c) is skipped and the frame is rendered on the GPU. */
extern bool (*Stage3D_hwClearHook)(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
	Number red, Number green, Number blue, Number alpha, Number depth, Number stencil, uint32_t mask);
extern bool (*Stage3D_hwDrawHook)(BitmapData *target, BitmapData *depthTarget, BitmapData *stencilTarget,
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
extern bool (*Stage3D_hwHasBackBufferHook)(const BitmapData *backBuffer);
/* Optional hardware read-back for Context3D.drawToBitmapData: returns true when it filled destination. */
extern bool (*Stage3D_hwReadBackHook)(BitmapData *backBuffer, BitmapData *destination);
/* Optional hardware resource disposal notification (kind: 0 buffer, 1 texture/RTT, 2 program, 3 context). */
extern void (*Stage3D_hwDisposeHook)(const void *key, int32_t kind);
void Stage3DRender_disposeResource(void *key, int32_t kind);

/* Context3D.present: the platform composites the back buffer into the stage picture at (x, y), the
 * Stage3D's place (Flash draws the 3D content behind the display list), when visible is true.
 * NULL: no stage (the picture is read back with drawToBitmapData only). */
extern void (*Stage3D_presentHook)(BitmapData *backBuffer, Number x, Number y, bool visible);
/* Same with the context's Stage3D slot (0..3): a stage composites every visible presented layer. */
extern void (*Stage3D_presentSlotHook)(BitmapData *backBuffer, Number x, Number y, bool visible, int32_t slot);
/* Optional hardware backend's present notification (stage3d_pica.inc): records the place and
 * visibility for its GPU composite. */
extern void (*Stage3D_hwPresentHook)(BitmapData *backBuffer, Number x, Number y, bool visible);
void Stage3DRender_present(BitmapData *backBuffer, Number x, Number y); /* old ABI: slot 0 visible */
void Stage3DRender_presentSlot(BitmapData *backBuffer, Number x, Number y, bool visible, int32_t slot);
void Stage3DRender_copyNumbers(As3List *dst, int32_t dstAt, As3List *src, int32_t count);
/* Context3D.setProgramConstantsFromVector / Matrix3D: dst[dstAt + i] = src[i], skipping past either length */
void Stage3DRender_copyConstants(As3List *dst, int32_t dstAt, As3List *src, int32_t count);
/* Matrix3D.copyRawDataTo: 16 matrix numbers into dst[dstAt..dstAt+15], transposed when transpose is true */
void Stage3DRender_copyMatrixTo(As3List *dst, int32_t dstAt, As3List *src, bool transpose);
/* Matrix3D.append/prepend: out = a * b (column-major 4x4); out may be the same vector as a or b */
void Stage3DRender_mulMatrix(As3List *out, As3List *a, As3List *b);
/* Matrix3D.invert: false when |determinant| < 1e-12; otherwise m becomes its inverse */
bool Stage3DRender_invertMatrix(As3List *m);
/* Vertex and index buffers of a hardware backend's cache: when each was filled last, by its address (two may share a place: one is
   then looked at again though the other was filled). Stage3D_bufferGen counts the uploads of all. */
#define STAGE3D_BUFFER_PLACES 1024
extern uint32_t Stage3D_bufferGen, Stage3D_bufferFilled[STAGE3D_BUFFER_PLACES];
extern uint8_t Stage3D_bufferDynamic[STAGE3D_BUFFER_PLACES];
static inline uint32_t Stage3D_bufferPlace(const void *buffer)
{
	uintptr_t k = (uintptr_t)buffer;
	return (uint32_t)(((k >> 4) ^ (k >> 14) ^ (k >> 24)) & (STAGE3D_BUFFER_PLACES - 1u));
}
/* Context3D.createVertexBuffer / createIndexBuffer: dynamic is Context3DBufferUsage.DYNAMIC_DRAW */
void Stage3DRender_bufferMade(As3Bytes *buffer, bool dynamic);
void Stage3DRender_copyFloats(As3Bytes *dst, int32_t dstAt, As3List *src, int32_t count);
void Stage3DRender_copyFloatBytes(As3Bytes *dst, int32_t dstAt, As3Bytes *src, uint32_t byteOffset, int32_t count);
void Stage3DRender_copyIndices(As3Bytes *dst, int32_t dstAt, As3List *src, int32_t count);
void Stage3DRender_copyIndexBytes(As3Bytes *dst, int32_t dstAt, As3Bytes *src, uint32_t byteOffset, int32_t count);
bool Stage3DRender_isHardware(void);
/* Context3D.drawToBitmapData: the hardware backend may render/read its GPU back buffer (true when it
 * filled destination); otherwise the caller copies backBuffer's CPU pixels. */
bool Stage3DRender_drawToBitmapData(BitmapData *backBuffer, BitmapData *destination);
/* Context3D Texture.uploadFromByteArray: unpack an uncompressed texture ByteArray into a
 * BitmapData (format: 0 BGRA, 1 BGR_PACKED 565, 2 BGRA_PACKED 4444, 5 RGBA_HALF_FLOAT). */
BitmapData *Stage3DRender_textureFromByteArray(int32_t width, int32_t height, int32_t format,
	const As3Bytes *data, int32_t byteOffset);
/* Texture.uploadFromBitmapData/uploadFromByteArray: remember the Stage3D format tag (0 RGBA8,
 * 1 RGB565 from BGR_PACKED, 2 RGBA4 from BGRA_PACKED) and whether a mip chain was requested. */
void Stage3DRender_setTextureMeta(BitmapData *picture, int32_t format, bool mipmap);
/* Flash's BitmapData is premultiplied and uploadFromBitmapData gives the texture these pixels; ours is not (flash.h), so the
 * texture's own copy is multiplied by its alpha here. (Samorost's menu: a white box round a button, 2026-12-22) */
void Stage3DRender_texturePremultiply(BitmapData *picture);
/* Dynamic Stage3D texture upload: copy src pixels (premultiplied) into dst, recording the changed bounding box
 * (texDirtyX/Y/W/H, texDirtyValid) and bumping dst->gen only when something changed. */
void Stage3DRender_textureUpdate(BitmapData *dst, const BitmapData *src);
/* A raw ETC1 block stream (an ATF's largest level) as a picture: the blocks are kept (BitmapData.etc). */
BitmapData *Stage3DRender_textureFromETC1(int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset);
/* The same with an alpha plane (ATF compressedAlpha format 5: colour blocks, then grey blocks). */
BitmapData *Stage3DRender_textureFromETC1Alpha(int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset);
/* The next smaller level of such a picture (length: its bytes); one that does not fit is left out. */
void Stage3DRender_addETC1Level(BitmapData *picture, int32_t width, int32_t height, const As3Bytes *data, int32_t byteOffset,
	int32_t length);
/* ATF compressed texture the runtime cannot decode: logs one line per format (once). */
void Stage3DRender_atfUnsupported(int32_t format);

/* Context3D.drawTriangles: the index buffer's triangles (firstIndex, triangleCount; -1 = to its end)
 * drawn into target with the AGAL programs:
 *   attributeBuffers/Offsets/Formats/Strides  the va registers (a Vector.<Number> each, or null);
 *                                            format 1..4 = float1..4, 5 = packed bytes4 (4 unsigned bytes)
 *   vertexConstants/fragmentConstants         the vc / fc registers, 4 numbers a register
 *   textures / cubeFaces                     the fs samplers (a BitmapData each, or null; cubeFaces = 8*6 or NULL)
 *   blendSource/blendDestination             Context3DBlendFactor as the AS3 side numbers them
 *   cullFace                                 0 none, 1 front, 2 back, 3 front and back
 *   depthMask/depthCompare                   whether to write depth, AGAL_CMP_* mode
 *   colorMask                                bitmask of RGBA writes (1=R, 2=G, 4=B, 8=A)
 *   scissorX/Y/Width/Height                   the scissor rectangle, Width < 0 = none
 */
void Stage3DRender_drawTriangles(BitmapData *target, BitmapData *depthTarget,
	As3Bytes *vertexProgram, As3Bytes *fragmentProgram,
	As3List *attributeBuffers, As3List *attributeOffsets, As3List *attributeFormats, As3List *attributeStrides,
	As3List *vertexConstants, As3List *fragmentConstants, As3List *textures, As3List *cubeFaces,
	void *indices, int32_t firstIndex, int32_t triangleCount,
	int32_t blendSource, int32_t blendDestination, int32_t cullFace,
	bool depthMask, int32_t depthCompare, int32_t colorMask,
	int32_t scissorX, int32_t scissorY, int32_t scissorWidth, int32_t scissorHeight);

/* Context3D.drawTriangles with stencil: stencilTarget NULL or all stencil state at its default
 * (compare ALWAYS, every action KEEP) skips the stencil work. Compare modes are AGAL_CMP_*,
 * actions are AGAL_STENCIL_*; front/back follow Context3DStencilAction's FRONT and BACK faces. */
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
	int32_t stencilRef, int32_t stencilReadMask, int32_t stencilWriteMask);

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
	int32_t stencilRef, int32_t stencilReadMask, int32_t stencilWriteMask);

#endif
