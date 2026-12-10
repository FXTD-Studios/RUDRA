#!/bin/bash
# One step (< 175 s) of the A1 run: the VM's calls end at 3 minutes and nothing survives them, so the run is a series
# of steps, each resuming where the last stopped. Prints NEXT or ALL DONE.
export TMPDIR=/tmp
R=$HOME/mnt/rudra; V=$HOME/mnt/video; T=$R/tmp/a1; F=/tmp/a1/dpfind; D=$R/tools/dead_pixel_eval; O=$D/results
cd $D; mkdir -p $O/a1_real $T
[ -x $F ] || g++ -O2 -march=native -std=c++20 -I$R/native/core/include -I$R/build/native_gate_b/_deps/nlohmann_json-src/include dpfind.cpp $R/native/core/src/dead_pixels.cpp -pthread -o $F
END=$((SECONDS+170))
left() { echo $((END-SECONDS)); }
rows() { python3 -c "import json,sys;print(len(json.load(open(sys.argv[1]))))" $1 2>/dev/null || echo 0; }
for s in 04V 09V Porch fire testwindow water; do
  [ -f $O/a1_real/real_$s.json ] && continue
  [ $(left) -lt 140 ] && { echo NEXT; exit; }
  timeout $(left) python3 -I real_lights.py $V/$s.mp4 $F $O/a1_real
done
JOBS="04V: 09V: Porch: fire: testwindow: water: Porch_static:--static testwindow_static:--static"
for j in $JOBS; do
  name=${j%%:*}; flag=${j#*:}; src=${name%_static}; want=20; dl=""
  [ -n "$flag" ] && { want=12; dl="--deliveries lossless,h264_cam,hevc_web"; }
  [ "$(rows $O/a1_$name.json)" -ge $want ] && continue
  if [ ! -f $T/$name/meta.json ]; then
    [ $(left) -lt 110 ] && { echo NEXT; exit; }
    timeout $(left) python3 -I gen_stream.py $V/$src.mp4 $T/$name --frames 96 --seed 20261210 $flag || { echo NEXT; exit; }
  fi
  [ $(left) -lt 45 ] && { echo NEXT; exit; }
  timeout $(left) python3 -I evaluate_a1.py $T/$name $F --json $O/a1_$name.json $dl | sed 's/^/  /'
  [ "$(rows $O/a1_$name.json)" -ge $want ] || { echo NEXT; exit; }
done
# the outside group (registration addendum 2026-12-10): reading 'app' only, as each clip arrives. Reserved, unseen, for A1b (amendment 2026-12-10); not run in A1.
# decides the licence question (Xiph copies say CC BY-NC-ND; Netflix's site now says CC BY 4.0): touch tmp/a1/OUTSIDE_OK
[ -f $T/OUTSIDE_OK ] || { echo "ALL DONE (outside group held: licence)"; exit; }
for c in Netflix_TunnelFlag Netflix_FoodMarket Netflix_SquareAndTimelapse Netflix_DinnerScene Netflix_BarScene Netflix_ToddlerFountain; do
  src=$V/open/${c}_1080p_10bit_96f.y4m
  [ -f $src ] || { echo "WAITING for $c"; exit; }
  if [ ! -f $O/a1_real/real_${c}_1080p_10bit_96f.json ]; then
    [ $(left) -lt 140 ] && { echo NEXT; exit; }
    timeout $(left) python3 -I real_lights.py $src $F $O/a1_real
  fi
  [ "$(rows $O/a1_$c.json)" -ge 10 ] && continue
  if [ ! -f $T/$c/meta.json ]; then
    [ $(left) -lt 110 ] && { echo NEXT; exit; }
    timeout $(left) python3 -I gen_stream.py $src $T/$c --frames 96 --seed 20261210 || { echo NEXT; exit; }
  fi
  [ $(left) -lt 45 ] && { echo NEXT; exit; }
  timeout $(left) python3 -I evaluate_a1.py $T/$c $F --json $O/a1_$c.json --readings app | sed 's/^/  /'
  [ "$(rows $O/a1_$c.json)" -ge 10 ] || { echo NEXT; exit; }
done
echo "ALL DONE"
