#!/bin/sh
# Settings > Audio routing > Headphone level: 1 % steps; held, it repeats one
# step every 100 ms after 500 ms (OD2_PACE=1: the script runs in real time,
# as the held-button timing does; stickAx=0 runs the held-button handling).
set -eu
export LC_ALL=C
mkdir -p build
base=$(mktemp -d build/cue-level.XXXXXX)
mkdir "$base/data" "$base/music"
where="0:sub=2,0:subsel=6"          # the routing page; below: the CUE & HEADPHONES tab
run() {   # run <script> <log name>
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" \
    OD2_SECONDS=3 OD2_SCRIPT="0:stickAx=0,0:settings=1,$where,$1,2.6:press=B,2.6:release=B" build/decks4all.host >"$base/$2.log" 2>&1
}
level() {  # level <start> <script> <expected> <what>
  printf 'out_mode = 0\ncue_level = %s\n' "$1" > "$base/data/settings.conf"
  run "$2" "$4"
  got=$(sed -n 's/^cue_level = //p' "$base/data/settings.conf")
  [ "$got" = "$3" ] || { echo "cue_level: $4: expected $3 %, got ${got:-nothing}"; exit 1; }
  echo "cue_level: $4: $1 -> $got %"
}
level 50 "1:press=RIGHT,1.05:release=RIGHT" 51 tap-up
level 50 "1:press=LEFT,1.05:release=LEFT" 49 tap-down
# held 1.05 s: the press, then 0.5, 0.6, 0.7, 0.8, 0.9 and 1.0 s
level 50 "1:press=RIGHT,2.05:release=RIGHT" 57 hold-up
level 50 "1:press=LEFT,2.05:release=LEFT" 43 hold-down
level 99 "1:press=RIGHT,2.05:release=RIGHT" 100 top
where="0:settab=2,0:setsel=3"
level 50 "1:press=RIGHT,1.05:release=RIGHT" 51 tab-tap-up
level 50 "1:press=RIGHT,2.05:release=RIGHT" 57 tab-hold-up
level 50 "1:press=LEFT,2.05:release=LEFT" 43 tab-hold-down
echo "cue_level: ok"
[ -n "${OD2_KEEP:-}" ] || rm -rf "$base"
