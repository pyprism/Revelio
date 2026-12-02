#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run Revelio locally. Extra arguments are passed to the application.
#
#   QT_DIR=/path/to/qt     Qt installation to use
#   BUILD_TYPE=Release     default: Debug
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build_type="${BUILD_TYPE:-Debug}"
build_dir="$root/build/$build_type"

args=(-S "$root" -B "$build_dir" -DCMAKE_BUILD_TYPE="$build_type")

# Prefer the newest Qt from the official installer, then Homebrew, then the system.
if [[ -z "${QT_DIR:-}" ]]; then
    kit=gcc_64
    [[ "$(uname -s)" == Darwin ]] && kit=macos
    [[ "$(uname -m)" == aarch64 ]] && kit=gcc_arm64
    QT_DIR="$(ls -d "$HOME"/Qt/6.*/"$kit" 2>/dev/null | sort -V | tail -n 1 || true)"
    if [[ -z "$QT_DIR" && "$(uname -s)" == Darwin ]] && command -v brew >/dev/null; then
        QT_DIR="$(brew --prefix)"
    fi
fi
[[ -n "${QT_DIR:-}" ]] && args+=(-DCMAKE_PREFIX_PATH="$QT_DIR")

# A build directory is tied to one Qt installation; start over if it changes.
stamp="$build_dir/.qt-dir"
if [[ -f "$build_dir/CMakeCache.txt" && "$(cat "$stamp" 2>/dev/null)" != "${QT_DIR:-}" ]]; then
    rm -rf "$build_dir"
fi
mkdir -p "$build_dir"
echo "${QT_DIR:-}" > "$stamp"

command -v ccache >/dev/null && args+=(-DCMAKE_CXX_COMPILER_LAUNCHER=ccache)

# Choose a generator only on first configure; CMake cannot change it later.
if [[ ! -f "$build_dir/CMakeCache.txt" ]] && command -v ninja >/dev/null; then
    args+=(-G Ninja)
fi

cmake "${args[@]}"
cmake --build "$build_dir" --parallel

if [[ "$(uname -s)" == Darwin ]]; then
    exec "$build_dir/Revelio.app/Contents/MacOS/Revelio" "$@"
else
    exec "$build_dir/revelio" "$@"
fi
