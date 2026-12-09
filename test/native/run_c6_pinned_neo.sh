#!/usr/bin/env bash
# Pass the directory of the unmodified PlatformIO Adafruit NeoPixel 1.15.2.
set -euo pipefail
neo=$(realpath "${1:?Adafruit NeoPixel 1.15.2 directory required}")
cd "$(dirname "$0")/../.."
build=$(mktemp -d)
trap 'rm -r -- "$build"' EXIT
ulimit -c 0
mock=test/native/c6_pinned_neo_mock
common=(-DESP32 -I"$mock" -Iinclude -Itest/native/mock -Itest/native/c6_status_mock)
size_c_flags=(); size_cpp_flags=()
if [[ ${C6_TEST_SIZE_OPT:-0} == 1 ]]; then
    # Match the firmware's file-scoped C rename and typed LTO adapter.
    size_c_flags=(-Os -flto -DespShow=fanargb_neopixel_esp_show)
    size_cpp_flags=(-Os -flto -fno-exceptions -Werror=lto-type-mismatch)
fi
"${CC:-gcc}" -std=c11 "${size_c_flags[@]}" "${common[@]}" -c "$neo/esp.c" -o "$build/esp.o"
flags=(-include "$mock/Arduino.h" -DARDUINO)
sources=(test/native/mock/Arduino.cpp "$neo/Adafruit_NeoPixel.cpp" test/native/test_light_c6_pinned_neo.cpp
         src/ArgbController.cpp src/Light/{main,C6Network,C6LanAuth,C6Ota,C6PinConfig}.cpp "$build/esp.o")
if [[ ${C6_TEST_SIZE_OPT:-0} == 1 ]]; then sources+=(src/Light/C6NeoPixelAbi.cpp); fi
compile() {
    local output=$1
    shift
    "${CXX:-g++}" -std=c++17 "${size_cpp_flags[@]}" -I"$neo" "${common[@]}" "${flags[@]}" "$@" "${sources[@]}" -o "$build/$output"
}

compile generic_abi -DFANARGB_LIGHT_C6=1 -DARDUINO_USB_CDC_ON_BOOT=0
"$build/generic_abi" abi

# Locked negative control: UART with the original unchecked Adafruit TX path.
compile legacy -DFANARGB_LIGHT_C6=1 -DARDUINO_USB_CDC_ON_BOOT=0 -DFANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED=1
for mode in '' injected; do
    args=(); [[ -z $mode ]] || args+=("$mode")
    rc=0
    "$build/legacy" "${args[@]}" > "$build/legacy.log" 2>&1 || rc=$?
    cat "$build/legacy.log"
    [[ $rc == 134 ]]
    if [[ -z $mode ]]; then
        grep -Fq 'mutex init=0, allocations=0, writes=0, mutex held=0' "$build/legacy.log"
    else
        grep -Fq 'mutex init=1, allocations=1, writes=0, mutex held=1' "$build/legacy.log"
    fi
done
# Use the actual environment flags so the UART test goes red if only the CDC
# environment opts in. The linker wrap is ESP-specific and not used here.
for transport in native_usb uart; do
    profile=$(python3 - "$transport" <<'PY'
import configparser
import re
import sys

config = configparser.ConfigParser(interpolation=None)
config.read('platformio.ini')

def build_flags(env):
    return re.sub(r'\$\{([^}]+)\.build_flags\}', lambda match: build_flags(match[1]),
                  config[env]['build_flags'])

print(' '.join(build_flags('env:esp32c6_light_waveshare_zero_' + sys.argv[1])
               .replace('-Wl,--wrap=nvs_flash_init', '').split()))
PY
    )
    read -r -a profile_flags <<< "$profile"
    echo "Checking Waveshare C6-Zero $transport"
    compile direct "${profile_flags[@]}"
    "$build/direct"
    "$build/direct" injected
done
