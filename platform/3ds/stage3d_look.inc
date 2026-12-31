/* TWO EFFECTS ON A FINISHED STAGE3D PICTURE that the game does not have itself: corners get less light (ambient occlusion),
   bright places shine on what is around them (bloom). Off unless the game's port/ asks: PortHooks_stage3dLook.
   Included by stage3d_pica.inc.

   The passes are CitroGX's (EstebanPdN, https://github.com/EstebanPdN/CitroGX, src/post.cpp, chapters 26 and 27 of its book;
   MIT, docs/CITROGX_LICENSE.txt), written again for citro3d. New here: Stage3D's depth is 0 at the camera, and its games put the
   camera's near plane where they like, so the depths that are looked at move with the scene (lookRange).

   ADAPTATION: the PC and Flash draw neither. */

#define LOOK_STEP 3 /* texels between a place and the neighbours it is compared with */

static struct {
	C3D_Tex tex[5]; /* 0 1 2: half the picture's size (shade, blur, depths); 3 4: a quarter (the glow, back and forth) */
	C3D_RenderTarget *rt[5];
	bool made[2], failed;
	shaderProgram_s program;
	DVLB_s *binary;
	u32 *file;
	float *corners;
	u16 *indices;
	int range;
} look3d;

/* an input of a combiner: where from, and which part of it. The numbers of a part are GPU_TEVOP_RGB's, or GPU_TEVOP_A's */
#define LOOK(source, part) ((source) | (part) << 8)
#define LOOK_BEFORE LOOK(GPU_PREVIOUS, 0)
#define LOOK_FIXED LOOK(GPU_CONSTANT, 0)

static void look_rgb(int stage, GPU_COMBINEFUNC f, GPU_TEVSCALE scale, int a, int b, int c)
{
	C3D_TexEnv *e = C3D_GetTexEnv(stage);
	C3D_TexEnvSrc(e, C3D_RGB, (GPU_TEVSRC)(a & 255), (GPU_TEVSRC)(b & 255), (GPU_TEVSRC)(c & 255));
	C3D_TexEnvOpRgb(e, (GPU_TEVOP_RGB)(a >> 8), (GPU_TEVOP_RGB)(b >> 8), (GPU_TEVOP_RGB)(c >> 8));
	C3D_TexEnvFunc(e, C3D_RGB, f);
	C3D_TexEnvScale(e, C3D_RGB, scale);
}

static void look_alpha(int stage, GPU_COMBINEFUNC f, GPU_TEVSCALE scale, int a, int b, int c)
{
	C3D_TexEnv *e = C3D_GetTexEnv(stage);
	C3D_TexEnvSrc(e, C3D_Alpha, (GPU_TEVSRC)(a & 255), (GPU_TEVSRC)(b & 255), (GPU_TEVSRC)(c & 255));
	C3D_TexEnvOpAlpha(e, (GPU_TEVOP_A)(a >> 8), (GPU_TEVOP_A)(b >> 8), (GPU_TEVOP_A)(c >> 8));
	C3D_TexEnvFunc(e, C3D_Alpha, f);
	C3D_TexEnvScale(e, C3D_Alpha, scale);
}

/* the constant of a stage, four bytes */
static void look_fixed(int stage, int r, int g, int b, int a)
{
	C3D_TexEnvColor(C3D_GetTexEnv(stage), (u32)r | (u32)g << 8 | (u32)b << 16 | (u32)a << 24);
}

static void look_stages(void)
{
	for (int i = 0; i < 6; i++) {
		C3D_TexEnvInit(C3D_GetTexEnv(i));
	}
}

/* target i with a size of w x h; -> false: no room */
static bool look_target(int i, int w, int h)
{
	if (!Gpu3ds_vramRoom((size_t)w * (size_t)h * 4u) || !C3D_TexInitVRAM(&look3d.tex[i], (u16)w, (u16)h, GPU_RGBA8)) {
		return false;
	}
	C3D_TexSetWrap(&look3d.tex[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	look3d.rt[i] = C3D_RenderTargetCreateFromTex(&look3d.tex[i], GPU_TEXFACE_2D, 0, -1);
	if (look3d.rt[i] == NULL) {
		C3D_TexDelete(&look3d.tex[i]);
		return false;
	}
	return true;
}

static void look_free(void)
{
	for (int i = 0; i < 5; i++) {
		if (look3d.rt[i] != NULL) {
			C3D_RenderTargetDelete(look3d.rt[i]);
			C3D_TexDelete(&look3d.tex[i]);
			look3d.rt[i] = NULL;
		}
	}
	look3d.made[0] = look3d.made[1] = look3d.failed = false;
}

/* the vertex program: a rectangle over the target, and three places in textures, each scaled and moved by a constant */
static bool look_program(void)
{
	if (look3d.binary != NULL) {
		return true;
	}
	static const u8 all = PICA_SWIZZLE(0, 1, 2, 3);
	PicaShader s;
	Pica_shaderInit(&s);
	PicaProgram *p = &s.program;
	/* c3 = -1, 2, 1, -0.5: the corner 0..1 becomes -1..1, z = -0.5, w = 1 */
	bool ok = s3d_emit_bin(p, AGAL_MUL, PICA_DST_TEMP(0), 0xF, PICA_SRC_CONSTANT(3), PICA_SWIZZLE(1, 1, 1, 1), false, PICA_SRC_VERTEX_ATTR(0), all, false) &&
		s3d_emit_bin(p, AGAL_ADD, PICA_DST_TEMP(0), 0xF, PICA_SRC_CONSTANT(3), PICA_SWIZZLE(0, 0, 0, 0), false, PICA_SRC_TEMP(0), all, false) &&
		s3d_emit_mov(p, PICA_DST_TEMP(0), 0x3, PICA_SRC_CONSTANT(3), PICA_SWIZZLE(3, 3, 3, 2), false) &&
		s3d_emit_mov(p, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(0), all, false);
	for (u8 i = 0; i < 3 && ok; i++) {
		ok = s3d_emit_bin(p, AGAL_MUL, PICA_DST_TEMP(1), 0xF, PICA_SRC_CONSTANT(i), all, false, PICA_SRC_VERTEX_ATTR(0), all, false) &&
			s3d_emit_bin(p, AGAL_ADD, PICA_DST_OUTPUT(i + 1), 0xF, PICA_SRC_CONSTANT(i), PICA_SWIZZLE(2, 3, 2, 3), false, PICA_SRC_TEMP(1), all, false);
	}
	ok = ok && Pica_programEnd(p);
	static const int type[4] = {RESULT_POSITION, RESULT_TEXCOORD0, RESULT_TEXCOORD1, RESULT_TEXCOORD2};
	for (int i = 0; i < 4; i++) {
		s.outputs[i] = (PicaOutput){(u8)type[i], (u8)i, 0xF};
	}
	s.outputCount = 4;
	s.inputMask = 1;
	look3d.file = malloc(4096);
	look3d.corners = Gpu3ds_linearAlloc(8 * sizeof(float));
	look3d.indices = Gpu3ds_linearAlloc(6 * sizeof(u16));
	if (!ok || look3d.file == NULL || look3d.corners == NULL || look3d.indices == NULL || Pica_writeShader(&s, look3d.file, 4096) == 0) {
		return false;
	}
	static const float corners[8] = {0, 0, 1, 0, 0, 1, 1, 1};
	static const u16 indices[6] = {0, 1, 2, 2, 1, 3};
	memcpy(look3d.corners, corners, sizeof corners);
	memcpy(look3d.indices, indices, sizeof indices);
	GSPGPU_FlushDataCache(look3d.corners, sizeof corners);
	GSPGPU_FlushDataCache(look3d.indices, sizeof indices);
	look3d.binary = DVLB_ParseFile(look3d.file, 4096);
	if (look3d.binary == NULL) {
		return false;
	}
	shaderProgramInit(&look3d.program);
	shaderProgramSetVsh(&look3d.program, &look3d.binary->DVLE[0]);
	return true;
}

/* where a unit reads: from (x, y), w x h of the texture for the whole rectangle */
static void look_read(int unit, C3D_Tex *tex, bool smooth, float x, float y, float w, float h)
{
	C3D_TexSetFilter(tex, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
	C3D_TexBind(unit, tex);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, unit, w, h, x, y);
}

/* into w x h pixels of a target, from its first row on; write: 7 the colour, 8 the alpha, 15 both */
static void look_draw(C3D_FrameBuf *into, int w, int h, int write, GPU_BLENDFACTOR from, GPU_BLENDFACTOR to)
{
	C3D_SetFrameBuf(into);
	C3D_SetViewport(0, 0, (u32)w, (u32)h);
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	C3D_DepthTest(false, GPU_ALWAYS, (GPU_WRITEMASK)write);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, from, to, GPU_ONE, GPU_ZERO);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, 3, -1.0f, 2.0f, 1.0f, -0.5f);
	C3D_DrawElements(GPU_TRIANGLES, 6, C3D_UNSIGNED_SHORT, look3d.indices);
}

/* three places on a line through a texel of target `from`, their mean into target `to`; w x h: the part of both that is used */
static void look_blur(int from, int to, int w, int h, bool vertical, float texels, int centre, int side)
{
	C3D_Tex *t = &look3d.tex[from];
	const float pw = (float)w / (float)t->width, ph = (float)h / (float)t->height;
	const float dx = vertical ? 0.0f : texels / (float)t->width, dy = vertical ? texels / (float)t->height : 0.0f;
	look_stages();
	for (int i = 0; i < 3; i++) {
		const float d = i == 0 ? 0.0f : i == 1 ? -1.0f : 1.0f;
		look_read(i, t, true, d * dx, d * dy, pw, ph);
		look_rgb(i, i == 0 ? GPU_MODULATE : GPU_MULTIPLY_ADD, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0 + i, 0), LOOK_FIXED, LOOK_BEFORE);
		look_alpha(i, GPU_REPLACE, GPU_TEVSCALE_1, LOOK_FIXED, 0, 0);
		const int k = i == 0 ? centre : side;
		look_fixed(i, k, k, k, k);
	}
	look_draw(&look3d.rt[to]->frameBuf, w, h, 15, GPU_ONE, GPU_ZERO);
}

/* stage `at` and the ones after it multiply by 2^power, at most 4 of them */
static void look_enlarge(void (*part)(int, GPU_COMBINEFUNC, GPU_TEVSCALE, int, int, int), int power, GPU_COMBINEFUNC first, int a, int b)
{
	for (int i = 0; i < 4; i++) {
		const GPU_TEVSCALE by = power >= 2 ? GPU_TEVSCALE_4 : power == 1 ? GPU_TEVSCALE_2 : GPU_TEVSCALE_1;
		power -= power >= 2 ? 2 : power;
		part(i, i == 0 ? first : GPU_REPLACE, by, i == 0 ? a : LOOK_BEFORE, i == 0 ? b : 0, 0);
	}
}

/* The scene's depths that the shade looks at. D = 1 - depth is nearly (near plane / distance), and a flat surface is straight in
   it. The combiners have 8 bits, so two stretches are kept with full steps: 256 D / 2^range from 0 to 1, and from 1 to 2. The
   range is the one that has the nearest object's middle, as far as the matrices in the first constants say it. */
static void look_range(void)
{
	float nearest = 0.0f;
	for (int i = 0; i < s3dCmdCount; i++) {
		const S3DCmd *c = s3d_cmd_at(i);
		if (c->isClear || c->rtIdx >= 0 || !c->depthMask || c->vconstCount < 4) {
			continue;
		}
		const float z = c->vconst[11], w = c->vconst[15];
		if (w > 0.0f && z > 0.0f && z < w && 1.0f - z / w > nearest) {
			nearest = 1.0f - z / w;
		}
	}
	const float v = nearest * 256.0f;
	while (look3d.range < 5 && v >= (float)(2 << look3d.range)) {
		look3d.range++;
	}
	while (look3d.range > 0 && v < 0.7f * (float)(1 << look3d.range)) { /* (not back and forth at a border) */
		look3d.range--;
	}
}

/* target 0's red: how much light the corners lose; its green and blue, and target 2's colour and alpha: the two stretches */
static void look_corners(C3D_Tex *depth, int w, int h, float strength)
{
	const float tw = (float)depth->width, th = (float)depth->height, sw = (float)look3d.tex[2].width, sh = (float)look3d.tex[2].height;
	const float pw = (float)w / sw, ph = (float)h / sh;
	const int k = look3d.range, part = 255 >> k;

	/* texel n is pixel 2 n: with an uneven step a long floor gets bands. Memory: green the highest byte of a depth, blue the next */
	enum { TOP = LOOK(GPU_TEXTURE0, GPU_TEVOP_RGB_ONE_MINUS_SRC_G), NEXT = LOOK(GPU_TEXTURE0, GPU_TEVOP_RGB_ONE_MINUS_SRC_B),
		TOP_A = LOOK(GPU_TEXTURE0, GPU_TEVOP_A_ONE_MINUS_SRC_G), NEXT_A = LOOK(GPU_TEXTURE0, GPU_TEVOP_A_ONE_MINUS_SRC_B) };
	const int first = 1 << k;
	look_stages();
	look_read(0, depth, false, -0.5f / tw, -0.5f / th, 2.0f * (float)w / tw, 2.0f * (float)h / th);
	look_enlarge(look_rgb, 8 - k, GPU_REPLACE, TOP, 0);
	look_rgb(4, GPU_MULTIPLY_ADD, GPU_TEVSCALE_1, NEXT, LOOK_FIXED, LOOK_BEFORE);
	look_fixed(4, part, part, part, 255);
	look_draw(&look3d.rt[2]->frameBuf, w, h, 7, GPU_ONE, GPU_ZERO);
	/* the second: red says whether the first is over. Before that the next byte is not wanted */
	look_stages();
	look_enlarge(look_rgb, 8, GPU_SUBTRACT, TOP, LOOK_FIXED);
	look_enlarge(look_alpha, 8 - k, GPU_SUBTRACT, TOP_A, LOOK_FIXED);
	look_fixed(0, first - 1, first - 1, first - 1, first);
	look_rgb(4, GPU_MODULATE, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK_FIXED, 0);
	look_alpha(4, GPU_REPLACE, GPU_TEVSCALE_1, LOOK_BEFORE, 0, 0);
	look_fixed(4, part, part, part, 255);
	look_alpha(5, GPU_MULTIPLY_ADD, GPU_TEVSCALE_1, LOOK(GPU_PREVIOUS, GPU_TEVOP_A_SRC_R), NEXT_A, LOOK_BEFORE);
	look_draw(&look3d.rt[2]->frameBuf, w, h, 8, GPU_ONE, GPU_ZERO);

	/* both, a twentieth farther than they are, for the last pass */
	look_stages();
	look_read(0, &look3d.tex[2], false, 0, 0, pw, ph);
	look_rgb(0, GPU_SUBTRACT, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, GPU_TEVOP_RGB_SRC_ALPHA), LOOK_FIXED, 0);
	look_fixed(0, 255, 255, 18, 255);
	look_rgb(1, GPU_MULTIPLY_ADD, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, 0), LOOK_FIXED, LOOK_BEFORE);
	look_fixed(1, 0, 243, 0, 255);
	look_draw(&look3d.rt[0]->frameBuf, w, h, 15, GPU_ONE, GPU_ZERO);

	/* A place is compared with the mean of its two neighbours: the same on a flat surface, farther in a corner. A half is zero
	   here. A mean that is more than a twentieth nearer is another object, and its shade is taken away again */
	for (int vertical = 0; vertical < 2; vertical++) {
		const float dx = vertical ? 0.0f : LOOK_STEP / sw, dy = vertical ? LOOK_STEP / sh : 0.0f;
		look_stages();
		look_read(0, &look3d.tex[2], false, -dx, -dy, pw, ph);
		look_read(1, &look3d.tex[2], false, dx, dy, pw, ph);
		look_read(2, &look3d.tex[2], false, 0, 0, pw, ph);
		look_rgb(0, GPU_INTERPOLATE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, 0), LOOK(GPU_TEXTURE1, 0), LOOK_FIXED);
		look_alpha(0, GPU_INTERPOLATE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, 0), LOOK(GPU_TEXTURE1, 0), LOOK_FIXED);
		look_fixed(0, 128, 128, 128, 128);
		look_rgb(1, GPU_ADD_SIGNED, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK(GPU_TEXTURE2, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR), 0);
		look_alpha(1, GPU_ADD_SIGNED, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK(GPU_TEXTURE2, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA), 0);
		look_rgb(2, GPU_ADD_SIGNED, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_ALPHA), 0);
		look_alpha(2, GPU_MODULATE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE2, GPU_TEVOP_A_SRC_B), LOOK_FIXED, 0);
		look_fixed(2, 127, 127, 127, 48);
		look_rgb(3, GPU_SUBTRACT, GPU_TEVSCALE_4, LOOK_BEFORE, LOOK_FIXED, 0);
		look_alpha(3, GPU_MULTIPLY_ADD, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE2, 0), LOOK_FIXED, LOOK_BEFORE);
		look_fixed(3, 127, 127, 127, 48);
		look_rgb(4, GPU_MODULATE, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK_FIXED, 0);
		look_alpha(4, GPU_SUBTRACT, GPU_TEVSCALE_4, LOOK(GPU_PREVIOUS, GPU_TEVOP_A_SRC_R), LOOK_BEFORE, 0);
		look_fixed(4, (int)(strength * 255.0f), 0, 0, 255);
		look_rgb(5, GPU_SUBTRACT, GPU_TEVSCALE_4, LOOK_BEFORE, LOOK(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_ALPHA), 0);
		look_alpha(5, GPU_REPLACE, GPU_TEVSCALE_1, LOOK_FIXED, 0, 0);
		look_draw(&look3d.rt[0]->frameBuf, w, h, 7, GPU_ONE, GPU_ONE);
	}
	look_blur(0, 1, w, h, false, 1.4f, 95, 80);
	look_blur(1, 0, w, h, true, 1.4f, 95, 80);
}

/* target 3: what is brighter than the threshold, spread about 20 pixels wide */
static void look_glow(C3D_Tex *picture, int w, int h, float threshold)
{
	const int half = look3d.tex[0].width, halfH = look3d.tex[0].height, side = look3d.tex[3].width, sideH = look3d.tex[3].height;
	look_stages();
	look_read(0, picture, true, 0, 0, (float)w / (float)picture->width, (float)h / (float)picture->height);
	look_rgb(0, GPU_REPLACE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, 0), 0, 0);
	look_draw(&look3d.rt[0]->frameBuf, half, halfH, 15, GPU_ONE, GPU_ZERO);
	look_stages();
	look_read(0, &look3d.tex[0], true, 0, 0, 1, 1);
	look_rgb(0, GPU_REPLACE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, 0), 0, 0);
	look_alpha(0, GPU_INTERPOLATE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, GPU_TEVOP_A_SRC_R), LOOK(GPU_TEXTURE0, GPU_TEVOP_A_SRC_G), LOOK_FIXED);
	look_fixed(0, 128, 128, 128, 128);
	const int least = (int)(threshold * 255.0f);
	look_rgb(1, GPU_REPLACE, GPU_TEVSCALE_1, LOOK_BEFORE, 0, 0);
	look_alpha(1, GPU_SUBTRACT, GPU_TEVSCALE_2, LOOK_BEFORE, LOOK_FIXED, 0);
	look_fixed(1, least, least, least, least);
	look_rgb(2, GPU_MODULATE, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_ALPHA), 0);
	look_draw(&look3d.rt[3]->frameBuf, side, sideH, 15, GPU_ONE, GPU_ZERO);
	static const float texels[3] = {1.3333f, 3.2f, 6.5f};
	for (int i = 0; i < 3; i++) {
		look_blur(3, 4, side, sideH, false, texels[i], 76, 90);
		look_blur(4, 3, side, sideH, true, texels[i], 76, 90);
	}
}

/* The effects on one eye's finished picture: w x h pixels of `tex` and of its depth. The targets are made at the first call; without
   room for them the picture stays as it is. */
static void s3d_look(C3D_FrameBuf *fb, C3D_Tex *tex, int w, int h)
{
	const Stage3DLook want = Port_stage3dLook();
	const bool corners = want.corners > 0.0f && fb->depthBuf != NULL && fb->depthFmt == GPU_RB_DEPTH24_STENCIL8, glow = want.glow > 0.0f;
	if ((!corners && !glow) || look3d.failed) {
		return;
	}
	const int hw = tex->width / 2, hh = tex->height / 2;
	if (!look3d.made[0] || (glow && !look3d.made[1])) {
		bool ok = look_program();
		for (int i = look3d.made[0] ? 3 : 0; i < (glow ? 5 : 3) && ok; i++) {
			ok = look_target(i, i < 3 ? hw : hw / 2, i < 3 ? hh : hh / 2);
		}
		if (!ok) {
			look_free();
			look3d.failed = true;
			pica_note("Stage3D PICA: no room for the corners' shade and the glow; the picture stays as the game drew it");
			return;
		}
		look3d.made[0] = true, look3d.made[1] = look3d.made[1] || glow;
		pica_note("Stage3D PICA: corners %.2f, glow %.2f, targets of %dx%d", (double)want.corners, (double)want.glow, hw, hh);
	}
	C3D_BindProgram(&look3d.program);
	C3D_AttrInfo attr;
	AttrInfo_Init(&attr);
	AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 2);
	C3D_SetAttrInfo(&attr);
	C3D_BufInfo buf;
	BufInfo_Init(&buf);
	BufInfo_Add(&buf, look3d.corners, 2 * sizeof(float), 1, 0x0);
	C3D_SetBufInfo(&buf);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_StencilTest(false, GPU_ALWAYS, 0, 0, 0);
	C3D_TexEnvBufUpdate(C3D_Both, 0);
	if (glow) {
		look_glow(tex, w, h, want.threshold);
	}
	if (corners) {
		/* the depth buffer is a texture with its bytes in the colours; the targets have a few texels more than the picture needs, for
		   the blur and the neighbours of the last ones */
		static C3D_Tex depth; /* (citro3d keeps the address of what is bound) */
		depth = *tex;
		depth.data = fb->depthBuf;
		const int pw = w / 2 + 6 < hw ? w / 2 + 6 : hw, ph = h / 2 + 6 < hh ? h / 2 + 6 : hh;
		look_range();
		look_corners(&depth, pw, ph, want.corners > 1.0f ? 1.0f : want.corners);
		/* the blur carries shade over the edge of a near object: it goes where the blurred depth is the nearer one */
		const float sw = (float)w / (2.0f * (float)hw), sh = (float)h / (2.0f * (float)hh);
		look_stages();
		look_read(0, &look3d.tex[0], true, 0, 0, sw, sh);
		look_read(1, &look3d.tex[2], false, 0, 0, sw, sh);
		look_rgb(0, GPU_SUBTRACT, GPU_TEVSCALE_4, LOOK(GPU_TEXTURE0, GPU_TEVOP_RGB_SRC_G), LOOK(GPU_TEXTURE1, 0), 0);
		look_alpha(0, GPU_SUBTRACT, GPU_TEVSCALE_4, LOOK(GPU_TEXTURE0, GPU_TEVOP_A_SRC_B), LOOK(GPU_TEXTURE1, 0), 0);
		look_rgb(1, GPU_ADD, GPU_TEVSCALE_1, LOOK_BEFORE, LOOK(GPU_PREVIOUS, GPU_TEVOP_RGB_SRC_ALPHA), 0);
		look_rgb(2, GPU_SUBTRACT, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, GPU_TEVOP_RGB_SRC_R), LOOK_BEFORE, 0);
		look_rgb(3, GPU_REPLACE, GPU_TEVSCALE_1, LOOK(GPU_PREVIOUS, GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR), 0, 0);
		look_draw(fb, w, h, 7, GPU_DST_COLOR, GPU_ZERO);
	}
	if (glow) { /* less where it is bright already */
		const int g = (int)((want.glow > 1.0f ? 1.0f : want.glow) * 255.0f);
		look_stages();
		look_read(0, &look3d.tex[3], true, 0, 0, 1, 1);
		look_rgb(0, GPU_MODULATE, GPU_TEVSCALE_1, LOOK(GPU_TEXTURE0, 0), LOOK_FIXED, 0);
		look_fixed(0, g, g, g, 255);
		look_draw(fb, w, h, 7, GPU_ONE_MINUS_DST_COLOR, GPU_ONE);
	}
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	s3d_tex_bind(1, NULL);
	s3d_tex_bind(2, NULL);
	s3dPendingDraws = true;
	memset(s3dLastVValid, 0, sizeof s3dLastVValid);
}
