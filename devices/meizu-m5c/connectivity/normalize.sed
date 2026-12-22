# Additional trace normalizations for the Meizu M5c connectivity tests, applied
# after the component's base masks (tests/run.sh, one()) in the C locale, so
# stock garbage that is not valid UTF-8 is matched byte by byte. One sed
# expression per line; '#' starts a comment.
#
# 1. The stock ELF64 wmt_loader calls ioctl(fd, COMBO_IOCTL_EXT_CHIP_PWR_ON)
#    without setting the argument register: at both call sites (0xc5c and
#    0x119c in the stock binary) x2 still holds whatever the previous call
#    left — 0x10 from strtoul's base argument on the empty-property path, a
#    stack address after the retry log on the 0x6630 path. The 32-bit stock of
#    the reference phone leaves the register unset at its call sites too
#    (0xb18, 0xb90); its leftover merely happens to equal the chip id the
#    replacement passes, which is why the reference device needs no mask. The
#    kernel ignores the argument on both lines (wmt_detect.c, case
#    COMBO_IOCTL_EXT_CHIP_PWR_ON: retval = wmt_detect_ext_chip_pwr_on()).
s/^\(ioctl \/dev\/wmtdetect 0x80047706\) [^ ]* ->/\1 ARG ->/
#
# 2. Started without -p, the stock M5c launcher opens its patch folder through
#    an uninitialized pointer (stock bug: the trace shows it opening a garbage
#    path; the "/etc/firmware" default string is in the binary, stored at
#    0x3d1c-0x3d2c, but that is not the branch taken). The replacement uses
#    the platform default instead (components/connectivity/SPEC.md,
#    "Deliberate differences"). Both opens fail with ENOENT and both launchers
#    log "patch path cannot be opened" and retry identically, so the failing
#    folder open of this no--p path is canonicalized. Lines with a -p folder
#    carry the (root-mapped) tag and a clean path and are not touched.
s|^open .* 0x84000 -> -1 errno=2$|open PATCH_FOLDER 0x84000 -> -1 errno=2|
s|^open /etc/firmware 0x84000 -> -1 errno=2 (root-mapped)$|open PATCH_FOLDER 0x84000 -> -1 errno=2|
