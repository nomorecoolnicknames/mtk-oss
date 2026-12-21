#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the replacement, the generated record table, the emulated kernel and the
# test drivers.  Usage: tests/build.sh <outdir>
set -eu
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(dirname "$HERE")
REPO=$(cd "$COMP/../.." && pwd)
OUT=${1:-${BUILD_DIR:?usage: build.sh <outdir>}}
PLATFORM=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
DEVICE=${NVRAM_DEVICE_DIR:-$(find "$REPO/devices" -mindepth 2 -maxdepth 2 -type d -name nvram -path "*/${MTKOSS_DEVICE:-ctyon-ct07}/*" | head -1)}
[ -n "$DEVICE" ] || { echo "no device nvram directory under $REPO/devices" >&2; exit 1; }
CONFIG=$OUT/config
CONFIG_SRC=$REPO/common/config/mtkoss_config.c
mkdir -p "$OUT/build" "$OUT/gen" "$CONFIG"
rm -f "$CONFIG"/*.conf
for f in "$DEVICE"/*.conf; do
    [ -e "$f" ] && cp "$f" "$CONFIG/"
done
INC=(-DMTKOSS_CONFIG_DIR="\"$CONFIG\"" -I "$COMP/include" -I "$PLATFORM" -I "$REPO/common/config")

python3 "$REPO/tools/nvram-extract-defaults.py" \
    "$MTKOSS_SYSROOT/system/lib/libcustom_nvram.so" "$OUT/gen" >/dev/null

bt() { "$ARMCC" "$@" || { echo "build failed: $*" >&2; exit 1; }; }

bt -c "${INC[@]}" "$CONFIG_SRC" -o "$OUT/build/mtkoss_config.o"
CONFIG_OBJ=$OUT/build/mtkoss_config.o
bt --so "${INC[@]}" "$OUT/gen/records.c" "$OUT/gen/extra_defaults.c" \
    "$COMP/src/libcustom_nvram/custom_nvram.c" \
    -o "$OUT/build/libcustom_nvram.so" -lcutils -llog
bt --so "${INC[@]}" "$COMP/src/libnvram_platform/nvram_platform.c" "$CONFIG_OBJ" \
    -o "$OUT/build/libnvram_platform.so" -lcutils -llog
bt --so "${INC[@]}" "$COMP/src/libnvram_sec/nvram_sec.c" \
    -o "$OUT/build/libnvram_sec.so" -lcutils -llog
bt --so "${INC[@]}" "$COMP/src/libnvram_daemon_callback/nvram_daemon_callback.c" \
    -o "$OUT/build/libnvram_daemon_callback.so" -lcutils -llog
bt --so "${INC[@]}" "$COMP/src/libhwm/hwm.c" \
    -o "$OUT/build/libhwm.so" -lnvram -lfile_op -llog
bt "${INC[@]}" "$HERE/t_hwm.c" "$HERE/hwm_sandbox.c" -o "$OUT/build/t_hwm" \
    -ldl -Wl,--export-dynamic
bt --so "${INC[@]}" "$COMP/src/libnvram"/*.c "$CONFIG_OBJ" -o "$OUT/build/libnvram.so" \
    -lcutils -llog -lcustom_nvram -lnvram_sec -lnvram_platform
bt "${INC[@]}" "$HERE/t_custom_nvram.c" -o "$OUT/build/t_custom_nvram" \
    -ldl -Wl,--export-dynamic
bt "${INC[@]}" "$HERE/t_checkdata.c" "$HERE/sandbox.c" "$CONFIG_OBJ" -o "$OUT/build/t_checkdata" \
    -ldl -Wl,--export-dynamic
bt "${INC[@]}" "$HERE/t_nvram.c" "$HERE/sandbox.c" "$CONFIG_OBJ" -o "$OUT/build/t_nvram" \
    -ldl -Wl,--export-dynamic
bt "${INC[@]}" "$HERE/t_files.c" "$HERE/sandbox.c" "$CONFIG_OBJ" -o "$OUT/build/t_files" \
    -ldl -Wl,--export-dynamic
bt "${INC[@]}" "$HERE/t_populate.c" "$HERE/sandbox.c" "$CONFIG_OBJ" -o "$OUT/build/t_populate" \
    -ldl -Wl,--export-dynamic
bt "${INC[@]}" "$HERE/t_misc.c" "$HERE/sandbox.c" "$CONFIG_OBJ" -o "$OUT/build/t_misc" \
    -ldl -Wl,--export-dynamic
bt "${INC[@]}" "$COMP/src/nvram_daemon/nvram_daemon.c" "$HERE/sandbox.c" "$CONFIG_OBJ" \
    -o "$OUT/build/nvram_daemon" -lnvram -lcustom_nvram -lfile_op -lhwm \
    -lnvram_daemon_callback -lnvram_sec -lcutils -llog -ldl \
    -Wl,--export-dynamic
bt --so "${INC[@]}" "$HERE/sandbox.c" "$CONFIG_OBJ" -o "$OUT/build/libsandbox.so" -ldl

CXXINC=("${INC[@]}" -I "$HERE/armcc_include" -I "$COMP/src/nvram_agent_binder")
bt --so -std=gnu++17 -fno-rtti "${CXXINC[@]}" \
    "$COMP/src/libnvramagentclient/INvRAMAgent.cpp" \
    "$COMP/src/libnvramagentclient/NvRAMAgentClient.cpp" "$HERE/armcc_compat.cpp" \
    -o "$OUT/build/libnvramagentclient.so" \
    -lnvram -lbinder -lutils -lcutils -llog
bt -std=gnu++17 -fno-rtti "${CXXINC[@]}" \
    "$COMP/src/nvram_agent_binder/NvRAMAgent.cpp" \
    "$COMP/src/nvram_agent_binder/main.cpp" \
    "$COMP/src/libnvramagentclient/INvRAMAgent.cpp" "$HERE/armcc_compat.cpp" \
    -o "$OUT/build/nvram_agent_binder" \
    -lnvram -lbinder -lutils -lcutils -llog
bt --so -std=gnu++17 -fno-rtti "${CXXINC[@]}" \
    "$COMP/src/nvram_agent_binder/NvRAMAgent.cpp" \
    "$COMP/src/libnvramagentclient/INvRAMAgent.cpp" "$HERE/agent_server_wrap.cpp" \
    "$HERE/armcc_compat.cpp" \
    -o "$OUT/build/libagent_server_repl.so" \
    -lnvram -lbinder -lutils -lcutils -llog
bt -c "${INC[@]}" "$HERE/sandbox.c" -o "$OUT/build/sandbox.o"
bt -std=gnu++17 -fno-rtti "${CXXINC[@]}" "$CONFIG_OBJ" \
    "$HERE/t_agent_server.cpp" "$HERE/armcc_compat.cpp" \
    -o "$OUT/build/t_agent_server" \
    -lbinder -lutils -lcutils -llog -ldl -Wl,--export-dynamic
bt -std=gnu++17 -fno-rtti "${CXXINC[@]}" \
    "$HERE/t_agent_client.cpp" "$HERE/armcc_compat.cpp" \
    -o "$OUT/build/t_agent_client" \
    -lbinder -lutils -lcutils -llog -ldl -Wl,--export-dynamic

echo "built into $OUT/build"
