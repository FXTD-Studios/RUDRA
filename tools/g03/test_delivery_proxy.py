"""Tests for the experimental delivery comparison. No media files required."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import numpy as np
import paired_proxy as paired
import reversal_trial as trial


class DeliveryTest(unittest.TestCase):
    def test_prepare(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/"proxy").mkdir()
            (root/"m480_hd.master.mkv.json").write_text(json.dumps(dict(max_cll=1000,max_fall=250)))
            (root/"proxy/m480_hd.hlg_exact.json").write_text(json.dumps(dict(digest="verified")))
            for label in ("native","plain_tagged"):
                (root/f"m480_hd.hlg_{label}.bands.json").write_text(json.dumps(dict(name=label)))
            with patch.object(paired.g,"validate_native"), patch.object(paired.g,"validate_delivery"), \
                    patch.object(paired.g,"probe",return_value={"rate":"60000/1001"}), \
                    patch.object(paired,"digest",return_value="verified"):
                _,_,path,args,controls = paired.prepare(root,"hlg","test")
            self.assertEqual(path.name,"m480_hd.hlg_test.mp4")
            self.assertEqual(args[-1],str(path))
            self.assertEqual([r["name"] for r in controls],["native","plain_tagged"])

    def test_reversal(self):
        with patch.object(trial,"N",7):
            before = np.array([86,86,86,86,86,66,228,512,512],dtype="<u2")
            current = np.array([88,84,90,91,88,64,230,510,516],dtype="<u2")
            after = before.copy()
            after[4] = 90
            for fmt,expected,count in [("hlg",[87,85,89,91,88,64,230,510,516],3),
                                       ("hdr10",[87,85,89,90,88,64,230,510,516],4)]:
                out,n = trial.correct(before,current,after,fmt)
                self.assertEqual(n,count)
                np.testing.assert_array_equal(out,expected)
                self.assertLessEqual(abs(current.astype(int)-out).max(),1)

    def test_checks(self):
        sample = dict(p95=.10,peak_1s_mbps=50,level=4.1,motion_error_p95=.4,totals=[1001,20,1020,9])
        controls = [sample,sample]
        self.assertEqual(paired.failures(sample,controls),[])
        with self.assertRaises(ValueError):
            paired.failures(dict(sample,totals=[1000,20,1020,9]),controls)
        bad = dict(sample,p95=.101,peak_1s_mbps=51,level=5,motion_error_p95=.41,totals=[1001,20,1020,10])
        self.assertEqual(paired.failures(bad,controls),["flicker","rate","level","motion_error","suppression"])


if __name__ == "__main__":
    unittest.main()
