// LD_PRELOAD interposer for the smoke probes (see README.md in this
// directory).  The stock codec libraries call drvb_f0 -- the MTK DRVB
// platform check -- at the top of every CVSD_ENC_Process
// (libcvsd_mtk.so 0x140c).  Under qemu there is no platform dev_info
// sysfs node, and the library's non-zero-return path (0x1530) is an
// anti-tamper branch that mixes time() into the codec state, so without
// this interposer the probe would measure the tamper path, not the codec.
// The interposer answers 0 ("check passed").  drvb_f0 is a userspace
// library call, not a kernel answer; AUDIT.md lists the reasoning.
int drvb_f0(void *arg) { (void)arg; return 0; }
