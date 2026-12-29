#!/bin/sh
# Settings > Audio cache: the page opens, the window changes in 15 s steps,
# the values are saved to settings.conf and survive a restart.
set -eu
base=$(mktemp -d build/acache-settings.XXXXXX)
mkdir "$base/data" "$base/music"
run() {
  SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_SECONDS="$1" OD2_SCRIPT="$2" \
    build/decks4all.host >"$base/$3.log" 2>&1
}
# open page 9, row 1 (window) one step right, row 0 (pre-decode) one step right, row 2 (low-res) one step right,
# row 3 (low-res in background, default ON) and row 4 (caching) toggled, back
run 4 "0:settings=1,0:sub=9,0:subsel=1,1:press=RIGHT,1:release=RIGHT,1.5:subsel=0,1.6:press=RIGHT,1.6:release=RIGHT,1.8:subsel=2,1.9:press=RIGHT,1.9:release=RIGHT,2.1:subsel=3,2.2:press=RIGHT,2.2:release=RIGHT,2.3:subsel=4,2.4:press=RIGHT,2.4:release=RIGHT,2.5:shot=$base/page.png,3:press=B,3:release=B" first
grep -q '^acache_window_s = 315$' "$base/data/settings.conf" || { echo "window not saved as 315 (default 5:00 + 15 s)"; grep acache "$base/data/settings.conf" || true; exit 1; }
grep -q '^acache_pre_s = 6$' "$base/data/settings.conf" || { echo "pre-decode not saved as 6"; exit 1; }
grep -q '^acache_lowres = 2$' "$base/data/settings.conf" || { echo "low-res not saved as 2"; exit 1; }
grep -q '^acache_lowres_bg = 0$' "$base/data/settings.conf" || { echo "low-res in background not saved as OFF (default ON)"; exit 1; }
grep -q '^acache_off = 1$' "$base/data/settings.conf" || { echo "caching off not saved (this host has plenty of memory)"; exit 1; }
test -s "$base/page.png" || { echo "no screenshot"; exit 1; }
# a restart keeps them (load + save)
run 1 "0:settings=1,0:sub=9,0.5:press=B,0.5:release=B" second
grep -q '^acache_window_s = 315$' "$base/data/settings.conf" || { echo "window lost on restart"; exit 1; }
grep -q '^acache_lowres = 2$' "$base/data/settings.conf" || { echo "low-res lost on restart"; exit 1; }
grep -q '^acache_lowres_bg = 0$' "$base/data/settings.conf" || { echo "low-res in background lost on restart"; exit 1; }
echo "acache_settings: ok"
rm -rf "$base"
