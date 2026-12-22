// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI of the MediaTek FM driver on the 4.9 kernel. The headers under
 * drivers/misc/mediatek/fmradio (inc/, mt6627/inc/) and core/fm_main.c are the
 * same as in the 3.18 kernel, core/fm_module.c differs in one line that does not
 * touch the ABI, so the 3.18 header and its line references hold here too.
 */
#include "../mt6735-k3.18/fm_kernel.h"
