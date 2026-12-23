"""Run H51 with matched H50 controls and fresh scenes kept separate."""
from pathlib import Path
import sys

from tools.h0 import h50_report, h51_motion


def main(root, panel, dest):
    h50_report.run(root, panel, dest, experiment=h51_motion, control="shot")


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]))
