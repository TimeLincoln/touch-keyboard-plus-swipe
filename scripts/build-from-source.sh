#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Builds touch-keyboard-plus-swipe from source and installs it for the current user, where the Touch Keyboard Plus
# extension finds it (~/.local/share/touch-keyboard-plus/). No root needed.
#
#   scripts/build-from-source.sh                 from a checkout of this repository
#   sh build-from-source.sh                      on its own: clones the sources into ~/.local/src first
#
# Options:
#   --src DIR       where to clone the sources (default ~/.local/src/touch-keyboard-plus-swipe)
#   --dest DIR      where to install (default ~/.local/share/touch-keyboard-plus)
#   --jobs N        parallel compile jobs (default: number of CPUs)
#   --no-install    build and test only
#
# The first build compiles ExecuTorch (PyTorch's on-device runtime): about 10 minutes and 3 GB of disk space.
set -eu

REPO=https://github.com/TimeLincoln/touch-keyboard-plus-swipe.git
SRC="${HOME}/.local/src/touch-keyboard-plus-swipe"
DEST="${HOME}/.local/share/touch-keyboard-plus"
JOBS=$(nproc 2>/dev/null || echo 4)
INSTALL=1

while [ $# -gt 0 ]; do
    case "$1" in
        --src) SRC=$2; shift 2 ;;
        --dest) DEST=$2; shift 2 ;;
        --jobs) JOBS=$2; shift 2 ;;
        --no-install) INSTALL=0; shift ;;
        -h|--help) sed -n '3,17p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1 (see --help)" >&2; exit 2 ;;
    esac
done

say() { printf '\n==> %s\n' "$*"; }

# ---- tools ----------------------------------------------------------------------------------------------------
missing=""
for tool in git curl make python3 base64 gunzip sha256sum; do
    command -v "$tool" >/dev/null 2>&1 || missing="$missing $tool"
done
if ! command -v c++ >/dev/null 2>&1 && ! command -v g++ >/dev/null 2>&1 && ! command -v clang++ >/dev/null 2>&1; then
    missing="$missing c++-compiler"
fi
if command -v python3 >/dev/null 2>&1 && ! python3 -c 'import venv, ensurepip' >/dev/null 2>&1; then
    missing="$missing python3-venv"
fi
if [ -n "$missing" ]; then
    echo "Missing:$missing" >&2
    echo "Install the build tools first, for example:" >&2
    echo "  Arch, Manjaro:    sudo pacman -S --needed base-devel git curl python" >&2
    echo "  Debian, Ubuntu:   sudo apt install build-essential git curl python3-venv" >&2
    echo "  Fedora:           sudo dnf install gcc-c++ make git curl python3" >&2
    echo "  openSUSE:         sudo zypper install gcc-c++ make git curl python3" >&2
    exit 1
fi

# ---- sources --------------------------------------------------------------------------------------------------
here=$(cd "$(dirname "$0")/.." 2>/dev/null && pwd || true)
if [ -n "$here" ] && [ -f "$here/src/main.cpp" ] && [ -f "$here/scripts/fetch-models.sh" ]; then
    SRC=$here
else
    if [ -d "$SRC/.git" ]; then
        say "Updating the sources in $SRC"
        git -C "$SRC" pull --ff-only
    else
        say "Cloning the sources into $SRC"
        mkdir -p "$(dirname "$SRC")"
        git clone "$REPO" "$SRC"
    fi
fi
cd "$SRC"

avail_kb=$(df -Pk . | awk 'NR==2 {print $4}')
if [ -n "$avail_kb" ] && [ "$avail_kb" -lt 3500000 ] && [ ! -f third_party/swipe-library/third_party/executorch/cmake-out-host/libexecutorch.a ]; then
    echo "Only $((avail_kb / 1024)) MB free in $SRC; the build needs about 3 GB." >&2
    exit 1
fi

say "Fetching the submodules (FUTO's swipe library and ExecuTorch, about 750 MB)"
git submodule update --init --recursive

# ---- build ----------------------------------------------------------------------------------------------------
say "Downloading the models and the word list (checksums verified)"
scripts/fetch-models.sh

say "Building (the first time: about 10 minutes)"
make JOBS="$JOBS"

say "Testing"
python3 scripts/selftest.py build/touch-keyboard-plus-swipe

if [ "$INSTALL" = 1 ]; then
    say "Installing into $DEST"
    make install DEST="$DEST"
    echo
    echo "Done: $DEST/touch-keyboard-plus-swipe"
    echo "The Touch Keyboard Plus extension finds it within a few seconds: \"Powered by FUTO Swipe\" appears above"
    echo "the keys. To remove it: make -C '$SRC' uninstall"
    case "$DEST" in
        "$HOME/.local/share/touch-keyboard-plus"|/usr/local/bin|/usr/bin) ;;
        *) echo "Note: the extension only looks in ~/.local/share/touch-keyboard-plus, /usr/local/bin and /usr/bin." ;;
    esac
else
    echo
    echo "Built: $SRC/build/touch-keyboard-plus-swipe (not installed)"
fi
