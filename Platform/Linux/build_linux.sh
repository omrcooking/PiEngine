#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"

echo "=== Pi Engine Linux x64 Build ==="
for tool in cmake ninja g++ pkg-config; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "Missing required tool: $tool"
        echo "Install prerequisites (Debian/Ubuntu): sudo apt install build-essential cmake ninja-build pkg-config libx11-dev libgl1-mesa-dev libvulkan-dev glslc qt6-base-dev"
        echo "Install prerequisites (Arch):          sudo pacman -S base-devel cmake ninja pkgconf libx11 mesa vulkan-headers vulkan-icd-loader shaderc qt6-base"
        exit 1
    fi
done

cd "$ROOT_DIR"
cmake --preset linux-release
cmake --build --preset linux-release -j"$(nproc)"
echo "Done: ${ROOT_DIR}/build-linux/PiRuntime"
