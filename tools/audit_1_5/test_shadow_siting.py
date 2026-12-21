"""Check the offline diagonal guard independently of FFmpeg."""
import unittest

import numpy as np

from shadow_siting import suppress_diagonal


class GuardTest(unittest.TestCase):
    def setUp(self):
        self.p = np.full((6, 4, 4), 128, np.uint8)
        self.p[:4] = 16
        self.p[4, 2, 2] = 129

    def result(self):
        frame = np.full((8, 8, 3), 11, np.uint16)
        suppress_diagonal(frame, self.p)
        return frame

    def test_all_four_diagonals_only(self):
        expected = np.full((8, 8, 3), 11, np.uint16)
        expected[np.ix_([3, 6], [3, 6])] = 0
        np.testing.assert_array_equal(self.result(), expected)
        self.p[4, 2, 2] = 128
        self.p[5, 2, 2] = 127
        np.testing.assert_array_equal(self.result(), expected)

    def test_protected_samples(self):
        for i, j in [(1, 1), (1, 2), (2, 1), (2, 2)]:
            self.p[5, i, j] = 129
            np.testing.assert_array_equal(self.result()[3, 3], 11)
            self.p[5, i, j] = 128
        self.p[:4].reshape(8, 8)[3, 3] = 17
        np.testing.assert_array_equal(self.result()[3, 3], 11)
        self.p[4, 2, 2] = 130
        np.testing.assert_array_equal(self.result(), 11)

    def test_no_wrap(self):
        self.p[4, 2, 2] = 128
        self.p[4, 0, 0] = 129
        expected = np.full((8, 8, 3), 11, np.uint16)
        expected[2, 2] = 0
        np.testing.assert_array_equal(self.result(), expected)


if __name__ == "__main__":
    unittest.main()
