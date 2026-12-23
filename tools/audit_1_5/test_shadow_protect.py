"""Distinguish decoded black from detail lost before decoding."""
import unittest

import numpy as np

from shadow_protect import counts


class ProtectTest(unittest.TestCase):
    def test_faint_boundary_and_black(self):
        peak = np.array([0, 0, 1, 8*257, 8*257+1])
        source = np.array([0, 1, 2, 8, 9])
        result = counts(peak, source, np.ones(5, bool), np.zeros(5, bool))
        self.assertEqual(result, dict(black=2, lifted_before=2, lifted_after=0,
                                     faint=2, new_faint_zero=2, png_faint=3,
                                     new_png_zero=3, png_lost_at_decoded_black=1))

    def test_preexisting_zero(self):
        result = counts(np.array([0, 257]), np.array([0, 1]),
                        np.array([False, False]), np.array([True, False]))
        self.assertEqual(result["lifted_after"], 1)
        self.assertEqual(result["new_faint_zero"], 0)
        self.assertEqual(result["new_png_zero"], 0)


if __name__ == "__main__":
    unittest.main()
