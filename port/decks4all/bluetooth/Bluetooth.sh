#!/bin/bash
# decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
# SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE
#
# ArkOS Options > Bluetooth: switch Bluetooth on or off, search for and pair
# headphones or a speaker, and connect, disconnect or forget paired devices.
# Driven by the gamepad (gptokeyb: A = enter, SELECT = back). Install:
#   sudo cp Bluetooth.sh /opt/system/ && sudo chmod 755 /opt/system/Bluetooth.sh
# Bluetooth audio additionally needs bluez-alsa (README, Installing on the R36 Ultra),
# resetting a stuck adapter needs bt-reset in /usr/local/bin (same place).

TTY=/dev/tty1
H=22; W=50
TITLE="Bluetooth"

# EmulationStation leaves the console in graphics mode (KD_GRAPHICS): text,
# and so dialog, would draw into a hidden layer -- a black screen. Text mode
# while this menu runs, graphics mode again for EmulationStation afterwards.
kdmode() { sudo python3 -c "import fcntl; fcntl.ioctl(open('$TTY','rb'), 0x4B3A, $1)" 2> /dev/null; }
sudo chmod 666 $TTY
kdmode 0
WD=/run/bt-watchdog                       # bt-watchdog: no calling back while this menu runs
[[ -d $WD ]] && sudo touch $WD/pause
if [[ -e "/dev/input/by-path/platform-odroidgo2-joypad-event-joystick" ]]; then
  sudo setfont /usr/share/consolefonts/Lat7-Terminus16.psf.gz
else
  sudo setfont /usr/share/consolefonts/Lat7-TerminusBold28x14.psf.gz
  H=20; W=48
fi
export DIALOGRC=/opt/inttools/noshadows.dialogrc
printf "\033c" > $TTY

if [[ -z $(pgrep -f gptokeyb) ]] && [[ -z $(pgrep -f oga_controls) ]]; then
  sudo chmod 666 /dev/uinput
  export SDL_GAMECONTROLLERCONFIG_FILE="/opt/inttools/gamecontrollerdb.txt"
  /opt/inttools/gptokeyb -1 "Bluetooth.sh" -c "/opt/inttools/keys.gptk" > /dev/null 2>&1 &
  disown
  set_gptokeyb="Y"
fi

finish() {
  if [[ -n "$set_gptokeyb" ]]; then
    pgrep -f gptokeyb | sudo xargs kill -9 2> /dev/null
    unset SDL_GAMECONTROLLERCONFIG_FILE
  fi
  if [[ ! -e "/dev/input/by-path/platform-odroidgo2-joypad-event-joystick" ]]; then
    sudo setfont /usr/share/consolefonts/Lat7-Terminus20x10.psf.gz
  fi
  export DIALOGRC=
  printf "\033c" > $TTY
  kdmode 1
  sudo rm -f $WD/pause
  exit 0
}
trap finish EXIT

menu() {      # menu <text> <tag> <label> ...: prints the chosen tag ("" on SELECT/back)
  local text=$1; shift
  # the screen goes to the console, the choice (dialog's stderr) to the caller
  dialog --no-cancel --no-tags --backtitle "$TITLE" --title "$TITLE" \
    --menu "$text" $H $W $((H - 8)) "$@" 3>&1 1> $TTY 2>&3 < $TTY || true
}
msg() { dialog --backtitle "$TITLE" --title "$TITLE" --msgbox "$1" $H $W > $TTY < $TTY 2>&1; }
info() { dialog --backtitle "$TITLE" --title "$TITLE" --infobox "$1" 7 $W > $TTY 2>&1; }

bt_on() { systemctl is-active --quiet bluetooth; }
adapter() { [[ -n "$(ls /sys/class/bluetooth 2> /dev/null)" ]]; }
BTRESET=/usr/local/bin/bt-reset

# An old dongle can stop answering altogether (switching Bluetooth off and on
# does not help then): re-plug it in software. Returns 1 if it stays stuck.
unstick() {
  [[ -x $BTRESET ]] || return 0
  sudo $BTRESET check; [[ $? -eq 1 ]] || return 0
  info "The Bluetooth adapter stopped answering.\n\nResetting it..."
  sudo $BTRESET reset > /dev/null 2>&1 && return 0
  msg "The Bluetooth adapter does not answer even after a reset.\n\nUnplug it and plug it in again."
  return 1
}

reset_adapter() {
  [[ -x $BTRESET ]] || { msg "bt-reset is not installed (see the decks4all README)."; return; }
  info "Resetting the Bluetooth adapter...\n\nPaired devices that are switched on reconnect."
  if sudo $BTRESET reset > /dev/null 2>&1; then msg "The adapter is back.\n\n$(bluetoothctl devices Connected | cut -d' ' -f3-)"
  else msg "The adapter does not answer even after a reset.\n\nUnplug it and plug it in again."; fi
}

switch_on() {
  info "Starting Bluetooth..."
  sudo systemctl enable --now bluetooth > /dev/null 2>&1
  sleep 2
  unstick
  bluetoothctl power on > /dev/null 2>&1
  bt_on || msg "Bluetooth could not be started.\n\nIs a Bluetooth USB dongle plugged in?"
}

switch_off() {
  info "Stopping Bluetooth..."
  sudo systemctl disable --now bluetooth > /dev/null 2>&1
}

# "MAC name" lines -> dialog items (tag = MAC, label = name)
items() { while read -r _ mac name; do [[ -n "$mac" ]] && printf '%s\n%s\n' "$mac" "${name:-$mac}"; done; }

search() {
  bt_on || switch_on
  bt_on || return
  unstick || return
  info "Searching for 20 s...\n\nPut your headphones or speaker into pairing mode now."
  bluetoothctl --timeout 20 scan on > /dev/null 2>&1
  mapfile -t found < <(comm -23 <(bluetoothctl devices | grep '^Device' | sort) \
                                <(bluetoothctl devices Paired | grep '^Device' | sort) | items)
  if [[ ${#found[@]} -eq 0 ]]; then
    msg "No new devices found.\n\nHeadphones only show up while they are in pairing mode. This dongle may also be too old for Bluetooth Low Energy devices."
    return
  fi
  local mac
  mac=$(menu "Pick a device to pair and connect:" "${found[@]}" "back" "<< Back")
  [[ -z "$mac" || "$mac" == "back" ]] && return
  pair_connect "$mac"
}

pair_connect() {
  local mac=$1 out
  info "Pairing with $mac..."
  out=$(timeout 30 bluetoothctl --agent NoInputNoOutput pair "$mac" 2>&1)
  if ! grep -q -E "Pairing successful|AlreadyExists" <<< "$out"; then
    msg "Pairing failed:\n\n$(tail -n 3 <<< "$out")"
    return
  fi
  bluetoothctl trust "$mac" > /dev/null 2>&1
  connect "$mac"
}

connect() {
  local out
  unstick || return
  info "Connecting to $1..."
  out=$(timeout 20 bluetoothctl connect "$1" 2>&1)
  if ! grep -q "Connection successful" <<< "$out" && [[ -x $BTRESET ]] && ! sudo $BTRESET check; then
    unstick || return                         # it got stuck on this very connect: once more
    info "Connecting to $1..."
    out=$(timeout 20 bluetoothctl connect "$1" 2>&1)
  fi
  if bluetoothctl info "$1" | grep -q "Connected: yes"; then
    msg "Connected.\n\nIn decks4all pick BLUETOOTH in Settings > AUDIO OUTPUTS."
  else
    msg "Could not connect:\n\n$(tail -n 3 <<< "$out")"
  fi
}

paired() {
  bt_on || { msg "Bluetooth is off."; return; }
  while true; do
    mapfile -t list < <(bluetoothctl devices Paired | grep '^Device' | items)
    if [[ ${#list[@]} -eq 0 ]]; then msg "No paired devices yet."; return; fi
    local mac
    mac=$(menu "Paired devices:" "${list[@]}" "back" "<< Back")
    [[ -z "$mac" || "$mac" == "back" ]] && return
    local state="disconnected"
    bluetoothctl info "$mac" | grep -q "Connected: yes" && state="connected"
    case $(menu "$mac is $state." "connect" "Connect" "disconnect" "Disconnect" "forget" "Forget (unpair)" "back" "<< Back") in
      connect) connect "$mac" ;;
      disconnect) info "Disconnecting..."; sudo rm -f $WD/want/$mac; bluetoothctl disconnect "$mac" > /dev/null 2>&1 ;;
      forget) info "Forgetting..."; sudo rm -f $WD/want/$mac; bluetoothctl remove "$mac" > /dev/null 2>&1 ;;
    esac
  done
}

status() {
  local s
  if ! adapter; then s="No Bluetooth adapter found.\nPlug a Bluetooth USB dongle into the OTG port.\n"
  else s="Adapter: $(ls /sys/class/bluetooth | head -n 1)\n"; fi
  if bt_on; then
    s+="Bluetooth: ON ($(systemctl is-enabled bluetooth 2> /dev/null) at boot)\n"
    s+="$(bluetoothctl show | grep -E 'Name:|Powered:' | head -n 2 | sed 's/^\s*//')\n\nConnected:\n"
    s+="$(bluetoothctl devices Connected | cut -d' ' -f3- | sed 's/^/  /')\n"
    if command -v bluealsa-cli > /dev/null; then
      s+="\nAudio (bluez-alsa): $(bluealsa-cli list-pcms 2> /dev/null | grep -c a2dpsrc) output(s)"
    else
      s+="\nbluez-alsa is not installed: no Bluetooth audio."
    fi
  else
    s+="Bluetooth: OFF"
  fi
  msg "$s"
}

while true; do
  if bt_on; then onoff="Bluetooth: ON  (switch off)"; else onoff="Bluetooth: OFF (switch on)"; fi
  case $(menu "Bluetooth headphones and speakers" \
      "toggle" "$onoff" "search" "Search and pair" "paired" "Paired devices" "status" "Status" "reset" "Reset the adapter" "exit" "Exit") in
    toggle) if bt_on; then switch_off; else switch_on; fi ;;
    search) search ;;
    paired) paired ;;
    status) status ;;
    reset) reset_adapter ;;
    *) exit 0 ;;
  esac
done
