"""Small deterministic checks for the offline G02 luma experiment."""
import unittest

import numpy as np

from shadow_luma import correct, LUT, STEP, intermittent, neighbors, check_controls


class LumaTest(unittest.TestCase):
    def setUp(self):
        self.rgb = np.full((2, 5, 3), 8*257, np.uint16)
        self.ycode = np.full((2, 5), 23, np.uint8)
        self.prev = np.full_like(self.rgb, 3000)
        self.frame = np.full_like(self.rgb, 6000)
        self.state = correct(self.prev, self.rgb, self.ycode, None)

    def test_intermittent_window(self):
        rgb = np.full((6, 1, 6, 3), 257, np.uint16)
        y = np.full(rgb.shape[:-1], 16, np.uint8)
        black = np.zeros_like(y, bool)
        black[0] = True
        y[1,0,1] = 17
        rgb[1,0,2,0] = 772
        rgb[2,0,3,0] = 772
        y[2,0,4] = 17
        for index, cuts, count in [(2, [], 1), (2, [1], 0), (3, [], 0)]:
            frame = np.full((1, 6, 3), 1000, np.uint16)
            frame[0,5] = 0
            before = frame.copy()
            found = intermittent(frame, rgb[index], y[index], neighbors(index, cuts, rgb, y, black))
            self.assertEqual(found, count)
            np.testing.assert_array_equal(frame[:,count:], before[:,count:])
            if count:
                self.assertAlmostEqual(LUT[frame[0,0,0]]/LUT[1000], 1/16, delta=.001)

    def test_intermittent_forward_cut_and_minimum(self):
        rgb = np.full((3, 1, 2, 3), 257, np.uint16)
        y = np.full(rgb.shape[:-1], 16, np.uint8)
        black = np.zeros_like(y, bool)
        black[2] = True
        for cuts, count in [([],2), ([1],0), ([2],0)]:
            frame = np.full((1, 2, 3), 1, np.uint16)
            found = intermittent(frame, rgb[0], y[0], neighbors(0, cuts, rgb, y, black))
            self.assertEqual(found, count)
            np.testing.assert_array_equal(frame, 1)

    def test_anchor_must_persist(self):
        rgb = np.full((3, 1, 3, 3), 257, np.uint16)
        y = np.full(rgb.shape[:-1], 16, np.uint8)
        black = np.zeros_like(y, bool)
        black[2,0,0] = True
        for mode in ("lit", "gap", "bright", "changed_y", "isolated"):
            frame = np.full((1, 3, 3), 1000, np.uint16)
            rgb[1,0,1] = 772 if mode == "bright" else 257
            black[1,0,1] = mode == "gap"
            y[1,0,1] = 17 if mode == "changed_y" else 16
            if mode == "isolated":
                frame[0,1] = 0
            before = frame.copy()
            count = intermittent(frame,rgb[0],y[0],neighbors(0,[],rgb,y,black),anchored=True)
            if mode == "lit":
                self.assertEqual(count,1)
                self.assertAlmostEqual(LUT[frame[0,0,0]]/LUT[1000],1/64,delta=.001)
                np.testing.assert_array_equal(frame[:,1:],before[:,1:])
            elif mode == "gap":
                # The middle pixel itself crosses, but cannot support the left one.
                np.testing.assert_array_equal(frame[0,0],before[0,0])
            else:
                self.assertEqual(count,0)
                np.testing.assert_array_equal(frame,before)

    def test_relative_gain_bounds(self):
        rgb = np.full((2, 1, 3, 3), 257, np.uint16)
        y = np.full(rgb.shape[:-1], 16, np.uint8)
        black = np.zeros_like(y, bool)
        black[1,0,1] = True
        for neighbor, expected in [(1000, 1/128), (1, 1/256), (25000, 1)]:
            frame = np.full((1, 3, 3), 25000, np.uint16)
            frame[0,0] = neighbor
            frame[0,1] = 1000
            count = dict(higher=0, lower=0)
            found = intermittent(frame, rgb[0], y[0], neighbors(0,[],rgb,y,black), relative=count)
            self.assertEqual(found, 1)
            self.assertEqual(sum(count.values()), 1)
            self.assertAlmostEqual(LUT[frame[0,1,0]]/LUT[1000], expected, delta=.001)
            np.testing.assert_array_equal(frame[0,0], neighbor)
            np.testing.assert_array_equal(frame[0,2], 25000)

    def test_relative_slew_limited_to_black_code(self):
        y = self.ycode.copy()
        y[0,0] = 16
        state = correct(self.prev,self.rgb,y,None,relative=True)
        correct(self.frame,self.rgb,y,state,relative=True)
        for col, limit in enumerate((2**.03, STEP)):
            self.assertAlmostEqual(LUT[self.frame[0,col,0]]/LUT[3000],limit,delta=.002)

    def test_controls_can_reject_clean_panel(self):
        controls = {mode: dict(positive=10, dimmed=0, affected_sequences=0)
                    for mode in ("flash", "blink", "corner")}
        controls["corner"]["affected_sequences"] = 20
        self.assertEqual(check_controls(14,controls), [])
        controls["corner"]["affected_sequences"] = 21
        self.assertEqual(check_controls(13,controls), ["corner"])
        controls["flash"]["dimmed"] = 1
        self.assertEqual(check_controls(12,controls), ["flash"])
        controls["blink"]["positive"] = 0
        with self.assertRaises(ValueError):
            check_controls(14,controls)

    def test_mixed_limit_is_local(self):
        rgb = np.full_like(self.rgb, 257)
        y = np.full_like(self.ycode, 16)
        y[1,0] = 17
        rgb[1,1] = 772
        state = correct(self.prev, rgb, y, None, mixed=True)
        self.frame[0,0] = 0
        correct(self.frame, rgb,y,state,mixed=True,preserve_positive=True)
        self.assertEqual(self.frame[0,0].max(), 0)
        for i,j,limit in [(0,1,2**.03),(0,2,STEP),(1,0,STEP),(1,1,STEP)]:
            self.assertAlmostEqual(LUT[self.frame[i,j,0]]/LUT[3000],limit,delta=.002)

    def test_independent_cap_releases_on_persistent_light(self):
        from shadow_recovery import step
        for code in (1,64,136,256,257):
            with self.subTest(code=code):
                r = step("rise", background=True, independent=True, code=code)
                self.assertLessEqual(r["outside"], 2)
                self.assertEqual(r["codes"][10:], [200]*38)
                if code == 257:
                    self.assertEqual(r["outside"], 0)
                else:
                    self.assertLess(r["codes"][8], 200)
        for k in ("rise","fall","blink"):
            for cut in (False,True):
                for background in (False,True):
                    r = step(k,cut,background=background,independent=True)
                    self.assertEqual(r["outside"], 0)

    def test_bounded_history_and_cut(self):
        from shadow_luma import BoundedHistory
        rgb = np.zeros((9,3,3,3),np.uint16)
        y = np.full(rgb.shape[:-1],16,np.uint8)
        rgb[:,1,0,2] = 257
        rgb[2:,1,1,2] = 257
        rgb[2:,0,2,0] = 257
        raw = np.where(rgb > 0,200,0).astype(np.uint16)
        black = raw.max(-1)==0
        for cuts in ([0],[0,2],[0,4]):
            history = BoundedHistory()
            out = raw.copy()
            for i,frame in enumerate(out):
                history.apply(frame,rgb,y,black,cuts,i)
            np.testing.assert_array_equal(out.max(-1)==0,black)
            expected = 2 if 2 in cuts else 4 if 4 in cuts else 6
            np.testing.assert_array_equal(out[expected:],raw[expected:])
            if 2 not in cuts:
                self.assertLess(out[2,1,1,2],200)

        for history in (BoundedHistory(immediate=True), BoundedHistory(settled=True), BoundedHistory(patch=True)):
            out = raw.copy()
            for i,frame in enumerate(out):
                history.apply(frame,rgb,y,black,[0],i)
            self.assertTrue(np.all(out[2:4,1,1,2] < 200))
            np.testing.assert_array_equal(out[4:],raw[4:])

    def test_guard_and_release(self):
        rgb = self.rgb.copy()
        plane = self.ycode.copy()
        plane[0, 1] += 1
        rgb[0, 2, 2] += 3*257
        rgb[0, 3, 2] += 3*257 + 1
        self.frame[0, 4] = 0
        state = correct(self.frame, rgb, plane, self.state)
        self.assertAlmostEqual(LUT[self.frame[0,0,0]]/LUT[3000], STEP, delta=.002)
        np.testing.assert_array_equal(self.frame[0,0], self.frame[0,2])
        np.testing.assert_array_equal(self.frame[0,1], 6000)
        np.testing.assert_array_equal(self.frame[0,3], 6000)
        np.testing.assert_array_equal(self.frame[0,4], 0)
        fresh = np.full_like(self.frame, 5000)
        correct(fresh, rgb, plane, state)
        np.testing.assert_array_equal(fresh[0,4], 5000)
        reset = np.full_like(self.frame, 6000)
        correct(reset, rgb, plane, None)
        np.testing.assert_array_equal(reset, 6000)

    def test_ramp_and_ceiling(self):
        rgb = self.rgb.copy()
        rgb[:, :, 0] = 64*257
        state = correct(self.prev, rgb, self.ycode, None)
        correct(self.frame, rgb, self.ycode, state)
        np.testing.assert_array_equal(self.frame, 6000)
        for step in range(1,9):
            frame = np.full_like(self.frame, 3000+step*300)
            self.state = correct(frame, self.rgb, self.ycode+step, self.state)
            np.testing.assert_array_equal(frame, 3000+step*300)

    def test_reversal_and_color(self):
        frame = self.frame.copy()
        frame[:,:,1] = 5000
        frame[:,:,2] = 4000
        before = LUT[frame[0,0]]
        state = correct(frame, self.rgb, self.ycode, self.state)
        after = LUT[frame[0,0]]
        np.testing.assert_allclose(after/after[0], before/before[0], rtol=.003)
        dark = np.full_like(frame, 1500)
        correct(dark, self.rgb, self.ycode, state)
        self.assertAlmostEqual(LUT[dark[0,0,0]]/LUT[3000], 1.0, delta=.002)



    def test_local_crossing_and_guards(self):
        for y, peak, adjust in [(16, 771, True), (17, 771, False), (16, 772, False)]:
            rgb = np.full((2, 2, 3), 257, np.uint16)
            plane = np.full((2, 2), 16, np.uint8)
            frame = np.full_like(rgb, 100)
            state = correct(frame, rgb.copy(), plane.copy(), None, local=True)
            frame[0, 0] = rgb[0, 0] = 0
            plane[1, 1] = y
            rgb[1, 1] = peak
            expected = frame.copy()
            result = correct(frame, rgb, plane, state, local=True)
            np.testing.assert_array_equal(frame == 0, expected == 0)
            if adjust:
                self.assertAlmostEqual(result[-1].sum()/state[-1].sum(), 1/STEP, delta=.015)
            else:
                np.testing.assert_array_equal(frame, expected)

    def test_local_motion_and_black(self):
        plane = np.full((2, 3), 16, np.uint8)
        state = None
        for x in (None, 0, 1, 2, None, 1, None):
            frame = np.zeros((2, 3, 3), np.uint16)
            if x is not None:
                frame[0, x] = [0, 80, 120]
            expected = frame.copy()
            state = correct(frame, frame.copy(), plane, state, local=True)
            np.testing.assert_array_equal(frame, expected)

    def test_local_rounding_keeps_faint_pixel(self):
        plane = np.full((2, 2), 16, np.uint8)
        prior = np.zeros((2, 2, 3), np.uint16)
        prior[:, :, 2] = 1
        state = correct(prior, prior, plane, None, local=True)
        frame = np.full_like(prior, 5)
        correct(frame, frame.copy(), plane, state, local=True)
        np.testing.assert_array_equal(frame, 5)

    def test_local_gain_bound(self):
        plane = np.full((2, 2), 16, np.uint8)
        frame = np.full((2, 2, 3), 100, np.uint16)
        state = correct(frame, frame.copy(), plane, None, local=True)
        frame.reshape(-1, 3)[1:] = 0
        correct(frame, frame.copy(), plane, state, local=True)
        self.assertAlmostEqual(LUT[frame[0, 0, 0]] / LUT[100], 2, delta=.02)
        self.assertEqual(np.count_nonzero(frame), 3)


if __name__ == "__main__":
    unittest.main()
