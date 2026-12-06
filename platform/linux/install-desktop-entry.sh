#!/bin/sh
# Adds decks4all to your applications menu (for this user only).
# Run it again after moving this folder; delete the .desktop file to remove it.
here="$(cd "$(dirname "$0")" && pwd)"
apps="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$apps"
cat > "$apps/decks4all.desktop" <<EOD
[Desktop Entry]
Type=Application
Name=decks4all
Comment=Two-deck DJ player
Exec="$here/decks4all.sh" %f
Icon=$here/decks4all.png
Terminal=false
Categories=AudioVideo;Audio;Music;
EOD
chmod 644 "$apps/decks4all.desktop"
echo "Added: $apps/decks4all.desktop"
