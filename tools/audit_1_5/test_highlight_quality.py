"""Small checks for the metrics in highlight_quality.py."""
import unittest
import numpy as np
from highlight_quality import edge_score, score


class HighlightMetrics(unittest.TestCase):
    def test_edges_ignore_exposure_and_require_both_endpoints(self):
        ref = np.array([[1., 2., 2., 4.]])
        mask = np.array([[True, True, True, False]])
        row = edge_score(ref * 3, ref, mask)
        self.assertEqual((row["pairs"], row["strong"], row["retained"], row["flat"]), (2, 1, 1, 1))
        self.assertAlmostEqual(row["error_sum"], 0)

    def test_inversion_and_flat_reference(self):
        ref = np.array([[1., 2.], [1., 2.]])
        pred = np.array([[2., 1.], [4., 1.]])
        row = edge_score(pred, ref, np.ones_like(ref, dtype=bool))
        self.assertEqual((row["pairs"], row["strong"], row["retained"], row["false_edges"]), (4, 2, 0, 1))

    def test_white_and_near_white_do_not_overlap(self):
        codes = np.repeat(np.array([[[229], [230], [253], [254], [255]]], dtype=np.float32), 3, axis=2) / 255
        ref = np.ones((1, 5))
        rows = score(ref, ref, codes)
        for row in rows.values():
            self.assertEqual(row["pixels"], 2)
            self.assertEqual(row["edges"]["pairs"], 1)
            self.assertFalse(row["midtones_available"])
            self.assertNotIn("median_ev", row)


if __name__ == "__main__":
    unittest.main()
