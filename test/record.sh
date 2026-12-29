#!/bin/sh
# Recording through the whole app: the file is the master output, in every
# format and rate; SELECT; settings that forbid it.
. test/rec_lib.sh
tone T1 300 20; tone T2 550 20
export OD2_LOAD_A="$base/music/T1.wav" OD2_LOAD_B="$base/music/T2.wav" OD2_WAIT_LIBRARY=1
R="$base/music/RECORDINGS"
play="0:browser=0,0:A.play,0:B.play,0:xf=0.5"
i=0
for f in "0 44100 wav" "1 44100 flac" "2 44100 mp3" "3 48000 mp3" "1 48000 flac"; do
  set -- $f; i=$((i+1)); n=$(printf %03d $i)
  printf 'rec_on = 1\nrec_format = %s\nrec_rate = %s\n' $1 $2 >"$base/data/settings.conf"
  OD2_WAV="$base/master$i.wav" app "fmt$i" "$play,$(dbl 1),$(dbl 6)" 8
  has "fmt$i" "REC REC-$n.$3"; has "fmt$i" "SAVED REC-$n.$3"
  python3 test/rec_compare.py "$base/master$i.wav" "$R/REC-$n.$3" $1 $2 || exit 1
done
# a single click does nothing; two slow ones neither (0.4 s of real time apart); a used SELECT neither
rm -f "$R"/*; printf 'rec_on = 1\n' >"$base/data/settings.conf"
OD2_PACE=1 app slow "$play,1:press=SELECT,1.05:release=SELECT,2:press=SELECT,2.05:release=SELECT,3:press=SELECT,3.05:press=X,3.1:release=X,3.12:release=SELECT,3.2:press=SELECT,3.25:release=SELECT,3.8:press=SELECT,4.2:release=SELECT,4.25:press=SELECT,4.7:release=SELECT" 5
hasnt slow "record:"
# in BROWSE too; off: it says so, and records nothing; quitting finishes the file; the open file is not listed
app browse "0:A.play,0:browser=1,$(dbl 1)" 4; has browse "SAVED REC-001.wav  0:00:0[23]"
app empty "0:A.play,0:browser=1,$(dbl 1)" 0.5                      # clicked, and quit before anything played: no file
printf 'rec_on = 0\n' >"$base/data/settings.conf"; app off "0:A.play,$(dbl 1)" 3; hasnt off "record:"; has off "RECORDING IS OFF"
app off1 "0:A.play,1:press=SELECT,1.02:release=SELECT" 3; hasnt off1 "RECORDING IS OFF"
# split decks: there is no master
printf 'rec_on = 1\nout_mode = 5\n' >"$base/data/settings.conf"; OD2_PACE=2 app split "$play,$(dbl 1)" 3; hasnt split "record: REC"; has split "NO MASTER TO RECORD"
# with the audio, 1 h limit untouched; begins with the first sound
printf 'rec_on = 1\nrec_start = 0\nrec_date_name = 1\nrec_base = LIVE\n' >"$base/data/settings.conf"
app auto "0:browser=0,2:A.play,5:A.play" 70; has auto "SAVED LIVE_20..-..-.._..-..-..\.wav  0:00:0[45]"
[ "$(ls "$R" | wc -l)" = 2 ] || { echo "FAIL files:"; ls "$R"; exit 1; }
ok record
