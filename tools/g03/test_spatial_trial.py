"""Guard against regressions in the experimental G03 command and masks."""
import tempfile
import unittest
from pathlib import Path
import numpy as np

from roi_trial import filters
from small_transform import configure
from spatial_trial import spatial
from noisy_detail import measure
from uhd_precision import TRIALS, blend, correct, coherent
from functools import partial


class SpatialTest(unittest.TestCase):
    def test_temporal_detail(self):
        n = 128*96
        func = partial(correct,wide=True,protect=coherent,spatial="soft",size=(128,96))
        for noise in (0,1):
            for side in (2,4,8,16):
                for amp in (1,2,5):
                    for moving in (True,False):
                        frames = np.random.default_rng(73).integers(92-noise,93+noise,(9,n*3//2),dtype=np.uint16)
                        for i,f in enumerate(frames):
                            if moving or i==4:
                                x = 16+i*min(side,8)
                                a = f[:n].reshape(96,128)[40:40+side,x:x+side*2]
                                a[:,:side] += amp
                                a[:,side:] -= amp
                        for x,(y,_) in zip(frames,blend(frames,func,n),strict=True):
                            np.testing.assert_array_equal(x,y)

    def test_uhd_trial_pairs(self):
        for first,second,rate in (("high","follow",0),("bright","standard",4)):
            a,b = TRIALS[first],TRIALS[second]
            self.assertEqual((a.mode,a.fmt),(b.mode,b.fmt))
            for trial in (a,b):
                self.assertIn(rate,trial.rates)
                self.assertNotIn(rate,trial.fine_rates)
            self.assertEqual(sorted(a.keys+b.keys),["m060_uhd","m330_uhd","m480_uhd"])

    def test_low_contrast_motion_in_grain(self):
        for mode,fmt,level in (("uniform","hlg",92),("pqguard","hdr10",123),
                               ("large","hdr10",123),("denoise","hlg",92),
                               ("temporal_guard","hdr10",123)):
            rows = measure(mode,1,fmt=fmt,level=level)
            self.assertEqual(len(rows),24)
            for row in rows:
                self.assertEqual(row["gain"],1.0,row)
                self.assertEqual(row["changed_background"],0,row)

    def test_roi_runs_and_partial_row(self):
        mask = np.zeros((68,120),bool)
        mask[0,:2] = mask[-1,-1] = True
        self.assertEqual(list(filters(mask,9)),[
            "addroi=x=0:y=0:w=32:h=16:qoffset=9/63",
            "addroi=x=1904:y=1072:w=16:h=8:qoffset=9/63"])
        self.assertTrue(all(line.endswith("qoffset=0/63") for line in filters(mask,0)))

    def test_uhd_and_hd_fine_commands(self):
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
            path = Path(tmp)/"sample.mp4"
            for uhd,level,rate in ((True,"5.1",120000),(False,"4.1",38000)):
                args = ["-x265-params","repeat-headers=1","-crf","12"]
                configure(args,path,True,uhd=uhd)
                self.assertEqual(args[-1],"4")
                self.assertIn("level-idc="+level,args[1].split(":"))
                self.assertIn("vbv-maxrate="+str(rate),args[1].split(":"))
                matrix = path.with_suffix(".txt").read_text()
                self.assertIn("INTRA4X4_LUMA =\n4,4,4,4,",matrix)
                self.assertIn("INTER4X4_LUMA =\n5,5,5,5,",matrix)
                self.assertIn("INTER4X4_CHROMAU =\n16,16,16,16,",matrix)

    def test_pq_guards_on_non_hd_size(self):
        w,h = 80,54
        n = w*h
        base = np.full(n*3//2,180,np.uint16)
        current = base.copy()
        y = current[:n].reshape(h,w)
        y[-2:,:2] += 5
        y[-2:,2:4] -= 5
        current[n:] = 511
        actual,count = spatial([base,base,current,base,base],"hdr10",size=(w,h))
        self.assertEqual(count,0)
        np.testing.assert_array_equal(actual,current)
