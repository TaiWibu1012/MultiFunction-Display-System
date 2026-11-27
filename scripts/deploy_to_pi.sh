#!/bin/bash
# ==============================================================================
# Script: deploy_to_pi.sh
# Purpose: Build, transfer, activate driver/overlay, auto-configure DRM card,
#          and start MFDS (mfds-agent + mfds-ui) on Raspberry Pi 4.
#          Supports BOTH systemd images and legacy SysVinit (core-image-minimal).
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

# 1. Verify pre-built artifacts exist before transferring
echo "[Step 1/4] Verifying pre-built MFDS artifacts..."
for artifact in "$UI_BIN_LOCAL" "$AGENT_BIN_LOCAL" "$DRIVER_KO_LOCAL" "$DTBO_LOCAL"; do
    if [ ! -f "$artifact" ]; then
        echo "[ERROR] Missing artifact: $artifact" >&2
        echo "Build the image/artifacts first (e.g., via 'kas build kas/mfds-rauc.yml')." >&2
        exit 1
    fi
done

# 2. Prepare target filesystem & transfer artifacts atomically
echo "[Step 2/4] Preparing target and transferring binaries, driver, overlay & configs..."
ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" \
    "mount -o remount,rw / 2>/dev/null || true; \
     systemctl stop mfds-ui.service mfds-agent.service 2>/dev/null || true; \
     /etc/init.d/mfds-kiosk stop 2>/dev/null || true; \
     killall mfds-ui mfds-agent 2>/dev/null || true; \
     mkdir -p '$REMOTE_DIR' /data/mfds /var/lib/mfds /run/mfds /etc/qt6 /etc/systemd/system /boot/overlays /boot/firmware/overlays"

# Atomic binary transfers (.tmp.<pid> -> sync -> mv)
REMOTE_UI_TMP="/usr/bin/mfds-ui.tmp.$$"
REMOTE_AGENT_TMP="/usr/bin/mfds-agent.tmp.$$"
scp -q "$UI_BIN_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_UI_TMP"
scp -q "$AGENT_BIN_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_AGENT_TMP"
ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" \
    "chmod +x '$REMOTE_UI_TMP' '$REMOTE_AGENT_TMP' && sync && \
     mv -f '$REMOTE_UI_TMP' /usr/bin/mfds-ui && \
     mv -f '$REMOTE_AGENT_TMP' /usr/bin/mfds-agent"

# Kernel driver, DTBO, and systemd unit files
scp -q "$DRIVER_KO_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_DIR/mfds_ctrl.ko"
scp -q "$DTBO_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_DIR/mfds-kiosk-overlay.dtbo"
scp -q "$UI_SERVICE_LOCAL" "$TARGET_USER@$TARGET_IP:/etc/systemd/system/mfds-ui.service"
scp -q "$AGENT_SERVICE_LOCAL" "$TARGET_USER@$TARGET_IP:/etc/systemd/system/mfds-agent.service"

if [ -f "$EGLFS_CFG_LOCAL" ]; then
    scp -q "$EGLFS_CFG_LOCAL" "$TARGET_USER@$TARGET_IP:/etc/qt6/eglfs_kms.json"
fi

# Seed initial data.json atomically with PID-scoped temp file & mfds-agent ownership
REMOTE_DATA_TMP="/var/lib/mfds/data.json.tmp.$$"
scp -q "$SAMPLE_DATA_LOCAL" "$TARGET_USER@$TARGET_IP:$REMOTE_DIR/data_sample.json"
ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" \
    "cp '$REMOTE_DIR/data_sample.json' '$REMOTE_DATA_TMP' && \
     chmod 0664 '$REMOTE_DATA_TMP' && \
     (chown mfds-agent:mfds '$REMOTE_DATA_TMP' 2>/dev/null || true) && \
     sync && mv -f '$REMOTE_DATA_TMP' /var/lib/mfds/data.json"

# 3. Activate Device Tree overlay, load driver, and auto-detect vc4-drm card
echo "[Step 3/4] Activating overlay, loading mfds_ctrl.ko & detecting vc4-drm card..."
ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" "REMOTE_DIR='$REMOTE_DIR' sh -s" <<'REMOTE_EOF'
set -e
cp -f "$REMOTE_DIR/mfds-kiosk-overlay.dtbo" /boot/overlays/ 2>/dev/null || true
cp -f "$REMOTE_DIR/mfds-kiosk-overlay.dtbo" /boot/firmware/overlays/ 2>/dev/null || true
dtoverlay mfds-kiosk-overlay 2>/dev/null || dtoverlay -d /boot/overlays mfds-kiosk-overlay 2>/dev/null || true

for cfg in /boot/firmware/config.txt /boot/config.txt; do
    if [ -f "$cfg" ]; then
        if ! grep -q '^dtoverlay=mfds-kiosk-overlay' "$cfg"; then
            echo 'dtoverlay=mfds-kiosk-overlay' >> "$cfg"
        fi
        if ! grep -q '^hdmi_force_hotplug:1' "$cfg"; then
            echo 'hdmi_force_hotplug:1=1' >> "$cfg"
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

# 4. Start services (auto-detect systemd vs SysVinit) or interactive VNC preview
echo "[Step 4/4] Starting MFDS services on target..."
if [ "$MODE" = "--eglfs" ] || [ "$MODE" = "--service" ]; then
    ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" "sh -s" <<'REMOTE_START_EOF'
set -e
if command -v systemctl >/dev/null 2>&1 && [ -d /run/systemd/system ]; then
    echo "[INFO] Detected systemd — configuring mfds accounts and starting units..."
    groupadd -r mfds 2>/dev/null || true
    id -u mfds-agent >/dev/null 2>&1 || useradd -r -g mfds -s /sbin/nologin -M mfds-agent 2>/dev/null || true
    id -u mfds-ui >/dev/null 2>&1 || useradd -r -g mfds -G video,render,input -s /sbin/nologin -M mfds-ui 2>/dev/null || true
    chown -R mfds-agent:mfds /data/mfds /var/lib/mfds /run/mfds 2>/dev/null || true
    chmod 2775 /data/mfds /var/lib/mfds /run/mfds 2>/dev/null || true

    systemctl daemon-reload
    systemctl enable mfds-agent.service mfds-ui.service
    systemctl restart mfds-agent.service mfds-ui.service
else
    echo "[INFO] Detected SysVinit — installing /etc/init.d/mfds-timesync and /etc/init.d/mfds-kiosk..."
    echo "ICT-7" > /etc/TZ

    # 1. Persistent boot-time NTP/time synchronization service (runs on every boot)
    cat <<'TIME_EOF' > /etc/init.d/mfds-timesync
#!/bin/sh
### BEGIN INIT INFO
# Provides:          mfds-timesync
# Required-Start:    $local_fs $network
# Required-Stop:     $local_fs
# Default-Start:     2 3 4 5
# Default-Stop:      0 1 6
# Short-Description: Automatic Boot-Time NTP Clock Synchronization for MFDS
### END INIT INFO

export TZ="ICT-7"
PIDFILE="/var/run/mfds-ntpd.pid"

sync_clock_bg() {
    # Wait up to 60s for network interface / default route to come up after boot
    i=0
    while [ "$i" -lt 30 ]; do
        if ip route 2>/dev/null | grep -q '^default'; then
            break
        fi
        sleep 2
        i=$((i + 1))
    done

    # Priority 1: chronyd (if present)
    if command -v chronyd >/dev/null 2>&1; then
        chronyc -a makestep >/dev/null 2>&1 || true
        return 0
    fi

    # Priority 2: BusyBox ntpd (bounded 15s one-shot step; if UDP/123 succeeds, keep daemon 24/7)
    if command -v ntpd >/dev/null 2>&1; then
        killall ntpd 2>/dev/null || true
        if timeout 15 ntpd -n -q -p pool.ntp.org -p time.google.com >/var/log/mfds-timesync.log 2>&1; then
            ntpd -p pool.ntp.org -p time.google.com >/dev/null 2>&1 &
            echo $! > "$PIDFILE"
            return 0
        fi
    fi

    # Priority 3: rdate fallback (bounded 10s)
    if command -v rdate >/dev/null 2>&1; then
        if timeout 10 rdate -s time.nist.gov >>/var/log/mfds-timesync.log 2>&1; then
            return 0
        fi
    fi

    # Priority 4: HTTP Date header fallback (when UDP/123 is blocked by firewall)
    if command -v wget >/dev/null 2>&1; then
        http_date="$(timeout 10 wget -qSO- --spider http://clients3.google.com/generate_204 2>&1 | sed -n 's/^[[:space:]]*Date:[[:space:]]*//p' | head -n 1)"
        if [ -n "$http_date" ]; then
            date -u -s "$http_date" >/dev/null 2>&1 || true
        fi
    fi
}

case "$1" in
    start|restart)
        echo "Starting mfds-timesync (background NTP sync)..."
        sync_clock_bg &
        ;;
    stop)
        killall ntpd 2>/dev/null || true
        rm -f "$PIDFILE"
        ;;
    status)
        if pgrep -x ntpd >/dev/null 2>&1; then
            echo "mfds-timesync (ntpd): RUNNING (UTC: $(date -u '+%Y-%m-%d %H:%M:%S'))"
        else
            echo "mfds-timesync: IDLE (UTC: $(date -u '+%Y-%m-%d %H:%M:%S'))"
        fi
        ;;
    *)
        echo "Usage: $0 {start|stop|restart|status}"
        exit 1
        ;;
esac
exit 0
TIME_EOF
    chmod +x /etc/init.d/mfds-timesync
    ln -snf /etc/init.d/mfds-timesync /etc/rc5.d/S45mfds-timesync 2>/dev/null || true
    /etc/init.d/mfds-timesync start

    # 2. MFDS Kiosk service (mfds-agent + mfds-ui)
    cat <<'INIT_EOF' > /etc/init.d/mfds-kiosk
#!/bin/sh
### BEGIN INIT INFO
# Provides:          mfds-kiosk
# Required-Start:    $local_fs $network mfds-timesync
# Required-Stop:     $local_fs
# Default-Start:     2 3 4 5
# Default-Stop:      0 1 6
# Short-Description: MFDS Edge Agent & Qt6 EGLFS Kiosk UI
### END INIT INFO

export TZ="ICT-7"
export MFDS_DATA_DIR="/var/lib/mfds"
export MFDS_STATE_DIR="/run/mfds"
export QT_QPA_PLATFORM="eglfs"
export QT_QPA_EGLFS_KMS_CONFIG="/etc/qt6/eglfs_kms.json"
export QT_QPA_EGLFS_FORCE888="1"
export QT_QPA_EGLFS_HIDECURSOR="1"

start() {
    mkdir -p "$MFDS_DATA_DIR" "$MFDS_STATE_DIR"
    echo "Starting mfds-agent..."
    if command -v logger >/dev/null 2>&1; then
        nohup sh -c '/usr/bin/mfds-agent 2>&1 | logger -t mfds-agent' >/dev/null 2>&1 &
    else
        nohup /usr/bin/mfds-agent >/var/log/mfds-agent.log 2>&1 &
    fi
    sleep 1
    echo "Starting mfds-ui (EGLFS KMS/DRM)..."
    if command -v logger >/dev/null 2>&1; then
        nohup sh -c '/usr/bin/mfds-ui 2>&1 | logger -t mfds-ui' >/dev/null 2>&1 &
    else
        nohup /usr/bin/mfds-ui >/var/log/mfds-ui.log 2>&1 &
    fi
}

stop() {
    echo "Stopping mfds-ui and mfds-agent..."
    killall mfds-ui mfds-agent 2>/dev/null || true
    i=0
    while [ "$i" -lt 5 ]; do
        if ! pgrep -x mfds-ui >/dev/null && ! pgrep -x mfds-agent >/dev/null; then
            return 0
        fi
        sleep 1
        i=$((i + 1))
    done
    killall -9 mfds-ui mfds-agent 2>/dev/null || true
}

status() {
    if pgrep -x mfds-agent >/dev/null; then
        echo "mfds-agent: RUNNING (PID $(pgrep -x mfds-agent))"
    else
        echo "mfds-agent: STOPPED"
    fi
    if pgrep -x mfds-ui >/dev/null; then
        echo "mfds-ui: RUNNING (PID $(pgrep -x mfds-ui))"
    else
        echo "mfds-ui: STOPPED"
    fi
}

case "$1" in
    start)   start ;;
    stop)    stop ;;
    restart) stop; start ;;
    status)  status ;;
    *)       echo "Usage: $0 {start|stop|restart|status}"; exit 1 ;;
esac
exit 0
INIT_EOF
    chmod +x /etc/init.d/mfds-kiosk
    ln -snf /etc/init.d/mfds-kiosk /etc/rc5.d/S99mfds-kiosk 2>/dev/null || true
    /etc/init.d/mfds-kiosk restart
fi
REMOTE_START_EOF
elif [ "$MODE" = "--vnc" ]; then
    echo "[INFO] Starting mfds-agent and mfds-ui in VNC mode (1920x1080 @ :5900)..."
    ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" "REMOTE_DIR='$REMOTE_DIR' sh -s" <<'REMOTE_VNC_EOF'
set -e
mkdir -p /data/mfds /var/lib/mfds /run/mfds
if [ ! -f /var/lib/mfds/data.json ] && [ -f "$REMOTE_DIR/data_sample.json" ]; then
    tmp_file="/var/lib/mfds/data.json.tmp.$$"
    cp "$REMOTE_DIR/data_sample.json" "$tmp_file"
    chmod 0664 "$tmp_file"
    chown mfds-agent:mfds "$tmp_file" 2>/dev/null || true
    sync
    mv -f "$tmp_file" /var/lib/mfds/data.json
fi

if command -v systemctl >/dev/null 2>&1 && [ -d /run/systemd/system ]; then
    systemctl daemon-reload 2>/dev/null || true
    systemctl stop mfds-ui.service 2>/dev/null || true
    systemctl restart mfds-agent.service 2>/dev/null || true
else
    /etc/init.d/mfds-kiosk stop 2>/dev/null || true
    killall mfds-ui mfds-agent 2>/dev/null || true
    MFDS_DATA_DIR=/var/lib/mfds MFDS_STATE_DIR=/run/mfds \
        nohup /usr/bin/mfds-agent >/tmp/mfds-agent.log 2>&1 &
    sleep 1
fi

killall mfds-ui 2>/dev/null || true
MFDS_DATA_DIR=/var/lib/mfds MFDS_STATE_DIR=/run/mfds \
    nohup /usr/bin/mfds-ui -platform vnc:size=1920x1080:port=5900 >/tmp/mfds-ui.log 2>&1 &
sleep 1
REMOTE_VNC_EOF
else
    echo "[ERROR] Unknown mode: $MODE (expected --service, --eglfs, or --vnc)" >&2
    exit 1
fi

# 5. Status verification
echo "=========================================================="
if [ "$MODE" = "--eglfs" ] || [ "$MODE" = "--service" ]; then
    ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" \
        "if command -v systemctl >/dev/null 2>&1 && [ -d /run/systemd/system ]; then \
             systemctl --no-pager -l status mfds-agent.service mfds-ui.service | head -n 30 || true; \
         else \
             /etc/init.d/mfds-kiosk status || true; \
             tail -n 10 /var/log/mfds-agent.log /var/log/mfds-ui.log 2>/dev/null || true; \
         fi"
else
    ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" "head -n 15 /tmp/mfds-ui.log 2>/dev/null || true"
fi

if ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" "pgrep -x mfds-ui >/dev/null && pgrep -x mfds-agent >/dev/null"; then
    echo "[SUCCESS] Both mfds-agent and mfds-ui are RUNNING on $TARGET_IP!"
    if [ "$MODE" = "--vnc" ]; then
        echo ">>> Connect with VNC viewer: $TARGET_IP:5900"
    fi
else
    echo "[WARNING] One or more MFDS processes did not stay running. Check journalctl or /var/log/mfds-*.log."
fi
echo "=========================================================="
