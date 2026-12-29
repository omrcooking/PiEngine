#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"

echo "=== Pi Engine macOS Universal Build (arm64 + x86_64) ==="
if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "Error: macOS .app bundles and Apple Metal shaders must be built on macOS with Xcode."
    exit 1
fi

for tool in cmake ninja clang++; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "Missing required tool: $tool (install Xcode Command Line Tools + Homebrew cmake ninja)"
        exit 1
    fi
done

cd "$ROOT_DIR"
cmake --preset macos-universal
cmake --build --preset macos-universal -j"$(sysctl -n hw.ncpu)"
echo "Done: ${ROOT_DIR}/build-macos/PiRuntime.app"
