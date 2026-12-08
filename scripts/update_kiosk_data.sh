#!/bin/bash
# ==============================================================================
# Script: update_kiosk_data.sh
# Purpose: Push a schema-validated, atomic JSON payload update to Pi 4 kiosk.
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
SAMPLE_JSON="$PROJECT_ROOT/docs/data_sample.json"
SCHEMA_JSON="$PROJECT_ROOT/docs/data_schema.json"
TEMP_JSON="$(mktemp /tmp/mfds_live_update.XXXXXX.json)"
REMOTE_TMP="/var/lib/mfds/data.json.tmp.$$"
REMOTE_TMP_ACTIVE=0

cleanup() {
    rm -f "$TEMP_JSON"
    if [ "$REMOTE_TMP_ACTIVE" -eq 1 ]; then
        {
            printf "REMOTE_TMP='%s'\n" "$REMOTE_TMP"
            cat <<'CLEANUP_EOF'
rm -f "$REMOTE_TMP"
CLEANUP_EOF
        } | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s' >/dev/null 2>&1 || true
    fi
}
trap cleanup EXIT

CURRENT_TIME="$(date '+%H:%M:%S')"
CURRENT_DATE="$(date '+%Y-%m-%d')"

# 1. Fetch current data or fall back to local schema-compliant sample
if ! scp -q -o BatchMode=yes -o ConnectTimeout=15 \
    "$TARGET_USER@$TARGET_IP:/var/lib/mfds/data.json" "$TEMP_JSON" 2>/dev/null; then
    echo "[WARNING] Could not fetch remote /var/lib/mfds/data.json; falling back to docs/data_sample.json." >&2
    cp "$SAMPLE_JSON" "$TEMP_JSON"
fi

# 2. Update & strictly validate payload against docs/data_schema.json BEFORE scp
python3 - "$TEMP_JSON" "$SAMPLE_JSON" "$SCHEMA_JSON" \
    "$CUSTOM_NOTICE_TITLE" "$CUSTOM_NOTICE_CONTENT" "$CURRENT_TIME" "$CURRENT_DATE" <<'EOF'
import json
import os
import re
import sys

json_file, sample_file, schema_file, title, content, time_str, date_str = sys.argv[1:8]
MAX_JSON_BYTES = 1048576
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
TIME_SLOT_RE = re.compile(r"^([01][0-9]|2[0-3]):[0-5][0-9] - ([01][0-9]|2[0-3]):[0-5][0-9]$")


def load_valid_base(path: str) -> dict:
    if not os.path.isfile(path) or os.path.getsize(path) == 0:
        raise ValueError(f"Missing or empty JSON file: {path}")
    if os.path.getsize(path) > MAX_JSON_BYTES:
        raise ValueError(f"JSON file exceeds {MAX_JSON_BYTES} bytes: {path}")
    with open(path, "r", encoding="utf-8") as f:
        obj = json.load(f)
    if not isinstance(obj, dict):
        raise ValueError(f"Root JSON value is not an object in {path}")
    for req in ("version", "system", "notices", "schedules", "news_ticker"):
        if req not in obj:
            raise ValueError(f"Missing required key {req!r} in {path}")
    return obj


def validate_strict(payload: dict, schema: dict) -> None:
    if not isinstance(payload, dict):
        raise ValueError("Root payload must be a JSON object")
    for req in schema.get("required", []):
        if req not in payload:
            raise ValueError(f"Missing required top-level key: {req}")

    if not isinstance(payload["version"], str) or not payload["version"]:
        raise ValueError("version must be a non-empty string")

    system = payload["system"]
    if not isinstance(system, dict):
        raise ValueError("system must be an object")
    for key in ("device_name", "location", "banner_title"):
        if not isinstance(system.get(key), str):
            raise ValueError(f"system.{key} must be a string")

    allowed_priorities = set(
        schema["properties"]["notices"]["items"]["properties"]["priority"]["enum"]
    )
    if not isinstance(payload["notices"], list):
        raise ValueError("notices must be an array")
    for idx, notice in enumerate(payload["notices"]):
        if not isinstance(notice, dict):
            raise ValueError(f"notices[{idx}] must be an object")
        nid = notice.get("id")
        if not isinstance(nid, int) or isinstance(nid, bool):
            raise ValueError(f"notices[{idx}].id must be an integer")
        for key in ("title", "content"):
            if not isinstance(notice.get(key), str):
                raise ValueError(f"notices[{idx}].{key} must be a string")
        if notice.get("priority") not in allowed_priorities:
            raise ValueError(f"notices[{idx}].priority invalid: {notice.get('priority')!r}")
        date_val = notice.get("date")
        if not isinstance(date_val, str) or not DATE_RE.match(date_val):
            raise ValueError(f"notices[{idx}].date invalid: {date_val!r}")
        if not isinstance(notice.get("active"), bool):
            raise ValueError(f"notices[{idx}].active must be a boolean")

    if not isinstance(payload["schedules"], list):
        raise ValueError("schedules must be an array")
    for idx, sched in enumerate(payload["schedules"]):
        if not isinstance(sched, dict):
            raise ValueError(f"schedules[{idx}] must be an object")
        sid = sched.get("id")
        if not isinstance(sid, int) or isinstance(sid, bool):
            raise ValueError(f"schedules[{idx}].id must be an integer")
        ts = sched.get("time_slot")
        if not isinstance(ts, str) or not TIME_SLOT_RE.match(ts):
            raise ValueError(f"schedules[{idx}].time_slot invalid: {ts!r}")
        for key in ("event_name", "room", "host"):
            if not isinstance(sched.get(key), str):
                raise ValueError(f"schedules[{idx}].{key} must be a string")

    if not isinstance(payload["news_ticker"], list) or not all(
        isinstance(item, str) for item in payload["news_ticker"]
    ):
        raise ValueError("news_ticker must be an array of strings")

    try:
        import jsonschema  # type: ignore
        jsonschema.validate(instance=payload, schema=schema)
    except ImportError:
        pass


with open(schema_file, "r", encoding="utf-8") as f:
    schema = json.load(f)

try:
    data = load_valid_base(json_file)
except Exception as exc:
    print(
        f"[WARNING] Failed to parse fetched data.json ({exc}); falling back to {sample_file}.",
        file=sys.stderr,
    )
    data = load_valid_base(sample_file)

notices = [n for n in data.get("notices", []) if isinstance(n, dict)]
existing_ids = [
    n["id"]
    for n in notices
    if isinstance(n.get("id"), int) and not isinstance(n.get("id"), bool)
]
next_id = max(existing_ids, default=0) + 1

new_notice = {
    "id": next_id,
    "title": title,
    "content": content,
    "priority": "update",
    "date": date_str,
    "active": True,
}
data["notices"] = [new_notice] + notices[:4]

ticker = [t for t in data.get("news_ticker", []) if isinstance(t, str)]
ticker_live = f"● LIVE UPDATE [{time_str}]: ĐỒNG BỘ DỮ LIỆU THÀNH CÔNG QUA INOTIFY ATOMIC IPC"
data["news_ticker"] = [ticker_live] + ticker[:4]

# Keep data.json strictly as CMS content (runtime weather/telemetry live in /run/mfds/state.json)
data.pop("weather", None)
data.pop("telemetry", None)

validate_strict(data, schema)
encoded = json.dumps(data, ensure_ascii=False, indent=2).encode("utf-8")
if len(encoded) > MAX_JSON_BYTES:
    raise ValueError(f"Serialized payload exceeds {MAX_JSON_BYTES} bytes ({len(encoded)} bytes)")

with open(json_file, "wb") as f:
    f.write(encoded)
    f.write(b"\n")
EOF

# 3. Transfer & commit atomically with fsync + dir sync + 0640 mfds-agent:mfds
REMOTE_TMP_ACTIVE=1
scp -q -o BatchMode=yes -o ConnectTimeout=15 "$TEMP_JSON" "$TARGET_USER@$TARGET_IP:$REMOTE_TMP"
{
    printf "REMOTE_TMP='%s'\n" "$REMOTE_TMP"
    cat <<'REMOTE_COMMIT_EOF'
set -eu
trap 'rm -f "$REMOTE_TMP"' EXIT
chmod 0640 "$REMOTE_TMP"
chown mfds-agent:mfds "$REMOTE_TMP" 2>/dev/null || true

TARGET_FILE="/var/lib/mfds/data.json"
if command -v python3 >/dev/null 2>&1; then
    python3 - "$REMOTE_TMP" "$TARGET_FILE" <<'PY_COMMIT'
import os
import sys

tmp_path, dst_path = sys.argv[1], sys.argv[2]
real_dst = os.path.realpath(dst_path)
dst_dir = os.path.dirname(real_dst)

fd = os.open(tmp_path, os.O_RDONLY)
try:
    os.fsync(fd)
finally:
    os.close(fd)

os.replace(tmp_path, real_dst)

dir_fd = os.open(dst_dir, os.O_RDONLY)
try:
    os.fsync(dir_fd)
finally:
    os.close(dir_fd)
PY_COMMIT
else
    sync "$REMOTE_TMP" 2>/dev/null || sync
    mv -f "$REMOTE_TMP" "$TARGET_FILE"
    DATA_DIR="$(readlink -f /var/lib/mfds 2>/dev/null || echo /var/lib/mfds)"
    sync "$DATA_DIR" 2>/dev/null || sync
fi
REMOTE_COMMIT_EOF
} | ssh -o BatchMode=yes -o ConnectTimeout=15 "$TARGET_USER@$TARGET_IP" 'sh -s'
REMOTE_TMP_ACTIVE=0

echo "=========================================================="
echo "[SUCCESS] Real-time data pushed at $CURRENT_TIME!"
echo "=========================================================="
