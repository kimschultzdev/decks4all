# shared by the recording / drives tests: a work folder, two tones, the app offline
set -eu
base=$(mktemp -d build/rec_run.XXXXXX); base=$(pwd)/$base
mkdir -p "$base/data" "$base/music" "$base/media"
tone() { ffmpeg -loglevel error -f lavfi -i "sine=frequency=$2:duration=$3" -af volume=0.5 -ac 2 -ar 44100 "$base/music/$1.wav"; }
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_MEDIA="$base/media" LC_ALL=C
app() { OD2_SCRIPT="$2" OD2_SECONDS="$3" build/decks4all.host >"$base/$1.log" 2>&1 || { tail -5 "$base/$1.log"; echo "FAIL $1: exit"; exit 1; }; }
has() { grep -q -- "$2" "$base/$1.log" || { echo "FAIL $1: no '$2'"; grep -E "record|library|media|mapping" "$base/$1.log" | tail -15; exit 1; }; }
hasnt() { if grep -q -- "$2" "$base/$1.log"; then echo "FAIL $1: '$2'"; exit 1; fi; }
conf() { grep -qx -- "$1" "$base/data/settings.conf" || { echo "FAIL settings: want '$1'"; grep rec_ "$base/data/settings.conf"; exit 1; }; }
ok() { echo "$1: passed"; rm -rf "$base"; }
# two clicks on SELECT from $1 seconds on
dbl() { awk -v t="$1" 'BEGIN{printf "%.2f:press=SELECT,%.2f:release=SELECT,%.2f:press=SELECT,%.2f:release=SELECT",t,t+.02,t+.04,t+.06}'; }
