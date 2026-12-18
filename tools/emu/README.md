# Emulation test environment

The tests run the stock binary and the replacement side by side with `qemu-arm`, against your
phone's own system files, and compare what they do.

You need:

- an Android 11 source tree (LineageOS 18.1 is what this was built with), with the C runtime objects
  built once: `m crtbegin_so crtend_so crtbegin_dynamic crtend_android`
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
