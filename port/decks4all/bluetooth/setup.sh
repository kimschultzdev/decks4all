#!/bin/bash
# decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
# SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE
#
# Bluetooth headphones for decks4all on ArkOS-style systems (Debian, systemd,
# an Options menu in /opt/system, sudo without a password), such as
# dArkOS4Clone on the R36 Ultra. Started from Ports > "decks4all Bluetooth
# Setup" it is a gamepad dialog; from a shell:
#   setup.sh install     install or update (bluez-alsa, the Options > Bluetooth
#                        menu, bt-reset and bt-watchdog.service)
#   setup.sh uninstall   remove all of it again (Bluetooth itself stays as it is)
#   setup.sh status
# bluez-alsa comes from the Debian 13 (arm64) packages in debs/, so no network
# is needed where their dependencies are already installed (as on
# dArkOS4Clone); otherwise apt fetches what is missing, or the packages
# themselves when they do not fit this system.
# APT_OPTS: extra apt-get options (the tests set a dead proxy: offline).

HERE=$(cd "$(dirname "$0")" && pwd)
LOG=$HERE/setup.log
PKGS="bluez-alsa-utils libasound2-plugin-bluez"
BIN=/usr/local/bin
UNIT=/etc/systemd/system/bt-watchdog.service
MENU=/opt/system/Bluetooth.sh
# SBC at "medium" (bitpool 35, 229 kbit/s) instead of bluealsa's "high" (53,
# 328 kbit/s): through a Bluetooth 2.0 dongle next to the R36's 2.4 GHz Wi-Fi
# only 93 % of the high-quality stream got across (btmon), so the headphones
# ran dry every 2-3 s -- a gap with noise; at medium 100 %.
DROPIN=/etc/systemd/system/bluealsa.service.d/decks4all.conf
DROPIN_TEXT="[Service]
ExecStart=
ExecStart=/usr/bin/bluealsa -S -p a2dp-source -p a2dp-sink --sbc-quality=medium"

supported() {
  command -v apt-get > /dev/null && command -v dpkg-query > /dev/null && command -v systemctl > /dev/null &&
    [[ -d /opt/system ]] && grep -q -E '^ID(_LIKE)?=.*debian' /etc/os-release 2> /dev/null && sudo -n true 2> /dev/null
}
pkg_ok() { [[ $(dpkg-query -W -f='${Status}' "$1" 2> /dev/null) == "install ok installed" ]]; }
alsa_ok() { local p; for p in $PKGS; do pkg_ok "$p" || return 1; done; }
installed() { [[ -e $MENU && -e $BIN/bt-watchdog && -e $UNIT ]]; }

status_text() {
  if ! supported; then echo "This system is not supported (needs Debian with apt, systemd, sudo and the ArkOS Options menu)."; return; fi
  if installed; then echo "Installed."; else echo "Not installed."; fi
  if alsa_ok; then echo "bluez-alsa: $(dpkg-query -W -f='${Version}' bluez-alsa-utils)"; else echo "bluez-alsa: not installed"; fi
  echo "Bluetooth adapter: $(ls /sys/class/bluetooth 2> /dev/null | head -n 1 || true)"
  [[ -e /sys/class/bluetooth/hci0 ]] || echo "  (none found: plug a Bluetooth USB dongle into the OTG port)"
}

do_install() {
  supported || { status_text; return 1; }
  echo "== install $(date)"
  if ! alsa_ok; then
    echo "-- bluez-alsa from the bundled packages"
    # shellcheck disable=SC2086
    if ! sudo apt-get install -y --no-install-recommends $APT_OPTS "$HERE"/debs/*.deb; then
      echo "-- they do not fit (or need more): bluez-alsa from the network"
      # shellcheck disable=SC2086
      sudo apt-get update $APT_OPTS && sudo apt-get install -y --no-install-recommends $APT_OPTS $PKGS || return 1
    fi
    # only a dependency: apt may remove it again together with bluez-alsa
    pkg_ok libspandsp2t64 && sudo apt-mark auto libspandsp2t64 > /dev/null
  fi
  echo "-- the menu, bt-reset and bt-watchdog"
  sudo install -m 755 "$HERE/bt-reset" "$HERE/bt-watchdog" $BIN/ || return 1
  sudo install -m 644 "$HERE/bt-watchdog.service" $UNIT || return 1
  sudo install -m 755 -o "$(stat -c %U /opt/system)" -g "$(stat -c %G /opt/system)" "$HERE/Bluetooth.sh" $MENU || return 1
  if [[ "$(cat $DROPIN 2> /dev/null)" != "$DROPIN_TEXT" ]]; then
    echo "-- bluealsa: SBC at medium quality"
    sudo mkdir -p "${DROPIN%/*}" && printf '%s\n' "$DROPIN_TEXT" | sudo tee $DROPIN > /dev/null || return 1
    sudo systemctl daemon-reload
    sudo systemctl try-restart bluealsa         # only when it changed: headphones reconnect
  fi
  sudo systemctl daemon-reload
  sudo systemctl enable bt-watchdog > /dev/null 2>&1
  sudo systemctl restart bt-watchdog
  systemctl is-active --quiet bt-watchdog || return 1
  echo "-- done"
}

do_uninstall() {
  supported || { status_text; return 1; }
  echo "== uninstall $(date)"
  sudo systemctl disable --now bt-watchdog > /dev/null 2>&1
  sudo rm -f $UNIT $BIN/bt-reset $BIN/bt-watchdog $MENU $DROPIN
  sudo rmdir "${DROPIN%/*}" 2> /dev/null
  sudo rm -rf /run/bt-watchdog
  sudo systemctl daemon-reload
  if alsa_ok; then
    # shellcheck disable=SC2086
    sudo apt-get purge -y $APT_OPTS $PKGS || return 1      # purge: 20-bluealsa.conf is what decks4all looks for
    # spandsp only came with bluez-alsa: remove it unless something else uses it
    if pkg_ok libspandsp2t64 && [[ -z $(apt-cache rdepends --installed libspandsp2t64 2> /dev/null | tail -n +3) ]]; then
      # shellcheck disable=SC2086
      sudo apt-get remove -y $APT_OPTS libspandsp2t64
    fi
  fi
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
TITLE="decks4all Bluetooth Setup"
restart_es=""

# EmulationStation leaves the console in graphics mode, where dialog draws
# into a hidden layer: text mode while this runs (as in Bluetooth.sh)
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
  case $(menu "Bluetooth headphones for decks4all.\n\n$(status_text)" "${items[@]}" "exit" "Exit") in
    install)
      info "$doing...\n\nThis takes up to a minute."
      if do_install >> "$LOG" 2>&1; then
        restart_es=1
        msg "Done.\n\nEmulationStation restarts now. Then:\n- Options > Bluetooth: switch it on, pair the headphones\n- decks4all: Settings > AUDIO OUTPUTS > BLUETOOTH"
        exit 0
      fi
      msg "That did not work. Without the network, bluez-alsa may be missing packages this system does not have.\n\nDetails: $LOG"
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
