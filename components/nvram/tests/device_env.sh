# SPDX-License-Identifier: Apache-2.0
# Shared device/platform resolution for the NVRAM tests.  Source this file
# from the test scripts; it sets:
#
#   NVRAM_DEV    the device's components/nvram directory under devices/
#                (devices/<vendor>-<device>/nvram), with its
#                fixtures/testworld.env sourced in
#   NVRAM_PLAT   the platform header directory (platform/<family>-k<version>)
#   NVRAM_*_PART partition numbers of the emmc branch, from testworld.env
#                with the CT07 layout as default
#
# and defines:
#
#   nvram_plat_str <macro> <fallback>     string #define from nvram_platform.h
#   nvram_cfg_get <conffile> <key> <dflt> last "key = value" in a conf file
#   nvram_lid_count                       entries in the generated record table
#
# The record table is extracted from the device's own stock
# libcustom_nvram.so at build time ($BUILD_DIR/gen/records.c), so every
# expectation derived from it follows the phone automatically.
NVRAM_TESTS_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
NVRAM_REPO=$(cd "$NVRAM_TESTS_DIR/../../.." && pwd)
NVRAM_DEV=${NVRAM_DEVICE_DIR:-$(find "$NVRAM_REPO/devices" -mindepth 2 -maxdepth 2 -type d -name nvram -path "*/${MTKOSS_DEVICE:-ctyon-ct07}/*" | head -1)}
[ -n "$NVRAM_DEV" ] || { echo "no device nvram directory under $NVRAM_REPO/devices" >&2; return 1 2>/dev/null || exit 1; }
# shellcheck source=/dev/null
. "$NVRAM_DEV/fixtures/testworld.env"
NVRAM_PLAT=${MTKOSS_PLATFORM_DIR:-$NVRAM_REPO/platform/mt6735-k3.18}

nvram_plat_str() { # <macro> <fallback> — string #define from the platform header
    local v
    # BRE needs \+ for one-or-more; a bare + matches a literal plus and the
    # extraction silently returns nothing (the fallbacks then apply).
    v=$(sed -n "s/^[[:space:]]*#define[[:space:]]\\+$1[[:space:]]\\+\"\([^\"]*\)\".*/\1/p" \
        "$NVRAM_PLAT/nvram_platform.h" | head -1)
    printf '%s\n' "${v:-$2}"
}

nvram_cfg_get() { # <conffile> <key> <default>
    if [ -f "$1" ] && grep -q "^[[:space:]]*$2[[:space:]]*=" "$1"; then
        sed -n "s/^[[:space:]]*$2[[:space:]]*=[[:space:]]*//p" "$1" | tail -1 \
            | sed 's/[[:space:]]*$//'
    else
        printf '%s\n' "$3"
    fi
}

# The nvram.conf the tests run with: the copy build.sh installed under
# BUILD_DIR when set, else the device's own.
nvram_conf() {
    if [ -n "${BUILD_DIR:-}" ] && [ -f "$BUILD_DIR/config/nvram.conf" ]; then
        printf '%s\n' "$BUILD_DIR/config/nvram.conf"
    else
        printf '%s\n' "$NVRAM_DEV/nvram.conf"
    fi
}

# ro.hardware the test world reports: the nvram.conf "hardware" key, else the
# platform default. setup_scenario.sh names the installed fstab after it
# (fstab.<ro.hardware>), so scenarios that remove it must use the same name.
nvram_ro_hardware() {
    nvram_cfg_get "$(nvram_conf)" hardware "$(nvram_plat_str NVRAM_DEFAULT_HARDWARE mt6735)"
}

# Partition numbers of the emmc branch. The stock blob carries its own
# numbers (SPEC.md "NVM_Init"); the test world must create the devices the
# blob opens, so they are per-device values in fixtures/testworld.env. The
# defaults are the CT07 layout.
NVRAM_NVRAM_PART=${NVRAM_NVRAM_PART:-2}
NVRAM_MISC_PART=${NVRAM_MISC_PART:-6}
NVRAM_PROINFO_PART=${NVRAM_PROINFO_PART:-1}
NVRAM_NVDATA_PART=${NVRAM_NVDATA_PART:-18}

# Entries in the record table the build extracted from this device's stock
# libcustom_nvram.so. FILE_VER holds one 74-byte record per entry plus its
# header records (SPEC.md "The version file FILE_VER"), and the LIDs are the
# table indices 0..count-1.
nvram_lid_count() {
    awk -F'[][]' '/^const TCFG_FILE g_akCFG_File(_Custom)?\[/{s+=$2} END{print s+0}' \
        "${BUILD_DIR:?set BUILD_DIR or run tests/run.sh <outdir>}/gen/records.c"
}

# Comma-separated list of every LID, 0..count-1.
nvram_lid_list() {
    seq -s, 0 $(($(nvram_lid_count) - 1))
}

# Size of one FILE_VER record: { char cFileName[FILENAMELENGTH];
# char cFileVer[FILEVERLENGTH]; } -- VER_RECO_SIZE in src/libnvram/nvram_file.c.
nvram_ver_record_size() {
    awk '/^#define FILENAMELENGTH/{f=$3} /^#define FILEVERLENGTH/{v=$3} END{print f+v}' \
        "$NVRAM_REPO/components/nvram/include/nvram_records.h"
}

# Expected FILE_VER size for a shape: "new" is the header record plus one
# record per LID (what a fresh tree gets), "update" has one unused record
# first (what the library's update path writes). SPEC.md "The version file
# FILE_VER".
nvram_verfile_size() { # <new|update>
    local n rec
    n=$(nvram_lid_count)
    rec=$(nvram_ver_record_size)
    if [ "$1" = update ]; then
        echo $((rec * (2 + n)))
    else
        echo $((rec * (1 + n)))
    fi
}
