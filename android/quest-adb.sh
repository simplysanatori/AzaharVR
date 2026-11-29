#!/usr/bin/env bash
# Wireless & USB ADB helper for Azahar VR on Meta Quest / standalone Android XR headsets.
set -euo pipefail

PKG="${AZAHAR_ANDROID_PKG:-org.azaharvr.quest}"
ACT="${AZAHAR_ANDROID_ACT:-org.azaharvr.quest.AzaharVrActivity}"
IP_CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/azahar-quest-adb-ip"
PORT="${QUEST_ADB_PORT:-5555}"

pick_serial() {
    if [[ -n "${ANDROID_SERIAL:-}" ]]; then
        echo "$ANDROID_SERIAL"
        return 0
    fi
    # Prefer wireless TCP connection if already connected, else USB, else reconnect cached IP.
    local wifi usb
    wifi="$(adb devices | awk 'NR>1 && $2=="device" && $1 ~ /:[0-9]+$/ {print $1; exit}')"
    if [[ -n "$wifi" ]]; then
        echo "$wifi"
        return 0
    fi
    usb="$(adb devices | awk 'NR>1 && $2=="device" && $1 !~ /:[0-9]+$/ {print $1; exit}')"
    if [[ -n "$usb" ]]; then
        echo "$usb"
        return 0
    fi
    if [[ -f "$IP_CACHE" ]]; then
        local ip
        ip="$(cat "$IP_CACHE")"
        if [[ -n "$ip" ]]; then
            adb connect "${ip}:${PORT}" >/dev/null 2>&1 || true
            wifi="$(adb devices | awk 'NR>1 && $2=="device" && $1 ~ /:[0-9]+$/ {print $1; exit}')"
            if [[ -n "$wifi" ]]; then
                echo "$wifi"
                return 0
            fi
        fi
    fi
    echo "error: no Quest device connected over Wi-Fi or USB (plug in USB and run '$0 wifi')" >&2
    return 1
}

adb_s() {
    local serial
    serial="$(pick_serial)"
    adb -s "$serial" "$@"
}

cmd="${1:-status}"
shift || true

case "$cmd" in
    wifi)
        # Switch a USB-connected Quest to TCP/IP ADB and connect wirelessly.
        usb="$(adb devices | awk 'NR>1 && $2=="device" && $1 !~ /:[0-9]+$/ {print $1; exit}')"
        ip="${1:-}"
        if [[ -n "$usb" ]]; then
            echo "Enabling TCP/IP ADB on port ${PORT} via USB ($usb)..."
            adb -s "$usb" tcpip "$PORT"
            sleep 2
            if [[ -z "$ip" ]]; then
                ip="$(adb -s "$usb" shell "ip -4 addr show wlan0" | awk '/inet / {sub(/\/.*/, "", $2); print $2; exit}')"
            fi
        elif [[ -z "$ip" && -f "$IP_CACHE" ]]; then
            ip="$(cat "$IP_CACHE")"
        fi
        if [[ -z "$ip" ]]; then
            echo "error: could not detect Quest Wi-Fi IP; pass it explicitly: $0 wifi <ip>" >&2
            exit 1
        fi
        mkdir -p "$(dirname "$IP_CACHE")"
        echo "$ip" > "$IP_CACHE"
        echo "Connecting wirelessly to ${ip}:${PORT}..."
        adb connect "${ip}:${PORT}"
        adb devices -l
        echo "Saved Quest IP (${ip}) to ${IP_CACHE}. You can safely unplug USB now."
        ;;
    status)
        adb devices -l
        if serial="$(pick_serial 2>/dev/null)"; then
            echo "--- Active target: $serial ---"
            adb -s "$serial" shell "echo Model: \$(getprop ro.product.model) Android \$(getprop ro.build.version.release) API \$(getprop ro.build.version.sdk); dumpsys battery | grep -E 'level|powered'; free -m | head -2"
        fi
        ;;
    install)
        apk="${1:?Usage: $0 install <path-to-apk>}"
        serial="$(pick_serial)"
        echo "Installing $apk onto $serial..."
        adb -s "$serial" install -r -g "$apk"
        # Grant All Files Access for /sdcard/AzaharVR/ without a VR popup.
        adb -s "$serial" shell appops set "$PKG" MANAGE_EXTERNAL_STORAGE allow || true
        adb -s "$serial" shell mkdir -p /sdcard/AzaharVR/roms
        echo "Installed and granted /sdcard/AzaharVR/ access."
        ;;
    run)
        serial="$(pick_serial)"
        adb -s "$serial" shell am force-stop "$PKG" || true
        adb -s "$serial" shell am start -n "${PKG}/${ACT}"
        ;;
    stop)
        adb_s shell am force-stop "$PKG"
        ;;
    log)
        adb_s logcat -v time -s CitraNative:V AzaharVR:V AzaharQuest:V OpenXR:V OpenXR-Loader:V VrApi:I Qt:V AndroidRuntime:E DEBUG:F libc:F
        ;;
    mem)
        adb_s shell dumpsys meminfo "$PKG" | head -40
        ;;
    push-rom)
        rom="${1:?Usage: $0 push-rom <rom-file>}"
        adb_s shell mkdir -p /sdcard/AzaharVR/roms
        adb_s push "$rom" /sdcard/AzaharVR/roms/
        ;;
    shell)
        adb_s shell "$@"
        ;;
    *)
        echo "Usage: $0 {wifi [ip]|status|install <apk>|run|stop|log|mem|push-rom <file>|shell ...}" >&2
        exit 1
        ;;
esac
