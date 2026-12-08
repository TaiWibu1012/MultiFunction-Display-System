#!/bin/sh
set -eu

STATE_FILE="/run/mfds/state.json"
MAX_WAIT_SEC=60
POLL_INTERVAL_SEC=2
SOAK_SEC=15

log_info() {
    printf '[mfds-boot-healthcheck] %s\n' "$*"
}

log_err() {
    printf '[mfds-boot-healthcheck] ERROR: %s\n' "$*" >&2
}

services_active() {
    systemctl is-active --quiet mfds-agent.service && \
        systemctl is-active --quiet mfds-ui.service
}

state_file_valid() {
    if [ ! -s "${STATE_FILE}" ]; then
        return 1
    fi
    if ! grep -q '"telemetry"' "${STATE_FILE}"; then
        return 1
    fi
    if command -v python3 >/dev/null 2>&1; then
        python3 -c 'import json, sys; json.load(open(sys.argv[1], "r", encoding="utf-8"))' "${STATE_FILE}" >/dev/null 2>&1 || return 1
    fi
    return 0
}

elapsed=0
log_info "Waiting up to ${MAX_WAIT_SEC}s for mfds-agent, mfds-ui, and ${STATE_FILE}..."
while [ "${elapsed}" -lt "${MAX_WAIT_SEC}" ]; do
    if services_active && state_file_valid; then
        break
    fi
    sleep "${POLL_INTERVAL_SEC}"
    elapsed=$((elapsed + POLL_INTERVAL_SEC))
done

if ! services_active; then
    log_err "Services did not become active within ${MAX_WAIT_SEC}s (agent=$(systemctl is-active mfds-agent.service || true), ui=$(systemctl is-active mfds-ui.service || true))"
    exit 1
fi

if ! state_file_valid; then
    log_err "${STATE_FILE} is missing, empty, invalid JSON, or missing \"telemetry\" key after ${MAX_WAIT_SEC}s"
    exit 1
fi

log_info "Initial health check passed; soaking for ${SOAK_SEC}s stability window..."
sleep "${SOAK_SEC}"

if ! services_active; then
    log_err "Service dropped out of active state during ${SOAK_SEC}s stability window (agent=$(systemctl is-active mfds-agent.service || true), ui=$(systemctl is-active mfds-ui.service || true))"
    exit 1
fi

agent_restarts="$(systemctl show -p NRestarts --value mfds-agent.service)"
ui_restarts="$(systemctl show -p NRestarts --value mfds-ui.service)"

if [ "${agent_restarts}" != "0" ] || [ "${ui_restarts}" != "0" ]; then
    log_err "Unexpected service restart during boot stability window (mfds-agent NRestarts=${agent_restarts}, mfds-ui NRestarts=${ui_restarts})"
    exit 1
fi

if ! state_file_valid; then
    log_err "${STATE_FILE} failed validation after ${SOAK_SEC}s stability window"
    exit 1
fi

log_info "Boot healthcheck PASSED (mfds-agent and mfds-ui active with NRestarts=0)"
exit 0
