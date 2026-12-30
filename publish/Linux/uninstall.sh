#!/usr/bin/env bash
# Takes away what install.sh put in place: the program, its link, desktop
# entry, icon and autostart entry. Nibbler's settings (~/.config/nibbler)
# and the server with its model files, which Nibbler installs into a folder
# of its own, stay: delete them by hand if they are no longer wanted.
#
#   ./uninstall.sh            (or ~/.local/lib/nibbler-app/uninstall.sh)
set -euo pipefail

case "${1:-}" in
    -h|--help) sed -n '2,7p' "$0"; exit 0 ;;
    "") ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
esac

data="${XDG_DATA_HOME:-$HOME/.local/share}"
config="${XDG_CONFIG_HOME:-$HOME/.config}"
lib="$HOME/.local/lib/nibbler-app"

# Started by the link, the entry or the full path: the program it runs is
# what tells.
for exe in /proc/[0-9]*/exe; do
    if [ "$(readlink "$exe" 2>/dev/null)" = "$lib/Nibbler" ]; then
        echo "Nibbler is running: quit it from its menu in the top bar first." >&2
        exit 1
    fi
done

rm -f "$HOME/.local/bin/nibbler-app"
rm -f "$data/applications/nibbler-app.desktop"
rm -f "$config/autostart/nibbler-app.desktop"
rm -f "$data"/icons/hicolor/*/apps/nibbler-app.png
[ -d "$data/icons/hicolor" ] && touch "$data/icons/hicolor"
command -v update-desktop-database >/dev/null && update-desktop-database -q "$data/applications" || true
rm -f "$lib/Nibbler" "$lib/LICENSE.txt" "$lib/THIRD-PARTY-NOTICES.md" "$lib/uninstall.sh"
rmdir "$lib" 2>/dev/null || true

echo "Nibbler is uninstalled. Its settings ($config/nibbler) and the server stay."
