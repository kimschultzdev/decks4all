#!/bin/bash
# PORTMASTER: decks4all.zip, decks4all.sh
# decks4all -- two-deck DJ player for 720x720 handhelds.
XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
if [ -d "/opt/system/Tools/PortMaster/" ]; then controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then controlfolder="$XDG_DATA_HOME/PortMaster"
else controlfolder="/roms/ports/PortMaster"; fi
source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls
# Older PortMaster (stock EmuELEC on the R36 Ultra X, for one) sets no
# DEVICE_ARCH and has no pm_platform_helper, pm_finish or gptokeyb2.
DEVICE_ARCH="${DEVICE_ARCH:-aarch64}"
type pm_platform_helper >/dev/null 2>&1 || pm_platform_helper() { :; }
type pm_finish >/dev/null 2>&1 || pm_finish() { :; }

GAMEDIR="/$directory/ports/decks4all"
BINARY="decks4all.${DEVICE_ARCH}"
cd "$GAMEDIR"
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1
echo "== decks4all launcher == $(date)  uptime $(cut -d. -f1 /proc/uptime)s"
echo "CFW=${CFW_NAME} ${CFW_VERSION} device=${DEVICE_NAME} panel=${DISPLAY_WIDTH}x${DISPLAY_HEIGHT}"

# Pad: read the pad natively by PHYSICAL position, using ROCKNIX's own map.
# Labels are Nintendo-style: A = east, B = south, X = north, Y = west.
for p in SOUTH EAST NORTH WEST SELECT START DPAD_UP:UP DPAD_DOWN:DOWN DPAD_LEFT:LEFT DPAD_RIGHT:RIGHT TL:L1 TR:R1 TL2:L2 TR2:R2 THUMBL:L3 THUMBR:R3; do
  src="${p%%:*}"; dst="${p#*:}"
  v="$(eval echo "\${DEVICE_BTN_${src}:-}")"
  [ -n "$v" ] && export "OD2_BTN_${dst}=$v"
done
[ -f "$GAMEDIR/pad.conf" ] && { set -a; . "$GAMEDIR/pad.conf"; set +a; }

export OD2_MUSIC="${OD2_MUSIC:-/$directory/music}"
export OD2_DATA="$GAMEDIR/data"
# Coming from the old "OpenDeck 2 Tracks" port: take over its settings,
# mapping and analysis cache (copied once; the old folder is left alone).
OLDDATA="/$directory/ports/opendeck-2tracks/data"
if [ ! -d "$OD2_DATA" ] && [ -d "$OLDDATA" ]; then
  echo "[launcher] copying settings and analysis from $OLDDATA"
  cp -r "$OLDDATA" "$OD2_DATA"
fi
mkdir -p "$OD2_DATA"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"

$ESUDO chmod +x "$GAMEDIR/$BINARY"
# R36 Ultra stick lights: the LED mode file is root-only after every boot;
# the mode before the start is put back after decks4all ends, killed or not
LEDMODE=/sys/class/leds/joyled/mode
[ -e $LEDMODE ] && $ESUDO chmod a+w $LEDMODE
LED0=$(sed -n 's/^current: //p' $LEDMODE 2>/dev/null)

# Optional WiFi hotspot for direct device-to-device multiplayer.
# Set D4A_HOTSPOT=1 in pad.conf (or env) on the HOST device only.
HOTSPOT_SCRIPT="$GAMEDIR/d4a-hotspot.sh"
if [ "${D4A_HOTSPOT:-0}" = "1" ] && [ -x "$HOTSPOT_SCRIPT" ]; then
  echo "[launcher] starting WiFi hotspot"
  "$HOTSPOT_SCRIPT" start
  HOTSPOT_STARTED=1
fi

# gptokeyb only as the Select+Start kill switch; every key is unassigned.
[ -n "$GPTOKEYB2" ] && $GPTOKEYB2 "$BINARY" -c "$GAMEDIR/decks4all.gptk" > /dev/null 2>&1 &
pm_platform_helper "$GAMEDIR/$BINARY"

./"$BINARY" &
APP=$!
( while kill -0 $APP 2>/dev/null; do sleep 15
    r=$(awk '/^VmRSS/{print $2}' /proc/$APP/status 2>/dev/null); a=$(awk '/^MemAvailable/{print $2}' /proc/meminfo)
    [ -n "$r" ] && echo "[mem] decks4all RSS $((r/1024)) MB, MemAvailable $((a/1024)) MB"; done ) &
wait $APP
RC=$?
# Tear down the hotspot if we started one.
[ "${HOTSPOT_STARTED:-0}" = "1" ] && "$HOTSPOT_SCRIPT" stop
echo "[launcher] exit $RC"
if [ -w $LEDMODE ] && [ -n "$LED0" ]; then
  [ "$LED0" = unknown ] && LED0=off
  echo "$LED0" > $LEDMODE
fi
pm_finish
