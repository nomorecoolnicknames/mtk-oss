// SPDX-License-Identifier: Apache-2.0
/*
 * Shared test-world definitions for the hwc differential tests: platform ABI,
 * the phone's handle layout and the ld_preload tap entry points.
 */
#pragma once

#include "graphics_ion.h"
#include "hwc.h"
#include "hwc_config.h"

/* gralloc_extra attribute numbers (libgralloc_extra ABI). */
#define GE_GET_ION_FD 1
#define GE_GET_FB_MVA 2
#define GE_GET_SECURE_HANDLE 3
#define GE_GET_ION_CLIENT 4
#define GE_GET_ION_HANDLE 5
#define GE_GET_WIDTH 10
#define GE_GET_HEIGHT 11
#define GE_GET_STRIDE 12
#define GE_GET_VERTICAL_STRIDE 13
#define GE_GET_ALLOC_SIZE 14
#define GE_GET_FORMAT 15
#define GE_GET_USAGE 16
#define GE_GET_VERTICAL_2ND_STRIDE 17
#define GE_GET_BYTE_2ND_STRIDE 18
#define GE_GET_SF_INFO 100
#define GE_GET_IOCTL_ION_DEBUG 101
#define GE_GET_SECURE_HANDLE_HWC 102
#define GE_GET_ROTATE_INFO 103
#define GE_GET_GPU_COMPRESSION_INFO 104
#define GE_GET_ORIENTATION 105
#define GE_GET_HDR_INFO 106
#define GE_PERFORM_SET_SF_INFO 100
#define GE_PERFORM_SET_ION_DEBUG 101

#define GE_OK 0
#define GE_NOT_SUPPORTED 2

/* Names used by the tap for the platform ABI types. */
#define tap_ion_allocation_data ion_allocation_data
#define tap_ion_fd_data ion_fd_data
#define tap_ion_handle_data ion_handle_data
#define tap_ion_custom_data ion_custom_data
#define tap_ion_mm_sf_buf_info ion_mm_sf_buf_info
#define tap_ion_mm_buf_debug_info ion_mm_buf_debug_info
#define tap_ion_mm_data ion_mm_data
#define tap_ion_sys_get_phys_param ion_sys_get_phys_param
#define tap_ion_sys_data ion_sys_data
#define tap_sync_fence_info_data sync_fence_info_data
#define tap_sync_merge_data sync_merge_data
#define tap_sw_sync_create_fence_data sw_sync_create_fence_data

int hwctap_fence_tag(int fd, char* buf, int n);
int hwctap_fence_signalled(int fd);
int hwctap_fence_state(int fd);
void hwctap_fence_stats(int* created, int* open_unsignalled, int* open_signalled, int* closed);
int hwctap_is_ion_fd(int fd);
int hwctap_fence_id(int fd);
int hwctap_fence_is_open(int id);
/* one panel vertical sync: the kernel releases the frame's present fence there
 * (tests/tap/tap.c, primary_display.c:4790-4822) */
void hwctap_vsync_tick(void);
