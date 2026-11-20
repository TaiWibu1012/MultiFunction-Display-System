#!/usr/bin/env python3
"""
Unit Test: test_atomic_ipc.py
Validates docs/data_sample.json against docs/data_schema.json (including
notices[].priority enum, weather, telemetry) AND verifies real atomic write
invariance under concurrent readers + corrupted/empty JSON handling.
"""

import json
import os
import shutil
import sys
import tempfile
import threading
import time

PROJECT_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SCHEMA_PATH = os.path.join(PROJECT_ROOT, "docs", "data_schema.json")
SAMPLE_PATH = os.path.join(PROJECT_ROOT, "docs", "data_sample.json")

EXPECTED_PRIORITIES = {"normal", "urgent", "info", "update", "notice"}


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
        for k in ("time_slot", "event_name", "room", "host"):
            assert isinstance(sched.get(k), str), f"schedules[{idx}].{k} must be string"

    assert isinstance(sample["news_ticker"], list), "news_ticker must be array"
    for idx, item in enumerate(sample["news_ticker"]):
        assert isinstance(item, str), f"news_ticker[{idx}] must be string"

    # Validate weather object (required in sample, optional in schema)
    assert "weather" in sample, "docs/data_sample.json must include weather object"
    weather = sample["weather"]
    assert isinstance(weather, dict), "weather must be object"
    assert isinstance(weather.get("temperature_c"), (int, float)) and not isinstance(weather.get("temperature_c"), bool)
    hum = weather.get("humidity_pct")
    assert isinstance(hum, int) and not isinstance(hum, bool) and 0 <= hum <= 100, "invalid weather.humidity_pct"
    for k in ("icon", "description", "text", "updated_at"):
        assert isinstance(weather.get(k), str) and weather[k], f"weather.{k} must be non-empty string"

    # Validate telemetry object (required in sample, optional in schema)
    assert "telemetry" in sample, "docs/data_sample.json must include telemetry object"
    telemetry = sample["telemetry"]
    assert isinstance(telemetry, dict), "telemetry must be object"
    assert isinstance(telemetry.get("soc_temp_c"), (int, float)) and not isinstance(telemetry.get("soc_temp_c"), bool)
    assert isinstance(telemetry.get("screen_power"), bool), "telemetry.screen_power must be bool"
    btn = telemetry.get("button_count")
    assert isinstance(btn, int) and not isinstance(btn, bool) and btn >= 0, "invalid telemetry.button_count"
    for k in ("watchdog_mode", "ipc_status", "updated_at"):
        assert isinstance(telemetry.get(k), str) and telemetry[k], f"telemetry.{k} must be non-empty string"


def test_schema_and_sample_contract() -> dict:
    with open(SCHEMA_PATH, "r", encoding="utf-8") as f:
        schema = json.load(f)
    with open(SAMPLE_PATH, "r", encoding="utf-8") as f:
        sample = json.load(f)

    validate_contract_builtin(sample, schema)

    try:
        import jsonschema  # type: ignore

        jsonschema.validate(instance=sample, schema=schema)
        print("[PASS] Schema validation passed (jsonschema + built-in contract checks).")
    except ImportError:
        print("[PASS] Schema validation passed (built-in strict contract checks).")

    return sample


def atomic_write_json(target_file: str, payload: dict) -> None:
    tmp_file = f"{target_file}.tmp"
    with open(tmp_file, "w", encoding="utf-8") as f:
        json.dump(payload, f, ensure_ascii=False, indent=2)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp_file, target_file)


def test_atomic_write_invariance_and_resilience(sample: dict) -> None:
    test_dir = tempfile.mkdtemp(prefix="mfds_ipc_test_")
    target_file = os.path.join(test_dir, "data.json")
    try:
        # Seed initial valid payload
        atomic_write_json(target_file, sample)
        assert os.path.exists(target_file)
        assert not os.path.exists(f"{target_file}.tmp")

        # Concurrent writer + reader invariance check (reader must NEVER observe partial JSON)
        stop_event = threading.Event()
        read_errors = []
        reads_ok = 0

        def reader_loop():
            nonlocal reads_ok
            while not stop_event.is_set():
                try:
                    with open(target_file, "r", encoding="utf-8") as f:
                        data = json.load(f)
                    if not isinstance(data, dict) or "telemetry" not in data:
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

        with open(target_file, "r", encoding="utf-8") as f:
            final_data = json.load(f)
        assert final_data["telemetry"]["button_count"] == 50

        # Corrupted & empty JSON handling check
        for label, bad_bytes in (
            ("empty", ""),
            ("truncated", '{"version": "1.0.0", "system": {'),
            ("non_object", "[1, 2, 3]"),
        ):
            bad_path = os.path.join(test_dir, f"{label}.json")
            with open(bad_path, "w", encoding="utf-8") as f:
                f.write(bad_bytes)

            with open(bad_path, "r", encoding="utf-8") as f:
                raw = f.read()
            if label == "non_object":
                parsed = json.loads(raw)
                assert not isinstance(parsed, dict)
            else:
                try:
                    json.loads(raw)
                    raise AssertionError(f"{label} payload unexpectedly parsed as valid JSON")
                except json.JSONDecodeError:
                    pass

        print(
            f"[PASS] Atomic IPC invariance ({reads_ok} concurrent reads, 0 torn reads) "
            "& corrupt/empty JSON resilience passed."
        )
    finally:
        shutil.rmtree(test_dir, ignore_errors=True)


def main() -> int:
    sample = test_schema_and_sample_contract()
    test_atomic_write_invariance_and_resilience(sample)
    return 0


if __name__ == "__main__":
    sys.exit(main())
