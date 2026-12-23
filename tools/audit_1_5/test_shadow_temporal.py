"""Deterministic tests for the offline one-frame guard."""
import unittest

import numpy as np

from shadow_temporal import repair


class TemporalTest(unittest.TestCase):
    def setUp(self):
        self.p = np.full((3, 6, 4, 4), 128, np.uint8)
        self.p[:, :4] = 16
        self.p[1, 4, 2, 1] = 129
        self.rgb = np.zeros((3, 8, 8, 3), np.uint16)
        self.rgb[1, 3, 2, 2] = 136

    def test_neighbor_and_inverse(self):
        np.testing.assert_array_equal(repair(self.p, self.rgb), 0)
        inverse = 136 - self.rgb
        inverse[:, :, :, :2] = 0
        np.testing.assert_array_equal(repair(self.p, inverse)[:, 3, 2, 2], 136)
        self.assertEqual(self.rgb[1, 3, 2, 2], 136)

    def test_guards(self):
        for cut in (1, 2):
            np.testing.assert_array_equal(repair(self.p, self.rgb, [cut]), self.rgb)
        for idx in [(1, 4, 1, 1), (1, 4, 2, 1), (2, 4, 2, 1), (1, 1, 2, 2)]:
            planes = self.p.copy()
            planes[idx] += 1
            np.testing.assert_array_equal(repair(planes, self.rgb), self.rgb)

    def test_no_feedback(self):
        p = self.p[[0, 1, 0, 1, 0]]
        rgb = self.rgb[[0, 1, 0, 1, 0]]
        np.testing.assert_array_equal(repair(p, rgb)[:, 3, 2, 2], [0, 0, 136, 0, 0])


if __name__ == "__main__":
    unittest.main()
