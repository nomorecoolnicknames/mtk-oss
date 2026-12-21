#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Re-run the reference scans behind components/misc's delete verdicts.
# Static only: no 32-bit program is run, so this works on any host.
#
#   MTKOSS_SYSROOT   a copy of the phone's root, with system/ (required)
#   MTKOSS_RC_DIR    directory with the device's *.rc files (optional; when
#                    set, the rc scan runs too)
#
# Exits non-zero if a file in MTKOSS_misc_REPLACES is still referenced
# anywhere, or if a documented precondition for a conditional delete stops
# holding.  See SPEC.md for what each check means.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
: "${MTKOSS_SYSROOT:?set MTKOSS_SYSROOT to a copy of the phone root (with system/)}"
SYS=$MTKOSS_SYSROOT/system
[ -d "$SYS" ] || { echo "no \$MTKOSS_SYSROOT/system"; exit 2; }
FAIL=0

check() { # <status> <message>
    if [ "$1" = 0 ]; then echo "PASS  $2"; else echo "FAIL  $2"; FAIL=1; fi
}
note() { echo "note: $*"; }

# The delete list, parsed out of component.mk (paths look like lib/x.so,
# bin/x, xbin/x).
REPLACES=$(awk '/^MTKOSS_misc_REPLACES/{f=1} f{print; if ($0 !~ /\\$/ && NR>1) exit}' \
    "$HERE/../component.mk" | grep -oE '(lib|bin|xbin)/[A-Za-z0-9_.-]+')
[ -n "$REPLACES" ] || { echo "could not parse MTKOSS_misc_REPLACES"; exit 2; }

# Absolute paths of the deleted files: a reference *between* two deleted
# files (libradio.so <-> libradioservice.so) disappears with both.
REPLACED_ABS=$(for r in $REPLACES; do echo "$SYS/$r"; done)

ELFS=$(find "$SYS" -type f \( -name '*.so' -o -perm -u+x \) -size -5M 2>/dev/null)

# One readelf pass: "<file> <needed-basename>" per NEEDED dependency.
DEPS=$(mktemp)
trap 'rm -f "$DEPS"' EXIT
for f in $ELFS; do
    readelf -d "$f" 2>/dev/null | grep -E '\(NEEDED\)' | grep -oE '\[[^]]+\]' | tr -d '[]' | while read -r d; do
        echo "$f $d"
    done
done >"$DEPS"

for rel in $REPLACES; do
    base=$(basename "$rel")
    [ -f "$SYS/$rel" ] || { note "$rel not in this tree (skipped)"; continue; }

    # 1. no NEEDED entry from any file that is not itself deleted
    users=$(grep -F " $base" "$DEPS" | awk '{print $1}' | grep -vxF "$REPLACED_ABS" || true)
    check "$([ -z "$users" ]; echo $?)" "$rel: no NEEDED user outside the delete list${users:+ ($users)}"

    case $rel in
    *.so)
        # 2. no dlopen string in any file that is not itself deleted
        hits=$(grep -rl --binary-files=text -e "$base" "$SYS" 2>/dev/null | grep -vxF "$REPLACED_ABS" || true)
        check "$([ -z "$hits" ]; echo $?)" "$rel: no other surviving file names it${hits:+ ($hits)}"
        ;;
    *)
        # executables are exec'd, not dlopen'd: the string scan is meaningless
        # for them (a three-letter name matches half the tree); the rc scan
        # below covers the automatic start paths.
        ;;
    esac

    # 3. rc: no auto-started service, no start trigger, no ctl.start
    if [ -n "${MTKOSS_RC_DIR:-}" ]; then
        block=$(awk -v n="$base" '
            { isours = ($0 ~ "^service " n "([ \t]|$)")
              if ($0 ~ "^(service|on|import)[ \t]" && !isours) inb=0
              if (isours) inb=1
              if (inb) print }
        ' "$MTKOSS_RC_DIR"/*.rc 2>/dev/null)
        if [ -z "$block" ]; then
            check 0 "$rel: no rc service block"
        elif echo "$block" | grep -qE '^[ \t]+class[ \t]+(early_hal|hal|core|main|late_start|charger)[ \t]*$' \
          && ! echo "$block" | grep -qE '^[ \t]+disabled[ \t]*$'; then
            check 1 "$rel: rc service block is auto-started at boot"
        else
            check 0 "$rel: rc block present but inert (no boot class, or disabled)"
        fi
        trig=$(grep -rnE "[ \t](start|ctl\.start)[ \t]+$base([ \t]|\$)" "$MTKOSS_RC_DIR" --include='*.rc' 2>/dev/null || true)
        check "$([ -z "$trig" ]; echo $?)" "$rel: no start trigger or ctl.start${trig:+ ($trig)}"
    fi
done

# Precondition checks for the conditional deletes: the references NOTES.md
# documents must still be there (if they vanish, the file can move into
# REPLACES; if they change, the verdict needs a re-read).
need_user() { # <basename> <expected-user-basename>
    local base=$1 want=$2 f
    while read -r f _; do
        [ "$(basename "$f")" = "$want" ] && return 0
    done < <(grep -F " $base" "$DEPS" || true)
    return 1
}
need_user libc2kutils.so ctclient;   check $? "precondition: ctclient still NEEDs libc2kutils.so (conditional delete stands)"
need_user libc2kutils.so cmddumper;  check $? "precondition: cmddumper still NEEDs libc2kutils.so (conditional delete stands)"
need_user libbluetooth_mtk_pure.so audio.primary.mt6737t.so \
                                     check $? "precondition: stock audio.primary still NEEDs libbluetooth_mtk_pure.so (conditional on open audio)"

if [ -n "${MTKOSS_RC_DIR:-}" ]; then
    for s in terservice mtk_agpsd slpd wifi2agps mdlogger; do
        grep -rq -e "$s" "$MTKOSS_RC_DIR" --include='*.rc' 2>/dev/null
        check $? "precondition: rc still mentions $s (conditional delete stands)"
    done
fi

echo
if [ "$FAIL" = 0 ]; then echo "all checks passed"; else echo "CHECKS FAILED"; fi
exit "$FAIL"
