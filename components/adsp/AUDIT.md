# Audit of the test world

The method (docs/METHOD.md step 4) requires every answer an emulated kernel
gives to be checked against the kernel source.  This component's proof is
deliberately built so that **no kernel is emulated at all**:

- `tests/run.sh` is static ELF analysis.  It reads `DT_NEEDED` entries and
  name strings out of the stock binaries and the image file list; it executes
  no blob, opens no device node, and answers no ioctl.  There is therefore no
  emulated-kernel answer that could diverge from the phone's kernel, and
  nothing to cite kernel lines for.
- The scanner itself is the thing that must be audited, and it is audited by
  construction inside the suite: the *stock control scan* must find the
  consumers the disassembly shows (the closed HAL and its chain, 30 relations
  on the reference tree).  A scanner that silently matched nothing would fail
  that control, so "no consumer remains" in the open-image scan cannot be a
  vacuous pass.

What the static proof cannot cover, stated plainly:

1. **Runtime-constructed `dlopen` names.**  The scans match whole
   NUL-terminated sonames and whole-word basenames in every file of the
   stock tree, the image list, the device tree, the open HAL and (opt-in)
   the AOSP tree.  Code outside those trees, or a name assembled from
   fragments that appear nowhere, cannot be excluded statically.  For the
   two orphans the fragment search was also run (`audioresampler` appears in
   no other file of the stock tree), which closes the realistic variant.
2. **Behaviour, not just linkage.**  The scans prove nothing loads the
   libraries; they say nothing about what the stock HAL did with them.  The
   call-path and gating claims rest on disassembly (addresses in SPEC.md),
   not on execution.  The one behavioural question that matters for the
   deletion — whether the speaker filter chain alters samples with the
   owner's NVRAM records — is listed as unknown in SPEC.md section 9 with
   the experiment that settles it, because static analysis cannot answer it.
3. **The image list is the device tree's word.**  The open-image scan trusts
   `proprietary-files.txt` plus the mtk-oss `REPLACES` lists to describe what
   the image ships.  A file shipped by some other mechanism (an apex, a
   prebuilt outside the list) would not be scanned; the AOSP-tree reference
   scan (opt-in via `MTKOSS_TREE`) is the mitigation for code-built
   consumers.

If a runtime differential harness is added later (driving the stock
`MtkAudioLoud` under `run32` with an LD_PRELOAD interposer), this file must
gain an audit of every interposed function: the DRVB entry points
(`sec_drv_base_check`, `sec_drv_info_update`, `drvb_f0` and family) are
userspace library calls, not kernel answers, and stubbing them changes no
kernel-visible behaviour — but each stub must be listed here with the reason
the stock library's real behaviour is not needed for the comparison.

## The smoke probes' interposer (`tests/smoke/`)

`tests/smoke/` executes the stock `libcvsd_mtk.so` / `libmsbc_mtk.so` under
qemu.  It is informational only — not part of the pass/fail proof, and its
output is not committed.  It emulates no kernel service: the probes open no
device node and issue no ioctl; `dlopen` and the codec entry points are pure
userspace.  It interposes exactly one function:

- `drvb_f0`, answered 0.  This is a userspace call into the MTK DRVB
  library, not a kernel answer, so there is no kernel source line to check
  it against; the audit question is whether stubbing it changes what the
  probe measures.  It does not: the probe measures the codec data path
  (state in, bits out).  The stock library's own behaviour on a non-zero
  return is an anti-tamper branch (`libcvsd_mtk.so` 0x1530) that mixes
  `time()` into the codec state — under qemu, where the platform dev_info
  node does not exist, an unstubbed run would measure that tamper path, not
  the codec.  Answering 0 ("check passed") is the only answer that lets the
  codec run as it does on a phone whose check passes.  What the real check
  reads on a phone is unknown (SPEC.md section 9); the probe makes no claim
  about it.
