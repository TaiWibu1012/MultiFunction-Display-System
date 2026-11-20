#!/bin/bash
# ==============================================================================
# Script: update_kiosk_data.sh
# Purpose: Push a real-time atomic JSON payload update to Raspberry Pi 4 kiosk.
# Usage:
#   ./scripts/update_kiosk_data.sh <TARGET_IP> [TITLE] [CONTENT]
#   TARGET_IP=192.168.1.50 ./scripts/update_kiosk_data.sh
# ==============================================================================

set -euo pipefail

TARGET_IP="${1:-${TARGET_IP:-}}"
TARGET_USER="${TARGET_USER:-root}"
CUSTOM_NOTICE_TITLE="${2:-CẬP NHẬT TRẠNG THÁI THỜI GIAN THỰC}"
CUSTOM_NOTICE_CONTENT="${3:-Đã nhận tín hiệu đồng bộ qua IPC Inotify lúc $(date '+%H:%M:%S'). Hệ thống phản hồi tức thì mà không cần khởi động lại.}"

if [ -z "$TARGET_IP" ]; then
    echo "[ERROR] Target IP address is required." >&2
    echo "Usage: $0 <TARGET_IP> [NOTICE_TITLE] [NOTICE_CONTENT]" >&2
    echo "   or: TARGET_IP=<ip> $0" >&2
    exit 1
fi

echo "=========================================================="
echo " Pushing Real-Time Atomic Data Update to Pi 4 ($TARGET_IP) "
echo "=========================================================="

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
TEMP_JSON="$(mktemp /tmp/mfds_live_update.XXXXXX.json)"
trap 'rm -f "$TEMP_JSON"' EXIT

CURRENT_TIME="$(date '+%H:%M:%S')"
CURRENT_DATE="$(date '+%Y-%m-%d')"

# 1. Fetch current data or fall back to local schema-compliant sample
scp -q -o ConnectTimeout=5 "$TARGET_USER@$TARGET_IP:/var/lib/mfds/data.json" "$TEMP_JSON" 2>/dev/null || \
    cp "$PROJECT_ROOT/docs/data_sample.json" "$TEMP_JSON"

# 2. Modify payload locally using python3
python3 - "$TEMP_JSON" "$CUSTOM_NOTICE_TITLE" "$CUSTOM_NOTICE_CONTENT" "$CURRENT_TIME" "$CURRENT_DATE" <<'EOF'
import json
import sys

json_file, title, content, time_str, date_str = sys.argv[1:6]

try:
    with open(json_file, "r", encoding="utf-8") as f:
        data = json.load(f)
except Exception:
    data = {}

notices = data.get("notices", [])
new_notice = {
    "id": 99,
    "title": title,
    "content": content,
    "priority": "update",
    "date": date_str,
    "active": True,
}
data["notices"] = [new_notice] + notices[:2]

ticker = data.get("news_ticker", [])
ticker_live = f"● LIVE UPDATE [{time_str}]: ĐỒNG BỘ DỮ LIỆU THÀNH CÔNG QUA INOTIFY ATOMIC IPC"
data["news_ticker"] = [ticker_live] + ticker[:2]

# Keep data.json strictly as CMS content (runtime weather/telemetry live in /run/mfds/state.json)
data.pop("weather", None)
data.pop("telemetry", None)

with open(json_file, "w", encoding="utf-8") as f:
    json.dump(data, f, ensure_ascii=False, indent=2)
EOF

# 3. Transfer atomically to target with PID-scoped temp file & mfds-agent permissions
REMOTE_TMP="/var/lib/mfds/data.json.tmp.$$"
scp -q "$TEMP_JSON" "$TARGET_USER@$TARGET_IP:$REMOTE_TMP"
ssh -o BatchMode=yes "$TARGET_USER@$TARGET_IP" \
    "chmod 0664 '$REMOTE_TMP' && \
     (chown mfds-agent:mfds '$REMOTE_TMP' 2>/dev/null || true) && \
     sync && mv -f '$REMOTE_TMP' /var/lib/mfds/data.json"

echo "=========================================================="
echo "[SUCCESS] Real-time data pushed at $CURRENT_TIME!"
echo "=========================================================="
