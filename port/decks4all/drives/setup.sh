#!/bin/bash
# decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
# SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE
#
# USB sticks and a Samba share for decks4all on ArkOS-style systems (Debian,
# systemd, an Options menu in /opt/system, sudo without a password), such as
# dArkOS4Clone on the R36 Ultra. Started from Ports > "decks4all Drives
# Setup" it is a gamepad dialog; from a shell:
#   setup.sh install     install or update: USB sticks appear in /media by
#                        themselves; Options > Mount remote Samba share
#   setup.sh uninstall   remove all of it again
#   setup.sh status
# The share needs rclone (Debian package, from the network). Without the
# network the USB part is installed all the same.
# APT_OPTS: extra apt-get options (the tests set a dead proxy: offline).

HERE=$(cd "$(dirname "$0")" && pwd)
LOG=$HERE/setup.log
BIN=/usr/local/bin
UNITS=/etc/systemd/system
RULE=/etc/udev/rules.d/91-decks4all-usb.rules
MENU="/opt/system/Mount remote Samba share.sh"
OLD_MENU="/opt/system/Samba Share.sh"         # its name at first
MARK=/etc/decks4all/rclone-installed         # rclone came with this: uninstall takes it along

supported() {
  command -v apt-get > /dev/null && command -v systemd-mount > /dev/null && command -v udevadm > /dev/null &&
    [[ -d /opt/system ]] && grep -q -E '^ID(_LIKE)?=.*debian' /etc/os-release 2> /dev/null && sudo -n true 2> /dev/null
}
installed() { [[ -e $MARK ]] || [[ -e $RULE && -e $BIN/decks4all-usb && -e $BIN/decks4all-samba ]]; }

status_text() {
  if ! supported; then echo "This system is not supported (needs Debian with apt, systemd, sudo and the ArkOS Options menu)."; return; fi
  if installed; then echo "Installed."; else echo "Not installed."; fi
  local at found=""
  for at in /run/decks4all-usb/*; do [[ -f $at ]] && { echo "USB: $(< "$at")"; found=1; }; done
  [[ -n $found ]] || echo "USB: no stick"
  if ! command -v rclone > /dev/null; then echo "Samba share: rclone is not installed"
  elif grep -q " /media/samba fuse" /proc/self/mounts; then echo "Samba share: /media/samba"
  else echo "Samba share: not connected"; fi
}
sticks() { udevadm trigger --action=add --subsystem-match=block --property-match=ID_BUS=usb; udevadm settle -t 5; }

do_install() {
  supported || { status_text; return 1; }
  echo "== install $(date)"
  local bad=0
  echo "-- USB sticks"
  sudo install -m 755 "$HERE/decks4all-usb" "$HERE/decks4all-samba" $BIN/ || return 1
  sudo install -m 644 "$HERE/decks4all-usb@.service" "$HERE/decks4all-samba.service" $UNITS/ || return 1
  sudo install -m 644 "$HERE/91-decks4all-usb.rules" $RULE || return 1
  sudo systemctl daemon-reload
  sudo udevadm control --reload
  sudo bash -c "$(declare -f sticks); sticks"
  echo "-- the Samba share"
  if ! command -v rclone > /dev/null; then
    # shellcheck disable=SC2086
    if sudo apt-get install -y --no-install-recommends $APT_OPTS rclone ||
      { sudo apt-get update $APT_OPTS && sudo apt-get install -y --no-install-recommends $APT_OPTS rclone; }; then
      sudo mkdir -p "${MARK%/*}" && sudo touch $MARK
    else
      bad=1
    fi
  fi
  if command -v rclone > /dev/null; then
    sudo install -m 755 -o "$(stat -c %U /opt/system)" -g "$(stat -c %G /opt/system)" "$HERE/Mount remote Samba share.sh" "$MENU" || return 1
    sudo rm -f "$OLD_MENU"
    sudo systemctl try-restart decks4all-samba
  fi
  [[ $bad = 0 ]] && echo "-- done"
  return $bad
}

do_uninstall() {
  supported || { status_text; return 1; }
  echo "== uninstall $(date)"
  local f
  sudo systemctl disable --now decks4all-samba > /dev/null 2>&1
  for f in /run/decks4all-usb/*; do [[ -f $f ]] && sudo systemctl stop "decks4all-usb@${f##*/}"; done
  sudo rm -f $RULE $BIN/decks4all-usb $BIN/decks4all-samba "$UNITS/decks4all-usb@.service" $UNITS/decks4all-samba.service "$MENU" "$OLD_MENU"
  sudo rm -f /run/decks4all-usb/.lock /etc/decks4all/samba.conf      # the settings may hold a password
  sudo rmdir /run/decks4all-usb 2> /dev/null
  sudo systemctl daemon-reload
  sudo udevadm control --reload
  if [[ -e $MARK ]]; then
    # shellcheck disable=SC2086
    sudo apt-get purge -y $APT_OPTS rclone || return 1
  fi
  sudo rm -f $MARK
  sudo rmdir /etc/decks4all 2> /dev/null
  echo "-- done"
}

# ---- from a shell -------------------------------------------------------------------
case "$1" in
  install) do_install; exit ;;
  uninstall) do_uninstall; exit ;;
  status) status_text; exit 0 ;;
  "") ;;
  *) echo "usage: setup.sh [install|uninstall|status]" >&2; exit 2 ;;
esac

# ---- from Ports: a gamepad dialog on the console ------------------------------------
TTY=/dev/tty1
H=20; W=50
TITLE="decks4all Drives Setup"
restart_es=""

# EmulationStation leaves the console in graphics mode, where dialog draws
# into a hidden layer: text mode while this runs (as in Mount remote Samba share.sh)
kdmode() { sudo python3 -c "import fcntl; fcntl.ioctl(open('$TTY','rb'), 0x4B3A, $1)" 2> /dev/null; }
sudo chmod 666 $TTY
kdmode 0
if [[ -e "/dev/input/by-path/platform-odroidgo2-joypad-event-joystick" ]]; then
  sudo setfont /usr/share/consolefonts/Lat7-Terminus16.psf.gz
else
  sudo setfont /usr/share/consolefonts/Lat7-TerminusBold28x14.psf.gz
  H=18; W=48
fi
export DIALOGRC=/opt/inttools/noshadows.dialogrc
printf "\033c" > $TTY

if [[ -z $(pgrep -f gptokeyb) ]] && [[ -z $(pgrep -f oga_controls) ]] && [[ -x /opt/inttools/gptokeyb ]]; then
  sudo chmod 666 /dev/uinput
  export SDL_GAMECONTROLLERCONFIG_FILE="/opt/inttools/gamecontrollerdb.txt"
  /opt/inttools/gptokeyb -1 "setup.sh" -c "/opt/inttools/keys.gptk" > /dev/null 2>&1 &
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
  # outside this script's process group: the restart ends it
  [[ -n $restart_es ]] && sudo systemd-run --no-block --quiet systemctl restart emulationstation
  exit 0
}
trap finish EXIT

menu() {
  local text=$1; shift
  dialog --no-cancel --no-tags --backtitle "$TITLE" --title "$TITLE" \
    --menu "$text" $H $W $((H - 10)) "$@" 3>&1 1> $TTY 2>&3 < $TTY || true
}
msg() { dialog --backtitle "$TITLE" --title "$TITLE" --msgbox "$1" $H $W > $TTY < $TTY 2>&1; }
info() { dialog --backtitle "$TITLE" --title "$TITLE" --infobox "$1" 7 $W > $TTY 2>&1; }

if ! supported; then
  msg "$(status_text)\n\nNothing was changed."
  exit 0
fi

while true; do
  if installed; then act="Update"; doing="Updating"; else act="Install"; doing="Installing"; fi
  items=("install" "$act")
  installed && items+=("uninstall" "Uninstall")
  case $(menu "USB sticks and a Samba share for decks4all.\n\n$(status_text)" "${items[@]}" "exit" "Exit") in
    install)
      info "$doing...\n\nThis takes up to a minute."
      if do_install >> "$LOG" 2>&1; then
        restart_es=1
        msg "Done.\n\nEmulationStation restarts now. Then:\n- USB sticks: just plug them in, decks4all lists them at the top of the music folder\n- Options > Mount remote Samba share: set up the network share"
        exit 0
      fi
      msg "That did not work. The Samba share needs rclone from the network: is the Wi-Fi on? USB sticks work without it.\n\nDetails: $LOG"
      ;;
    uninstall)
      info "Uninstalling..."
      if do_uninstall >> "$LOG" 2>&1; then
        restart_es=1
        msg "Removed. EmulationStation restarts now."
        exit 0
      fi
      msg "That did not work.\n\nDetails: $LOG"
      ;;
    *) exit 0 ;;
  esac
done
