import unittest
import numpy as np
from coherent_trial import coherent, preserve
from mixed_motion import fixture
from plane_rmse import squared
from paired_proxy import failures


class CoherenceTest(unittest.TestCase):
    def test_resolution_and_plane_boundaries(self):
        for w,h in ((1920,1080),(3840,2160)):
            n = w*h
            base = np.full(n*3//2,92,np.uint16)
            pulse = base.copy()
            y = pulse[:n].reshape(h,w)
            y[-3:,-5:-3] = 93
            y[-3:,-3:-1] = 91
            y[:5,:5] = 90
            pulse[n:] = 512
            out,count = preserve([base,base,pulse,base,base],"hdr10",size=(w,h))
            self.assertEqual(count,0)
            np.testing.assert_array_equal(out,pulse)
            self.assertEqual(squared(out,base,n).tolist(),[112,420**2*n//4,420**2*n//4])

    def test_uhd_budget_is_explicit(self):
        r = dict(totals=[1600,0,1000,0],p95=.10,motion_error_p95=.4,peak_1s_mbps=160,level=5.1)
        self.assertEqual(failures(r,[r,r],uhd=True),[])
        self.assertEqual(failures(r,[r,r]),["rate","level"])
        self.assertEqual(failures(dict(r,peak_1s_mbps=160.001),[r,r],uhd=True),["rate"])

    def test_cells(self):
        changes = np.zeros((5,7),np.int16)
        changes[0,0] = 1
        self.assertFalse(coherent(changes).any())
        changes[0:2,0:2] = 1
        changes[-2:,-2:] = -2
        np.testing.assert_array_equal(coherent(changes),changes!=0)
        changes[0,0] = -1
        self.assertEqual(int(coherent(changes).sum()),4)

    def test_adjacent_moving_detail(self):
        frames = fixture("moving",2,1)
        for fmt in ("hdr10","hlg"):
            output,count = preserve(frames,fmt)
            self.assertEqual(count,0)
            np.testing.assert_array_equal(output,frames[2])


if __name__ == "__main__":
    unittest.main()
