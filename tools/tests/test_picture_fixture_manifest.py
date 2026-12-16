"""Tests for tools/pictures/fixture_manifest.py.

    python -m unittest discover tools/tests
"""
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))

from fixture_manifest import make_id, validate_entry  # noqa: E402

FFDEC_SHAPE = {
    "id": "ffdec.shapes.static-shape",
    "criterion": "ffdec",
    "expected_outputs": ["shapes/static-shape.json", "shapes/static-shape.png"],
    "tolerances": {"pixel": 0.0, "bounds": 0.5},
    "command": "ffdec -export shape StaticShape.swf",
}
FFDEC_TEXT = {
    "id": "ffdec.text.dynamic-text",
    "criterion": "ffdec",
    "expected_outputs": ["text/dynamic-text.json"],
    "tolerances": {"advance": 0.25},
    "command": "ffdec -export text DynamicText.swf",
}
FLASHPLAYER = {
    "id": "flashplayer.renderer.arrays",
    "criterion": "flashplayer",
    "expected_outputs": ["renderer/arrays.ppm"],
    "tolerances": {"pixel": 0.0},
    "command": "flashplayer RendererArrays.swf",
}
ENTRIES = (FFDEC_SHAPE, FFDEC_TEXT, FLASHPLAYER)


class FixtureManifestTests(unittest.TestCase):
    def test_make_id_normalizes(self):
        self.assertEqual("ffdec.shapes.static-shape", make_id("FFDec", "Shapes", "T_Static_Shape"))
        self.assertEqual("flashplayer.renderer.arrays", make_id("FlashPlayer", "Renderer", "t_Arrays"))
        self.assertEqual("ffdec.sprite-shape.hello-world", make_id("ffdec", "Sprite/Shape", "T_Hello World!"))
        self.assertEqual("as2c.gc.retained-object", make_id("as2c", "GC", "Retained__Object"))

    def test_make_id_rejects_empty_segments(self):
        for args in (("", "draw", "shape"), ("ffdec", "___", "shape"), ("ffdec", "draw", "T_")):
            with self.subTest(args=args), self.assertRaises(ValueError):
                make_id(*args)

    def test_make_id_rejects_volatile_tokens(self):
        for name in ("2024-01-01", "T_2024_01_01", "retry3", "deadbeef", "cafe1234"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                make_id("ffdec", "draw", name)

    def test_example_entries_are_valid(self):
        for entry in ENTRIES:
            with self.subTest(id=entry["id"]):
                self.assertEqual([], validate_entry(entry))

    def test_example_entry_ids_match_make_id(self):
        self.assertEqual(FFDEC_SHAPE["id"], make_id("ffdec", "shapes", "T_Static_Shape"))
        self.assertEqual(FFDEC_TEXT["id"], make_id("ffdec", "text", "T_Dynamic_Text"))
        self.assertEqual(FLASHPLAYER["id"], make_id("flashplayer", "renderer", "T_Arrays"))

    def test_validate_entry_requires_fields(self):
        self.assertEqual([
            "missing required field: id",
            "missing required field: criterion",
            "missing required field: expected_outputs",
            "missing required field: tolerances",
            "missing required field: command",
        ], validate_entry({}))
        self.assertEqual(["entry must be a mapping"], validate_entry(None))

    def test_validate_entry_rejects_invalid_ids(self):
        cases = {
            "": ["id is empty"],
            "FlashPlayer.renderer.arrays": ["id segment 'FlashPlayer' must match [a-z0-9-]+"],
            "flashplayer..arrays": ["id has an empty segment"],
            "flashplayer.renderer.retry2": ["id segment 'retry2' contains a volatile retry token"],
            "flashplayer.renderer.2024-01-01": ["id segment '2024-01-01' contains a volatile date token"],
            "flashplayer.renderer.deadbeef": ["id segment 'deadbeef' contains a volatile hash token"],
            "flashplayer": ["id must have three segments: criterion.category.name"],
            "flashplayer.renderer.arrays.extra": ["id must have three segments: criterion.category.name"],
        }
        for bad_id, expected in cases.items():
            with self.subTest(id=bad_id):
                self.assertEqual(expected, validate_entry(dict(FLASHPLAYER, id=bad_id)))

    def test_validate_entry_rejects_wrong_types(self):
        entry = dict(FLASHPLAYER, criterion=1, expected_outputs="x", tolerances=[], command=None)
        self.assertEqual([
            "criterion must be a string",
            "expected_outputs must be a list",
            "tolerances must be a dict",
            "command must be a string",
        ], validate_entry(entry))

    def test_validate_entry_rejects_bad_members(self):
        entry = dict(FLASHPLAYER, expected_outputs=["ok", 3],
                     tolerances={"pixel": "0.0", 7: 0.5, "bounds": True, "edge": float("nan")})
        self.assertEqual([
            "expected_outputs[1] must be a string",
            "tolerances['pixel'] must be a number",
            "tolerances key 7 must be a string",
            "tolerances['bounds'] must be a number",
            "tolerances['edge'] must be finite",
        ], validate_entry(entry))

    def test_whole_number_tolerances_are_numbers(self):
        # json.loads("1") is an int; a manifest that writes 1 for one pixel is valid
        entry = dict(FLASHPLAYER, tolerances={"pixel": 1, "bounds": 0})
        self.assertEqual([], validate_entry(entry))

    def test_a_whole_number_too_large_for_a_float_is_not_finite(self):
        entry = dict(FLASHPLAYER, tolerances=json.loads('{"pixel": 1%s}' % ("0" * 400)))
        self.assertEqual(["tolerances['pixel'] must be finite"], validate_entry(entry))

    def test_validate_entry_rejects_empty_strings(self):
        entry = dict(FLASHPLAYER, criterion="", command="")
        self.assertEqual(["criterion is empty", "command is empty"], validate_entry(entry))


if __name__ == "__main__":
    unittest.main()
