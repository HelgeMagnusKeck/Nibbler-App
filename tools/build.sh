#!/usr/bin/env bash
# Builds Nibbler on Linux, for the machine it runs on: ARM64 (the DGX
# Spark's Ubuntu, or WSL 2 on an ARM64 Windows machine) or x64, with GCC 13
# or later, CMake and Ninja.
#
#     tools/build.sh [debug|release] [--target T] [--test] [--clean]
#
# debug     (default) the tree "debug", tests included
# release   the tree "release"
# --target  one target instead of all (Nibbler, tst_theme, ...)
# --test    runs ctest after the build
# --clean   deletes the tree first
#
# The tree is out of the source folder, on Linux's own disk:
# ~/nibbler-app-build/<the work tree's folder name>/<debug|release>. A work
# tree on a Windows drive (/mnt/c/...) builds there too, rather than over
# the slow 9P file share, and two work trees never share a tree.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
config=Debug
tree=debug
target=""
run_tests=0
clean=0
while [ $# -gt 0 ]; do
    case "$1" in
        debug) config=Debug; tree=debug ;;
        release) config=Release; tree=release ;;
        --target) shift; target="${1:-}" ;;
        --test) run_tests=1 ;;
        --clean) clean=1 ;;
        *) echo "Error: unknown argument \"$1\"."; echo "BUILD FAILED"; exit 1 ;;
    esac
    shift
done

case "$(uname -m)" in
    aarch64|arm64|x86_64) ;;
    *) echo "Error: Nibbler builds on ARM64 and x64 only, and this machine is $(uname -m)."
       echo "BUILD FAILED"; exit 1 ;;
esac

# The newest GCC there is, 13 at the least (CMakeLists.txt checks it too).
cxx=""
for candidate in g++-14 g++-13 g++; do
    if command -v "$candidate" >/dev/null 2>&1; then
        major="$("$candidate" -dumpversion | cut -d. -f1)"
        if [ "$major" -ge 13 ]; then cxx="$candidate"; break; fi
    fi
done
if [ -z "$cxx" ]; then
    echo "Error: no GCC 13 or later was found (g++-14, g++-13 or g++)."
    echo "BUILD FAILED"; exit 1
fi
cc="${cxx/g++/gcc}"
for tool in cmake ninja pkg-config; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "Error: $tool was not found."
        echo "BUILD FAILED"; exit 1
    fi
done

build_dir="$HOME/nibbler-app-build/$(basename "$repo")/$tree"
if [ "$clean" = 1 ]; then rm -rf "$build_dir"; fi

if ! cmake -S "$repo" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE="$config" \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx"; then
    echo "BUILD FAILED"; exit 1
fi
if [ -n "$target" ]; then
    cmake --build "$build_dir" --target "$target" || { echo "BUILD FAILED"; exit 1; }
else
    cmake --build "$build_dir" || { echo "BUILD FAILED"; exit 1; }
fi
if [ "$run_tests" = 1 ]; then
    ctest --test-dir "$build_dir" --output-on-failure || { echo "BUILD FAILED"; exit 1; }
fi
echo "BUILD OK: $build_dir"
