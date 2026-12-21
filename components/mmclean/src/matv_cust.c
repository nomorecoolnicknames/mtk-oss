// SPDX-License-Identifier: Apache-2.0
/*
 * libmatv_cust: open stub of MediaTek's mobile-TV customer library.
 *
 * The stock library exports 43 functions (matv_init, matv_chscan,
 * matv_get_chtable, the fm_powerup/fm_scan FM hooks, ...).  Nothing in
 * the phone's system tree imports a single one of them: the only file
 * with a DT_NEEDED entry for it is libcamdrv.so, and libcamdrv.so
 * references no symbol and no symbol version of libmatv_cust.so
 * (tests/run.sh re-checks both facts over the whole tree).  The kernel of this phone has no MATV driver at all (no
 * CONFIG_MTK_MATV, no driver under drivers/), so /dev/MATV is never
 * created and the functions could not do anything anyway.
 *
 * The stub therefore exports nothing: it exists only so that the DT_NEEDED
 * entry of the closed libcamdrv.so keeps resolving after the stock file is
 * left out of the image.  SPEC.md section 6 carries the evidence.
 */
