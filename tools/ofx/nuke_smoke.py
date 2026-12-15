"""Run only in a fresh Nuke terminal process with RUDRA_OFX_CHECK_DIR set to a new folder."""
import json
import math
import os
from pathlib import Path

import nuke


def sample(node, frame):
    nuke.frame(frame)
    result = [node.sample(channel, 32, 24) for channel in ("red", "green", "blue", "alpha")]
    if not all(map(math.isfinite, result)):
        raise ValueError("Nonfinite output at frame %d" % frame)
    return result


def run():
    if nuke.GUI or nuke.allNodes():
        raise RuntimeError("Requires an empty terminal session")
    folder = Path(os.environ["RUDRA_OFX_CHECK_DIR"]).resolve()
    folder.mkdir(exist_ok=False)
    fmt = nuke.addFormat("128 96 0 0 128 96 1 RudraHostCheck")
    source = nuke.nodes.Constant(name="SyntheticPlate", format=fmt)
    source["color"].setValue([.75, .5, .25, 1.])
    key = nuke.nodes.Constant(name="SyntheticMask", format=fmt)
    key["color"].setValue([0., 0., 0., 0.])
    node = nuke.createNode("OFXcom.fxtdstudios.rudra.SdrToHdr_v1", inpanel=False)
    node.setName("RudraHostCheck")
    node.setInput(0, source)
    node["exposure"].setAnimated()
    node["exposure"].setValueAt(0., 1)
    node["exposure"].setValueAt(1., 12)
    a, b, back = sample(node, 1), sample(node, 12), sample(node, 1)
    if a != back or a[:3] == b[:3] or a[3] != 1. or b[3] != 1.:
        raise ValueError("Seek, animated exposure or alpha failed")
    if not node.setInput(1, key):
        raise ValueError("Cannot connect mask input")
    node["maskInvert"].setValue(False)
    masked = sample(node, 12)
    node["maskInvert"].setValue(True)
    inverted = sample(node, 12)
    if masked[:3] == inverted[:3] or inverted != b:
        raise ValueError("Mask or inverse mask mismatch")
    script = str(folder / "synthetic.nk")
    nuke.scriptSaveAs(script)
    nuke.scriptClear()
    nuke.scriptOpen(script)
    reopened = sample(nuke.toNode("RudraHostCheck"), 12)
    if reopened != inverted:
        raise ValueError("Reopened result changed")
    with (folder / "samples.json").open("x", encoding="utf8") as f:
        json.dump(dict(host=nuke.NUKE_VERSION_STRING, frame1=a, frame12=b, seek=back,
                       masked=masked, inverted=inverted, reopened=reopened), f, indent=2)


if __name__ == "__main__":
    run()
