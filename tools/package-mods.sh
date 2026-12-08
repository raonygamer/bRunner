#!/usr/bin/env bash
# Builds the runtime, and the mods built with bRunner, for Linux and then for Windows into
# one mods folder, so that each package carries both systems' libraries, as its manifest
# names them. The folder is RUNNER_MODS_DIR where it is set, else the repository's run/mods.
#
#   tools/package-mods.sh [linux preset] [windows preset]
#
# The Linux preset defaults to linux-debug, the Windows one to windows-cross, which needs
# XWIN_ROOT the first time it is configured. Each build is configured again with the mods
# folder, as CMake keeps the package folders it was last given.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
linux="${1:-linux-debug}"
windows="${2:-windows-cross}"
export RUNNER_MODS_DIR="${RUNNER_MODS_DIR:-$root/run/mods}"
jobs=$(( $(nproc) * 4 / 5 ))

build() {
    local preset="$1"
    local folder="$root/out/build/$preset"
    echo "package-mods: $preset -> $RUNNER_MODS_DIR"
    local log
    if [[ -f "$folder/CMakeCache.txt" ]]; then
        log="$(cmake -U FOUNDRY_PACKAGE_DIR "$folder" 2>&1)" || { echo "$log"; exit 1; }
    else
        log="$(cd "$root" && cmake --preset "$preset" 2>&1)" || { echo "$log"; exit 1; }
    fi
    cmake --build "$folder" --target bFoundry -j "$jobs"
}

build "$linux"
build "$windows"
ls -l "$RUNNER_MODS_DIR"/bundled/bfoundry/*.so "$RUNNER_MODS_DIR"/bundled/bfoundry/*.dll
