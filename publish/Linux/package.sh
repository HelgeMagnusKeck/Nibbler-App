#!/usr/bin/env bash
# Builds Nibbler in Release (tools/build.sh) and packs it for Linux on this
# machine's processor: Nibbler-<version>-linux-<arm64|x64>.tar.gz, with the
# program, its desktop entry, its icon in the sizes the desktop asks for, the
# licence and notices, and install.sh / uninstall.sh, which put it under
# ~/.local -- no root needed. The program needs the glibc of the system it is
# built on, or a newer one: Ubuntu 24.04 is the oldest there is a package for.
#
#   publish/Linux/package.sh [--clean] [--out DIR]
#
# The archive lands in DIR, by default beside the build, out of the work
# tree: ~/nibbler-app-build/<the work tree's folder name>/package.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
build_args=(release)
out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --clean) build_args+=(--clean) ;;
        --out) shift; out="${1:?--out needs a folder}" ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
    shift
done

bash "$repo/tools/build.sh" "${build_args[@]}"
build_dir="$HOME/nibbler-app-build/$(basename "$repo")/release"
[ -x "$build_dir/Nibbler" ] || { echo "no program at $build_dir/Nibbler" >&2; exit 1; }

# The version the build was made with: project(Nibbler VERSION x.y.z).
version="$(sed -n 's/^project(Nibbler VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt")"
[ -n "$version" ] || { echo "no version in CMakeLists.txt" >&2; exit 1; }
case "$(uname -m)" in x86_64) arch=x64 ;; *) arch=arm64 ;; esac
name="Nibbler-$version-linux-$arch"
out="${out:-$HOME/nibbler-app-build/$(basename "$repo")/package}"
stage="$out/$name"
rm -rf "$stage" "$out/$name.tar.gz"
mkdir -p "$stage/icons"

# The program, stripped of its symbols: the release build keeps none it
# needs, and they are most of its size.
install -m 755 "$build_dir/Nibbler" "$stage/Nibbler"
strip --strip-unneeded "$stage/Nibbler"
# Beside the program, as on Windows: Home's Licence and Third-party
# notices buttons open them from the program's folder.
install -m 644 "$repo/LICENSE" "$stage/LICENSE.txt"
install -m 644 "$repo/THIRD-PARTY-NOTICES.md" "$stage/THIRD-PARTY-NOTICES.md"
install -m 644 "$here/nibbler-app.desktop" "$stage/nibbler-app.desktop"
install -m 755 "$here/install.sh" "$stage/install.sh"
install -m 755 "$here/uninstall.sh" "$stage/uninstall.sh"

# The icon: the white mark on its backplate, in the sizes of the desktop's
# icon theme, as tools/make-icons.py draws them into packaging/linux (the
# Windows .ico keeps the mark alone).
for size in 16 24 32 48 64 96 128 256; do
    png="$repo/packaging/linux/nibbler-app-$size.png"
    [ -f "$png" ] || { echo "no icon at $png: run tools/make-icons.py" >&2; exit 1; }
    install -m 644 "$png" "$stage/icons/nibbler-app-$size.png"
done

tar -C "$out" --owner=0 --group=0 -czf "$out/$name.tar.gz" "$name"
echo "PACKAGE OK: $out/$name.tar.gz"
