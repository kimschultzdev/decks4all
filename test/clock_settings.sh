#!/bin/sh
# Settings > ADVANCED > System time. OD2_CLOCK_CMD stands in for the system: the
# script writes down what it is asked, so this never touches the real clock.
# OD2_PACE: in real time, the commands run in a thread.
. test/rec_lib.sh
export OD2_PACE=1 TZ=UTC OD2_CLOCK_CMD="$base/clock"
cat >"$base/clock" <<EOF
#!/bin/sh
echo "\$*" >>"$base/asked"
case "\$1" in status) cat "$base/ntp";; auto) [ "\$2" = on ] && echo yes >"$base/ntp" || echo no >"$base/ntp";; esac
[ ! -e "$base/broken" ] || [ "\$1" = status ]
EOF
chmod +x "$base/clock"; echo yes >"$base/ntp"; : >"$base/asked"
asked() { grep -qx -- "$1" "$base/asked" || { echo "FAIL asked: want '$1'"; cat "$base/asked"; exit 1; }; }
notasked() { if grep -q -- "$1" "$base/asked"; then echo "FAIL asked: '$1'"; cat "$base/asked"; exit 1; fi; }
page="0:settings=1,0:sub=12"
# looking and leaving sets nothing; the last row of ADVANCED opens the page
app look "$page,0.2:press=B" 1; notasked set; asked status
app row "0:settings=1,0:settab=10,0:press=UP,0.1:press=A,0.3:subsel=6,0.4:press=A" 1; asked 'set [0-9]*'
# unchanged, it is the time now (to the minute); LEFT on the last row does nothing
: >"$base/asked"; app left "$page,0.2:subsel=6,0.3:press=LEFT" 1; notasked set
now=$(date +%s); app same "$page,0.2:subsel=6,0.3:press=A" 1; t=$(sed -n 's/^set //p' "$base/asked"); [ $((now - t)) -lt 120 ] && [ $((t - now)) -lt 60 ] || { echo "FAIL same: $t, now $now"; exit 1; }
# a fixed start (OD2_CLOCK_NOW): 2028-01-31 23:59; month +1 -> the 29th, not March; hour and minute wrap alone
export OD2_CLOCK_NOW=$(date -d '2028-01-31 23:59:30' +%s)
set_to() { : >"$base/asked"; app "$1" "$page,$2,0.7:subsel=6,0.8:press=A" 1.5; asked "set $(date -d "$3" +%s)"; }
set_to feb "0.2:subsel=2,0.3:press=RIGHT" '2028-02-29 23:59:00'
set_to leap "0.2:subsel=2,0.3:press=RIGHT,0.4:subsel=1,0.5:press=RIGHT" '2029-02-28 23:59:00'
set_to wrap "0.2:subsel=4,0.3:press=RIGHT,0.4:subsel=5,0.5:press=RIGHT" '2028-01-31 00:00:00'
set_to back "0.2:subsel=3,0.3:press=RIGHT,0.4:subsel=2,0.5:press=LEFT" '2028-12-01 23:59:00'
has back "CLOCK SET"
# automatic and online: it would be corrected at once, so it says so; offline (above) or with automatic off it sets
: >"$base/asked"; OD2_CLOCK_SYNCED=1 app online "$page,0.3:subsel=6,0.4:press=A" 1; has online "AUTOMATIC IS ON"; notasked set
# automatic: off and on again
app off "$page,0.3:press=RIGHT" 1; asked 'auto off'; app on "$page,0.3:press=RIGHT" 1; asked 'auto on'
# a system that refuses says so
: >"$base/broken"; app broken "$page,0.2:subsel=6,0.3:press=A" 1; has broken "CLOCK NOT SET"
# nothing to set it with (a desktop): the row shows the time and opens nothing
unset OD2_CLOCK_CMD; : >"$base/asked"; OD2_DESKTOP=1 app desk "0:settings=1,0:settab=10,0:press=UP,0.1:press=A,0.3:press=B" 1; has desk "SYSTEM SETTINGS"
ok clock_settings
