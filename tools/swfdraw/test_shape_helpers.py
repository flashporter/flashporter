"""Tests of shape.py's outline helpers: join_pieces (open pieces of a fill joined in file order) and
flatten (a curve as line segments), with the depth cap and the chord distance (2026-12-17). The expected
values are what the code does today.

    python tools/swfdraw/test_shape_helpers.py
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from shape import _chord_distance, flatten, join_pieces  # noqa: E402


class ShapeHelpersTest(unittest.TestCase):
    def test_join_pieces_keeps_closed_contours(self):
        first = [(0, 0), (2, 0), (2, 2), (0, 0)]
        second = [(5, 5), (6, 5), (6, 6), (5, 5)]
        self.assertEqual(join_pieces([first, second]), [first, second])

    def test_join_pieces_joins_open_pieces_in_file_order(self):
        first = [(0, 0), (1, 0)]
        second = [(2, 0), (3, 0)]
        third = [(1, 0), (2, 0)]
        self.assertEqual(
            join_pieces([first, second, third]),
            [[(0, 0), (1, 0), (2, 0), (3, 0)]],
        )

    def test_join_pieces_handles_shared_vertices(self):
        first = [(0, 0), (1, 0)]
        second = [(1, 0), (2, 0)]
        third = [(1, 0), (3, 0)]
        self.assertEqual(
            join_pieces([first, second, third]),
            [[(0, 0), (1, 0), (2, 0)], [(1, 0), (3, 0)]],
        )

    def test_join_pieces_handles_loop_and_single_piece(self):
        loop_a = [(0, 0), (1, 0)]
        loop_b = [(1, 0), (0, 0)]
        single = [(5, 5), (6, 6)]
        self.assertEqual(
            join_pieces([loop_a, loop_b, single]),
            [[(5, 5), (6, 6)], [(0, 0), (1, 0), (0, 0)]],
        )

    def test_flatten_line_like_and_degenerate_control_points(self):
        self.assertEqual(flatten((0, 0), (1, 0), (2, 0), tol=0.5), [(2, 0)])
        self.assertEqual(flatten((0, 0), (0, 0), (0, 0), tol=0.1), [(0, 0)])
        self.assertEqual(flatten((0, 0), (0, 0), (2, 0), tol=0.1), [(2, 0)])

    def test_flatten_subdivides_in_point_order(self):
        self.assertEqual(
            flatten((0, 0), (1, 2), (2, 0), tol=0.3),
            [(0.5, 0.75), (1.0, 1.0), (1.5, 0.75), (2.0, 0.0)],
        )

    def test_flatten_depth_cap_and_chord_distance(self):
        self.assertEqual(
            flatten((0, 0), (0, 0), (0, 0), tol=-1.0),
            [(0, 0)] * (2 ** 16),
        )
        self.assertEqual(_chord_distance((1, 1), (0, 0), (2, 0)), 1.0)
        self.assertEqual(_chord_distance((0, 0), (3, 4), (3, 4)), 5.0)


if __name__ == "__main__":
    unittest.main()
