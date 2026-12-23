"""H35 isolate the effect of allowing PQ-rounded peaks as inputs."""
from tools.h0 import h34_stabilize as trial

REG=trial.REG.with_name("h35_peak_1_5.json")
VARIANTS={"strict":(240,False),"rounded":(240,True)}

if __name__=="__main__":
    import sys
    trial.main(*map(trial.Path,sys.argv[1:]),variants=VARIANTS,reg=REG)
