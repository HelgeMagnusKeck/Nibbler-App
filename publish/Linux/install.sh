#!/usr/bin/env bash
# Installs Nibbler for this user, from the folder the archive unpacked to:
# the program under ~/.local/lib/nibbler-app, a link to it in ~/.local/bin,
# its desktop entry and icon, and -- with --autostart -- an entry that
# starts it with the session, into the top bar. No root needed. Run again
# to update; uninstall.sh takes it away.
#
#   ./install.sh [--autostart | --no-autostart]
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
autostart=keep
for arg in "$@"; do
    case "$arg" in
        --autostart) autostart=on ;;
        --no-autostart) autostart=off ;;
        -h|--help) sed -n '2,8p' "$0"; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

[ -x "$here/Nibbler" ] || { echo "no program beside install.sh: run it from the unpacked archive." >&2; exit 1; }
# The processor the program is for, from its ELF header.
case "$(od -An -tu2 -j18 -N2 "$here/Nibbler" | tr -d ' ')" in 62) built=x86_64 ;; *) built=aarch64 ;; esac
[ "$(uname -m)" = "$built" ] || { echo "This Nibbler is built for $built, and this computer is $(uname -m): take the other archive." >&2; exit 1; }

data="${XDG_DATA_HOME:-$HOME/.local/share}"
config="${XDG_CONFIG_HOME:-$HOME/.config}"
lib="$HOME/.local/lib/nibbler-app"
bin="$HOME/.local/bin"
entry="$data/applications/nibbler-app.desktop"
autostart_entry="$config/autostart/nibbler-app.desktop"

mkdir -p "$lib" "$bin" "$data/applications"

# Each file beside its final name, then renamed over it: a running Nibbler
# keeps the program it started from, and the next start takes the new one.
put() {
    install -m "$1" "$2" "$3.new"
    mv -f "$3.new" "$3"
}
put 755 "$here/Nibbler" "$lib/Nibbler"
put 644 "$here/LICENSE.txt" "$lib/LICENSE.txt"
put 644 "$here/THIRD-PARTY-NOTICES.md" "$lib/THIRD-PARTY-NOTICES.md"
put 755 "$here/uninstall.sh" "$lib/uninstall.sh"
ln -sfn "$lib/Nibbler" "$bin/nibbler-app"

for png in "$here"/icons/nibbler-app-*.png; do
    size="${png##*-}"
    size="${size%.png}"
    mkdir -p "$data/icons/hicolor/${size}x${size}/apps"
    put 644 "$png" "$data/icons/hicolor/${size}x${size}/apps/nibbler-app.png"
done
# The theme's folder changed: the desktop looks again.
touch "$data/icons/hicolor"

# The program by its full path: ~/.local/bin is not on every session's PATH.
sed "s|@EXEC@|$lib/Nibbler|" "$here/nibbler-app.desktop" > "$entry.new"
chmod 644 "$entry.new"
mv -f "$entry.new" "$entry"
command -v update-desktop-database >/dev/null && update-desktop-database -q "$data/applications" || true

if [ "$autostart" = on ]; then
    mkdir -p "$config/autostart"
    {
        sed "s|@EXEC@|$lib/Nibbler|" "$here/nibbler-app.desktop"
        echo "X-GNOME-Autostart-enabled=true"
    } > "$autostart_entry.new"
    chmod 644 "$autostart_entry.new"
    mv -f "$autostart_entry.new" "$autostart_entry"
elif [ "$autostart" = off ]; then
    rm -f "$autostart_entry"
elif [ -f "$autostart_entry" ]; then
    # Installed with --autostart before: the entry follows the program.
    {
        sed "s|@EXEC@|$lib/Nibbler|" "$here/nibbler-app.desktop"
        echo "X-GNOME-Autostart-enabled=true"
    } > "$autostart_entry.new"
    mv -f "$autostart_entry.new" "$autostart_entry"
fi

echo "Nibbler is installed: $lib"
echo "Start it from the applications, or with $bin/nibbler-app."
[ -f "$autostart_entry" ] && echo "It starts with the session ($autostart_entry)."
case ":$PATH:" in *":$bin:"*) ;; *) echo "($bin is not on your PATH; the applications' entry does not need it.)" ;; esac
exit 0
