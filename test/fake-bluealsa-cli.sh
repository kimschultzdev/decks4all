#!/bin/sh
# Stands in for bluealsa-cli in test/bt_output.sh: headphones are connected
# while the file $BT_FAKE_CONNECTED exists; their delay is 210 ms.
case "$1" in
  list-pcms)
    [ -e "$BT_FAKE_CONNECTED" ] && {
      echo /org/bluealsa/hci0/dev_00_11_22_33_44_55/a2dpsrc/sink
      echo /org/bluealsa/hci0/dev_00_11_22_33_44_55/hfpag/source
    }
    exit 0 ;;
  info)
    [ -e "$BT_FAKE_CONNECTED" ] || exit 1
    printf 'Device: /org/bluez/hci0/dev_00_11_22_33_44_55\nTransport: A2DP-source\nRunning: true\nCodec: SBC\nDelay: 210.0 ms\n' ;;
esac
