// SPDX-License-Identifier: Apache-2.0
/*
 * Compile-time and run-time check of the FM platform ABI header.
 * tests/run.sh compares the printed values with the kernel header values
 * cited in platform/mt6735-k3.18/fm_kernel.h.
 */
#include <stdio.h>

#include "fm_defaults.h"
#include "fm_kernel.h"

FM_STATIC_ASSERT(FM_IOCTL_POWERUP == 0xc004f500, "POWERUP request");
FM_STATIC_ASSERT(FM_IOCTL_POWERDOWN == 0xc004f501, "POWERDOWN request");
FM_STATIC_ASSERT(FM_IOCTL_TUNE == 0xc004f502, "TUNE request");
FM_STATIC_ASSERT(FM_IOCTL_SEEK == 0xc004f503, "SEEK request");
FM_STATIC_ASSERT(FM_IOCTL_MUTE == 0xc004f506, "MUTE request");
FM_STATIC_ASSERT(FM_IOCTL_GETCHIPID == 0xc004f50a, "GETCHIPID request");
FM_STATIC_ASSERT(FM_IOCTL_SOFT_MUTE_TUNE == 0xc004f53f, "SOFT_MUTE_TUNE request");
FM_STATIC_ASSERT(FM_IOCTL_DESENSE_CHECK == 0xc004f540, "DESENSE_CHECK request");
FM_STATIC_ASSERT(FM_IOCTL_GET_AUDIO_INFO == 0xc004f530, "GET_AUDIO_INFO request");
FM_STATIC_ASSERT(sizeof(struct fm_tune_parm) == 6, "fm_tune_parm size");
FM_STATIC_ASSERT(sizeof(struct fm_seek_parm) == 8, "fm_seek_parm size");
FM_STATIC_ASSERT(sizeof(struct fm_softmute_tune_t) == 12, "fm_softmute_tune_t size");
FM_STATIC_ASSERT(sizeof(fm_desense_check_t) == 8, "fm_desense_check_t size");
FM_STATIC_ASSERT(sizeof(fm_audio_info_t) == 20, "fm_audio_info_t size");
FM_STATIC_ASSERT(sizeof(RDSData_Struct) == 688, "rds_t size");

int main(void) {
    printf("powerup=0x%08lx\n", (unsigned long)FM_IOCTL_POWERUP);
    printf("powerdown=0x%08lx\n", (unsigned long)FM_IOCTL_POWERDOWN);
    printf("tune=0x%08lx\n", (unsigned long)FM_IOCTL_TUNE);
    printf("seek=0x%08lx\n", (unsigned long)FM_IOCTL_SEEK);
    printf("mute=0x%08lx\n", (unsigned long)FM_IOCTL_MUTE);
    printf("getchipid=0x%08lx\n", (unsigned long)FM_IOCTL_GETCHIPID);
    printf("soft_mute_tune=0x%08lx\n", (unsigned long)FM_IOCTL_SOFT_MUTE_TUNE);
    printf("desense_check=0x%08lx\n", (unsigned long)FM_IOCTL_DESENSE_CHECK);
    printf("get_audio_info=0x%08lx\n", (unsigned long)FM_IOCTL_GET_AUDIO_INFO);
    printf("tune_parm=%zu seek_parm=%zu softmute=%zu desense=%zu audio_info=%zu rds=%zu\n",
           sizeof(struct fm_tune_parm), sizeof(struct fm_seek_parm),
           sizeof(struct fm_softmute_tune_t), sizeof(fm_desense_check_t), sizeof(fm_audio_info_t),
           sizeof(RDSData_Struct));
    printf("rds_offsets pi=%zu ps3=%zu text3=%zu textlen=%zu event=%zu\n",
           offsetof(RDSData_Struct, PI), offsetof(RDSData_Struct, PS_Data) + 3 * 8,
           offsetof(RDSData_Struct, RT_Data) + 3 * 64,
           offsetof(RDSData_Struct, RT_Data) + offsetof(RT_Info, TextLength),
           offsetof(RDSData_Struct, event_status));
    printf("default_chip=0x%04x default_property=%s\n", FM_DEFAULT_CHIP_ID,
           FM_DEFAULT_CHIPID_PROPERTY);
    return 0;
}
