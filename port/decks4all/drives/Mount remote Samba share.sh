#!/bin/bash
# decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
# SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE
#
# ArkOS Options > Mount remote Samba share: a folder of a PC, NAS or Raspberry Pi on the
# network as the local folder /media/samba, read-only. Driven by the gamepad
# (gptokeyb: A = enter, SELECT = back); text is typed with the system's
# on-screen keyboard. Installed by setup.sh next to this file.

TTY=/dev/tty1
H=22; W=50
TITLE="Mount remote Samba share"

# EmulationStation leaves the console in graphics mode (KD_GRAPHICS): text,
# and so dialog, would draw into a hidden layer -- a black screen. Text mode
# while this menu runs, graphics mode again for EmulationStation afterwards.
kdmode() { sudo python3 -c "import fcntl; fcntl.ioctl(open('$TTY','rb'), 0x4B3A, $1)" 2> /dev/null; }
sudo chmod 666 $TTY
kdmode 0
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
  /opt/inttools/gptokeyb -1 "Mount remote Samba share.sh" -c "/opt/inttools/keys.gptk" > /dev/null 2>&1 &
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

S="sudo /usr/local/bin/decks4all-samba"
SVC=decks4all-samba.service
AT=/media/samba

get() { $S get "$1"; }
put() { printf '%s\n' "$2" | $S set "$1"; }
mounted() { grep -q " $AT fuse" /proc/self/mounts; }
type_in() {                                 # <prompt>: what was typed
  osk "$1" 2> /dev/null | tail -n 1
  sudo setfont /usr/share/consolefonts/Lat7-TerminusBold28x14.psf.gz 2> /dev/null
}
# "name" lines -> dialog items
items() { while IFS= read -r n; do [[ -n $n ]] && printf '%s\n%s\n' "$n" "$n"; done; }

where() {
  local s sh f
  s=$(get server); sh=$(get share); f=$(get folder)
  [[ -n $s ]] && echo "//$s/$sh${f:+/$f}" || echo "(nothing set up yet)"
}

connect() {
  [[ -n $(get share) ]] || { msg "Set up a server and a share first."; return; }
  info "Connecting to\n$(where)..."
  sudo systemctl reset-failed $SVC 2> /dev/null
  sudo systemctl stop $SVC
  if sudo timeout 45 systemctl start $SVC && mounted; then
    msg "Connected, read-only.\n\nIt is the folder $AT; decks4all lists it at the top of the music folder."
  else
    local why; why=$(sudo journalctl -u $SVC -n 6 -o cat --no-pager 2> /dev/null | grep -iE 'error|failed|fatal|refused|denied|no such' | head -n 2)
    systemctl is-enabled --quiet $SVC || sudo systemctl stop $SVC      # not asked to keep trying
    msg "Could not connect.\n\n${why:0:300}"
  fi
}
disconnect() { info "Disconnecting..."; sudo systemctl stop $SVC; }

pick_share() {
  local list choice
  info "Asking $(get server) for its shares..."
  if ! list=$($S shares 2> /dev/null); then
    msg "$(get server) does not answer, or wants a user name and password (see the menu)."
    return 1
  fi
  mapfile -t found < <(items <<< "$list")
  choice=$(menu "Shares on $(get server):" "${found[@]}" "/type" "Type the name..." "/back" "<< Back")
  case $choice in
    "" | /back) return 1 ;;
    /type) choice=$(type_in "Name of the share"); [[ -n $choice ]] || return 1 ;;
  esac
  put share "$choice"; put folder ""
  pick_folder
}

pick_folder() {
  local at="" list choice
  while true; do
    info "Reading //$(get server)/$(get share)/$at ..."
    list=$($S dirs "$at" 2> /dev/null) || { msg "That folder cannot be read."; return 1; }
    mapfile -t found < <(items <<< "$list")
    choice=$(menu "Which folder? Now: /$at" "/use" "[ Use this folder ]" "${found[@]}" "/back" "<< Back")
    case $choice in
      "") return ;;
      /back) [[ -z $at ]] && return; if [[ $at == */* ]]; then at=${at%/*}; else at=""; fi ;;
      /use) put folder "$at"; return ;;
      *) at="${at:+$at/}$choice" ;;
    esac
  done
}

set_server() {
  local v; v=$(type_in "Server: name or address, e.g. 192.168.1.20")
  [[ -n $v ]] || return
  put server "$v"; put share ""; put folder ""
  pick_share
}
login() {
  local u p
  case $(menu "Log in as: $(u=$(get user); echo "${u:-guest}")" "guest" "Guest (no password)" "user" "User name and password..." "back" "<< Back") in
    guest) put user ""; put pass "" ;;
    user)
      u=$(type_in "User name"); [[ -n $u ]] || return
      p=$(type_in "Password for $u (shown while typing)")
      put user "$u"; put pass "$p"
      ;;
  esac
}

while true; do
  if mounted; then state="CONNECTED"; act="Disconnect"; elif systemctl is-active --quiet $SVC || [[ $(systemctl show -P SubState $SVC) == auto-restart ]]; then state="trying again..."; act="Stop trying"; else state="not connected"; act="Connect"; fi
  if systemctl is-enabled --quiet $SVC; then boot="ON"; else boot="OFF"; fi
  user=$(get user)
  case $(menu "$(where)\n$state" "connect" "$act" "server" "Server..." "share" "Share and folder..." "login" "Log in as: ${user:-guest}" "boot" "Connect at start: $boot" "exit" "Exit") in
    connect) if [[ $act == Connect ]]; then connect; else disconnect; fi ;;
    server) set_server ;;
    share) if [[ -n $(get server) ]]; then pick_share; else set_server; fi ;;
    login) login ;;
    boot) if [[ $boot == ON ]]; then sudo systemctl disable $SVC > /dev/null 2>&1; else sudo systemctl enable $SVC > /dev/null 2>&1; fi ;;
    *) exit 0 ;;
  esac
done
