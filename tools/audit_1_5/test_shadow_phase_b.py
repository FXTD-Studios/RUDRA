"""Guard the separate G02 phase B acceptance criteria."""
import copy
import unittest
from pathlib import Path
from unittest.mock import patch
import tempfile
import numpy as np
from shadow_phase_b import evaluate, diagnostic_identity


class PhaseBTest(unittest.TestCase):
    def setUp(self):
        self.before = dict(verdict=dict(shadows="PASS", midtones="PASS"), cuts=[0], qa_cuts=[0],
                           pairs=1000, shadow_level_mae=0., shadow_level_n=1000, shadow_motion_p95=0.,
                           shadow_motion_n=1000, **{"pu_-3ev":30., "pu_+3ev":30.})
        self.after = copy.deepcopy(self.before)
        self.scores = [self.before,self.after]

    def test_exact_limits(self):
        self.after.update(pairs=990, shadow_level_mae=.01, shadow_motion_p95=.02, **{"pu_-3ev":29.5})
        self.assertEqual(evaluate(self.scores), [])

    def test_failures(self):
        self.after.update(pairs=989, shadow_level_mae=.011, shadow_motion_p95=.021, **{"pu_+3ev":29.49})
        self.after["verdict"].update(shadows="FAIL",midtones="FAIL")
        self.after["cuts"].append(12)
        self.assertEqual(set(evaluate(self.scores)), {"cuts","support","shadows","regression_shadows",
                         "regression_midtones","shadow_level_mae","shadow_motion_p95","pu_+3ev"})

    def test_support_loss(self):
        self.after["verdict"]["shadows"] = "NOT_MEASURED"
        self.assertIn("shadows",evaluate(self.scores))
        self.before["verdict"]["shadows"] = "NOT_MEASURED"
        self.assertEqual(evaluate(self.scores), [])

    def test_missing_motion(self):
        self.after["shadow_motion_p95"] = None
        self.assertIn("missing_shadow_motion_p95",evaluate(self.scores))
        self.before["shadow_motion_n"] = 999
        self.assertEqual(evaluate(self.scores), [])

    def test_missing_scores_stay_failed(self):
        for score in self.scores:
            score["pu_-3ev"] = score["pu_+3ev"] = None
        result = dict(clip="example", fps=24, scores=self.scores, failures=evaluate(self.scores))
        self.assertEqual(result["failures"], ["missing_pu_-3ev","missing_pu_+3ev"])
        with tempfile.TemporaryDirectory() as folder, patch("shadow_phase_b.dev.decode_codes") as decode:
            out = Path(folder)
            self.after["pu_-3ev"] = 29.
            self.assertFalse(diagnostic_identity(result,out))
            self.after["pu_-3ev"] = None
            result["failures"].append("cuts")
            self.assertFalse(diagnostic_identity(result,out))
            decode.assert_not_called()
            result["failures"].pop()
            decode.return_value = np.zeros((1,1,1,3),dtype=np.uint16)
            with self.assertRaises(ValueError):
                diagnostic_identity(result,out)
            self.assertEqual(result["failures"],evaluate(self.scores))
