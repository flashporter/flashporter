/* Pixel Bender (.pbj) bytecode parser, generic interpreter, and AOT kernel dispatcher.
 * Game-agnostic: parses any PBJ v1 bytecode, binds ShaderData inputs/parameters,
 * and dispatches to a registered AOT C kernel (pbj2c.py) or the C interpreter. */
#include "pbj.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PBJ_MAX_INPUTS 8
#define PBJ_MAX_PARAMS 32
#define PBJ_MAX_FREGS  64
#define PBJ_MAX_IREGS  32
#define PBJ_MAX_OPS    2048
#define PBJ_MAX_AOT    64
#define PBJ_NAME_MAX   64

typedef struct {
	uint64_t hash;
	PbjAotFn fn;
} PbjAotEntry;

static PbjAotEntry pbjAotTable[PBJ_MAX_AOT];
static int32_t pbjAotCount = 0;
static bool pbjLastAot = false;

void Pbj_registerAot(uint64_t hash, PbjAotFn fn)
{
	if (fn == NULL) {
		return;
	}
	for (int32_t i = 0; i < pbjAotCount; i++) {
		if (pbjAotTable[i].hash == hash) {
			pbjAotTable[i].fn = fn;
			return;
		}
	}
	if (pbjAotCount < PBJ_MAX_AOT) {
		pbjAotTable[pbjAotCount].hash = hash;
		pbjAotTable[pbjAotCount].fn = fn;
		pbjAotCount++;
	}
}

bool ShaderJobNative_lastUsedAot(void)
{
	return pbjLastAot;
}

static PbjAotFn pbj_find_aot(uint64_t hash)
{
	for (int32_t i = 0; i < pbjAotCount; i++) {
		if (pbjAotTable[i].hash == hash) {
			return pbjAotTable[i].fn;
		}
	}
	return NULL;
}

static uint64_t pbj_hash64(const uint8_t *data, uint32_t len)
{
	uint64_t h = 0xcbf29ce484222325ULL;
	for (uint32_t i = 0; i < len; i++) {
		h ^= (uint64_t)data[i];
		h *= 0x100000001b3ULL;
	}
	return h;
}

static float pbj_read_f32_le(const uint8_t *p)
{
	uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	float f;
	memcpy(&f, &u, sizeof(f));
	return f;
}

static float pbj_read_f32_be(const uint8_t *p)
{
	uint32_t u = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
	float f;
	memcpy(&f, &u, sizeof(f));
	return f;
}

static int32_t pbj_read_i32_be(const uint8_t *p)
{
	uint32_t u = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
	int32_t v;
	memcpy(&v, &u, sizeof(v));
	return v;
}

static uint16_t pbj_read_u16_le(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int16_t pbj_read_i16_le(const uint8_t *p)
{
	uint16_t u = pbj_read_u16_le(p);
	int16_t v;
	memcpy(&v, &u, sizeof(v));
	return v;
}

static bool pbj_is_bitmap_class(const As3Class *k)
{
	for (; k != NULL; k = k->super) {
		if (k == &BitmapData_class) {
			return true;
		}
	}
	return false;
}

void Pbj_sampleNearestSlow(const PbjInput *in, int32_t ix, int32_t iy, float *out)
{
	int32_t ch = in->channels;
	uint32_t base = ((uint32_t)iy * (uint32_t)in->width + (uint32_t)ix) * (uint32_t)ch;
	out[0] = 0.0f;
	out[1] = 0.0f;
	out[2] = 0.0f;
	out[3] = 1.0f;
	if (in->list != NULL) {
		for (int32_t c = 0; c < ch && c < 4; c++) {
			if (base + (uint32_t)c < in->list->length) {
				out[c] = (float)any_to_num(list_item(in->list, base + (uint32_t)c));
			}
		}
		return;
	}
	if (in->bytes != NULL) {
		uint32_t byteAt = base * 4u;
		uint8_t raw[16];
		uint32_t need = (uint32_t)(ch < 4 ? ch : 4) * 4u;
		if (byteAt + need <= in->bytes->length) {
			As3Bytes_copyOut(in->bytes, byteAt, raw, need);
			for (int32_t c = 0; c < ch && c < 4; c++) {
				out[c] = pbj_read_f32_le(raw + c * 4);
			}
		}
	}
}

void Pbj_writePixelSlow(PbjOutput *out, int32_t x, int32_t y, const float *v)
{
	int32_t ch = out->channels;
	uint32_t base = ((uint32_t)y * (uint32_t)out->width + (uint32_t)x) * (uint32_t)ch;
	if (out->list != NULL) {
		for (int32_t c = 0; c < ch && c < 4; c++) {
			if (base + (uint32_t)c < out->list->length) {
				list_put(out->list, base + (uint32_t)c, any_num((Number)v[c]));
			}
		}
		return;
	}
	if (out->bytes != NULL) {
		uint32_t byteAt = base * 4u;
		uint8_t raw[16];
		int32_t n = ch < 4 ? ch : 4;
		for (int32_t c = 0; c < n; c++) {
			uint32_t u;
			memcpy(&u, &v[c], sizeof(u));
			raw[c * 4 + 0] = (uint8_t)(u & 0xFFu);
			raw[c * 4 + 1] = (uint8_t)((u >> 8) & 0xFFu);
			raw[c * 4 + 2] = (uint8_t)((u >> 16) & 0xFFu);
			raw[c * 4 + 3] = (uint8_t)((u >> 24) & 0xFFu);
		}
		if (byteAt + (uint32_t)n * 4u <= out->bytes->length) {
			As3Bytes_copyIn(out->bytes, byteAt, raw, (uint32_t)n * 4u);
		}
	}
}

typedef struct {
	char name[PBJ_NAME_MAX];
	uint8_t channels;
	bool used;
} PbjInputDecl;

typedef struct {
	char name[PBJ_NAME_MAX];
	uint8_t qual;
	uint8_t ptype;
	uint16_t reg;
	uint8_t mask;
	bool isInt;
	float defF[16];
	int32_t defI[4];
	int32_t count;
} PbjParamDecl;

typedef struct {
	char kernelName[PBJ_NAME_MAX];
	PbjInputDecl inputs[PBJ_MAX_INPUTS];
	int32_t inputCount;
	PbjParamDecl params[PBJ_MAX_PARAMS];
	int32_t paramCount;
	uint16_t outCoordReg;
	uint8_t outCoordMask;
	bool hasOutCoord;
	uint16_t dstReg;
	uint8_t dstMask;
	int32_t dstChannels;
	bool hasDst;
	uint32_t codeOffset;
	uint32_t opCount;
} PbjParsed;

static bool pbj_read_cstr(const uint8_t *buf, uint32_t len, uint32_t *pos, char *dst, size_t dstSize)
{
	size_t n = 0;
	while (*pos < len) {
		uint8_t c = buf[(*pos)++];
		if (c == 0) {
			if (dst != NULL && dstSize > 0) {
				dst[n < dstSize ? n : dstSize - 1] = '\0';
			}
			return true;
		}
		if (dst != NULL && n + 1 < dstSize) {
			dst[n++] = (char)c;
		}
	}
	if (dst != NULL && dstSize > 0) {
		dst[n < dstSize ? n : dstSize - 1] = '\0';
	}
	return false;
}

static int32_t pbj_type_count(uint8_t ptype)
{
	if (ptype >= 0x01 && ptype <= 0x04) {
		return (int32_t)ptype;
	}
	if (ptype == 0x05) {
		return 4;
	}
	if (ptype == 0x06) {
		return 9;
	}
	if (ptype == 0x07) {
		return 16;
	}
	if (ptype >= 0x08 && ptype <= 0x0B) {
		return (int32_t)(ptype - 0x07);
	}
	if (ptype >= 0x0D && ptype <= 0x10) {
		return (int32_t)(ptype - 0x0C);
	}
	return 1;
}

static bool pbj_parse_header(const uint8_t *buf, uint32_t len, PbjParsed *out)
{
	memset(out, 0, sizeof(*out));
	if (buf == NULL || len < 6) {
		return false;
	}
	uint32_t pos = 0;
	int32_t lastParam = -1;
	while (pos < len) {
		uint8_t op = buf[pos];
		if (op < 0xA0 || op > 0xA5) {
			break;
		}
		pos++;
		if (op == 0xA5) {
			if (pos + 4 > len) {
				return false;
			}
			pos += 4;
		} else if (op == 0xA4) {
			if (pos + 2 > len) {
				return false;
			}
			uint16_t nlen = pbj_read_u16_le(buf + pos);
			pos += 2;
			if (pos + nlen > len) {
				return false;
			}
			size_t copy = nlen < PBJ_NAME_MAX - 1 ? nlen : PBJ_NAME_MAX - 1;
			memcpy(out->kernelName, buf + pos, copy);
			out->kernelName[copy] = '\0';
			pos += nlen;
		} else if (op == 0xA0 || op == 0xA2) {
			if (pos + 2 > len) {
				return false;
			}
			uint8_t mtype = buf[pos++];
			char key[PBJ_NAME_MAX];
			if (!pbj_read_cstr(buf, len, &pos, key, sizeof(key))) {
				return false;
			}
			bool isDefault = (op == 0xA2 && lastParam >= 0 && strcmp(key, "defaultValue") == 0);
			if (mtype == 0x0C) {
				if (!pbj_read_cstr(buf, len, &pos, NULL, 0)) {
					return false;
				}
			} else if (mtype >= 0x01 && mtype <= 0x07) {
				int32_t cnt = pbj_type_count(mtype);
				if (pos + (uint32_t)cnt * 4u > len) {
					return false;
				}
				for (int32_t i = 0; i < cnt; i++) {
					float fv = pbj_read_f32_le(buf + pos);
					pos += 4;
					if (isDefault && i < 16) {
						out->params[lastParam].defF[i] = fv;
					}
				}
			} else if (mtype >= 0x08 && mtype <= 0x0B) {
				int32_t cnt = pbj_type_count(mtype);
				if (pos + (uint32_t)cnt * 2u > len) {
					return false;
				}
				for (int32_t i = 0; i < cnt; i++) {
					int16_t iv = pbj_read_i16_le(buf + pos);
					pos += 2;
					if (isDefault && i < 4) {
						out->params[lastParam].defI[i] = (int32_t)iv;
						out->params[lastParam].defF[i] = (float)iv;
					}
				}
			} else if (mtype >= 0x0D && mtype <= 0x10) {
				int32_t cnt = pbj_type_count(mtype);
				if (pos + (uint32_t)cnt > len) {
					return false;
				}
				for (int32_t i = 0; i < cnt; i++) {
					uint8_t bv = buf[pos++];
					if (isDefault && i < 4) {
						out->params[lastParam].defI[i] = bv != 0 ? 1 : 0;
						out->params[lastParam].defF[i] = bv != 0 ? 1.0f : 0.0f;
					}
				}
			} else {
				return false;
			}
		} else if (op == 0xA1) {
			if (pos + 6 > len) {
				return false;
			}
			uint8_t qual = buf[pos++];
			uint8_t ptype = buf[pos++];
			uint16_t reg = pbj_read_u16_le(buf + pos);
			pos += 2;
			uint8_t mask = buf[pos++];
			char pname[PBJ_NAME_MAX];
			if (!pbj_read_cstr(buf, len, &pos, pname, sizeof(pname))) {
				return false;
			}
			if (strcmp(pname, "_OutCoord") == 0) {
				out->outCoordReg = (uint16_t)(reg & 0x7FFFu);
				out->outCoordMask = mask;
				out->hasOutCoord = true;
				lastParam = -1;
			} else if (qual == 2) {
				out->dstReg = (uint16_t)(reg & 0x7FFFu);
				out->dstMask = mask;
				out->dstChannels = pbj_type_count(ptype);
				out->hasDst = true;
				lastParam = -1;
			} else if (qual == 1 && out->paramCount < PBJ_MAX_PARAMS) {
				PbjParamDecl *p = &out->params[out->paramCount];
				memcpy(p->name, pname, PBJ_NAME_MAX);
				p->qual = qual;
				p->ptype = ptype;
				p->reg = (uint16_t)(reg & 0x7FFFu);
				p->isInt = (reg & 0x8000u) != 0 || ptype >= 0x08;
				p->mask = mask;
				p->count = pbj_type_count(ptype);
				lastParam = out->paramCount;
				out->paramCount++;
			} else {
				lastParam = -1;
			}
		} else if (op == 0xA3) {
			if (pos + 3 > len) {
				return false;
			}
			uint8_t tidx = buf[pos++];
			uint8_t tch = buf[pos++];
			char tname[PBJ_NAME_MAX];
			if (!pbj_read_cstr(buf, len, &pos, tname, sizeof(tname))) {
				return false;
			}
			if (tidx < PBJ_MAX_INPUTS) {
				memcpy(out->inputs[tidx].name, tname, PBJ_NAME_MAX);
				out->inputs[tidx].channels = tch;
				out->inputs[tidx].used = true;
				if ((int32_t)tidx + 1 > out->inputCount) {
					out->inputCount = (int32_t)tidx + 1;
				}
			}
			lastParam = -1;
		}
	}
	if (!out->hasDst || out->dstChannels <= 0 || out->dstChannels > 4) {
		return false;
	}
	out->codeOffset = pos;
	out->opCount = (len - pos) / 8u;
	return true;
}

static void pbj_load_param_reg(float f[PBJ_MAX_FREGS][4], int32_t ir[PBJ_MAX_IREGS][4],
	const PbjParamDecl *decl, const PbjParam *val)
{
	if (decl->ptype == 0x05) {
		/* mat2x2: 2 columns of 2 floats in consecutive float regs */
		for (int32_t col = 0; col < 2; col++) {
			uint16_t r = (uint16_t)(decl->reg + col);
			if (r < PBJ_MAX_FREGS) {
				f[r][0] = val->f[col * 2 + 0];
				f[r][1] = val->f[col * 2 + 1];
			}
		}
		return;
	}
	if (decl->ptype == 0x06) {
		/* mat3x3: 3 columns of 3 floats */
		for (int32_t col = 0; col < 3; col++) {
			uint16_t r = (uint16_t)(decl->reg + col);
			if (r < PBJ_MAX_FREGS) {
				f[r][0] = val->f[col * 3 + 0];
				f[r][1] = val->f[col * 3 + 1];
				f[r][2] = val->f[col * 3 + 2];
			}
		}
		return;
	}
	if (decl->ptype == 0x07) {
		/* mat4x4: 4 columns of 4 floats */
		for (int32_t col = 0; col < 4; col++) {
			uint16_t r = (uint16_t)(decl->reg + col);
			if (r < PBJ_MAX_FREGS) {
				f[r][0] = val->f[col * 4 + 0];
				f[r][1] = val->f[col * 4 + 1];
				f[r][2] = val->f[col * 4 + 2];
				f[r][3] = val->f[col * 4 + 3];
			}
		}
		return;
	}
	int32_t k = 0;
	for (int32_t c = 0; c < 4; c++) {
		if ((decl->mask & (8 >> c)) != 0) {
			if (decl->isInt) {
				if (decl->reg < PBJ_MAX_IREGS) {
					ir[decl->reg][c] = k < 4 ? val->i[k] : 0;
				}
			} else {
				if (decl->reg < PBJ_MAX_FREGS) {
					f[decl->reg][c] = k < 16 ? val->f[k] : 0.0f;
				}
			}
			k++;
		}
	}
}

static void pbj_interpret(const PbjParsed *parsed, const uint8_t *code, uint32_t opCount,
	const PbjInput *inputs, int32_t inputCount, const PbjParam *params, int32_t paramCount,
	PbjOutput *out)
{
	if (opCount > PBJ_MAX_OPS) {
		opCount = PBJ_MAX_OPS;
	}
	/* Precompute if/else/endif jump targets and register upper bounds */
	uint16_t jump[PBJ_MAX_OPS];
	uint16_t stack[64];
	int32_t sp = 0;
	uint16_t maxF = parsed->dstReg + 1;
	uint16_t maxI = 2;
	if (parsed->hasOutCoord && parsed->outCoordReg + 1 > maxF) {
		maxF = parsed->outCoordReg + 1;
	}
	for (int32_t p = 0; p < parsed->paramCount; p++) {
		uint16_t endR = parsed->params[p].reg + 4;
		if (parsed->params[p].isInt) {
			if (endR > maxI) {
				maxI = endR;
			}
		} else {
			if (endR > maxF) {
				maxF = endR;
			}
		}
	}
	for (uint32_t pc = 0; pc < opCount; pc++) {
		jump[pc] = (uint16_t)opCount;
		const uint8_t *ins = code + pc * 8u;
		uint8_t op = ins[0];
		uint16_t d = pbj_read_u16_le(ins + 1);
		uint16_t s = pbj_read_u16_le(ins + 4);
		if (op != 0x34 && op != 0x35 && op != 0x36) {
			uint16_t di = (uint16_t)(d & 0x7FFFu);
			if ((d & 0x8000u) != 0) {
				if (di + 1 > maxI) {
					maxI = di + 1;
				}
			} else {
				if (di + 4 > maxF) {
					maxF = di + 4;
				}
			}
		}
		if (op != 0x32 && op != 0x33 && op != 0x35 && op != 0x36) {
			uint16_t si = (uint16_t)(s & 0x7FFFu);
			if ((s & 0x8000u) != 0) {
				if (si + 1 > maxI) {
					maxI = si + 1;
				}
			} else {
				if (si + 4 > maxF) {
					maxF = si + 4;
				}
			}
		}
		if (op == 0x34) {
			if (sp < 64) {
				stack[sp++] = (uint16_t)pc;
			}
		} else if (op == 0x35) {
			if (sp > 0) {
				uint16_t ifPc = stack[sp - 1];
				jump[ifPc] = (uint16_t)(pc + 1u);
				stack[sp - 1] = (uint16_t)pc;
			}
		} else if (op == 0x36) {
			if (sp > 0) {
				uint16_t prevPc = stack[--sp];
				jump[prevPc] = (uint16_t)(pc + 1u);
			}
		}
	}
	if (maxF > PBJ_MAX_FREGS) {
		maxF = PBJ_MAX_FREGS;
	}
	if (maxI > PBJ_MAX_IREGS) {
		maxI = PBJ_MAX_IREGS;
	}

	float fInit[PBJ_MAX_FREGS][4];
	int32_t iInit[PBJ_MAX_IREGS][4];
	memset(fInit, 0, sizeof(fInit[0]) * maxF);
	memset(iInit, 0, sizeof(iInit[0]) * maxI);
	for (int32_t p = 0; p < parsed->paramCount && p < paramCount; p++) {
		pbj_load_param_reg(fInit, iInit, &parsed->params[p], &params[p]);
	}

	int32_t dstComp[4] = {0, 1, 2, 3};
	int32_t dstCompN = 0;
	for (int32_t c = 0; c < 4; c++) {
		if ((parsed->dstMask & (8 >> c)) != 0) {
			dstComp[dstCompN++] = c;
		}
	}
	int32_t ocX = 0, ocY = 1;
	if (parsed->hasOutCoord) {
		int32_t n = 0;
		for (int32_t c = 0; c < 4; c++) {
			if ((parsed->outCoordMask & (8 >> c)) != 0) {
				if (n == 0) {
					ocX = c;
				} else if (n == 1) {
					ocY = c;
				}
				n++;
			}
		}
	}

	float f[PBJ_MAX_FREGS][4];
	int32_t ir[PBJ_MAX_IREGS][4];

	for (int32_t py = 0; py < out->height; py++) {
		float coordY = (float)py + 0.5f;
		for (int32_t px = 0; px < out->width; px++) {
			memcpy(f, fInit, sizeof(f[0]) * maxF);
			memcpy(ir, iInit, sizeof(ir[0]) * maxI);
			if (parsed->hasOutCoord && parsed->outCoordReg < PBJ_MAX_FREGS) {
				f[parsed->outCoordReg][ocX] = (float)px + 0.5f;
				f[parsed->outCoordReg][ocY] = coordY;
			}

			for (uint32_t pc = 0; pc < opCount; pc++) {
				const uint8_t *ins = code + pc * 8u;
				uint8_t op = ins[0];
				if (op == 0x00) {
					continue;
				}
				if (op == 0x35) {
					pc = (uint32_t)jump[pc] - 1u;
					continue;
				}
				if (op == 0x36) {
					continue;
				}
				if (op == 0x34) {
					uint16_t sraw = pbj_read_u16_le(ins + 4);
					bool sInt = (sraw & 0x8000u) != 0;
					uint16_t si = (uint16_t)(sraw & 0x7FFFu);
					int32_t sc = (ins[6] >> 6) & 3;
					bool cond = false;
					if (sInt) {
						if (si < PBJ_MAX_IREGS) {
							cond = ir[si][sc] != 0;
						}
					} else {
						if (si < PBJ_MAX_FREGS) {
							cond = f[si][sc] != 0.0f;
						}
					}
					if (!cond) {
						pc = (uint32_t)jump[pc] - 1u;
					}
					continue;
				}

				uint16_t draw = pbj_read_u16_le(ins + 1);
				bool dInt = (draw & 0x8000u) != 0;
				uint16_t di = (uint16_t)(draw & 0x7FFFu);
				uint8_t dinfo = ins[3];
				uint8_t dmask = (uint8_t)((dinfo >> 4) & 0xFu);
				int32_t slen = (int32_t)(dinfo & 0x3u) + 1;

				if (op == 0x32) {
					float fv = pbj_read_f32_be(ins + 4);
					if (!dInt && di < PBJ_MAX_FREGS) {
						for (int32_t c = 0; c < 4; c++) {
							if ((dmask & (8 >> c)) != 0) {
								f[di][c] = fv;
							}
						}
					}
					continue;
				}
				if (op == 0x33) {
					int32_t iv = pbj_read_i32_be(ins + 4);
					if (dInt && di < PBJ_MAX_IREGS) {
						for (int32_t c = 0; c < 4; c++) {
							if ((dmask & (8 >> c)) != 0) {
								ir[di][c] = iv;
							}
						}
					}
					continue;
				}

				uint16_t sraw = pbj_read_u16_le(ins + 4);
				bool sInt = (sraw & 0x8000u) != 0;
				uint16_t si = (uint16_t)(sraw & 0x7FFFu);
				uint8_t swiz = ins[6];
				int32_t scomp[4];
				scomp[0] = (swiz >> 6) & 3;
				scomp[1] = (swiz >> 4) & 3;
				scomp[2] = (swiz >> 2) & 3;
				scomp[3] = swiz & 3;
				uint8_t extra = ins[7];

				if (op == 0x30 || op == 0x31) {
					float sx = (!sInt && si < PBJ_MAX_FREGS) ? f[si][scomp[0]] : 0.0f;
					float sy = (!sInt && si < PBJ_MAX_FREGS) ? f[si][scomp[1]] : 0.0f;
					float samp[4] = {0.0f, 0.0f, 0.0f, 0.0f};
					if ((int32_t)extra < inputCount) {
						if (op == 0x30) {
							Pbj_sampleNearest(&inputs[extra], sx, sy, samp);
						} else {
							Pbj_sampleLinear(&inputs[extra], sx, sy, samp);
						}
					}
					if (!dInt && di < PBJ_MAX_FREGS) {
						int32_t k = 0;
						for (int32_t c = 0; c < 4; c++) {
							if ((dmask & (8 >> c)) != 0) {
								f[di][c] = samp[k++];
							}
						}
					}
					continue;
				}

				int32_t dcomp[4];
				int32_t dlen = 0;
				for (int32_t c = 0; c < 4; c++) {
					if ((dmask & (8 >> c)) != 0) {
						dcomp[dlen++] = c;
					}
				}
				if (dlen == 0) {
					continue;
				}

				/* Snapshot source values so dst == src aliasing works cleanly */
				float sv[4] = {0.0f, 0.0f, 0.0f, 0.0f};
				int32_t siv[4] = {0, 0, 0, 0};
				for (int32_t k = 0; k < 4; k++) {
					int32_t sc = k < slen ? scomp[k] : scomp[0];
					if (sInt) {
						if (si < PBJ_MAX_IREGS) {
							siv[k] = ir[si][sc];
							sv[k] = (float)siv[k];
						}
					} else {
						if (si < PBJ_MAX_FREGS) {
							sv[k] = f[si][sc];
							siv[k] = (int32_t)sv[k];
						}
					}
				}

				if (op == 0x1D) {
					/* mov */
					if (dInt) {
						if (di < PBJ_MAX_IREGS) {
							for (int32_t k = 0; k < dlen; k++) {
								ir[di][dcomp[k]] = siv[k];
							}
						}
					} else {
						if (di < PBJ_MAX_FREGS) {
							for (int32_t k = 0; k < dlen; k++) {
								f[di][dcomp[k]] = sv[k];
							}
						}
					}
					continue;
				}
				if (op == 0x1E || op == 0x37) {
					/* f2i / f2b */
					if (dInt && di < PBJ_MAX_IREGS) {
						for (int32_t k = 0; k < dlen; k++) {
							ir[di][dcomp[k]] = (op == 0x37) ? (sv[k] != 0.0f ? 1 : 0) : (int32_t)sv[k];
						}
					}
					continue;
				}
				if (op == 0x1F || op == 0x38) {
					/* i2f / b2f */
					if (!dInt && di < PBJ_MAX_FREGS) {
						for (int32_t k = 0; k < dlen; k++) {
							f[di][dcomp[k]] = (op == 0x38) ? (siv[k] != 0 ? 1.0f : 0.0f) : (float)siv[k];
						}
					}
					continue;
				}
				if (op == 0x39 || op == 0x3A) {
					/* i2b / b2i */
					if (dInt && di < PBJ_MAX_IREGS) {
						for (int32_t k = 0; k < dlen; k++) {
							ir[di][dcomp[k]] = siv[k] != 0 ? 1 : 0;
						}
					}
					continue;
				}
				if (op == 0x28 || op == 0x29 || op == 0x2A || op == 0x2B) {
					/* scalar compare -> i0.r */
					bool res = false;
					if (dInt || sInt) {
						int32_t a = (dInt && di < PBJ_MAX_IREGS) ? ir[di][dcomp[0]] : (di < PBJ_MAX_FREGS ? (int32_t)f[di][dcomp[0]] : 0);
						int32_t b = siv[0];
						if (op == 0x28) {
							res = a == b;
						} else if (op == 0x29) {
							res = a != b;
						} else if (op == 0x2A) {
							res = a < b;
						} else {
							res = a <= b;
						}
					} else {
						float a = di < PBJ_MAX_FREGS ? f[di][dcomp[0]] : 0.0f;
						float b = sv[0];
						if (op == 0x28) {
							res = a == b;
						} else if (op == 0x29) {
							res = a != b;
						} else if (op == 0x2A) {
							res = a < b;
						} else {
							res = a <= b;
						}
					}
					ir[0][0] = res ? 1 : 0;
					continue;
				}
				if (op == 0x3B || op == 0x3C) {
					/* vector eq / ne -> i0.r */
					bool allEq = true;
					for (int32_t k = 0; k < dlen; k++) {
						if (dInt) {
							int32_t a = di < PBJ_MAX_IREGS ? ir[di][dcomp[k]] : 0;
							if (a != siv[k]) {
								allEq = false;
							}
						} else {
							float a = di < PBJ_MAX_FREGS ? f[di][dcomp[k]] : 0.0f;
							if (a != sv[k]) {
								allEq = false;
							}
						}
					}
					ir[0][0] = (op == 0x3B) ? (allEq ? 1 : 0) : (!allEq ? 1 : 0);
					continue;
				}
				if (op == 0x3D || op == 0x3E) {
					/* any / all */
					bool res = (op == 0x3E);
					for (int32_t k = 0; k < slen; k++) {
						bool nz = siv[k] != 0;
						if (op == 0x3D && nz) {
							res = true;
						}
						if (op == 0x3E && !nz) {
							res = false;
						}
					}
					if (dInt && di < PBJ_MAX_IREGS) {
						ir[di][dcomp[0]] = res ? 1 : 0;
					}
					continue;
				}
				if (op >= 0x2C && op <= 0x2F) {
					/* logical not/and/or/xor */
					if (dInt && di < PBJ_MAX_IREGS) {
						for (int32_t k = 0; k < dlen; k++) {
							int32_t a = ir[di][dcomp[k]] != 0 ? 1 : 0;
							int32_t b = siv[k] != 0 ? 1 : 0;
							if (op == 0x2C) {
								ir[di][dcomp[k]] = b ? 0 : 1;
							} else if (op == 0x2D) {
								ir[di][dcomp[k]] = (a && b) ? 1 : 0;
							} else if (op == 0x2E) {
								ir[di][dcomp[k]] = (a || b) ? 1 : 0;
							} else {
								ir[di][dcomp[k]] = (a ^ b) ? 1 : 0;
							}
						}
					}
					continue;
				}
				if (op == 0x20 || op == 0x21 || op == 0x22) {
					/* matrix * matrix, vec * matrix, matrix * vec */
					int32_t dim = slen;
					if (dim < 2) {
						dim = 2;
					}
					if (dim > 4) {
						dim = 4;
					}
					if (!dInt && !sInt && di + (uint16_t)dim <= PBJ_MAX_FREGS && si + (uint16_t)dim <= PBJ_MAX_FREGS) {
						if (op == 0x20) {
							float res[4][4];
							for (int32_t col = 0; col < dim; col++) {
								for (int32_t row = 0; row < dim; row++) {
									float sum = 0.0f;
									for (int32_t m = 0; m < dim; m++) {
										sum += f[di + m][row] * f[si + col][m];
									}
									res[col][row] = sum;
								}
							}
							for (int32_t col = 0; col < dim; col++) {
								for (int32_t row = 0; row < dim; row++) {
									f[di + col][row] = res[col][row];
								}
							}
						} else if (op == 0x21) {
							float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
							for (int32_t k = 0; k < dlen; k++) {
								v[k] = f[di][dcomp[k]];
							}
							for (int32_t col = 0; col < dim && col < dlen; col++) {
								float sum = 0.0f;
								for (int32_t row = 0; row < dim; row++) {
									sum += v[row] * f[si + col][row];
								}
								f[di][dcomp[col]] = sum;
							}
						} else {
							float res[4] = {0.0f, 0.0f, 0.0f, 0.0f};
							for (int32_t row = 0; row < dim; row++) {
								float sum = 0.0f;
								for (int32_t col = 0; col < dim; col++) {
									sum += f[di + col][row] * sv[col];
								}
								res[row] = sum;
							}
							for (int32_t k = 0; k < dlen; k++) {
								f[di][dcomp[k]] = res[k];
							}
						}
					}
					continue;
				}
				if (op == 0x23 || op == 0x24 || op == 0x25 || op == 0x26 || op == 0x27) {
					/* vector ops: norm, len, dist, dot, cross */
					if (!dInt && di < PBJ_MAX_FREGS) {
						if (op == 0x23) {
							float sum = 0.0f;
							for (int32_t k = 0; k < slen; k++) {
								sum += sv[k] * sv[k];
							}
							float inv = sum > 0.0f ? (1.0f / sqrtf(sum)) : 0.0f;
							for (int32_t k = 0; k < dlen; k++) {
								f[di][dcomp[k]] = sv[k] * inv;
							}
						} else if (op == 0x24) {
							float sum = 0.0f;
							for (int32_t k = 0; k < slen; k++) {
								sum += sv[k] * sv[k];
							}
							f[di][dcomp[0]] = sqrtf(sum);
						} else if (op == 0x25) {
							float sum = 0.0f;
							for (int32_t k = 0; k < slen && k < dlen; k++) {
								float diff = f[di][dcomp[k]] - sv[k];
								sum += diff * diff;
							}
							f[di][dcomp[0]] = sqrtf(sum);
						} else if (op == 0x26) {
							float sum = 0.0f;
							for (int32_t k = 0; k < slen && k < dlen; k++) {
								sum += f[di][dcomp[k]] * sv[k];
							}
							f[di][dcomp[0]] = sum;
						} else {
							float ax = f[di][dcomp[0]];
							float ay = dlen > 1 ? f[di][dcomp[1]] : 0.0f;
							float az = dlen > 2 ? f[di][dcomp[2]] : 0.0f;
							float rx = ay * sv[2] - az * sv[1];
							float ry = az * sv[0] - ax * sv[2];
							float rz = ax * sv[1] - ay * sv[0];
							f[di][dcomp[0]] = rx;
							if (dlen > 1) {
								f[di][dcomp[1]] = ry;
							}
							if (dlen > 2) {
								f[di][dcomp[2]] = rz;
							}
						}
					}
					continue;
				}

				/* Element-wise int arithmetic (add/sub/mul/div/mod/min/max/abs) */
				if (dInt && di < PBJ_MAX_IREGS) {
					for (int32_t k = 0; k < dlen; k++) {
						int32_t a = ir[di][dcomp[k]];
						int32_t b = siv[k];
						switch (op) {
						case 0x01: a = a + b; break;
						case 0x02: a = a - b; break;
						case 0x03: a = a * b; break;
						case 0x05: a = b != 0 ? a / b : 0; break;
						case 0x08: a = b != 0 ? a % b : 0; break;
						case 0x09: a = a < b ? a : b; break;
						case 0x0A: a = a > b ? a : b; break;
						case 0x18: a = b < 0 ? -b : b; break;
						case 0x19: a = b > 0 ? 1 : (b < 0 ? -1 : 0); break;
						default: break;
						}
						ir[di][dcomp[k]] = a;
					}
					continue;
				}

				/* Element-wise float arithmetic & math */
				if (!dInt && di < PBJ_MAX_FREGS) {
					for (int32_t k = 0; k < dlen; k++) {
						float a = f[di][dcomp[k]];
						float b = sv[k];
						switch (op) {
						case 0x01: a = a + b; break;
						case 0x02: a = a - b; break;
						case 0x03: a = a * b; break;
						case 0x04: a = 1.0f / b; break;
						case 0x05: a = a / b; break;
						case 0x06: a = atan2f(a, b); break;
						case 0x07: a = powf(a, b); break;
						case 0x08: a = a - b * floorf(a / b); break;
						case 0x09: a = a < b ? a : b; break;
						case 0x0A: a = a > b ? a : b; break;
						case 0x0B: a = b < a ? 0.0f : 1.0f; break;
						case 0x0C: a = sinf(b); break;
						case 0x0D: a = cosf(b); break;
						case 0x0E: a = tanf(b); break;
						case 0x0F: a = asinf(b); break;
						case 0x10: a = acosf(b); break;
						case 0x11: a = atanf(b); break;
						case 0x12: a = expf(b); break;
						case 0x13: a = exp2f(b); break;
						case 0x14: a = logf(b); break;
						case 0x15: a = log2f(b); break;
						case 0x16: a = sqrtf(b); break;
						case 0x17: a = 1.0f / sqrtf(b); break;
						case 0x18: a = fabsf(b); break;
						case 0x19: a = b > 0.0f ? 1.0f : (b < 0.0f ? -1.0f : 0.0f); break;
						case 0x1A: a = floorf(b); break;
						case 0x1B: a = ceilf(b); break;
						case 0x1C: a = b - floorf(b); break;
						default: break;
						}
						f[di][dcomp[k]] = a;
					}
				}
			}

			float pix[4] = {0.0f, 0.0f, 0.0f, 1.0f};
			if (parsed->dstReg < PBJ_MAX_FREGS) {
				for (int32_t c = 0; c < parsed->dstChannels && c < dstCompN; c++) {
					pix[c] = f[parsed->dstReg][dstComp[c]];
				}
			}
			Pbj_writePixel(out, px, py, pix);
		}
	}
}

static void pbj_bind_params(const PbjParsed *parsed, void *shaderData, PbjParam *params)
{
	memset(params, 0, sizeof(PbjParam) * PBJ_MAX_PARAMS);
	for (int32_t p = 0; p < parsed->paramCount; p++) {
		params[p].name = parsed->params[p].name;
		params[p].count = parsed->params[p].count;
		memcpy(params[p].f, parsed->params[p].defF, sizeof(params[p].f));
		memcpy(params[p].i, parsed->params[p].defI, sizeof(params[p].i));
		if (shaderData == NULL) {
			continue;
		}
		Any sp = dyn_get(any_obj(shaderData), parsed->params[p].name);
		if (any_to_inst(sp) == NULL) {
			continue;
		}
		Any val = dyn_get(sp, "value");
		void *valObj = any_to_inst(val);
		if (valObj != NULL && as3_is_list_class(((As3Object *)valObj)->klass)) {
			As3List *vl = (As3List *)valObj;
			int32_t n = parsed->params[p].count;
			if ((uint32_t)n > vl->length) {
				n = (int32_t)vl->length;
			}
			for (int32_t k = 0; k < n && k < 16; k++) {
				Number nv = any_to_num(list_item(vl, (uint32_t)k));
				params[p].f[k] = (float)nv;
				if (k < 4) {
					params[p].i[k] = (int32_t)nv;
				}
			}
		}
	}
}

static void pbj_bind_inputs(const PbjParsed *parsed, void *shaderData, void *target,
	int32_t startIdx, PbjInput *inputs, void **aliasCopies)
{
	for (int32_t i = startIdx; i < parsed->inputCount; i++) {
		if (!parsed->inputs[i].used || shaderData == NULL) {
			continue;
		}
		Any si = dyn_get(any_obj(shaderData), parsed->inputs[i].name);
		void *siObj = any_to_inst(si);
		if (siObj == NULL) {
			continue;
		}
		Any inpVal = dyn_get(si, "input");
		void *obj = any_to_inst(inpVal);
		if (obj == NULL) {
			continue;
		}
		const As3Class *icls = ((As3Object *)obj)->klass;
		int32_t iw = (int32_t)any_to_num(dyn_get(si, "width"));
		int32_t ih = (int32_t)any_to_num(dyn_get(si, "height"));
		int32_t ich = (int32_t)any_to_num(dyn_get(si, "channels"));
		if (ich <= 0 || ich > 4) {
			ich = parsed->inputs[i].channels;
		}
		if (pbj_is_bitmap_class(icls)) {
			BitmapData *bd = (BitmapData *)obj;
			BITMAP_READ(bd);
			BITMAP_SETTLE(bd);
			inputs[i].width = bd->width;
			inputs[i].height = bd->height;
			inputs[i].channels = 4;
			if (obj == target && bd->pixels != NULL) {
				size_t sz = (size_t)bd->width * (size_t)bd->height * sizeof(uint32_t);
				uint32_t *copy = (uint32_t *)malloc(sz);
				if (copy != NULL) {
					memcpy(copy, bd->pixels, sz);
					aliasCopies[i] = copy;
					inputs[i].u32 = copy;
				} else {
					inputs[i].u32 = bd->pixels;
				}
			} else {
				inputs[i].u32 = bd->pixels;
			}
		} else if (as3_is_list_class(icls)) {
			As3List *l = (As3List *)obj;
			inputs[i].width = iw;
			inputs[i].height = ih;
			inputs[i].channels = ich;
			uint32_t need = (iw > 0 && ih > 0) ? (uint32_t)iw * (uint32_t)ih * (uint32_t)ich : 0u;
			if (need > 0 && l->compact == 5 && l->items != NULL && l->length >= need) {
				if (obj == target) {
					float *copy = (float *)malloc((size_t)need * sizeof(float));
					if (copy != NULL) {
						memcpy(copy, l->items, (size_t)need * sizeof(float));
						aliasCopies[i] = copy;
						inputs[i].f32 = copy;
					} else {
						inputs[i].f32 = (const float *)(const void *)l->items;
					}
				} else {
					inputs[i].f32 = (const float *)(const void *)l->items;
				}
			} else if (need > 0 && l->compact == 2 && l->items != NULL && l->length >= need) {
				if (obj == target) {
					double *copy = (double *)malloc((size_t)need * sizeof(double));
					if (copy != NULL) {
						memcpy(copy, l->items, (size_t)need * sizeof(double));
						aliasCopies[i] = copy;
						inputs[i].f64 = copy;
					} else {
						inputs[i].f64 = (const double *)(const void *)l->items;
					}
				} else {
					inputs[i].f64 = (const double *)(const void *)l->items;
				}
			} else {
				inputs[i].list = l;
			}
		} else if (as3_is_bytes_class(icls)) {
			As3Bytes *b = (As3Bytes *)obj;
			inputs[i].width = iw;
			inputs[i].height = ih;
			inputs[i].channels = ich;
			uint32_t needBytes = (iw > 0 && ih > 0) ? (uint32_t)iw * (uint32_t)ih * (uint32_t)ich * 4u : 0u;
			if (needBytes > 0 && b->pages == NULL && b->data != NULL && b->length >= needBytes && (((uintptr_t)b->data & 3u) == 0)) {
				if (obj == target) {
					float *copy = (float *)malloc(needBytes);
					if (copy != NULL) {
						memcpy(copy, b->data, needBytes);
						aliasCopies[i] = copy;
						inputs[i].f32 = copy;
					} else {
						inputs[i].f32 = (const float *)(const void *)b->data;
					}
				} else {
					inputs[i].f32 = (const float *)(const void *)b->data;
				}
			} else {
				inputs[i].bytes = b;
			}
		}
	}
}

void ShaderJobNative_run(As3Bytes *byteCode, void *shaderData, void *target,
	int32_t width, int32_t height)
{
	pbjLastAot = false;
	if (byteCode == NULL || byteCode->length < 6 || target == NULL) {
		return;
	}
	uint8_t *heapBuf = NULL;
	const uint8_t *raw = NULL;
	if (byteCode->pages == NULL && byteCode->data != NULL) {
		raw = (const uint8_t *)byteCode->data;
	} else {
		heapBuf = (uint8_t *)malloc(byteCode->length);
		if (heapBuf == NULL) {
			return;
		}
		As3Bytes_copyOut(byteCode, 0, heapBuf, byteCode->length);
		raw = heapBuf;
	}

	PbjParsed parsed;
	if (!pbj_parse_header(raw, byteCode->length, &parsed)) {
		free(heapBuf);
		return;
	}

	/* Bind output target (defer BITMAP_WRITTEN until after inputs are read/copied for in-place jobs) */
	PbjOutput out;
	BitmapData *targetBd = NULL;
	memset(&out, 0, sizeof(out));
	out.channels = parsed.dstChannels;
	const As3Class *tcls = ((As3Object *)target)->klass;
	if (pbj_is_bitmap_class(tcls)) {
		BitmapData *bd = (BitmapData *)target;
		if (width <= 0) {
			width = bd->width;
		}
		if (height <= 0) {
			height = bd->height;
		}
		if (width > bd->width) {
			width = bd->width;
		}
		if (height > bd->height) {
			height = bd->height;
		}
		if (width <= 0 || height <= 0) {
			free(heapBuf);
			return;
		}
		targetBd = bd;
		out.width = width;
		out.height = height;
		out.transparent = bd->transparent;
	} else if (as3_is_list_class(tcls)) {
		if (width <= 0 || height <= 0) {
			free(heapBuf);
			return;
		}
		As3List *l = (As3List *)target;
		uint32_t needed = (uint32_t)width * (uint32_t)height * (uint32_t)out.channels;
		if (l->length < needed) {
			List_setLength(l, needed, any_num(0.0));
		}
		out.width = width;
		out.height = height;
		if (l->compact == 5 && l->items != NULL && l->length >= needed) {
			out.f32 = (float *)(void *)l->items;
		} else if (l->compact == 2 && l->items != NULL && l->length >= needed) {
			out.f64 = (double *)(void *)l->items;
		} else {
			out.list = l;
		}
	} else if (as3_is_bytes_class(tcls)) {
		if (width <= 0 || height <= 0) {
			free(heapBuf);
			return;
		}
		As3Bytes *b = (As3Bytes *)target;
		uint32_t neededBytes = (uint32_t)width * (uint32_t)height * (uint32_t)out.channels * 4u;
		if (b->length < neededBytes) {
			As3Bytes_set_length(b, neededBytes);
		}
		out.width = width;
		out.height = height;
		if (b->pages == NULL && b->data != NULL && b->length >= neededBytes && (((uintptr_t)b->data & 3u) == 0)) {
			out.f32 = (float *)(void *)b->data;
		} else {
			out.bytes = b;
		}
	} else {
		free(heapBuf);
		return;
	}

	PbjInput inputs[PBJ_MAX_INPUTS];
	void *aliasCopies[PBJ_MAX_INPUTS];
	memset(inputs, 0, sizeof(inputs));
	memset(aliasCopies, 0, sizeof(aliasCopies));
	pbj_bind_inputs(&parsed, shaderData, target, 0, inputs, aliasCopies);

	PbjParam params[PBJ_MAX_PARAMS];
	pbj_bind_params(&parsed, shaderData, params);

	/* Finalize BitmapData target write preparation after all inputs are read/copied */
	if (targetBd != NULL) {
		BITMAP_SETTLE(targetBd);
		BITMAP_WRITTEN(targetBd);
		out.u32 = targetBd->pixels;
	}

	/* Dispatch to AOT kernel if registered, else generic interpreter */
	uint64_t hash = pbj_hash64(raw, byteCode->length);
	PbjAotFn aot = pbj_find_aot(hash);
	if (aot != NULL) {
		pbjLastAot = true;
		aot(inputs, parsed.inputCount, params, parsed.paramCount, &out);
	} else {
		pbj_interpret(&parsed, raw + parsed.codeOffset, parsed.opCount,
			inputs, parsed.inputCount, params, parsed.paramCount, &out);
	}

	for (int32_t i = 0; i < PBJ_MAX_INPUTS; i++) {
		if (aliasCopies[i] != NULL) {
			free(aliasCopies[i]);
		}
	}
	free(heapBuf);
}

void ShaderJobNative_runFilter(As3Bytes *byteCode, void *shaderData,
	BitmapData *target, BitmapData *source,
	int32_t sx, int32_t sy, int32_t sw, int32_t sh, int32_t dx, int32_t dy)
{
	pbjLastAot = false;
	if (byteCode == NULL || byteCode->length < 6 || target == NULL || source == NULL) {
		return;
	}
	/* Clip sourceRect against source and destPoint against target */
	if (sx < 0) {
		dx -= sx;
		sw += sx;
		sx = 0;
	}
	if (sy < 0) {
		dy -= sy;
		sh += sy;
		sy = 0;
	}
	if (dx < 0) {
		sx -= dx;
		sw += dx;
		dx = 0;
	}
	if (dy < 0) {
		sy -= dy;
		sh += dy;
		dy = 0;
	}
	if (sx + sw > source->width) {
		sw = source->width - sx;
	}
	if (sy + sh > source->height) {
		sh = source->height - sy;
	}
	if (dx + sw > target->width) {
		sw = target->width - dx;
	}
	if (dy + sh > target->height) {
		sh = target->height - dy;
	}
	if (sw <= 0 || sh <= 0) {
		return;
	}

	uint8_t *heapBuf = NULL;
	const uint8_t *raw = NULL;
	if (byteCode->pages == NULL && byteCode->data != NULL) {
		raw = (const uint8_t *)byteCode->data;
	} else {
		heapBuf = (uint8_t *)malloc(byteCode->length);
		if (heapBuf == NULL) {
			return;
		}
		As3Bytes_copyOut(byteCode, 0, heapBuf, byteCode->length);
		raw = heapBuf;
	}

	PbjParsed parsed;
	if (!pbj_parse_header(raw, byteCode->length, &parsed)) {
		free(heapBuf);
		return;
	}

	BITMAP_READ(source);
	BITMAP_SETTLE(source);
	if (source->pixels == NULL) {
		free(heapBuf);
		return;
	}

	PbjInput inputs[PBJ_MAX_INPUTS];
	void *aliasCopies[PBJ_MAX_INPUTS];
	memset(inputs, 0, sizeof(inputs));
	memset(aliasCopies, 0, sizeof(aliasCopies));

	/* Input 0 of a ShaderFilter is always the filtered source image region */
	bool fullSrc = (sx == 0 && sy == 0 && sw == source->width && sh == source->height);
	inputs[0].width = sw;
	inputs[0].height = sh;
	inputs[0].channels = 4;
	if (fullSrc && source != target) {
		inputs[0].u32 = source->pixels;
	} else {
		uint32_t *srcCopy = (uint32_t *)malloc((size_t)sw * (size_t)sh * sizeof(uint32_t));
		if (srcCopy == NULL) {
			free(heapBuf);
			return;
		}
		for (int32_t row = 0; row < sh; row++) {
			memcpy(srcCopy + (size_t)row * (size_t)sw,
				source->pixels + (size_t)(sy + row) * (size_t)source->width + (size_t)sx,
				(size_t)sw * sizeof(uint32_t));
		}
		aliasCopies[0] = srcCopy;
		inputs[0].u32 = srcCopy;
	}
	int32_t inputCount = parsed.inputCount > 0 ? parsed.inputCount : 1;
	pbj_bind_inputs(&parsed, shaderData, target, 1, inputs, aliasCopies);

	PbjParam params[PBJ_MAX_PARAMS];
	pbj_bind_params(&parsed, shaderData, params);

	BITMAP_SETTLE(target);
	BITMAP_WRITTEN(target);
	if (target->pixels == NULL) {
		for (int32_t i = 0; i < PBJ_MAX_INPUTS; i++) {
			if (aliasCopies[i] != NULL) {
				free(aliasCopies[i]);
			}
		}
		free(heapBuf);
		return;
	}

	bool fullDst = (dx == 0 && dy == 0 && sw == target->width && sh == target->height);
	uint32_t *dstTmp = NULL;
	PbjOutput out;
	memset(&out, 0, sizeof(out));
	out.width = sw;
	out.height = sh;
	out.channels = parsed.dstChannels;
	out.transparent = target->transparent;
	if (fullDst) {
		out.u32 = target->pixels;
	} else {
		dstTmp = (uint32_t *)malloc((size_t)sw * (size_t)sh * sizeof(uint32_t));
		if (dstTmp == NULL) {
			for (int32_t i = 0; i < PBJ_MAX_INPUTS; i++) {
				if (aliasCopies[i] != NULL) {
					free(aliasCopies[i]);
				}
			}
			free(heapBuf);
			return;
		}
		out.u32 = dstTmp;
	}

	uint64_t hash = pbj_hash64(raw, byteCode->length);
	PbjAotFn aot = pbj_find_aot(hash);
	if (aot != NULL) {
		pbjLastAot = true;
		aot(inputs, inputCount, params, parsed.paramCount, &out);
	} else {
		pbj_interpret(&parsed, raw + parsed.codeOffset, parsed.opCount,
			inputs, inputCount, params, parsed.paramCount, &out);
	}

	if (dstTmp != NULL) {
		for (int32_t row = 0; row < sh; row++) {
			memcpy(target->pixels + (size_t)(dy + row) * (size_t)target->width + (size_t)dx,
				dstTmp + (size_t)row * (size_t)sw,
				(size_t)sw * sizeof(uint32_t));
		}
		free(dstTmp);
	}
	for (int32_t i = 0; i < PBJ_MAX_INPUTS; i++) {
		if (aliasCopies[i] != NULL) {
			free(aliasCopies[i]);
		}
	}
	free(heapBuf);
}
