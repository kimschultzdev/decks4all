#!/bin/sh
# USB sticks and shares (folders in /media) come first in the music folder;
# coming and going is noticed; a folder that vanished is left.
. test/rec_lib.sh
tone T1 300 3; mkdir "$base/music/AAA" "$base/media/ZSTICK"; cp "$base/music/T1.wav" "$base/media/ZSTICK/On stick.wav"
app rows "0:rows" 1; has rows "row 1: dir ZSTICK"; has rows "row 2: dir AAA"
(sleep 3; mkdir "$base/media/SECOND") & OD2_PACE=1 app plug "0:browser=1,0:rows,7:rows" 8; wait; has plug "media: 2 mounted"; has plug "row 1: dir SECOND"
(sleep 3; mv "$base/media/ZSTICK" "$base/away") & OD2_PACE=1 app pull "0.1:cd=$base/media/ZSTICK,1:rows,7:rows" 8; wait
has pull "row 1: track On stick.wav"; has pull "ZSTICK is gone"; has pull "row 2: dir AAA"; has pull "toast THE USB STICK OR SHARE IS GONE"
# the share: listed, its tracks not analysed in the background; when it does not answer, the browser stays where it is
mkdir "$base/media/samba"; mv "$base/away/On stick.wav" "$base/media/samba/Net.wav"; rm -rf "$base/data/cache"
OD2_WAIT_LIBRARY=1 app net "0:cd=$base/media/samba,0:libstate,1:rows" 2; has net "row 1: track Net.wav"; has net "pending 0"; hasnt net "Net.wav ->"
OD2_TEST_DEAD_SHARE=1 app dead "0:cd=$base/media/samba,1:rows" 2; has dead "toast THE NETWORK SHARE DOES NOT ANSWER"; has dead "dir AAA"
# with a deck on screen a change waits until BROWSE is opened
(sleep 2; mkdir "$base/media/LATE") & OD2_PACE=1 app later "0.1:browser=0,5:rows,5.1:browser=1,8:rows" 9; wait; [ "$(grep -c 'dir LATE' "$base/later.log")" = 1 ] || { echo "FAIL later"; grep row "$base/later.log"; exit 1; }
ok media_rows
