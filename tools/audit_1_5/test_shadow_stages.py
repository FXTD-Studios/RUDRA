"""Fixed-coordinate shadow comparisons must never score black as quiet."""
import unittest

import numpy as np

from shadow_stages import classify


class StageTest(unittest.TestCase):
    def test_step_categories(self):
        values = np.array([[1, 2], [2, 1], [1, 1], [0, 1], [0, 0], [1, 0]], float)
        opposite, report = classify(values, np.full(len(values), -1.))
        np.testing.assert_array_equal(opposite, [True, False, False, False, False, False])
        self.assertEqual([report[k] for k in ("zeros", "quiet", "follows", "agrees")],
                         [3, 1, 1, 1])
        self.assertEqual(report["median_error"], 1.)

    def test_missing_motion(self):
        _, report = classify(np.zeros((1, 2)), np.ones(1))
        self.assertIsNone(report["median_error"])
        self.assertEqual(report["agrees"], 0)


if __name__ == "__main__":
    unittest.main()
