#!/usr/bin/env python3
"""
Analyze and visualize 24-hour MFDS Raspberry Pi 4 soak-test CSV data.
Generates 300-DPI publication-ready PNG charts and a summary report.
"""

import argparse
import csv
import os
import statistics
from datetime import datetime

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.dates as mdates


def linear_slope_per_hour(hours_list, values):
    """Compute ordinary least-squares slope (units per hour)."""
    n = len(hours_list)
    if n < 2:
        return 0.0
    mean_x = sum(hours_list) / n
    mean_y = sum(values) / n
    denom = sum((x - mean_x) ** 2 for x in hours_list)
    if denom == 0:
        return 0.0
    numer = sum((x - mean_x) * (y - mean_y) for x, y in zip(hours_list, values))
    return numer / denom


def estimate_rpi4_power_w(cpu_pct, screen_power):
    """
    Load-based power estimation model for Raspberry Pi 4 Model B (5V rail):
      - Base idle (OS + Wi-Fi + standby): ~2.75 W
      - Dynamic CPU load (0..100% -> 0..3.65 W)
      - Active HDMI display output (screen_power=1 -> +0.35 W)
    Note: Software estimate based on RPi 4B hardware power profile (no onboard INA219).
    """
    base_w = 2.75
    dyn_w = 3.65 * (max(0.0, min(100.0, cpu_pct)) / 100.0)
    hdmi_w = 0.35 if screen_power else 0.0
    return base_w + dyn_w + hdmi_w


def load_csv(csv_path):
    rows = []
    with open(csv_path, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        for r in reader:
            rows.append({
                "ts": datetime.fromisoformat(r["timestamp"]),
                "uptime_s": int(r["uptime_s"]),
                "soc_temp_c": float(r["soc_temp_c"]),
                "cpu_pct": float(r["cpu_pct"]),
                "cpu_freq_mhz": int(r["cpu_freq_mhz"]),
                "load_1m": float(r["load_1m"]),
                "mem_avail_mb": float(r["mem_avail_mb"]),
                "mem_used_mb": float(r["mem_used_mb"]),
                "ui_rss_kb": int(r["ui_rss_kb"]),
                "ui_fds": int(r["ui_fds"]),
                "ui_restarts": int(r["ui_restarts"]),
                "agent_rss_kb": int(r["agent_rss_kb"]),
                "agent_fds": int(r["agent_fds"]),
                "agent_restarts": int(r["agent_restarts"]),
                "screen_power": int(r["screen_power"]),
                "button_count": int(r["button_count"]),
                "throttled_hex": r["throttled_hex"],
                "tmpfs_used_kb": int(r["tmpfs_used_kb"]),
            })
    return rows


def setup_style():
    plt.rcParams.update({
        "figure.facecolor": "white",
        "axes.facecolor": "#fafafa",
        "axes.grid": True,
        "grid.alpha": 0.35,
        "grid.linestyle": "--",
        "font.size": 10,
        "axes.titlesize": 11.5,
        "axes.titleweight": "bold",
        "axes.labelsize": 10,
    })


def format_time_axis(ax):
    ax.xaxis.set_major_formatter(mdates.DateFormatter("%H:%M"))
    ax.xaxis.set_major_locator(mdates.AutoDateLocator(minticks=6, maxticks=12))


def main():
    parser = argparse.ArgumentParser(description="Plot 24h MFDS soak-test telemetry.")
    parser.add_argument("csv_file", help="Path to mfds_soak_24h.csv")
    parser.add_argument("--out-dir", default="soak_report", help="Output directory for charts & summary")
    args = parser.parse_args()

    rows = load_csv(args.csv_file)
    if len(rows) < 2:
        raise SystemExit(f"Not enough samples in {args.csv_file} (found {len(rows)}).")

    os.makedirs(args.out_dir, exist_ok=True)
    setup_style()

    t0 = rows[0]["ts"]
    times = [r["ts"] for r in rows]
    hours = [(r["ts"] - t0).total_seconds() / 3600.0 for r in rows]

    temps = [r["soc_temp_c"] for r in rows]
    cpus = [r["cpu_pct"] for r in rows]
    freqs = [r["cpu_freq_mhz"] for r in rows]
    est_watts = [estimate_rpi4_power_w(r["cpu_pct"], r["screen_power"]) for r in rows]

    # Trapezoidal integration for total Wh & active runtime (skip offline gaps > 5 min)
    total_wh = 0.0
    active_h = 0.0
    for idx in range(1, len(rows)):
        dt_h = (rows[idx]["ts"] - rows[idx - 1]["ts"]).total_seconds() / 3600.0
        if 0 < dt_h <= (5.0 / 60.0):
            active_h += dt_h
            total_wh += 0.5 * (est_watts[idx] + est_watts[idx - 1]) * dt_h
    duration_h = active_h if active_h > 0 else hours[-1]

    ui_rss_mb = [r["ui_rss_kb"] / 1024.0 for r in rows]
    agent_rss_mb = [r["agent_rss_kb"] / 1024.0 for r in rows]
    mem_avail = [r["mem_avail_mb"] for r in rows]
    mem_used = [r["mem_used_mb"] for r in rows]

    ui_rss_slope_kb_h = linear_slope_per_hour(hours, [r["ui_rss_kb"] for r in rows])
    agent_rss_slope_kb_h = linear_slope_per_hour(hours, [r["agent_rss_kb"] for r in rows])

    # --- Chart 1: Thermal, CPU & Estimated Power ---
    fig, axes = plt.subplots(3, 1, figsize=(11, 9), sharex=True)
    fig.suptitle(f"MFDS Raspberry Pi 4 — {duration_h:.1f}h Thermal, CPU & Power Profile", fontsize=13, fontweight="bold")

    ax = axes[0]
    ax.plot(times, temps, color="#d62728", linewidth=1.3, label=f"SoC Temp (avg {statistics.mean(temps):.1f}°C, max {max(temps):.1f}°C)")
    ax.axhline(80.0, color="#ff7f0e", linestyle=":", linewidth=1.2, label="Thermal Throttle Limit (80°C)")
    ax.set_ylabel("Temp (°C)")
    ax.set_title("BCM2711 SoC Temperature")
    ax.legend(loc="upper right", fontsize=9)

    ax = axes[1]
    ax.plot(times, cpus, color="#1f77b4", linewidth=1.1, label=f"CPU Usage (avg {statistics.mean(cpus):.1f}%)")
    ax2 = ax.twinx()
    ax2.plot(times, freqs, color="#2ca02c", alpha=0.55, linewidth=1.0, label="CPU Freq (MHz)")
    ax2.set_ylabel("Freq (MHz)", color="#2ca02c")
    ax.set_ylabel("CPU (%)")
    ax.set_title("CPU Utilization & Clock Frequency")
    ax.legend(loc="upper left", fontsize=9)

    ax = axes[2]
    ax.plot(times, est_watts, color="#9467bd", linewidth=1.2,
            label=f"Estimated Power (avg {statistics.mean(est_watts):.2f} W, total {total_wh:.1f} Wh)")
    ax.set_ylabel("Power (W)")
    ax.set_xlabel("Time")
    ax.set_title("Estimated Board Power (RPi 4B Load Model — No Onboard Current Sensor)")
    ax.legend(loc="upper right", fontsize=9)
    format_time_axis(ax)

    plt.tight_layout()
    fig.savefig(os.path.join(args.out_dir, "01_thermal_cpu_power.png"), dpi=300)
    plt.close(fig)

    # --- Chart 2: Memory Leak Analysis ---
    fig, axes = plt.subplots(2, 1, figsize=(11, 7), sharex=True)
    fig.suptitle(f"MFDS Memory Leak & Stability Verification ({duration_h:.1f}h)", fontsize=13, fontweight="bold")

    ax = axes[0]
    ax.plot(times, ui_rss_mb, color="#1f77b4", linewidth=1.4,
            label=f"mfds-ui VmRSS (avg {statistics.mean(ui_rss_mb):.1f} MB, slope {ui_rss_slope_kb_h:+.1f} KB/h)")
    ax.plot(times, agent_rss_mb, color="#2ca02c", linewidth=1.4,
            label=f"mfds-agent VmRSS (avg {statistics.mean(agent_rss_mb):.1f} MB, slope {agent_rss_slope_kb_h:+.1f} KB/h)")
    ax.set_ylabel("Process RSS (MB)")
    ax.set_title("Process Resident Set Size (VmRSS) — Leak Detection")
    ax.legend(loc="upper right", fontsize=9)

    ax = axes[1]
    ax.plot(times, mem_avail, color="#17becf", linewidth=1.3, label=f"System MemAvailable (min {min(mem_avail):.1f} MB)")
    ax.plot(times, mem_used, color="#e377c2", linewidth=1.3, label=f"System MemUsed (max {max(mem_used):.1f} MB)")
    ax.set_ylabel("RAM (MB)")
    ax.set_xlabel("Time")
    ax.set_title("System-Wide RAM Usage")
    ax.legend(loc="upper right", fontsize=9)
    format_time_axis(ax)

    plt.tight_layout()
    fig.savefig(os.path.join(args.out_dir, "02_memory_leak_analysis.png"), dpi=300)
    plt.close(fig)

    # --- Chart 3: File Descriptors, Restarts & Button Events ---
    fig, axes = plt.subplots(2, 1, figsize=(11, 6.5), sharex=True)
    fig.suptitle(f"MFDS Resource Descriptors & Service Uptime ({duration_h:.1f}h)", fontsize=13, fontweight="bold")

    ax = axes[0]
    ax.plot(times, [r["ui_fds"] for r in rows], color="#1f77b4", linewidth=1.3, label="mfds-ui Open FDs")
    ax.plot(times, [r["agent_fds"] for r in rows], color="#ff7f0e", linewidth=1.3, label="mfds-agent Open FDs")
    ax.set_ylabel("Open FDs")
    ax.set_title("Open File Descriptors (Inotify / Qt / Socket Leak Check)")
    ax.legend(loc="upper right", fontsize=9)

    ax = axes[1]
    ax.step(times, [r["ui_restarts"] for r in rows], where="post", color="#d62728", linewidth=1.4, label="mfds-ui Restarts")
    ax.step(times, [r["agent_restarts"] for r in rows], where="post", color="#9467bd", linewidth=1.4, label="mfds-agent Restarts")
    ax2 = ax.twinx()
    ax2.step(times, [r["button_count"] for r in rows], where="post", color="#2ca02c", alpha=0.65, linewidth=1.2, label="GPIO 17 Button Count")
    ax2.set_ylabel("Button Count", color="#2ca02c")
    ax.set_ylabel("Service Restarts")
    ax.set_xlabel("Time")
    ax.set_title("Service Crash/Restart Count & Physical Button Events")
    ax.legend(loc="upper left", fontsize=9)
    format_time_axis(ax)

    plt.tight_layout()
    fig.savefig(os.path.join(args.out_dir, "03_resources_stability.png"), dpi=300)
    plt.close(fig)

    # --- Summary Report ---
    throttled_vals = sorted(set(r["throttled_hex"] for r in rows))
    summary = "\n".join([
        "==============================================================",
        " MFDS 24-HOUR SOAK TEST SUMMARY",
        "==============================================================",
        f"Samples         : {len(rows)} ({duration_h:.2f} hours)",
        f"Start -> End    : {rows[0]['ts']} -> {rows[-1]['ts']}",
        f"SoC Temp (°C)   : min={min(temps):.1f} | avg={statistics.mean(temps):.1f} | max={max(temps):.1f}",
        f"CPU Usage (%)   : min={min(cpus):.1f} | avg={statistics.mean(cpus):.1f} | max={max(cpus):.1f}",
        f"Est. Power (W)  : avg={statistics.mean(est_watts):.2f} W | total={total_wh:.2f} Wh (Load Model)",
        f"mfds-ui RSS     : min={min(ui_rss_mb):.1f} | avg={statistics.mean(ui_rss_mb):.1f} | max={max(ui_rss_mb):.1f} MB (slope {ui_rss_slope_kb_h:+.2f} KB/h)",
        f"mfds-agent RSS  : min={min(agent_rss_mb):.1f} | avg={statistics.mean(agent_rss_mb):.1f} | max={max(agent_rss_mb):.1f} MB (slope {agent_rss_slope_kb_h:+.2f} KB/h)",
        f"Open FDs        : mfds-ui={min(r['ui_fds'] for r in rows)}..{max(r['ui_fds'] for r in rows)} | mfds-agent={min(r['agent_fds'] for r in rows)}..{max(r['agent_fds'] for r in rows)}",
        f"Service Restarts: mfds-ui={rows[-1]['ui_restarts']} | mfds-agent={rows[-1]['agent_restarts']}",
        f"Throttled Flags : {', '.join(throttled_vals)}",
        f"Button Presses  : {rows[-1]['button_count'] - rows[0]['button_count']} during test",
        "==============================================================",
    ])
    print(summary)
    with open(os.path.join(args.out_dir, "summary.txt"), "w", encoding="utf-8") as f:
        f.write(summary + "\n")


if __name__ == "__main__":
    main()
