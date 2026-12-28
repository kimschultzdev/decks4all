#!/bin/sh
# The FN layer (hold FN, TAB on a keyboard): empty by default, FN + START,
# assigning from the mapping menu, saving and loading. Run from the project
# root after make host.
set -eu
root=$(mktemp -d build/fn-layer.XXXXXX)
echo "Test output in $root"
export SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_SECONDS=6 OD2_MUSIC="$root"

# the mapping menu's row for an action is its number
printf '#include "od2.h"\n#include <stdio.h>\nint main(void) { printf("%%d %%d %%d", ACT_A_KILL_HI, ACT_A_KILL_LOW, ACT_A_EQ_RESET); return 0; }\n' > "$root/act.c"
cc -Isrc -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) "$root/act.c" -o "$root/act"
set -- $("$root/act"); hi_row=$1 low_row=$2 reset_row=$3

absent() {                                 # absent PATTERN FILE (a plain "! grep" never stops set -e)
    test -f "$2" || { echo "missing $2"; exit 1; }
    if grep -q "$1" "$2"; then echo "unexpected '$1' in $2"; exit 1; fi
}
run() {                                    # run NAME DATA SCRIPT
    OD2_DATA="$2" OD2_SCRIPT="$3" build/decks4all.host >"$root/$1.log" 2>&1
}

# 1. The default mapping leaves the FN layer empty; FN + START is not a START tap.
mkdir "$root/fresh"
run fresh "$root/fresh" "0:browser=0,\
0:fn=1,0:press=L1,0:release=L1,0:press=X,0:release=X,0:fn=0,0:eqstate,\
1:fn=1,1:press=START,1:release=START,1:fn=0,1:state,\
2:press=START,2:release=START,2:state"
grep -q 'eqstate: A kill 0 0 0 | B kill 0 0 0' "$root/fresh.log"
grep -q 'state: .* browser 0' "$root/fresh.log"
grep -q 'state: .* browser 1' "$root/fresh.log"     # START alone still opens BROWSE

# 2. Mapping menu: hold FN and press L1, then FN and START; leaving the menu saves.
mkdir "$root/assign"
run assign "$root/assign" "0:settings=1,0:sub=1,\
0:subsel=$low_row,0:press=A,0:release=A,0:fn=1,0:press=L1,0:release=L1,0:fn=0,\
1:subsel=$reset_row,1:press=A,1:release=A,1:fn=1,1:press=START,1:release=START,1:fn=0,\
2:press=B,2:release=B"
m="$root/assign/mapping.conf"
grep -q '^fn L1 A_KILL_LOW$' "$m"
grep -q '^fn START A_EQ_RESET$' "$m"
grep -q '^pad plain L1 A_SYNC$' "$m"                 # the plain layer is untouched
absent '^pad fn ' "$m"                              # older versions would read that as the plain layer

# 3. Loading: FN-layer lines work, BROWSE is refused there, plain buttons keep their jobs,
#    and assigning moves an action from another layer.
mkdir "$root/load"
printf 'pad plain L1 A_SYNC\npad plain START BROWSER\npad start LEFT A_KILL_HI\nfn L1 A_KILL_LOW\nfn START A_EQ_RESET\nfn Y BROWSER\nstart_layer_saved 1\n' > "$root/load/mapping.conf"
run load "$root/load" "0:browser=0,\
0:fn=1,0:press=L1,0:release=L1,0:fn=0,0:eqstate,\
1:press=L1,1:release=L1,1:eqstate,\
2:fn=1,2:press=Y,2:release=Y,2:fn=0,2:state,\
3:fn=1,3:press=START,3:release=START,3:fn=0,3:eqstate,\
4:settings=1,4:sub=1,4:subsel=$hi_row,4:press=A,4:release=A,4:fn=1,4:press=X,4:release=X,4:fn=0,\
5:press=B,5:release=B"
test "$(grep -c 'eqstate: A kill 0 0 1 | B kill 0 0 0' "$root/load.log")" = 2   # FN + L1, then plain L1 (SYNC)
grep -q 'state: .* browser 0' "$root/load.log"      # FN + Y: BROWSE was refused
grep -q 'eqstate: A kill 0 0 0 | B kill 0 0 0' "$root/load.log"                   # FN + START: flat EQ
m="$root/load/mapping.conf"
grep -q '^fn X A_KILL_HI$' "$m"
absent 'LEFT A_KILL_HI' "$m"                        # moved, not copied
absent '^fn .* BROWSER$' "$m"

echo 'FN layer checks passed'
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
