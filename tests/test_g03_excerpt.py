"""Regression checks for the registered 300-frame Meridian extracts."""
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.g03 import long_check as g


class ExcerptTest(unittest.TestCase):
    def setUp(self):
        self.info = dict(codec="ffv1", width=1920, height=1080, pix_fmt="yuv420p", transfer="bt709",
                         primaries="bt709", matrix="bt709", range="tv",
                         packets=[(round(i*1001/60000, 3), 42) for i in range(300)])

    def verify(self):
        with patch.object(g, "probe", return_value=self.info):
            g.validate_excerpt(Path("m060_hd.sdr.mkv"), "hd")

    def test_rounded_matroska_timestamps(self):
        self.verify()

    def test_reject_299(self):
        self.info["packets"].pop()
        with self.assertRaises(ValueError):
            self.verify()

    def test_duplicate_timestamp(self):
        self.info["packets"][17] = self.info["packets"][16]
        with self.assertRaises(ValueError):
            self.verify()

    def test_wrong_tags(self):
        for field in ("primaries", "matrix", "range", "transfer", "pix_fmt"):
            with self.subTest(field=field), patch.dict(self.info, {field: "unknown"}):
                with self.assertRaises(ValueError):
                    self.verify()

    def test_wrong_resolution(self):
        self.info["width"] = 3840
        with self.assertRaises(ValueError):
            self.verify()


class DeliveryTest(unittest.TestCase):
    def setUp(self):
        self.info = dict(width=1920, height=1080, codec="hevc", profile="Main 10",
                         pix_fmt="yuv420p10le", transfer="smpte2084", primaries="bt2020",
                         matrix="bt2020nc", range="tv",
                         packets=[(i*1001/60000, 42) for i in reversed(range(300))])

    def test_decode_order(self):
        g.validate_delivery(self.info, "m060_hd", "hdr10")
        with self.assertRaises(ValueError):
            g.validate_delivery(self.info, "m060_hd", "hlg")
        self.info["transfer"] = "arib-std-b67"
        g.validate_delivery(self.info, "m060_hd", "hlg")

    def test_incomplete(self):
        self.info["packets"].pop()
        with self.assertRaises(ValueError):
            g.validate_delivery(self.info, "m060_hd", "hdr10")

    def test_wrong_clock(self):
        self.info["packets"] = [(i/60, 42) for i in range(300)]
        with self.assertRaises(ValueError):
            g.validate_delivery(self.info, "m060_hd", "hdr10")

    def test_pq_table(self):
        import numpy as np
        codes = np.arange(65536, dtype=np.uint16).reshape(-1, 1, 1).repeat(3, axis=-1)
        expected = g.b0.pq_to_nits(codes.astype(np.float64)/65535.) @ g.W2020
        np.testing.assert_array_equal(g.to_nits(codes, "pq"), expected)


class PacketTest(unittest.TestCase):
    def test_final_frame_spike(self):
        packets = [(i*1001/60000, 100) for i in range(300)]
        packets[-1] = (packets[-1][0], 1000000)
        self.assertEqual(g.bitrate(packets[::-1])["peak_1s_mbps"], 8.047)

    def test_one_second_boundary(self):
        self.assertEqual(g.bitrate([(0, 1000000), (1, 1000000)])["peak_1s_mbps"], 8)

    def test_hvcc(self):
        self.assertEqual(g.hevc_tier("00000000: 0102 2000"), "Main")
        self.assertEqual(g.hevc_tier("00000000: 0122 2000"), "High")
        for invalid in ("", "00000000: 0000 0001", "00000000: 01"):
            with self.assertRaises(ValueError):
                g.hevc_tier(invalid)
