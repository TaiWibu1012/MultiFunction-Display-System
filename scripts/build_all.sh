#!/bin/bash
# ==============================================================================
# Script: build_all.sh
# Purpose: Cross-compile all MFDS ARM64 artifacts (Kernel Driver, DTBO,
#          mfds-agent, and mfds-ui) using the Yocto Scarthgap Qt6 SDK.
# Usage:
#   ./scripts/build_all.sh
#   SDK_ENV=/path/to/environment-setup ./scripts/build_all.sh
# ==============================================================================

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
SDK_ENV="${SDK_ENV:-/opt/poky/5.0.19-pi4-64/environment-setup-cortexa72-poky-linux}"

# Source Yocto Cross-SDK if not already active in the environment
if [ -z "${OECORE_TARGET_SYSROOT:-}" ]; then
    if [ -f "$SDK_ENV" ]; then
        echo "[INFO] Sourcing Yocto SDK environment: $SDK_ENV"
        # shellcheck disable=SC1090
        source "$SDK_ENV"
    else
        echo "[ERROR] Yocto SDK environment not found at: $SDK_ENV" >&2
        echo "[HINT]  Override with: SDK_ENV=/path/to/environment-setup $0" >&2
        exit 1
    fi
fi

echo "=========================================================="
echo " Building MFDS Full Stack (ARM64 Cortex-A72 / Qt 6.8) "
echo "=========================================================="

# 1. Kernel Platform Driver & Device Tree Overlay
echo "[1/3] Compiling kernel driver (mfds_ctrl.ko) & Device Tree overlay..."
make -C "$PROJECT_ROOT/src/driver" all

# 2. Edge Device & Sync Agent (mfds-agent)
echo "[2/3] Cross-compiling mfds-agent..."
qt-cmake -B "$PROJECT_ROOT/src/agent/build" -S "$PROJECT_ROOT/src/agent" \
    -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$PROJECT_ROOT/src/agent/build" --parallel

# 3. Kiosk Presentation UI (mfds-ui)
echo "[3/3] Cross-compiling mfds-ui..."
qt-cmake -B "$PROJECT_ROOT/src/ui/build" -S "$PROJECT_ROOT/src/ui" \
    -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$PROJECT_ROOT/src/ui/build" --parallel

echo "=========================================================="
echo "[SUCCESS] All MFDS ARM64 build artifacts ready:"
echo " - Driver:  $PROJECT_ROOT/src/driver/mfds_ctrl.ko"
echo " - Overlay: $PROJECT_ROOT/devicetree/mfds-kiosk-overlay.dtbo"
echo " - Agent:   $PROJECT_ROOT/src/agent/build/mfds-agent"
echo " - UI:      $PROJECT_ROOT/src/ui/build/mfds-ui"
echo "=========================================================="
