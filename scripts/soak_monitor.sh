#!/bin/sh
# ==============================================================================
# Script: soak_monitor.sh
# Purpose: Lightweight 24-hour soak-test telemetry collector for MFDS on Pi 4.
#          Pure POSIX sh + BusyBox/procfs/sysfs (near-zero CPU overhead).
# Usage:
#   INTERVAL_SEC=30 DURATION_HOURS=24 OUT_CSV=/data/mfds_soak_24h.csv ./soak_monitor.sh
# ==============================================================================

set -u

INTERVAL_SEC="${INTERVAL_SEC:-30}"
DURATION_HOURS="${DURATION_HOURS:-24}"
OUT_CSV="${OUT_CSV:-/data/mfds_soak_24h.csv}"

TOTAL_LOOPS=$(( (DURATION_HOURS * 3600) / INTERVAL_SEC ))
SYSFS_MFDS="/sys/devices/platform/mfds_ctrl"
THERMAL_FALLBACK="/sys/class/thermal/thermal_zone0/temp"
THROTTLED_SYSFS=""
for p in /sys/class/hwmon/hwmon*/in0_lcrit_alarm; do
    if [ -r "$p" ]; then
        THROTTLED_SYSFS="$p"
        break
    fi
done
CPUFREQ_SYSFS="/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"

STOP_REQ=0
trap 'STOP_REQ=1' INT TERM

mkdir -p "$(dirname "$OUT_CSV")"

if [ ! -f "$OUT_CSV" ]; then
    echo "timestamp,uptime_s,soc_temp_c,cpu_pct,cpu_freq_mhz,load_1m,mem_avail_mb,mem_used_mb,ui_rss_kb,ui_fds,ui_restarts,agent_rss_kb,agent_fds,agent_restarts,screen_power,button_count,throttled_hex,tmpfs_used_kb" > "$OUT_CSV"
fi

read_cpu_stat() {
    cpu_line="$(awk '/^cpu / {
        idle = $5 + $6;
        total = $2 + $3 + $4 + $5 + $6 + $7 + $8 + $9;
        print total, idle;
        exit;
    }' /proc/stat)"
    CPU_TOTAL="${cpu_line%% *}"
    CPU_IDLE="${cpu_line##* }"
    [ -n "$CPU_TOTAL" ] || CPU_TOTAL=0
    [ -n "$CPU_IDLE" ] || CPU_IDLE=0
}

read_soc_temp_c() {
    raw=""
    if [ -r "$SYSFS_MFDS/temp_mc" ]; then
        raw="$(cat "$SYSFS_MFDS/temp_mc" 2>/dev/null || true)"
    elif [ -r "$THERMAL_FALLBACK" ]; then
        raw="$(cat "$THERMAL_FALLBACK" 2>/dev/null || true)"
    fi
    if [ -n "$raw" ]; then
        awk -v t="$raw" 'BEGIN { printf "%.1f", t / 1000.0 }'
    else
        echo "0.0"
    fi
}

read_proc_metrics() {
    proc_name="$1"
    pid="$(pidof "$proc_name" 2>/dev/null | awk '{print $1}')"
    if [ -n "$pid" ] && [ -r "/proc/$pid/status" ]; then
        PROC_RSS="$(awk '/^VmRSS:/ {print $2; exit}' "/proc/$pid/status" 2>/dev/null || echo 0)"
        [ -n "$PROC_RSS" ] || PROC_RSS=0
        PROC_FDS="$(find "/proc/$pid/fd" -mindepth 1 -maxdepth 1 2>/dev/null | wc -l | awk '{print $1}')"
        [ -n "$PROC_FDS" ] || PROC_FDS=0
    else
        PROC_RSS=0
        PROC_FDS=0
    fi
}

read_restarts() {
    unit="$1"
    if command -v systemctl >/dev/null 2>&1; then
        systemctl show -p NRestarts --value "$unit" 2>/dev/null || echo 0
    else
        echo 0
    fi
}

# Initial CPU baseline for delta calculation
read_cpu_stat
PREV_TOTAL="$CPU_TOTAL"
PREV_IDLE="$CPU_IDLE"

echo "[mfds-soak] Started: duration=${DURATION_HOURS}h, interval=${INTERVAL_SEC}s, loops=${TOTAL_LOOPS}, out=${OUT_CSV}"

i=1
while [ "$i" -le "$TOTAL_LOOPS" ] && [ "$STOP_REQ" -eq 0 ]; do
    sleep "$INTERVAL_SEC"
    [ "$STOP_REQ" -eq 0 ] || break

    TS="$(date +%Y-%m-%dT%H:%M:%S)"
    UPTIME_S="$(awk '{printf "%d", $1}' /proc/uptime 2>/dev/null || echo 0)"
    SOC_TEMP="$(read_soc_temp_c)"

    # CPU % delta over the interval
    read_cpu_stat
    CUR_TOTAL="$CPU_TOTAL"
    CUR_IDLE="$CPU_IDLE"
    CPU_PCT="$(awk -v ct="$CUR_TOTAL" -v pt="$PREV_TOTAL" -v ci="$CUR_IDLE" -v pi="$PREV_IDLE" '
        BEGIN {
            dt = ct - pt;
            di = ci - pi;
            if (dt > 0) printf "%.1f", ((dt - di) * 100.0) / dt;
            else printf "0.0";
        }')"
    PREV_TOTAL="$CUR_TOTAL"
    PREV_IDLE="$CUR_IDLE"

    if [ -r "$CPUFREQ_SYSFS" ]; then
        CPU_FREQ_MHZ="$(awk '{printf "%d", $1 / 1000}' "$CPUFREQ_SYSFS" 2>/dev/null || echo 0)"
    else
        CPU_FREQ_MHZ=0
    fi

    LOAD_1M="$(awk '{print $1}' /proc/loadavg 2>/dev/null || echo 0.00)"

    MEM_PAIR="$(awk '
        /^MemTotal:/     { total = $2 }
        /^MemAvailable:/ { avail = $2 }
        END {
            used = total - avail;
            printf "%.1f %.1f", avail / 1024.0, used / 1024.0;
        }' /proc/meminfo)"
    MEM_AVAIL_MB="${MEM_PAIR%% *}"
    MEM_USED_MB="${MEM_PAIR##* }"
    [ -n "$MEM_AVAIL_MB" ] || MEM_AVAIL_MB="0.0"
    [ -n "$MEM_USED_MB" ] || MEM_USED_MB="0.0"

    read_proc_metrics "mfds-ui"
    UI_RSS_KB="$PROC_RSS"
    UI_FDS="$PROC_FDS"
    UI_RESTARTS="$(read_restarts "mfds-ui.service")"

    read_proc_metrics "mfds-agent"
    AGENT_RSS_KB="$PROC_RSS"
    AGENT_FDS="$PROC_FDS"
    AGENT_RESTARTS="$(read_restarts "mfds-agent.service")"

    SCREEN_POWER="$(cat "$SYSFS_MFDS/screen_power" 2>/dev/null || echo 1)"
    BUTTON_COUNT="$(cat "$SYSFS_MFDS/button_count" 2>/dev/null || echo 0)"

    if [ -n "$THROTTLED_SYSFS" ] && [ -r "$THROTTLED_SYSFS" ]; then
        THROTTLED_HEX="$(cat "$THROTTLED_SYSFS" 2>/dev/null || echo 0)"
    else
        THROTTLED_HEX="0"
    fi

    TMPFS_USED_KB="$(df -k /run/mfds 2>/dev/null | awk 'NR==2 {print $3}' || echo 0)"
    [ -n "$TMPFS_USED_KB" ] || TMPFS_USED_KB=0

    echo "${TS},${UPTIME_S},${SOC_TEMP},${CPU_PCT},${CPU_FREQ_MHZ},${LOAD_1M},${MEM_AVAIL_MB},${MEM_USED_MB},${UI_RSS_KB},${UI_FDS},${UI_RESTARTS},${AGENT_RSS_KB},${AGENT_FDS},${AGENT_RESTARTS},${SCREEN_POWER},${BUTTON_COUNT},${THROTTLED_HEX},${TMPFS_USED_KB}" >> "$OUT_CSV"

    i=$((i + 1))
done

echo "[mfds-soak] Finished cleanly at $(date +%Y-%m-%dT%H:%M:%S)."
