// SPDX-License-Identifier: Apache-2.0
/* MTK CCMNI data-interface configuration; see SPEC.md §9. */
#ifndef MTKOSS_RIL_CCMNI_H
#define MTKOSS_RIL_CCMNI_H

#include <stddef.h>

int ccmni_name(int cid, char* buf, size_t len);
int ccmni_up(const char* ifname);
int ccmni_down(const char* ifname);
int ccmni_set_v4(const char* ifname, const char* address);
int ccmni_set_v6(const char* ifname, const char* address);
int ccmni_configure(const char* ifname, const char* v4, const char* v6);

#endif /* MTKOSS_RIL_CCMNI_H */
