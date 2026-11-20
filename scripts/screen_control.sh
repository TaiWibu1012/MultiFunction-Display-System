#!/bin/sh
# ==============================================================================
# Script: screen_control.sh
# Purpose: Control HDMI Display Power (DPMS) to prevent burn-in and save energy
# Usage:   screen_control.sh {on|off|status}
# ==============================================================================

set -e

ACTION="${1:-status}"
DRM_DPMS="/sys/class/drm/card0-HDMI-A-1/dpms"
SYSFS_POWER="/sys/devices/platform/mfds_ctrl/screen_power"

set_dpms_kms() {
    val="$1" # 0: On, 3: Off
    if [ -f "$DRM_DPMS" ]; then
        printf '%s\n' "$val" > "$DRM_DPMS" 2>/dev/null && return 0
    fi
    return 1
}

case "$ACTION" in
    on)
        echo "[ScreenControl] Turning HDMI Display ON..."
        if [ -f "$SYSFS_POWER" ]; then
            printf '1\n' > "$SYSFS_POWER" 2>/dev/null || true
        fi
        if command -v vcgencmd >/dev/null 2>&1; then
            vcgencmd display_power 1
        elif ! set_dpms_kms 0; then
            echo "[ScreenControl] Fallback: Waking virtual terminal..."
            printf '\033[9;0]' > /dev/tty1 2>/dev/null || true
        fi
        ;;
    off)
        echo "[ScreenControl] Turning HDMI Display OFF (Standby)..."
        if [ -f "$SYSFS_POWER" ]; then
            printf '0\n' > "$SYSFS_POWER" 2>/dev/null || true
        fi
        if command -v vcgencmd >/dev/null 2>&1; then
            vcgencmd display_power 0
        elif ! set_dpms_kms 3; then
            echo "[ScreenControl] Fallback: Blanking virtual terminal..."
            printf '\033[9;1]' > /dev/tty1 2>/dev/null || true
        fi
        ;;
    status)
        if [ -f "$SYSFS_POWER" ]; then
            printf 'MFDS Hardware Power: '
            cat "$SYSFS_POWER"
        fi
        if command -v vcgencmd >/dev/null 2>&1; then
            vcgencmd display_power
        elif [ -f "$DRM_DPMS" ]; then
            cat "$DRM_DPMS"
        else
            echo "Display control interface not detected."
        fi
        ;;
    *)
        echo "Usage: $0 {on|off|status}" >&2
        exit 1
        ;;
esac

exit 0
