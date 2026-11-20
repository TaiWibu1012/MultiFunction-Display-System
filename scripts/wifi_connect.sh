#!/bin/sh
# ==============================================================================
# Script: wifi_connect.sh (install on Pi 4 as /usr/local/bin/wifi-up)
# Purpose: Manual on-demand Wi-Fi connection on Raspberry Pi 4 (fallback when
#          NetworkManager is unavailable on minimal bring-up images).
# Usage:
#   wifi-up                       # Connect using saved /etc/wpa_supplicant.conf
#   wifi-up "<SSID>" "<PASSWORD>" # Save new Wi-Fi credentials and connect
#   wifi-up "<SSID>"              # Save open (no-password) Wi-Fi and connect
#   wifi-up --ask                 # Prompt interactively for SSID and password
# ==============================================================================

set -eu

WPA_CONF="/etc/wpa_supplicant.conf"
IFACE="${IFACE:-wlan0}"

write_wpa_config() {
    ssid="$1"
    psk="$2"

    if [ -z "$ssid" ]; then
        echo "[ERROR] Wi-Fi SSID cannot be empty." >&2
        return 1
    fi

    tmp_conf="${WPA_CONF}.tmp"
    if [ -z "$psk" ]; then
        cat <<EOF > "$tmp_conf"
ctrl_interface=/var/run/wpa_supplicant
update_config=1

network={
    ssid="$ssid"
    key_mgmt=NONE
}
EOF
    else
        if ! psk_block="$(wpa_passphrase "$ssid" "$psk")"; then
            echo "[ERROR] Invalid WPA2 passphrase (must be 8-63 characters)." >&2
            return 1
        fi
        {
            echo "ctrl_interface=/var/run/wpa_supplicant"
            echo "update_config=1"
            printf '%s\n' "$psk_block" | grep -v '#psk='
        } > "$tmp_conf"
    fi

    chmod 600 "$tmp_conf"
    sync
    mv -f "$tmp_conf" "$WPA_CONF"
    echo "[OK] Saved Wi-Fi configuration for \"$ssid\" to $WPA_CONF."
}

prompt_and_save_wifi() {
    printf 'Enter Wi-Fi SSID: '
    read -r INPUT_SSID
    printf 'Enter Wi-Fi passphrase (leave blank for open network): '
    read -r INPUT_PSK
    write_wpa_config "$INPUT_SSID" "$INPUT_PSK"
}

print_usage() {
    echo "Usage:"
    echo "  $0                       Connect using saved $WPA_CONF"
    echo "  $0 \"<SSID>\" \"<PASSWORD>\" Save new Wi-Fi credentials and connect"
    echo "  $0 \"<SSID>\"              Save open Wi-Fi and connect"
    echo "  $0 --ask                 Prompt interactively for SSID and password"
}

case "${1:-}" in
    -h|--help)
        print_usage
        exit 0
        ;;
    --ask)
        prompt_and_save_wifi || exit 1
        ;;
    "")
        if [ ! -f "$WPA_CONF" ]; then
            echo "[INFO] $WPA_CONF not found. Please enter Wi-Fi credentials:"
            prompt_and_save_wifi || exit 1
        fi
        ;;
    *)
        write_wpa_config "$1" "${2:-}" || exit 1
        ;;
esac

echo "[1/3] Bringing up $IFACE and cleaning stale network daemons..."
killall wpa_supplicant 2>/dev/null || true
for pid in $(pgrep -f "udhcpc.*$IFACE" 2>/dev/null || true); do
    kill "$pid" 2>/dev/null || true
done
rm -f "/var/run/wpa_supplicant/$IFACE" 2>/dev/null || true

if ! ip link set "$IFACE" up; then
    echo "[ERROR] Failed to bring up interface $IFACE." >&2
    exit 1
fi

echo "[2/3] Authenticating Wi-Fi via $WPA_CONF..."
if ! wpa_supplicant -B -i "$IFACE" -c "$WPA_CONF"; then
    echo "[ERROR] Failed to start wpa_supplicant." >&2
    exit 1
fi

i=0
connected=0
while [ "$i" -lt 15 ]; do
    if wpa_cli -i "$IFACE" status 2>/dev/null | grep -q "wpa_state=COMPLETED"; then
        connected=1
        break
    fi
    sleep 1
    i=$((i + 1))
done

if [ "$connected" -ne 1 ]; then
    echo "[ERROR] Wi-Fi association timed out after 15s (check SSID/passphrase/signal)." >&2
    exit 1
fi

echo "[3/3] Requesting IPv4 lease via DHCP..."
if ! udhcpc -i "$IFACE" -R -b; then
    echo "[ERROR] udhcpc failed to start on $IFACE." >&2
    exit 1
fi

i=0
has_ip=0
while [ "$i" -lt 10 ]; do
    if ip -4 addr show "$IFACE" 2>/dev/null | grep -q "inet "; then
        has_ip=1
        break
    fi
    sleep 1
    i=$((i + 1))
done

if [ "$has_ip" -ne 1 ]; then
    echo "[ERROR] Associated with Wi-Fi but did not obtain a DHCP IPv4 address." >&2
    exit 1
fi

echo "=========================================================="
echo "[SUCCESS] Wi-Fi connected on $IFACE!"
ip -4 addr show "$IFACE" | grep "inet "
echo "=========================================================="
