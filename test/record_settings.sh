#!/bin/sh
# Settings > AUDIO OUTPUTS: the eight recording rows, the folder chooser, the
# name keyboard; the record button in Button & MIDI mapping.
. test/rec_lib.sh
tone T1 300 5
mkdir -p "$base/music/Gigs/2025" "$base/media/USB-STICK/Sets"; chmod 555 "$base/music/Gigs/2025"
tab="0:settings=1,0:settab=1"
# rows 4..11: every one changes and is saved
app rows "$tab,0.1:setsel=4,0.1:press=RIGHT,0.2:setsel=5,0.2:press=RIGHT,0.3:setsel=6,0.3:press=RIGHT,0.4:setsel=7,0.4:press=RIGHT,0.5:setsel=10,0.5:press=RIGHT,0.6:setsel=11,0.6:press=LEFT,1:settings=0" 2
conf 'rec_on = 1'; conf 'rec_start = 0'; conf 'rec_format = 1'; conf 'rec_rate = 48000'; conf 'rec_date_name = 1'; conf 'rec_limit_h = 4'; conf 'rec_dir = '; conf 'rec_base = REC-'
# directory: opens in the music folder. USE, NEW, UP, USB-STICK, Gigs -> Gigs/2025 is read only
app dir "$tab,0:setsel=8,0.1:press=A,0.2:press=DOWN,0.2:press=DOWN,0.2:press=DOWN,0.2:press=DOWN,0.3:press=A,0.4:press=A" 1; conf "rec_dir = $base/music/Gigs"
app ro "$tab,0:setsel=8,0.1:press=A,0.2:press=UP,0.3:press=A,0.4:press=A,0.5:press=B" 1; conf "rec_dir = $base/music/Gigs"
# a stick, then a new folder on it, typed "aQ1" (small letters: L1)
app new "$tab,0:setsel=8,0.1:press=A,0.2:dirgo=$base/media/USB-STICK/Sets,0.3:press=DOWN,0.4:press=A,0.5:press=L1,0.5:press=DOWN,0.5:press=A,0.6:press=L1,0.6:press=UP,0.6:press=A,0.7:press=UP,0.7:press=A,0.8:press=START,0.9:press=A" 2
[ -d "$base/media/USB-STICK/Sets/aQ1" ] || { echo "FAIL new folder"; ls -R "$base/media"; exit 1; }
conf "rec_dir = $base/media/USB-STICK/Sets/aQ1"
# the default folder again is saved as "default"
mkdir "$base/music/RECORDINGS"; app def "$tab,0:setsel=8,0.1:press=A,0.2:dirgo=$base/music/RECORDINGS,0.3:press=A" 1; conf 'rec_dir = '
# name: X deletes, R1 suggests, B leaves it, characters no file may have are dropped
app name "$tab,0:setsel=9,0.1:press=A,0.2:press=R1,0.3:press=START" 1; conf 'rec_base = LIVE'
app name2 "$tab,0:setsel=9,0.1:press=A,0.2:press=R1,0.3:press=B" 1; conf 'rec_base = LIVE'
app name3 "$tab,0:setsel=9,0.1:press=A,0.2:type=/x:y,0.3:press=START" 1; conf 'rec_base = LIVExy'
app name4 "$tab,0:setsel=9,0.1:press=A,0.2:press=X,0.2:press=X,0.2:press=X,0.2:press=X,0.2:press=X,0.2:press=X,0.3:press=START" 1; conf 'rec_base = REC-'
# the button: SELECT by default, also for a mapping saved before the recorder; not once it was cleared
M="$base/data/mapping.conf"
app map "0:settings=1,0:sub=1,0.1:press=B" 1; grep -qx 'pad plain SELECT RECORD' "$M"; grep -qx 'record_button_saved 1' "$M"
grep -v RECORD "$M" | grep -v record_button >"$M.old"; mv "$M.old" "$M"; app map2 "0:settings=1,0:sub=1,0.1:press=B" 1; grep -qx 'pad plain SELECT RECORD' "$M"
R=$(sed -n 's/^    \[ACT_RECORD\].*/x/p' src/mapping.c | wc -l); [ "$R" = 1 ]
app map3 "0:settings=1,0:sub=1,0:submap=RECORD,0.1:press=Y,0.2:press=B" 1; ! grep -q ' RECORD$' "$M"; app map4 "0:settings=1,0:sub=1,0.1:press=B" 1; ! grep -q ' RECORD$' "$M"
app map5 "0:settings=1,0:sub=1,0:submap=RECORD,0.1:press=A,0.2:press=SELECT,0.3:press=L3,0.4:release=L3,0.5:release=SELECT,0.6:press=B" 1; grep -qx 'pad select L3 RECORD' "$M"
app map6 "0:settings=1,0:sub=1,0:submap=RECORD,0.1:press=A,0.2:press=SELECT,0.3:release=SELECT,0.6:press=B" 1; grep -qx 'pad plain SELECT RECORD' "$M"
app map7 "0:settings=1,0:sub=1,0:submap=QUANTIZE,0.1:press=A,0.2:press=SELECT,0.3:release=SELECT,0.6:press=B" 1; ! grep -q 'plain SELECT QUANT' "$M"
chmod 755 "$base/music/Gigs/2025"
ok record_settings
