"""Check visibility of brief shadow signals across both proxy transfers."""
import unittest
from unittest.mock import patch
from coherent_trial import preserve
from deep_trial import padded
from spatial_trial import spatial,expanded,pooled,deep,area,broad
import numpy as np
import protected_trial as p
from consensus_trial import filtered


class SignalTest(unittest.TestCase):
    def setUp(self):
        # This pointwise filter only uses footprints up to 7x7.
        self.enterContext(patch.multiple(p, H=32,W=48,N=32*48))

    def test_static_texture(self):
        still = np.random.default_rng(8).integers(84,92,p.N*3//2,dtype=np.uint16)
        for func in (spatial,expanded,pooled,deep,area,broad):
            out,count = func([still]*5,"hlg")
            self.assertEqual(count,0)
            np.testing.assert_array_equal(out,still)

    def test_cut_boundaries_and_short_shots(self):
        for radius in (2,4):
            for length in range(1,2*radius+4):
                frames = list(range(length*3))
                def mark(window,fmt):
                    self.assertEqual(window[0]//length,window[-1]//length)
                    return window[radius],1
                out = list(filtered(iter(frames),"hlg",mark,radius=radius,
                                    cuts=[length,2*length]))
                expected = [(i,int(radius <= i%length < length-radius)) for i in frames]
                self.assertEqual(out,expected)

    def test_long_window_limits(self):
        rng = np.random.default_rng(41)
        frames = [rng.integers(110,116,p.N*3//2,dtype=np.uint16) for _ in range(9)]
        short,n = preserve(frames[2:7],"hlg")
        long,m = preserve(frames,"hlg")
        self.assertGreater(n,0)
        np.testing.assert_array_equal(long,short)
        self.assertEqual(n,m)
        for f in frames:
            f[:p.N] -= 25
        for i in (0,1,7,8):
            frames[i][:p.N] = 200
        long,m = preserve(frames,"hlg")
        self.assertEqual(m,0)
        np.testing.assert_array_equal(long,frames[4])

    def test_flash_and_return(self):
        for func in (p.correct,p.wider,preserve,padded,spatial,expanded,pooled,deep,area,broad):
            self.check_signals(func)

    def check_signals(self,func):
        base = np.full(p.N*3//2,92,np.uint16)
        for fmt in ("hlg","hdr10"):
            for extent in (1,3,16,p.W):
                for delta in (-5,-2,-1,1,2,5):
                    pulse = base.copy()
                    pulse[:p.N].reshape(p.H,p.W)[:extent,:extent] = 92+delta
                    for window in ([base,base,pulse,base,base],[pulse,pulse,base,base,base]):
                        actual,_ = func(window,fmt)
                        np.testing.assert_array_equal(actual,window[2])

    def test_endpoints_and_chroma(self):
        for func in (p.correct,p.wider,preserve,padded,spatial,expanded,pooled,deep,area,broad):
            self.check_endpoints(func)

    def check_endpoints(self,func):
        rng = np.random.default_rng(23)
        frames = [rng.integers(64,70,p.N*3//2,dtype=np.uint16) for i in range(11)]
        radius = 4 if func is padded else 2
        results = list(filtered(iter(frames),"hlg",preserve if radius == 4 else func,radius=radius))
        self.assertEqual(len(results),len(frames))
        self.assertGreater(sum(n for f,n in results),0)
        for i,(out,_) in enumerate(results):
            src = frames[i]
            if i < radius or i >= len(frames)-radius:
                np.testing.assert_array_equal(src,out)
            np.testing.assert_array_equal(src[p.N:],out[p.N:])
            np.testing.assert_array_equal(out[src==64],src[src==64])


if __name__ == "__main__":
    unittest.main()
