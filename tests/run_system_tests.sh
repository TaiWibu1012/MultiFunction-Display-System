#!/bin/bash
# ==============================================================================
# Script: tests/run_system_tests.sh
# Purpose: Comprehensive Automated Verification & Integrity Suite for MFDS
# ==============================================================================

set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
SDK_ENV="${SDK_ENV:-/opt/poky/5.0.19-pi4-64/environment-setup-cortexa72-poky-linux}"
DTC_PATH="${DTC_PATH:-/opt/poky/5.0.19-pi4-64/sysroots/x86_64-pokysdk-linux/usr/bin/dtc}"

TOTAL_TESTS=0
PASSED_TESTS=0
FAILED_TESTS=0

COLOR_GREEN="\033[0;32m"
COLOR_RED="\033[0;31m"
COLOR_BLUE="\033[0;34m"
COLOR_RESET="\033[0m"

log_pass() {
    echo -e "${COLOR_GREEN}[PASS]${COLOR_RESET} $1"
    ((PASSED_TESTS++))
}

log_fail() {
    echo -e "${COLOR_RED}[FAIL]${COLOR_RESET} $1"
    ((FAILED_TESTS++))
}

run_test() {
    local test_name="$1"
    shift
    ((TOTAL_TESTS++))
    echo -e "\n---> Running: ${COLOR_BLUE}${test_name}${COLOR_RESET}"
    if "$@"; then
        log_pass "${test_name}"
    else
        log_fail "${test_name}"
    fi
}

echo "======================================================================"
echo "    MULTI-FUNCTION DISPLAY SYSTEM (MFDS) - SYSTEM TEST SUITE"
echo "======================================================================"

# ----------------------------------------------------------------------
# Test 1: Shell Scripts Syntax Verification (bash -n)
# ----------------------------------------------------------------------
test_shell_scripts() {
    local has_err=0
    local found=0
    for script in "$PROJECT_ROOT"/scripts/*.sh; do
        if [ -f "$script" ]; then
            found=1
            if ! bash -n "$script"; then
                echo "Syntax error in $script"
                has_err=1
            fi
        fi
    done
    if [ "$found" -eq 0 ]; then
        echo "No scripts/*.sh found"
        return 1
    fi
    return $has_err
}
run_test "Test 1: Shell Scripts Syntax Verification (bash -n)" test_shell_scripts

# ----------------------------------------------------------------------
# Test 2: Device Tree Overlay Compilation (dtc)
# ----------------------------------------------------------------------
test_device_tree() {
    local dts_file="$PROJECT_ROOT/devicetree/mfds-kiosk-overlay.dts"
    local dtbo_tmp
    dtbo_tmp="$(mktemp /tmp/mfds_test_overlay_XXXXXX.dtbo)"

    if [ ! -f "$dts_file" ]; then
        echo "DTS file not found: $dts_file"
        rm -f "$dtbo_tmp"
        return 1
    fi

    local dtc_bin="dtc"
    if [ -x "$DTC_PATH" ]; then
        dtc_bin="$DTC_PATH"
    fi

    "$dtc_bin" -@ -I dts -O dtb -o "$dtbo_tmp" "$dts_file" 2>&1
    local ret=$?
    rm -f "$dtbo_tmp"
    return $ret
}
run_test "Test 2: Device Tree Overlay Compilation (dtc)" test_device_tree

# ----------------------------------------------------------------------
# Test 3: Kernel Driver Build (mfds_ctrl.ko) & modinfo DT alias
# ----------------------------------------------------------------------
test_driver_build() {
    local driver_dir="$PROJECT_ROOT/src/driver"
    if [ ! -f "$SDK_ENV" ]; then
        echo "Yocto SDK not found at $SDK_ENV"
        return 1
    fi

    (
        # shellcheck disable=SC1090
        source "$SDK_ENV"
        make -C "$driver_dir" clean >/dev/null 2>&1 && make -C "$driver_dir" all
    ) || return 1

    local ko_file="$driver_dir/mfds_ctrl.ko"
    if [ ! -f "$ko_file" ]; then
        echo "Expected kernel module not found: $ko_file"
        return 1
    fi

    if ! modinfo "$ko_file" | grep -q "alias:.*mfds,kiosk-ctrl"; then
        echo "Module alias does not match compatible string mfds,kiosk-ctrl"
        return 1
    fi
    return 0
}
run_test "Test 3: Kernel Driver Build (mfds_ctrl.ko) & modinfo DT alias" test_driver_build

# ----------------------------------------------------------------------
# Test 4: JSON Schema & Sample Contract Validation
# ----------------------------------------------------------------------
test_json_schema_contract() {
    python3 - "$PROJECT_ROOT" << 'EOF'
import json
import os
import sys

root = sys.argv[1]
with open(os.path.join(root, "docs/data_schema.json"), "r", encoding="utf-8") as f:
    schema = json.load(f)
with open(os.path.join(root, "docs/data_sample.json"), "r", encoding="utf-8") as f:
    sample = json.load(f)

expected_priorities = {"normal", "urgent", "info", "update", "notice"}
schema_priorities = set(schema["properties"]["notices"]["items"]["properties"]["priority"]["enum"])
assert schema_priorities == expected_priorities, f"Unexpected priority enum: {schema_priorities}"

for key in ("version", "system", "notices", "schedules", "news_ticker", "weather", "telemetry"):
    assert key in sample, f"Missing key in data_sample.json: {key}"

for n in sample["notices"]:
    assert n["priority"] in schema_priorities, f"Invalid notice priority: {n['priority']}"

try:
    import jsonschema
    jsonschema.validate(instance=sample, schema=schema)
except ImportError:
    pass

print("JSON Schema & data_sample.json contract verified (priority enum, weather, telemetry).")
EOF
}
run_test "Test 4: JSON Schema & Sample Contract Validation" test_json_schema_contract

# ----------------------------------------------------------------------
# Test 5: Atomic IPC Python Test (test_atomic_ipc.py)
# ----------------------------------------------------------------------
test_atomic_ipc_suite() {
    python3 "$PROJECT_ROOT/tests/test_atomic_ipc.py"
}
run_test "Test 5: Atomic IPC Invariance & Resilience (test_atomic_ipc.py)" test_atomic_ipc_suite

# ----------------------------------------------------------------------
# Test 6: Cross-Compile src/agent (mfds-agent) with Yocto Qt6 SDK
# ----------------------------------------------------------------------
test_agent_cross_build() {
    if [ ! -f "$SDK_ENV" ]; then
        echo "Yocto SDK not found at $SDK_ENV"
        return 1
    fi

    local build_dir
    build_dir="$(mktemp -d /tmp/mfds_agent_build_XXXXXX)"

    (
        # shellcheck disable=SC1090
        source "$SDK_ENV"
        qt-cmake -S "$PROJECT_ROOT/src/agent" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release && \
        cmake --build "$build_dir" --parallel
    )
    local ret=$?
    if [ $ret -eq 0 ] && [ ! -f "$build_dir/mfds-agent" ]; then
        echo "mfds-agent binary was not generated"
        ret=1
    fi
    rm -rf "$build_dir"
    return $ret
}
run_test "Test 6: Cross-Compile src/agent (mfds-agent) with Yocto Qt6 SDK" test_agent_cross_build

# ----------------------------------------------------------------------
# Test 7: Cross-Compile src/ui (mfds-ui) with Yocto Qt6 SDK & Zero Qt6Network Check
# ----------------------------------------------------------------------
test_ui_cross_build() {
    if [ ! -f "$SDK_ENV" ]; then
        echo "Yocto SDK not found at $SDK_ENV"
        return 1
    fi

    local build_dir
    build_dir="$(mktemp -d /tmp/mfds_ui_build_XXXXXX)"

    (
        # shellcheck disable=SC1090
        source "$SDK_ENV"
        qt-cmake -S "$PROJECT_ROOT/src/ui" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release && \
        cmake --build "$build_dir" --parallel
    )
    local ret=$?
    if [ $ret -eq 0 ]; then
        if [ ! -f "$build_dir/mfds-ui" ]; then
            echo "mfds-ui binary was not generated"
            ret=1
        elif readelf -d "$build_dir/mfds-ui" | grep -q "libQt6Network"; then
            echo "SECURITY/ARCH VIOLATION: mfds-ui must NOT link against libQt6Network!"
            ret=1
        fi
    fi
    rm -rf "$build_dir"
    return $ret
}
run_test "Test 7: Cross-Compile src/ui (mfds-ui) with Yocto Qt6 SDK (no Qt6Network)" test_ui_cross_build

# ----------------------------------------------------------------------
# Test 8: Real C++ / Qt6 Host Unit Tests via CMake + CTest
# ----------------------------------------------------------------------
test_host_unit_tests() {
    local build_dir
    build_dir="$(mktemp -d /tmp/mfds_host_tests_XXXXXX)"

    cmake -S "$PROJECT_ROOT/tests" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release && \
    cmake --build "$build_dir" --parallel && \
    ctest --test-dir "$build_dir" --output-on-failure
    local ret=$?
    rm -rf "$build_dir"
    return $ret
}
run_test "Test 8: Real C++ / Qt6 Host Unit Tests (5 CTest Binaries)" test_host_unit_tests

# ----------------------------------------------------------------------
# Test 9: Yocto meta-mfds, kas YAML Syntax & systemd Unit Sanity Check
# ----------------------------------------------------------------------
test_yocto_kas_and_systemd() {
    python3 - "$PROJECT_ROOT" << 'EOF'
import glob
import os
import sys
import yaml

root = sys.argv[1]

# Validate kas YAML files
kas_files = sorted(glob.glob(os.path.join(root, "kas", "*.yml")) + glob.glob(os.path.join(root, "kas", "*.yaml")))
assert len(kas_files) >= 2, f"Expected >= 2 kas YAML files, found {kas_files}"
for path in kas_files:
    with open(path, "r", encoding="utf-8") as f:
        data = yaml.safe_load(f)
    assert isinstance(data, dict) and "header" in data, f"Invalid kas YAML structure: {path}"
    print(f"  [OK] kas YAML: {os.path.relpath(path, root)}")

# Validate CI workflow YAML
ci_path = os.path.join(root, ".github", "workflows", "ci.yml")
assert os.path.isfile(ci_path), "Missing .github/workflows/ci.yml"
with open(ci_path, "r", encoding="utf-8") as f:
    ci_data = yaml.safe_load(f)
assert isinstance(ci_data, dict) and "jobs" in ci_data, "Invalid ci.yml"
print("  [OK] CI YAML: .github/workflows/ci.yml")

# Validate required meta-mfds files exist
required_meta = [
    "meta-mfds/conf/layer.conf",
    "meta-mfds/conf/distro/mfds-distro.conf",
    "meta-mfds/wic/mfds-ab.wks.in",
    "meta-mfds/recipes-kernel/mfds-ctrl/mfds-ctrl_1.0.bb",
    "meta-mfds/recipes-kernel/mfds-ctrl/files/99-mfds-ctrl.rules",
    "meta-mfds/recipes-bsp/dtbo/mfds-kiosk-overlay_1.0.bb",
    "meta-mfds/recipes-core/rauc/rauc-conf.bbappend",
    "meta-mfds/recipes-core/rauc/files/system.conf",
    "meta-mfds/recipes-core/rauc/mfds-bundle.bb",
    "meta-mfds/recipes-core/systemd/systemd-conf_%.bbappend",
    "meta-mfds/recipes-core/systemd/files/watchdog.conf",
    "meta-mfds/recipes-apps/mfds-agent/mfds-agent_1.0.bb",
    "meta-mfds/recipes-apps/mfds-ui/mfds-ui_1.0.bb",
    "meta-mfds/recipes-images/mfds-image.bb",
]
for rel in required_meta:
    full = os.path.join(root, rel)
    assert os.path.isfile(full), f"Missing required Yocto file: {rel}"
print(f"  [OK] Verified all {len(required_meta)} meta-mfds layer files.")

# Validate systemd units
for unit_rel, expected_user, extra_tokens in (
    ("systemd/mfds-agent.service", "User=mfds-agent", ("RuntimeDirectory=mfds", "StartLimitBurst=")),
    ("systemd/mfds-ui.service", "User=mfds-ui", ("PrivateNetwork=yes", "StartLimitBurst=")),
):
    full = os.path.join(root, unit_rel)
    assert os.path.isfile(full), f"Missing systemd unit: {unit_rel}"
    with open(full, "r", encoding="utf-8") as f:
        text = f.read()
    for token in ("[Unit]", "[Service]", "[Install]", "Type=notify", "WatchdogSec=", expected_user) + extra_tokens:
        assert token in text, f"{unit_rel} missing required directive: {token}"
    print(f"  [OK] systemd unit: {unit_rel}")

# Validate driver uses race-free .dev_groups sysfs registration ([DRV-2])
driver_src = os.path.join(root, "src", "driver", "mfds_ctrl.c")
with open(driver_src, "r", encoding="utf-8") as f:
    drv_text = f.read()
assert ".dev_groups" in drv_text and "ATTRIBUTE_GROUPS" in drv_text, "src/driver/mfds_ctrl.c missing .dev_groups / ATTRIBUTE_GROUPS"
print("  [OK] driver sysfs registration: .dev_groups verified")
EOF
}
run_test "Test 9: Yocto meta-mfds, kas YAML Syntax & systemd Unit Sanity Check" test_yocto_kas_and_systemd

# ----------------------------------------------------------------------
# Test 10: Dead File Removal & Clean Workspace Hygiene Check
# ----------------------------------------------------------------------
test_dead_files_and_hygiene() {
    local has_err=0
    local forbidden_paths=(
        "src/app"
        "systemd/mfds-kiosk.service"
        "scripts/build_app.sh"
        "scripts/mfds-kiosk.init"
    )

    for rel in "${forbidden_paths[@]}"; do
        if [ -e "$PROJECT_ROOT/$rel" ]; then
            echo "Dead legacy path still exists: $rel"
            has_err=1
        fi
    done

    if find "$PROJECT_ROOT/src" -name "*NewsFetcher*" -print -quit | grep -q .; then
        echo "Dead NewsFetcher source files still exist under src/"
        has_err=1
    fi

    if [ ! -f "$PROJECT_ROOT/LICENSE" ]; then
        echo "Missing LICENSE file at repository root"
        has_err=1
    fi

    return $has_err
}
run_test "Test 10: Zero Dead Legacy Files & Repository Hygiene Check" test_dead_files_and_hygiene

# ----------------------------------------------------------------------
# Summary
# ----------------------------------------------------------------------
echo -e "\n======================================================================"
echo "                          TEST SUITE RESULTS"
echo "======================================================================"
echo -e "Total Tests Executed : ${TOTAL_TESTS}"
echo -e "Tests Passed         : ${COLOR_GREEN}${PASSED_TESTS}${COLOR_RESET}"
echo -e "Tests Failed         : ${COLOR_RED}${FAILED_TESTS}${COLOR_RESET}"
echo "======================================================================"

if [ "$FAILED_TESTS" -eq 0 ]; then
    echo -e "${COLOR_GREEN}[SUCCESS] All automated verification tests passed cleanly!${COLOR_RESET}"
    exit 0
else
    echo -e "${COLOR_RED}[FAILURE] Some verification tests failed. Inspect logs above.${COLOR_RESET}"
    exit 1
fi
