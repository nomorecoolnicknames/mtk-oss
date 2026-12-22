# Emulation test environment

The tests run the stock binary and the replacement side by side with `qemu-arm`, against your
phone's own system files, and compare what they do. ELF64 (AArch64) stock binaries run the same
way under `run64`/`qemu-aarch64`, compiled with `armcc64`; `env.sh` exports `RUN64` and `ARMCC64`
alongside `RUN32` and `ARMCC`.

You need:

- an Android 11 source tree (LineageOS 18.1 is what this was built with), with the C runtime objects
  built once: `m crtbegin_so crtend_so crtbegin_dynamic crtend_android`. For AArch64 the objects
  must exist for `android_arm64` too; if the tree was only ever built for a 32-bit target,
  `tools/emu/crt64.sh <dir>` compiles them from the tree's own bionic sources — point
  `MTKOSS_CRT_DIR64` at `<dir>` (the 32-bit equivalent is `MTKOSS_CRT_DIR`).
- a copy of your phone's root filesystem, at least `system/` (pull it with adb or extract it from
  the firmware); the stock binaries are taken from there
- `qemu-user` and python3, or the `Dockerfile` here (the optional compatibility proofs in
  `tools/tests` also use pyelftools and capstone, for the comparison only)

Then:

    export MTKOSS_TREE=~/los18 MTKOSS_SYSROOT=~/ct07-root MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/lights/tests/run.sh /tmp/lights

Some ARM programs need more syscalls than Docker's default seccomp profile allows; if qemu fails
inside a container with "Operation not permitted", run with `--security-opt seccomp=unconfined`.
