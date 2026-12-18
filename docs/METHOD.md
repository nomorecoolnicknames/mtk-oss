# Method

1. **Specification** (`SPEC.md` per component): the exported interface, structures with offsets,
   device nodes and ioctls named from the kernel headers, files, sockets, properties, threads,
   start-up order and error paths. Every claim gives its evidence: a function address in the stock
   binary, or a file and line in the kernel. Guesses are marked as guesses; unknowns say what would
   settle them.
2. **Source**, written from the specification as ordinary readable code. No decompiler output and
   no instruction-by-instruction translation.
3. **Differential tests**: the stock binary and the replacement run under `qemu-arm` against the same
   emulated kernel (an `LD_PRELOAD` library that answers `open`/`ioctl`/`read`/`write` on the device
   nodes). Results, device traffic and files written are compared; any difference fails.
4. **Audit of the test world**: every answer the emulated kernel gives cites the kernel line that
   gives the same answer on the phone. A default with no evidence (for example "unknown ioctl
   returns 0") is a defect of the test, not a property of the phone.

Step 4 exists because tests that compare two programs in a wrong world pass while both programs
would fail, or differ, on hardware.
