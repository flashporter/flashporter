"""Regression tests for 3DS PICA200 Stage3D invariants (platform/3ds/stage3d_pica.inc).

The PICA200 backend compiles only for ARM/libctru (3DS) and does not run on PC,
so—following test_gpu_frame_start.py—these tests verify the structural safety and
performance invariants that caught real New 3DS hardware bugs:

    python -m unittest tools.tests.test_stage3d_pica
"""
import re
import unittest
from pathlib import Path

PICA = (Path(__file__).resolve().parents[2] / "platform/3ds/stage3d_pica.inc").read_text(encoding="utf-8")


def fn_body(name: str) -> str:
    m = re.search(r"^(?:static )?[\w\s\*]+?\b%s\([^;]*?\)\n\{\n(.*?)^\}" % re.escape(name), PICA, re.S | re.M)
    if not m:
        raise AssertionError(f"function {name} not found in stage3d_pica.inc")
    return re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)


class Stage3dPicaRegressions(unittest.TestCase):
    def test_vbo_and_ibo_reclaim_stale_linear_buffers(self):
        """Replacing large procedural VBOs (e.g. FractalTree regenerate) must evict stale
        linear buffers instead of failing linearAlloc and falling back to CPU software draw."""
        vbo = fn_body("s3d_get_vbo_entry")
        ibo = fn_body("s3d_find_ibo")
        self.assertIn("s3d_linear_alloc_buf(bytes)", vbo)
        self.assertIn("s3d_linear_alloc_buf(bytes)", ibo)

        alloc = fn_body("s3d_linear_alloc_buf")
        self.assertIn("s3d_free_retired()", alloc)
        self.assertIn("s3d_buf_drop(2)", alloc)
        self.assertIn("s3d_tex_drop(2)", alloc)
        # Idle==1 eviction is only safe outside C3D_FrameBegin after syncing the GPU.
        self.assertIn("if (mem == NULL && !inRender)", alloc)
        self.assertLess(alloc.index("C3D_FrameSync()"), alloc.index("s3d_buf_drop(1)"))
        self.assertLess(alloc.index("s3d_free_retired_now()"), alloc.index("s3d_buf_drop(1)"))

        drop = fn_body("s3d_buf_drop")
        self.assertIn("renderFrame - e->lastFrame >= idle", drop)
        self.assertIn("s3dBufMap[m] = 0", drop)

    def test_vram_texture_promotion_reserves_room_for_right_eye_stereo(self):
        """Frame-0 static texture VRAM promotion must keep enough headroom for the primary
        target, Bloom RTTs, and the right-eye stereo target (TerrainDemo regression)."""
        tex = fn_body("s3d_get_tex2d_lim")
        self.assertIn("!s3dRightEyeDone ? (2560u * 1024u) : (1024u * 1024u)", tex)
        self.assertIn("Gpu3ds_vramRoom((size_t)totalBytes + vramReserve)", tex)
        # Dynamic textures whose gen changes must demote out of VRAM so updates never stall on DMA.
        # (and one drawn in this frame already gets another copy: stage3d3ds/case_texture_twice.c)
        self.assertIn("e->gen != bd->gen && (e->inVram || e->lastFrame == renderFrame)", tex)
        self.assertIn("forceLinear = true", tex)

        eye = fn_body("s3d_ensure_target_eye")
        self.assertIn("s3dRightEyeDone = true", eye)

    def test_tbn_sh1pass_avoids_r10_collision_with_shadow_varying(self):
        """Unified 1-pass shadow receiver (SH1PASS) on litHasTbn meshes (PerelithKnightMD2)
        must route TBN row 2 to r7 only when maxTemp < 7 and TBN varyings don't alias shadowVary."""
        vary = fn_body("s3d_vary_temp")
        self.assertIn("s3dTbn2InR7 ? PICA_DST_TEMP(7) : PICA_DST_TEMP(10)", vary)

        vsh = fn_body("s3d_compile_vsh")
        self.assertIn("s3dTbn2InR7 = false;", vsh)
        self.assertIn(
            "bool allowTbnShadow = (flags & S3D_VPROG_SH1PASS) != 0 && !wantBump && shadowVary < 8 && maxTemp < 7;",
            vsh,
        )
        self.assertIn("ta != shadowVary && tb != shadowVary && tc != shadowVary", vsh)
        self.assertIn("uint8_t tbn2Reg = s3dTbn2InR7 ? PICA_SRC_TEMP(7) : PICA_SRC_TEMP(10);", vsh)

    def test_skybox_f24_far_clip_pin_linear_and_zero_convergence(self):
        """Real PICA200 24-bit float vertex shaders far-clip skybox corners at far/sqrt(3);
        skybox must pin z=(1-c92.x)*w, use GPU_LINEAR, 4x4 subdivision, and zero stereo convergence."""
        vsh = fn_body("s3d_compile_vsh")
        self.assertIn("(flags & S3D_VPROG_SKYBOX) != 0", vsh)
        self.assertIn("PICA_DST_TEMP(14), 0x2, PICA_SRC_TEMP(14), PICA_SWIZZLE(3, 3, 3, 3)", vsh)

        sky = fn_body("s3d_try_queue_skybox_2d")
        self.assertIn("c->isSkybox = true;", sky)
        self.assertIn("c->fplan.sampFlags = (1u << 28);", sky)
        self.assertIn("SKY_SUB = 4", sky)

        replay = fn_body("s3d_replay_frame")
        self.assertIn("c->vconst[15] >= 1.0f && c->vconst[15] <= 10000.0f", replay)

        target = fn_body("s3d_replay_target")
        self.assertIn("float drawConv = (c->rttTex[0] >= 0 || c->rttTex[1] >= 0 || c->isSkybox) ? 0.0f : zConv;", target)

    def test_lower_3d_replay_allows_240px_bottom_screen_height(self):
        """Lower 3DS screen (240px tall) borrows s3dTarget[0]'s 256px depth buffer; rejecting
        height != 256 froze ShallowWater's live bottom screen black."""
        lower = fn_body("s3d_replay_lower")
        self.assertIn("lower.target->frameBuf.height > s3dTarget[0]->frameBuf.height", lower)
        self.assertNotIn("lower.target->frameBuf.height != s3dTarget[0]->frameBuf.height", lower)
        self.assertIn("lower.target->frameBuf.depthBuf = kept.depthBuf;", lower)

    def test_heavy_tanlit_requires_bump_normal_for_point_light_safety(self):
        """Non-normal-mapped litTangentLights shaders (Sponza floor torchlight) must not enable
        canTanFast without hasBumpNormal, or usePointPos drops and floor PointLights go dark."""
        draw = fn_body("s3d_hw_draw")
        self.assertIn("bool canTanFast = heavyNoBump && hasBumpNormal && prePlan.litTangentLights;", draw)
        self.assertIn("bool usePointPos = hasPointLight && (!prePlan.litTangentLights || (!wantBump && !canTanFast))", draw)

    def test_real_pica_initializes_unread_temps_and_writes_o0_once(self):
        """Real PICA200 does not zero r0..r15 per vertex and can hang on double o0 writes."""
        vsh = fn_body("s3d_compile_vsh")
        self.assertIn("if (canZeroTemps)", vsh)
        self.assertIn("if ((initMask & (1u << r)) != 0)", vsh)
        # o0 must be written exactly once via r13 with full mask 0xF.
        o0_writes = re.findall(r"PICA_DST_OUTPUT\(0\)", vsh)
        self.assertEqual(len(o0_writes), 1)
        self.assertIn("PICA_DST_OUTPUT(0), 0xF, PICA_SRC_TEMP(13)", vsh)

    def test_tex_cache_avoids_mipmap_thrashing_near_linear_threshold(self):
        """Resident textures must keep their cache hit when linearSpaceFree() hovers near 6 MB
        instead of reallocating and re-swizzling every frame (Basic_Shading 8.6 -> 49.2 FPS)."""
        tex = fn_body("s3d_get_tex2d_lim")
        self.assertIn("me->srcFmt == bd->stage3dFormat && (!me->mip || bd->stage3dMipmap)", tex)
        self.assertIn("fe->srcFmt == bd->stage3dFormat && (!fe->mip || bd->stage3dMipmap)", tex)
        self.assertIn("if (e->srcFmt != bd->stage3dFormat || (e->mip && !bd->stage3dMipmap))", tex)

    def test_c3d_init_scales_cmdbuf_above_default(self):
        """Complex 3D scenes (Sponza, PerelithKnightMD2) need >256 KB command buffer to avoid
        mid-frame PICA queue restarts."""
        main3ds = (Path(__file__).resolve().parents[2] / "platform/flash/main_3ds.c").read_text(encoding="utf-8")
        self.assertIn("C3D_DEFAULT_CMDBUF_SIZE * 4u", main3ds)
        self.assertIn("C3D_DEFAULT_CMDBUF_SIZE * 2u", main3ds)
        self.assertIn("C3D_Init(cmdBufSize);", main3ds)

    def test_additive_light_coalescing_supports_tanlit_and_protects_shadowed_base(self):
        """Additive PointLight coalescing must merge TANLIT pairs without folding indoor point
        lights into shadow-masked base draws."""
        coal = fn_body("s3d_coalesce_additive_lights")
        self.assertIn("bool baseOpaque = (base->blendDst == 0 && base->depthMask && !base->fplan.litShadowMap);", coal)
        self.assertIn("(base->vprog->flags & (S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT)) != 0", coal)
        self.assertIn("(add->vprog->flags & (S3D_VPROG_POINTPOS | S3D_VPROG_TANLIT)) != 0", coal)

    def test_zfade_fog_folding_and_zero_fogmin_extreme_near_remap(self):
        """MultiPass zfade passes fold into hardware GPU_FOG, and fogMin==0 scenes with huge
        far/near ratios (FractalTree) remap near via fogSpan so distant meshes stay lit."""
        replay = fn_body("s3d_replay_frame")
        self.assertIn("s3d_fold_zfade_fog();", replay)
        self.assertIn("s3d_remap_extreme_fog_near();", replay)

        fold = fn_body("s3d_fold_zfade_fog")
        self.assertIn("zf->fplan.zfade", fold)
        self.assertIn("zf->idxCount = 0;", fold)

        remap = fn_body("s3d_remap_extreme_fog_near")
        self.assertIn("float rDist = c->fogMin >= 200.0f ? c->fogMin : fogSpan * 0.125f;", remap)

    def test_as2c_pbj_scanner_searches_library_roots_for_leading_slash_embeds(self):
        """Library classes embedding '/...pbj' (Away3D PBPickingCollider RayTriangleKernel.pbj)
        must resolve against --library roots so AOT compilation never falls back to pbj_interpret."""
        as2c = (Path(__file__).resolve().parents[2] / "tools/as2c/as2c.py").read_text(encoding="utf-8")
        block = as2c.split('if raw_src.startswith(("/", "\\\\")):', 1)[1].split("\n            else:", 1)[0]
        self.assertIn("for lib_dir in libraries:", block)
        self.assertIn("(lib_dir / stripped).resolve()", block)

    def test_depth_pack_uses_c94_not_c92_for_gpu_skinned_shadow_casters(self):
        """GPU-skinned shadow casters set maxConst=94 (hasRel), so depthPack must saturate z via
        c94=(0,1) under S3D_VPROG_DEPTHPACK instead of relying on c92 (PolarBearAWD shadow)."""
        self.assertIn("#define S3D_VPROG_DEPTHPACK", PICA)
        vsh = fn_body("s3d_compile_vsh")
        self.assertIn("if ((flags & S3D_VPROG_DEPTHPACK) != 0)", vsh)
        draw = fn_body("s3d_hw_draw")
        self.assertIn("prePlan.depthPack ? S3D_VPROG_DEPTHPACK", draw)
        depth_vp = fn_body("s3d_get_skin_depth_vprog")
        self.assertIn("S3D_VPROG_DEPTHPACK", depth_vp)

    def test_cpu_skin_draw_caches_paged_as3bytes_via_vbo(self):
        """Paged As3Bytes vertex buffers (PolarBear.awd) must use cached flat float* from
        s3d_get_vbo instead of calling As3Bytes_copyOut per float per vertex."""
        skin = fn_body("s3d_try_skin_draw")
        self.assertIn("posF = (const float *)s3d_get_vbo(posList, &sb);", skin)
        self.assertIn("idxF = (const float *)s3d_get_vbo(idxList, &sb);", skin)
        self.assertIn("wgtF = (const float *)s3d_get_vbo(wgtList, &sb);", skin)

    def test_shadow_pass2_copies_extra_vconst_and_bounds_uploads_by_program(self):
        """Base-pass DCE can strip shadow projection registers (vc13..vc17) while Pass 2
        vprogShadow2 still needs them; s3d_hw_draw must extend c->vconst and both replay
        passes must clamp uploads to each program's own maxConst so c92..c94 stay intact."""
        draw = fn_body("s3d_hw_draw")
        self.assertGreaterEqual(
            draw.count("s3d_copy_vconst_range(c, vertexConstants, c->vconstCount, (int)c->vprogShadow2->maxConst);"),
            2,
        )
        copy_fn = fn_body("s3d_copy_vconst_range")
        self.assertIn("if (toReg > c->vconstCount)", copy_fn)
        replay = fn_body("s3d_replay_target")
        self.assertIn("int baseVcN = (c->vprog != NULL && (int)c->vprog->maxConst < c->vconstCount) ? (int)c->vprog->maxConst : c->vconstCount;", replay)
        flush = fn_body("s3d_flush_shadow_masks")
        self.assertIn("int shVcN = ((int)c->vprogShadow2->maxConst < c->vconstCount) ? (int)c->vprogShadow2->maxConst : c->vconstCount;", flush)

    def test_shadow_subdiv_handles_both_receivers_and_depthpack_casters(self):
        """Giant 2-triangle ground quads (PlaneGeometry(50000,50000) with castsShadows=true)
        clamp corner depths in DepthMapPass and invert shadows unless subdivided in both passes
        with independent cache/VBO slots."""
        sub = fn_body("s3d_shadow_subdiv_quad")
        self.assertIn("int slot = isDepthPass ? 1 : 0;", sub)
        self.assertIn("float wMin = isDepthPass ? 0.01f : 1.0f;", sub)
        replay = fn_body("s3d_replay_target")
        self.assertIn("if (c->fplan.depthPack && s3d_shadow_subdiv_quad(c, c->vprog, true, &depthSubCmd))", replay)
        flush = fn_body("s3d_flush_shadow_masks")
        self.assertIn("if (s3d_shadow_subdiv_quad(c, c->vprogShadow2, false, &subCmd))", flush)

    def test_shadow_pass2_floor_undoes_lit_diff_scale(self):
        """Multi-light scenes divide fconst0 by litDiffScale (2) for TEVSCALE_2; Pass 2
        shadow masks must multiply fconst0 back by litDiffScale so snow shadows don't turn charcoal."""
        flush = fn_body("s3d_flush_shadow_masks")
        self.assertIn("float ambMul = (c->litEnv && c->litDiffScale > 1u) ? (float)c->litDiffScale : 1.0f;", flush)
        self.assertIn("float a = c->fconst0[k] * ambMul;", flush)

    def test_trig_particle_clouds_skip_depthpack_and_use_flat_lit_cap(self):
        """Huge trig-animated particle clouds (3000 snowflakes) must skip DepthMapPass
        (removing noisy dark snow streaks) and drop LightEnv + cap per-draw indices to 90000
        so real New 3DS locks 30 FPS in full 3D stereo."""
        vsh = fn_body("s3d_compile_vsh")
        self.assertIn("out->hasTrig = usesC93;", vsh)
        draw = fn_body("s3d_hw_draw")
        self.assertIn("if (prePlan.depthPack && rtIdx >= 0 && vp->hasTrig && idxCount > 24000)", draw)
        self.assertIn("if (litEnvOk && rtIdx < 0 && !prePlan.hasTex && prePlan.litMatColorReg != 0xFFu &&", draw)
        self.assertIn("if (idxCount > 90000)", draw)


if __name__ == "__main__":
    unittest.main()
