#!/bin/bash
# ==============================================================================
# Script: deploy_to_pi.sh
# Purpose: Transfer pre-built MFDS artifacts, activate driver/overlay,
#          auto-configure vc4-drm card, and start systemd units on a
#          READ-WRITE development Raspberry Pi 4 image (mfds-image-dev).
#          Production Read-Only SquashFS devices MUST use RAUC OTA instead.
# Usage:
#   ./scripts/deploy_to_pi.sh <TARGET_IP> [--service|--eglfs|--vnc]
#   TARGET_IP=192.168.1.50 ./scripts/deploy_to_pi.sh
# ==============================================================================

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

TARGET_IP="${1:-${TARGET_IP:-}}"
MODE="${2:-${MODE:---service}}"
TARGET_USER="${TARGET_USER:-root}"
REMOTE_DIR="${REMOTE_DIR:-/home/root/mfds}"

if [ -z "$TARGET_IP" ]; then
    echo "[ERROR] Target IP address is required." >&2
    echo "Usage: $0 <TARGET_IP> [--service|--eglfs|--vnc]" >&2
    echo "   or: TARGET_IP=<ip> $0" >&2
    exit 1
fi

case "$MODE" in
    --service|--eglfs|--vnc)
        ;;
    *)
        echo "[ERROR] Unknown mode: $MODE (expected --service, --eglfs, or --vnc)" >&2
        exit 1
        ;;
esac

case "$REMOTE_DIR" in
    *"'"*|*$'\n'*)
        echo "[ERROR] Invalid REMOTE_DIR: $REMOTE_DIR" >&2
        exit 1
        ;;
esac

UI_BIN_LOCAL="$PROJECT_ROOT/src/ui/build/mfds-ui"
AGENT_BIN_LOCAL="$PROJECT_ROOT/src/agent/build/mfds-agent"
DRIVER_KO_LOCAL="$PROJECT_ROOT/src/driver/mfds_ctrl.ko"
DTBO_LOCAL="$PROJECT_ROOT/devicetree/mfds-kiosk-overlay.dtbo"
UI_SERVICE_LOCAL="$PROJECT_ROOT/systemd/mfds-ui.service"
AGENT_SERVICE_LOCAL="$PROJECT_ROOT/systemd/mfds-agent.service"
EGLFS_CFG_LOCAL="$PROJECT_ROOT/configs/eglfs_kms.json"
SAMPLE_DATA_LOCAL="$PROJECT_ROOT/docs/data_sample.json"

echo "=========================================================="
echo " Deploying MFDS to Raspberry Pi 4 ($TARGET_USER@$TARGET_IP) "
echo " Mode: $MODE"
echo "=========================================================="

# 1. Verify pre-built artifacts exist before connecting
echo "[Step 1/4] Verifying pre-built MFDS artifacts..."
for artifact in "$UI_BIN_LOCAL" "$AGENT_BIN_LOCAL" "$DRIVER_KO_LOCAL" "$DTBO_LOCAL"; do
    if [ ! -f "$artifact" ]; then
        echo "[ERROR] Missing artifact: $artifact" >&2
        echo "Build the dev artifacts first (or use 'kas build kas/mfds-rauc.yml' for RAUC OTA)." >&2
        exit 1
    fi
done

# 2. Fail-fast guard against Read-Only SquashFS production targets & legacy non-systemd images
echo "[Step 2/4] Checking target rootfs mutability and systemd runtime..."
ROOT_FSTYPE="$(ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" \
    'findmnt -n -o FSTYPE / 2>/dev/null || stat -f -c %T / 2>/dev/null || true')"

if [ "$ROOT_FSTYPE" = "squashfs" ]; then
    echo "[ERROR] Target runs immutable Read-Only SquashFS. Use RAUC OTA ('rauc install') instead of scp deploy." >&2
    exit 1
fi

ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" \
    'if ! command -v systemctl >/dev/null 2>&1 || [ ! -d /run/systemd/system ]; then
         echo "[ERROR] Target does not run systemd. MFDS v1.0 requires systemd." >&2
         exit 1
     fi'

# Prepare directories, stop running services, and ensure accounts/permissions exist
{
    printf "REMOTE_DIR='%s'\n" "$REMOTE_DIR"
    cat <<'REMOTE_PREP_EOF'
set -eu
mount -o remount,rw / 2>/dev/null || true
systemctl stop mfds-ui.service mfds-agent.service 2>/dev/null || true
killall mfds-ui mfds-agent 2>/dev/null || true

groupadd -r mfds 2>/dev/null || true
groupadd -r mfds-hw 2>/dev/null || true
id -u mfds-agent >/dev/null 2>&1 || useradd -r -g mfds -G mfds-hw -s /sbin/nologin -M mfds-agent 2>/dev/null || true
usermod -aG mfds-hw mfds-agent 2>/dev/null || true
id -u mfds-ui >/dev/null 2>&1 || useradd -r -g mfds -G video,render,input -s /sbin/nologin -M mfds-ui 2>/dev/null || true

mkdir -p "$REMOTE_DIR" /data/mfds /run/mfds /etc/qt6 /etc/systemd/system /boot/overlays /boot/firmware/overlays
if [ ! -e /var/lib/mfds ]; then
    ln -snf /data/mfds /var/lib/mfds
fi

chown mfds-agent:mfds /data/mfds /run/mfds
chmod 0750 /data/mfds
chmod 0755 /run/mfds
if [ -d /var/lib/mfds ] && [ ! -L /var/lib/mfds ]; then
    chown mfds-agent:mfds /var/lib/mfds
    chmod 0750 /var/lib/mfds
fi
REMOTE_PREP_EOF
} | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s'

# Atomic binary transfers (.tmp.<pid> -> sync -> mv) with cleanup on failure
REMOTE_UI_TMP="/usr/bin/mfds-ui.tmp.$$"
REMOTE_AGENT_TMP="/usr/bin/mfds-agent.tmp.$$"
REMOTE_DATA_TMP="/var/lib/mfds/data.json.tmp.$$"
REMOTE_TMP_CLEANUP=1

cleanup_remote_tmps() {
    if [ "$REMOTE_TMP_CLEANUP" -eq 1 ]; then
        {
            printf "REMOTE_UI_TMP='%s'\nREMOTE_AGENT_TMP='%s'\nREMOTE_DATA_TMP='%s'\n" \
                "$REMOTE_UI_TMP" "$REMOTE_AGENT_TMP" "$REMOTE_DATA_TMP"
            cat <<'CLEANUP_EOF'
rm -f "$REMOTE_UI_TMP" "$REMOTE_AGENT_TMP" "$REMOTE_DATA_TMP"
CLEANUP_EOF
        } | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s' >/dev/null 2>&1 || true
    fi
}
trap cleanup_remote_tmps EXIT

scp -q -o BatchMode=yes -o ConnectTimeout=15 "$UI_BIN_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_UI_TMP"
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$AGENT_BIN_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_AGENT_TMP"
{
    printf "REMOTE_UI_TMP='%s'\nREMOTE_AGENT_TMP='%s'\n" "$REMOTE_UI_TMP" "$REMOTE_AGENT_TMP"
    cat <<'REMOTE_BIN_EOF'
set -eu
chmod 0755 "$REMOTE_UI_TMP" "$REMOTE_AGENT_TMP"
sync
mv -f "$REMOTE_UI_TMP" /usr/bin/mfds-ui
mv -f "$REMOTE_AGENT_TMP" /usr/bin/mfds-agent
sync
REMOTE_BIN_EOF
} | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s'

# Kernel driver, DTBO, and systemd unit files
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$DRIVER_KO_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_DIR/mfds_ctrl.ko"
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$DTBO_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_DIR/mfds-kiosk-overlay.dtbo"
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$UI_SERVICE_LOCAL" "$TARGET_USER@$TARGET_IP:/etc/systemd/system/mfds-ui.service"
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$AGENT_SERVICE_LOCAL" "$TARGET_USER@$TARGET_IP:/etc/systemd/system/mfds-agent.service"

if [ -f "$EGLFS_CFG_LOCAL" ]; then
    scp -q -o BatchMode=yes -o ConnectTimeout=15 "$EGLFS_CFG_LOCAL" "$TARGET_USER@$TARGET_IP:/etc/qt6/eglfs_kms.json"
fi

# Seed initial data.json atomically with 0640 mfds-agent:mfds ownership
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$SAMPLE_DATA_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_DIR/data_sample.json"
{
    printf "REMOTE_DIR='%s'\nREMOTE_DATA_TMP='%s'\n" "$REMOTE_DIR" "$REMOTE_DATA_TMP"
    cat <<'REMOTE_DATA_EOF'
set -eu
cp "$REMOTE_DIR/data_sample.json" "$REMOTE_DATA_TMP"
chmod 0640 "$REMOTE_DATA_TMP"
chown mfds-agent:mfds "$REMOTE_DATA_TMP"
sync
mv -f "$REMOTE_DATA_TMP" /var/lib/mfds/data.json
sync
REMOTE_DATA_EOF
} | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s'

REMOTE_TMP_CLEANUP=0

# 3. Activate Device Tree overlay, load driver, and auto-detect vc4-drm card
echo "[Step 3/4] Activating overlay, loading mfds_ctrl.ko & detecting vc4-drm card..."
{
    printf "REMOTE_DIR='%s'\n" "$REMOTE_DIR"
    cat <<'REMOTE_EOF'
set -eu
cp -f "$REMOTE_DIR/mfds-kiosk-overlay.dtbo" /boot/overlays/ 2>/dev/null || true
cp -f "$REMOTE_DIR/mfds-kiosk-overlay.dtbo" /boot/firmware/overlays/ 2>/dev/null || true
dtoverlay mfds-kiosk-overlay 2>/dev/null || dtoverlay -d /boot/overlays mfds-kiosk-overlay 2>/dev/null || true

for cfg in /boot/firmware/config.txt /boot/config.txt; do
    if [ -f "$cfg" ]; then
        if ! grep -q '^dtoverlay=mfds-kiosk-overlay' "$cfg"; then
            echo 'dtoverlay=mfds-kiosk-overlay' >> "$cfg"
        fi
    fi
done

rmmod mfds_ctrl 2>/dev/null || true
insmod "$REMOTE_DIR/mfds_ctrl.ko" 2>/dev/null || modprobe mfds_ctrl 2>/dev/null || true

if [ -d /sys/devices/platform/mfds_ctrl ]; then
    echo "[SUCCESS] mfds_ctrl driver probed at /sys/devices/platform/mfds_ctrl"
else
    echo "[WARNING] /sys/devices/platform/mfds_ctrl not yet probed (reboot required if overlay newly registered)"
fi

# Auto-detect vc4-drm card (handles card0 vs card1 swap on Linux 6.6)
VC4_DEV=""
for c in /sys/class/drm/card[0-9]; do
    if [ -f "$c/device/uevent" ] && grep -qi 'vc4' "$c/device/uevent" 2>/dev/null; then
        VC4_DEV="/dev/dri/$(basename "$c")"
        break
    fi
done
if [ -n "$VC4_DEV" ] && [ -f /etc/qt6/eglfs_kms.json ]; then
    sed -i "s|\"device\"[[:space:]]*:[[:space:]]*\"/dev/dri/card[0-9]*\"|\"device\": \"$VC4_DEV\"|" /etc/qt6/eglfs_kms.json
    echo "[INFO] Detected vc4-drm at $VC4_DEV -> updated /etc/qt6/eglfs_kms.json"
fi
REMOTE_EOF
} | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s'

# 4. Start systemd services or unprivileged localhost VNC preview
echo "[Step 4/4] Starting MFDS services on target..."
if [ "$MODE" = "--eglfs" ] || [ "$MODE" = "--service" ]; then
    ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s' <<'REMOTE_START_EOF'
set -eu
systemctl daemon-reload
systemctl enable mfds-agent.service mfds-ui.service
systemctl restart mfds-agent.service mfds-ui.service
REMOTE_START_EOF
else
    echo "[INFO] Starting mfds-agent (systemd) and unprivileged mfds-ui in VNC mode (127.0.0.1:5900)..."
    ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s' <<'REMOTE_VNC_EOF'
set -eu
systemctl daemon-reload
systemctl stop mfds-ui.service 2>/dev/null || true
systemctl restart mfds-agent.service

killall mfds-ui 2>/dev/null || true
rm -f /tmp/mfds-ui-vnc.log
touch /tmp/mfds-ui-vnc.log
chown mfds-ui:mfds /tmp/mfds-ui-vnc.log
chmod 0640 /tmp/mfds-ui-vnc.log

# Qt's qvnc QPA plugin binds INADDR_ANY by default; restrict TCP/5900 to loopback when firewall tools exist.
if command -v nft >/dev/null 2>&1; then
    nft add table inet mfds_vnc 2>/dev/null || true
    nft add chain inet mfds_vnc input '{ type filter hook input priority 0; policy accept; }' 2>/dev/null || true
    nft flush chain inet mfds_vnc input 2>/dev/null || true
    nft add rule inet mfds_vnc input iifname != "lo" tcp dport 5900 drop 2>/dev/null || true
elif command -v iptables >/dev/null 2>&1; then
    iptables -C INPUT ! -i lo -p tcp --dport 5900 -j DROP 2>/dev/null || \
        iptables -I INPUT ! -i lo -p tcp --dport 5900 -j DROP 2>/dev/null || true
else
    echo "[WARNING] Neither nft nor iptables found; ensure TCP/5900 is firewalled and use an SSH tunnel." >&2
fi

su -s /bin/sh mfds-ui -c '
    export MFDS_DATA_DIR=/var/lib/mfds
    export MFDS_STATE_DIR=/run/mfds
    nohup /usr/bin/mfds-ui -platform vnc:size=1920x1080:port=5900 >/tmp/mfds-ui-vnc.log 2>&1 &
'
for _ in 1 2 3 4 5; do
    pgrep -x mfds-ui >/dev/null 2>&1 && break
    sleep 1
done
REMOTE_VNC_EOF
fi

# 5. Status verification
echo "=========================================================="
if [ "$MODE" = "--eglfs" ] || [ "$MODE" = "--service" ]; then
    ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" \
        'systemctl --no-pager -l status mfds-agent.service mfds-ui.service | head -n 30 || true'
else
    ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" \
        'head -n 15 /tmp/mfds-ui-vnc.log 2>/dev/null || true'
fi

if ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" \
    'pgrep -x mfds-ui >/dev/null && pgrep -x mfds-agent >/dev/null'; then
    echo "[SUCCESS] Both mfds-agent and mfds-ui are RUNNING on $TARGET_IP!"
    if [ "$MODE" = "--vnc" ]; then
        echo ">>> Open an SSH tunnel first: ssh -N -L 5900:127.0.0.1:5900 $TARGET_USER@$TARGET_IP"
        echo ">>> Then connect VNC viewer to: 127.0.0.1:5900"
    fi
else
    echo "[WARNING] One or more MFDS processes did not stay running. Check journalctl -u mfds-agent -u mfds-ui."
fi
echo "=========================================================="
