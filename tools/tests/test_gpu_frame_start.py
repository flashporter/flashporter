"""Every GPU frame begins with frame_start (platform/3ds/gpu.c): citro2d and citro3d keep the address of the texture drawn last, also when it
was given back. The console's code does not run on the PC, so this reads it:

    python -m unittest tools.tests.test_gpu_frame_start
"""
import re
import unittest
from pathlib import Path

GPU = (Path(__file__).resolve().parents[2] / "platform/3ds/gpu.c").read_text(encoding="utf-8")


JOBS = (Path(__file__).resolve().parents[2] / "platform/common/tilejobs.h").read_text(encoding="utf-8")


def body(name):
    at = re.search(r"^(?:static )?\w+ %s\([^;]*?\)\n\{\n(.*?)^\}" % name, GPU, re.S | re.M)
    return re.sub(r"/\*.*?\*/", "", at.group(1), flags=re.S)


class FrameStart(unittest.TestCase):
    def test_fragmented_heap_splits_before_evicting_live_textures(self):
        upload = GPU.split("static Tex *texture_upload_now(")[-1].split("\n}", 1)[0]
        self.assertIn("if (!texture_page_init(pg, narrow))", upload)
        self.assertLess(upload.index("texture_page_init(pg, narrow)"), upload.index("squaresOnly = true;"))
        init = body("texture_page_init")
        for guard in ("!triangleTexture", "!narrow", "!squaresOnly", "__ctru_linear_heap_size <= SPARSE_TIGHT_HEAP",
                      "pg->tw * pg->th * 4 >= SPARSE_TIGHT_BYTES", "linearSpaceFree() >="):
            self.assertIn(guard, init)
        self.assertLess(init.index("return C3D_TexInit("), init.index("return tex_init("))
        self.assertNotIn("linear_give", init)

    def test_prepare_all_equal_size_surfaces_before_uploads(self):
        plan = body("surfaces_promised")
        # A pair of 512x160 render targets both need a contiguous
        # allocation. Retry the size only when we removed a candidate.
        self.assertIn("surface_of(largest, true) != NULL", plan)
        self.assertIn("below = made ? most + 1 : most;", plan)
        self.assertIn("surface_of(bd, false) == NULL", plan)
        self.assertIn("bytes < below", plan)

    def test_ready_queue_does_not_reopen_failed_worker_reads(self):
        flash = (Path(__file__).resolve().parents[2] / "flash/flash.c").read_text(encoding="utf-8")
        # (what it does is tried by the C check @soon_reader: here only that the reader's way has no opening of its own)
        read = flash.split("static bool soon_deliver(", 1)[1].split("\n}", 1)[0]
        self.assertNotIn("fopen(", read)
        self.assertIn("soon_fill(e, word, true)", read)
        self.assertLess(read.index("aheadOffer("), read.index("aheadPeek("))
        self.assertIn("return soon_deliver(room)", flash.split("static bool soon_read(", 1)[1].split("fopen(", 1)[0])

    def test_partial_pages_are_finished_before_use_and_misses_back_off(self):
        take = body("take_prepared")
        self.assertIn("while (p->row < p->high)", take)
        self.assertLess(take.index("finish_strip("), take.index("pg->tex = p->tex"))
        self.assertIn("preparedMisses", body("discard_prepared"))
        self.assertIn("preparedMisses = 0", take)
        self.assertIn("Gpu_frameNo - lastMiss", body("Gpu3ds_prefetch"))

    def test_optional_uploads_never_evict_live_textures(self):
        idle = body("Gpu3ds_prefetch")
        self.assertIn("C3D_TexInit(", idle)
        self.assertIn("prepared_room(", idle)
        self.assertIn("TileTexels_needsRGBA(", idle)
        self.assertNotIn("tex_init_as(", idle)
        self.assertNotIn("Embed_back(", idle)
        self.assertIn("Embed_pending(", idle)
        take = body("take_prepared")
        for guard in ("Embed_epoch", "bd->gen", "bd->embedGen", "bd->embedName",
                      "pg->tw", "pg->th", "page_wide", "page_high", "TEXEL_PLAIN", "t->half", "TileTexels_pushed"):
            self.assertIn(guard, take)
        init = body("tex_init_as")
        self.assertLess(init.index("drop_prepared("), init.index("give_fitting_page("))

    def test_color_matrix_can_use_a_smaller_copy(self):
        draw = body("color_matrix_into")
        self.assertNotIn("x + w > copyT.tw", draw)
        self.assertIn("copyT.rows", draw)
        self.assertIn("copyT.tw", draw)
        self.assertIn("color_matrix_tile(", draw)
        tile = body("color_matrix_tile")
        self.assertIn("q.tx = -x", tile)
        self.assertIn("q.ty = -y", tile)
        self.assertIn("q.sx = q.sy = 0", tile)
        self.assertIn("q.tx = x", tile)
        self.assertIn("q.ty = y", tile)

    def test_direct_pages_do_not_need_an_expanded_copy(self):
        direct = body("page_small").split("if (pending[0].name")[0]
        self.assertIn("TileTexels_rawKind(", direct)
        self.assertIn(".raw = bd->pixels", direct)
        self.assertIn(".grey = true", direct)
        self.assertGreaterEqual(direct.count("TileJob_run(&job, FlashParallel_split)"), 3)
        self.assertIn("TileTexels_rawPage(out,", JOBS)
        self.assertIn("TileTexels_writePage(j->grey ? NULL", JOBS)
        self.assertIn("j->grey ? (uint16_t *)j->dst + base", JOBS)
        self.assertNotIn("malloc(", JOBS)
        self.assertIn("!p.patch", direct)
        self.assertIn("!t->half", direct)

    def test_a_fitting_cold_page_can_spare_a_live_texture(self):
        self.assertIn("give_fitting_page(", body("tex_init_as"))
        self.assertIn("tryPage && linearSpaceFree() >= bytes", body("tex_init_as"))
        self.assertIn("TileTexels_hasLight(", body("page_small"))
        code = body("give_fitting_page")
        for guard in ("t->sparse", "pg->tex.size", "in_vram(", "pg->seen", "ROOM_IDLE"):
            self.assertIn(guard, code)
        self.assertNotIn("free_tex(", code)

    def test_nothing_stays_bound(self):
        code = body("frame_start")
        self.assertIn("C2D_Prepare();", code)
        self.assertIn("C3D_TexBind(0, &none);", code)
        self.assertLess(code.index("C2D_Prepare();"), code.index("C3D_TexBind(0, &none);"))

    def test_every_frame_begins_so(self):
        for name in ("play_early", "Gpu3ds_render"):
            code = body(name)
            self.assertEqual(code.count("frame_start();"), 1, name)
            self.assertNotIn("inRender = true", code, name)
        self.assertEqual(len(re.findall(r"inRender = true;", GPU)), 1)


class SmallTexels(unittest.TestCase):
    """The picture of a square is put together in 256 KB for a moment. The heap of a console with 64 MB had no such hole while linear memory had
    3.7 MB: the square was left out of every frame, without a word (Naya's Quest's arrows, Azahar, 2026-12-25)"""

    def test_local_palettes_skip_row_expansion(self):
        # Ordinary textures can share a page. Preserve the other pictures in it.
        start = GPU.index("one = Packed_onePalette(&from);", GPU.index("bool one = false; /* packed"))
        end = GPU.index("static uint32_t *line;", start)
        code = GPU[start:end]
        self.assertIn(".first = from.first", code)  # the palettes of the squares go along
        self.assertIn("TileJob_run(&job, FlashParallel_split)", code)
        self.assertIn("from.first && !from.patch", code)
        self.assertIn("form == TEXEL_PLAIN", code)

    def test_shared_palette_is_prepared_once(self):
        page = body("page_small")
        self.assertIn("TileTexels_useTable(", page)
        self.assertNotIn("TileTexels_shortTable(", page)

    def test_indexed_small_formats_skip_rgba_buffer(self):
        page = body("page_small").split("if (pending[0].name")[0]
        self.assertIn("TileTexels_indexKind(", page)
        self.assertIn("TILETEXELS_GREY", page)
        self.assertIn("TILETEXELS_COVERED", page)
        indexed = page.split("TileTexels_useTable(", 1)[1].split("return true;", 1)[0]
        self.assertIn(".dst = pg->tex.data", indexed)
        self.assertIn(".lut = table.lut", indexed)
        self.assertIn("TileJob_run(&job, FlashParallel_split)", indexed)
        self.assertIn("TileTexels_indexShort((uint16_t *)j->dst + base", JOBS)

    def test_rgba_proof_writes_directly(self):
        page = body("page_small")
        self.assertIn("TileTexels_needsRGBA(", page)
        direct = page[:page.index("if (pending[0].name")]
        self.assertIn("!TileTexels_pushed(", direct)
        self.assertIn("sparse_fill(t, bd, r, c, pg->tex.data, NULL)", direct)

    def test_a_refused_large_canvas_gets_its_retry(self):
        # Opportunistic movement runs both between frames and during uploads.
        prepare = body("surfaces_prepare")
        self.assertRegex(prepare, r"room && vramWanted > SINK_LEAVE")
        self.assertIn("sinkWait = Gpu_frameNo", prepare)
        for name in ("textures_sink", "sink_new"):
            code = body(name)
            self.assertIn("sink_waiting()", code)
            self.assertLess(code.index("sink_waiting()"), code.index("sink_page("))

    def test_optional_park_does_not_evict_live_textures(self):
        code = body("tex_rows")
        self.assertNotIn("Gpu3ds_linearAlloc(bytes)", code)
        self.assertIn("linearAlloc(bytes)", code)

    def test_room_for_a_moment(self):
        code = body("page_small")
        self.assertRegex(code, r"work = malloc\(need\);")
        self.assertRegex(code, r"lent = linearAlloc\(need\);")
        # Direct uploads may return before any temporary storage is requested.
        allocation = code.index("lent = linearAlloc(need);")
        exits = re.findall(r"\n(.*)\n\t*return (?:false|true);", code[allocation:])
        self.assertGreaterEqual(len(exits), 3)
        self.assertIn("*noWork = true;", exits[0])
        for left in exits[1:]:
            self.assertIn("linearFree(lent);", left)

    def test_without_it_the_whole_texture(self):
        self.assertRegex(body("page_small"), r"\*noWork = true;\n\t*return false;")
        self.assertRegex(body("sparse_upload"), r"if \(noWork\) \{\s*small = false;\s*made = tex_init\(&pg->tex, pg->tw, pg->th\);")


if __name__ == "__main__":
    unittest.main()
