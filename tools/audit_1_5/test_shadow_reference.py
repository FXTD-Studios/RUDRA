"""Signed reference change diagnostics, including zero and reverse motion."""
import unittest

import numpy as np

from shadow_reference import summarize


class ReferenceTest(unittest.TestCase):
    def test_partition(self):
        samples = np.array([[1, 0, 0, 1, 2, 2, 4],
                            [1, 0, 1, 1, 2, 4, 2],
                            [1, 0, 2, 1, 2, 2, 2],
                            [1, 0, 3, 1, 2, 0, 1]], dtype=float)
        result = summarize(samples)
        self.assertEqual([result[k] for k in ("reference_zero", "quiet", "moving",
                                             "opposite", "matches", "excess")], [1, 1, 2, 1, 1, 1])
        self.assertEqual(result["median_abs_residual"], 1.)

    def test_no_positive_reference(self):
        result = summarize(np.array([[1, 0, 0, 2, 1, 1, 0]], dtype=float))
        self.assertIsNone(result["median_abs_residual"])
        self.assertEqual(result["reference_zero"], 1)


if __name__ == "__main__":
    unittest.main()
