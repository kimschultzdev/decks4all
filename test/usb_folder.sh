#!/bin/bash
# port/decks4all/drives/decks4all-usb: folder names and mount options, without
# a drive or root (systemd-mount and udevadm are stand-ins).
set -eu
b=$(mktemp -d build/usb_folder.XXXXXX); b=$(pwd)/$b; mkdir -p "$b/bin" "$b/media"; U=port/decks4all/drives/decks4all-usb
cat > "$b/bin/udevadm" <<'E'
#!/bin/bash
cat "$PROPS"
E
printf '#!/bin/bash\nprintf "%%s\\n" "$@" > "$OUT"\nexit ${FAIL:-0}\n' > "$b/bin/systemd-mount"
printf '#!/bin/bash\n[ "$1" = "-p" ] && echo x.automount\nexit 0\n' > "$b/bin/systemd-escape"; printf '#!/bin/bash\nexit 0\n' > "$b/bin/systemctl"
chmod +x "$b/bin/"*; export PATH="$b/bin:$PATH" PROPS="$b/props" OUT="$b/out" MEDIA="$b/media" RUN="$b/run"
props() { printf "ID_FS_TYPE='%s'\nID_FS_UUID='%s'\nID_FS_LABEL_ENC='%s'\nID_PART_ENTRY_TYPE='%s'\n" "$1" "$2" "$3" "${4:-}" > "$PROPS"; }
want() { [ "$(tail -n 1 "$OUT")" = "$b/media/$1" ] && [ -d "$b/media/$1" ] || { echo "FAIL: $(tail -n 1 "$OUT"), want $1"; exit 1; }; }
props vfat E8C2-26B9 ''; $U add sdy1 >/dev/null; want USB-E8C2-26B9; grep -q 'utf8,flush' "$OUT"; $U remove sdy1; [ -z "$(ls "$b/media")" ]
props exfat 1 'DJ\x20Sticks\x20\xc3\x84'; $U add sdy1 >/dev/null; want 'DJ Sticks Ä'; ! grep -q flush "$OUT"
$U add sdy2 >/dev/null; want 'DJ Sticks Ä'                       # empty and not mounted: a leftover is used again
$U remove sdy1; $U remove sdy2; mkdir "$b/media/DJ Sticks Ä"; touch "$b/media/DJ Sticks Ä/own"
$U add sdy1 >/dev/null; want 'DJ Sticks Ä 1'; $U remove sdy1; [ -f "$b/media/DJ Sticks Ä/own" ]
props vfat 2 '..\x2f..\x2fetc'; $U add sdy1 >/dev/null; want '_.._etc'; $U remove sdy1
props vfat 2 '\x24\x28touch\x20x\x29\x60id\x60'; $U add sdy1 >/dev/null; want '$(touch x)`id`'; $U remove sdy1; [ ! -e x ]
props vfat 3 samba; $U add sdy1 >/dev/null; want 'samba 3'; $U remove sdy1
props ntfs 4 WIN; $U add sdy1 >/dev/null; want WIN; grep -qx ntfs3 "$OUT"; FAIL=1 $U remove sdy1
rm "$OUT"; props vfat 5 EFI c12a7328-f81f-11d2-ba4b-00a0c93ec93b; $U add sdy1; props swap 6 ''; $U add sdy1 >/dev/null; [ ! -e "$OUT" ]
props vfat 7 BAD; FAIL=1 $U add sdy1 >/dev/null && exit 1; $U remove sdy1; [ ! -e "$b/media/BAD" ]
# another drive holds that name, even before it is mounted (any existing block device will do)
o=$(ls /sys/class/block | grep -E '^[a-z0-9]+$' | head -1); mkdir -p "$b/run"; printf %s "$b/media/TWIN" > "$b/run/$o"; props vfat 8 TWIN; $U add sdz1 >/dev/null; want 'TWIN 8'; $U remove sdz1; rm "$b/run/$o"
! $U add '../x' 2>/dev/null
rm -rf "$b"; echo "usb_folder: passed"
