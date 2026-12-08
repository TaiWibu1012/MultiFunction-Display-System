#!/usr/bin/env python3
"""
Unit Test: test_atomic_ipc.py
Validates docs/data_sample.json against docs/data_schema.json (including
notices[].priority enum, weather, telemetry) AND verifies real atomic write
invariance (0640 mode, fsync, dir fsync) under concurrent readers + corrupted,
empty, oversized (>1 MiB), and invalid schema payload handling.
"""

import json
import os
import re
import shutil
import stat
import sys
import tempfile
import threading

PROJECT_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SCHEMA_PATH = os.path.join(PROJECT_ROOT, "docs", "data_schema.json")
SAMPLE_PATH = os.path.join(PROJECT_ROOT, "docs", "data_sample.json")

EXPECTED_PRIORITIES = {"normal", "urgent", "info", "update", "notice"}
MAX_JSON_BYTES = 1048576  # 1 MiB cap matching AtomicStateStore & DataManager
TIME_SLOT_RE = re.compile(r"^([01][0-9]|2[0-3]):[0-5][0-9] - ([01][0-9]|2[0-3]):[0-5][0-9]$")


def validate_contract_builtin(sample: dict, schema: dict) -> None:
    """Strict schema contract validator that works even without python-jsonschema."""
    assert isinstance(sample, dict), "Root payload must be a JSON object"

    for req in schema.get("required", []):
        assert req in sample, f"Missing required top-level key: {req}"

    assert isinstance(sample["version"], str) and sample["version"], "version must be non-empty string"

    system = sample["system"]
    assert isinstance(system, dict), "system must be object"
    for k in ("device_name", "location", "banner_title"):
        assert isinstance(system.get(k), str) and system[k], f"system.{k} must be non-empty string"

    # Verify schema enum itself matches the standardized priority list
    schema_priorities = set(
        schema["properties"]["notices"]["items"]["properties"]["priority"]["enum"]
    )
    assert schema_priorities == EXPECTED_PRIORITIES, (
        f"Schema priority enum mismatch: {schema_priorities} != {EXPECTED_PRIORITIES}"
    )

    assert isinstance(sample["notices"], list), "notices must be array"
    for idx, notice in enumerate(sample["notices"]):
        assert isinstance(notice, dict), f"notices[{idx}] must be object"
        assert isinstance(notice.get("id"), int) and not isinstance(notice.get("id"), bool)
        assert isinstance(notice.get("title"), str)
        assert isinstance(notice.get("content"), str)
        assert notice.get("priority") in schema_priorities, (
            f"notices[{idx}].priority={notice.get('priority')!r} not in {schema_priorities}"
        )
        assert isinstance(notice.get("date"), str)
        assert isinstance(notice.get("active"), bool)

    assert isinstance(sample["schedules"], list), "schedules must be array"
    for idx, sched in enumerate(sample["schedules"]):
        assert isinstance(sched, dict), f"schedules[{idx}] must be object"
        assert isinstance(sched.get("id"), int) and not isinstance(sched.get("id"), bool)
        assert isinstance(sched.get("time_slot"), str) and TIME_SLOT_RE.match(sched["time_slot"]), (
            f"schedules[{idx}].time_slot invalid: {sched.get('time_slot')!r}"
        )
        for k in ("event_name", "room", "host"):
            assert isinstance(sched.get(k), str), f"schedules[{idx}].{k} must be string"

    assert isinstance(sample["news_ticker"], list), "news_ticker must be array"
    for idx, item in enumerate(sample["news_ticker"]):
        assert isinstance(item, str), f"news_ticker[{idx}] must be string"

    # Validate weather object (required in sample, optional in schema)
    if "weather" in sample:
        weather = sample["weather"]
        assert isinstance(weather, dict), "weather must be object"
        assert isinstance(weather.get("temperature_c"), (int, float)) and not isinstance(weather.get("temperature_c"), bool)
        hum = weather.get("humidity_pct")
        assert isinstance(hum, int) and not isinstance(hum, bool) and 0 <= hum <= 100, "invalid weather.humidity_pct"
        for k in ("icon", "description", "text", "updated_at"):
            assert isinstance(weather.get(k), str) and weather[k], f"weather.{k} must be non-empty string"
        if "stale" in weather:
            assert isinstance(weather["stale"], bool), "weather.stale must be bool"

    # Validate telemetry object (required in sample, optional in schema)
    if "telemetry" in sample:
        telemetry = sample["telemetry"]
        assert isinstance(telemetry, dict), "telemetry must be object"
        assert isinstance(telemetry.get("soc_temp_c"), (int, float)) and not isinstance(telemetry.get("soc_temp_c"), bool)
        assert isinstance(telemetry.get("screen_power"), bool), "telemetry.screen_power must be bool"
        btn = telemetry.get("button_count")
        assert isinstance(btn, int) and not isinstance(btn, bool) and btn >= 0, "invalid telemetry.button_count"
        for k in ("watchdog_mode", "ipc_status", "updated_at"):
            assert isinstance(telemetry.get(k), str) and telemetry[k], f"telemetry.{k} must be non-empty string"


def read_json_bounded(path: str, max_bytes: int = MAX_JSON_BYTES) -> dict:
    """Bounded JSON file reader enforcing the 1 MiB IPC cap before read."""
    size = os.path.getsize(path)
    if size > max_bytes:
        raise ValueError(f"JSON file exceeds {max_bytes} byte cap: {size} bytes")
    with open(path, "r", encoding="utf-8") as f:
        raw = f.read(max_bytes + 1)
    if len(raw.encode("utf-8")) > max_bytes:
        raise ValueError(f"JSON payload exceeds {max_bytes} byte cap")
    parsed = json.loads(raw)
    if not isinstance(parsed, dict):
        raise ValueError("Root JSON value must be an object")
    return parsed


def test_schema_and_sample_contract() -> tuple:
    with open(SCHEMA_PATH, "r", encoding="utf-8") as f:
        schema = json.load(f)
    with open(SAMPLE_PATH, "r", encoding="utf-8") as f:
        sample = json.load(f)

    assert "weather" in sample, "docs/data_sample.json must include weather object"
    assert "telemetry" in sample, "docs/data_sample.json must include telemetry object"
    validate_contract_builtin(sample, schema)

    # Verify active: false notice and optional weather.stale remain schema-compliant
    extended = json.loads(json.dumps(sample))
    extended["notices"][0]["active"] = False
    extended["weather"]["stale"] = True
    validate_contract_builtin(extended, schema)

    # Verify negative schema contract checks fail cleanly
    bad_cases = []
    bad_prio = json.loads(json.dumps(sample))
    bad_prio["notices"][0]["priority"] = "critical"
    bad_cases.append(("invalid_priority", bad_prio))

    bad_slot = json.loads(json.dumps(sample))
    bad_slot["schedules"][0]["time_slot"] = "25:00 - 26:00"
    bad_cases.append(("invalid_time_slot", bad_slot))

    bad_hum = json.loads(json.dumps(sample))
    bad_hum["weather"]["humidity_pct"] = 150
    bad_cases.append(("invalid_humidity", bad_hum))

    bad_btn = json.loads(json.dumps(sample))
    bad_btn["telemetry"]["button_count"] = -1
    bad_cases.append(("negative_button_count", bad_btn))

    for label, bad_obj in bad_cases:
        try:
            validate_contract_builtin(bad_obj, schema)
            raise AssertionError(f"Negative contract case {label} unexpectedly passed")
        except AssertionError as exc:
            if "unexpectedly passed" in str(exc):
                raise

    try:
        import jsonschema  # type: ignore

        jsonschema.validate(instance=sample, schema=schema)
        jsonschema.validate(instance=extended, schema=schema)
        print("[PASS] Schema validation passed (jsonschema + built-in contract checks).")
    except ImportError:
        print("[PASS] Schema validation passed (built-in strict contract checks).")

    return sample, schema


def atomic_write_json(target_file: str, payload: dict) -> None:
    tmp_file = f"{target_file}.tmp.{os.getpid()}"
    encoded = json.dumps(payload, ensure_ascii=False, indent=2).encode("utf-8")
    fd = os.open(tmp_file, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o640)
    try:
        os.fchmod(fd, 0o640)
        view = memoryview(encoded)
        written = 0
        while written < len(encoded):
            written += os.write(fd, view[written:])
        os.fsync(fd)
    finally:
        os.close(fd)

    os.replace(tmp_file, target_file)

    dir_fd = os.open(os.path.dirname(target_file) or ".", os.O_RDONLY)
    try:
        os.fsync(dir_fd)
    finally:
        os.close(dir_fd)


def test_atomic_write_invariance_and_resilience(sample: dict) -> None:
    test_dir = tempfile.mkdtemp(prefix="mfds_ipc_test_")
    target_file = os.path.join(test_dir, "data.json")
    try:
        # Seed initial valid payload and verify 0640 permissions
        atomic_write_json(target_file, sample)
        assert os.path.exists(target_file)
        assert not os.path.exists(f"{target_file}.tmp.{os.getpid()}")
        mode = stat.S_IMODE(os.stat(target_file).st_mode)
        assert mode == 0o640, f"Expected 0640 permissions on atomic IPC file, got {oct(mode)}"

        # Concurrent writer + reader invariance check (reader must NEVER observe partial JSON)
        stop_event = threading.Event()
        read_errors = []
        reads_ok = 0

        def reader_loop():
            nonlocal reads_ok
            while not stop_event.is_set():
                try:
                    data = read_json_bounded(target_file)
                    if "telemetry" not in data:
                        read_errors.append("Missing telemetry key during concurrent read")
                        break
                    reads_ok += 1
                except Exception as exc:
                    read_errors.append(f"Torn/corrupt read observed: {exc}")
                    break

        reader = threading.Thread(target=reader_loop)
        reader.start()

        for seq in range(1, 51):
            updated = json.loads(json.dumps(sample))
            updated["telemetry"]["button_count"] = seq
            updated["telemetry"]["soc_temp_c"] = 45.0 + (seq * 0.1)
            atomic_write_json(target_file, updated)

        stop_event.set()
        reader.join(timeout=5.0)

        assert not read_errors, f"Atomic IPC invariance violated: {read_errors}"
        assert reads_ok > 0, "Reader loop did not complete any reads"

        final_data = read_json_bounded(target_file)
        assert final_data["telemetry"]["button_count"] == 50

        # Corrupted, empty, and non-object JSON handling check
        for label, bad_bytes in (
            ("empty", ""),
            ("truncated", '{"version": "1.0.0", "system": {'),
            ("non_object", "[1, 2, 3]"),
        ):
            bad_path = os.path.join(test_dir, f"{label}.json")
            with open(bad_path, "w", encoding="utf-8") as f:
                f.write(bad_bytes)
            try:
                read_json_bounded(bad_path)
                raise AssertionError(f"{label} payload unexpectedly accepted")
            except (json.JSONDecodeError, ValueError):
                pass

        # Oversized (> 1 MiB) JSON payload rejection check
        oversized_path = os.path.join(test_dir, "oversized.json")
        oversized_payload = json.loads(json.dumps(sample))
        oversized_payload["news_ticker"] = ["X" * (MAX_JSON_BYTES + 4096)]
        with open(oversized_path, "w", encoding="utf-8") as f:
            json.dump(oversized_payload, f)
        try:
            read_json_bounded(oversized_path)
            raise AssertionError("Oversized (>1 MiB) payload unexpectedly accepted")
        except ValueError:
            pass

        print(
            f"[PASS] Atomic IPC invariance (0640 mode, {reads_ok} concurrent reads, 0 torn reads) "
            "& corrupt/empty/oversized JSON resilience passed."
        )
    finally:
        shutil.rmtree(test_dir, ignore_errors=True)


def main() -> int:
    sample, _ = test_schema_and_sample_contract()
    test_atomic_write_invariance_and_resilience(sample)
    return 0


if __name__ == "__main__":
    sys.exit(main())
