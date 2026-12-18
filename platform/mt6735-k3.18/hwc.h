// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI for the MTK MT6735/MT6737 display stack on the 3.18 kernel.
 * The display session, sync and framebuffer interfaces live in separate
 * headers; every value cites the kernel source it comes from.
 */
#pragma once

#include "hwc_chip.h"
#include "hwc_disp.h"
#include "hwc_defaults.h"
#include "hwc_fb.h"
#include "hwc_misc.h"
#include "hwc_sync.h"
