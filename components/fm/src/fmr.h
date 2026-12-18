// SPDX-License-Identifier: Apache-2.0
/*
 * FM JNI library interfaces, matching the exported ABI of the stock
 * libfmjni.so (components/fm/SPEC.md section 2).
 */
#ifndef MTKOSS_FMR_H
#define MTKOSS_FMR_H

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>

#include "fm_cust.h"
#include "fm_defaults.h"
#include "fm_kernel.h"

#define CUST_LIB_NAME "libfmcust.so"

struct fm_cbk_tbl {
    int (*open_dev)(const char* pname, int* fd);
    int (*close_dev)(int fd);
    int (*pwr_up)(int fd, int band, int freq);
    int (*pwr_down)(int fd, int type);
    int (*seek)(int fd, int* freq, int band, int dir, int lev);
    int (*scan)(int fd, uint16_t* tbl, int* num, int band, int sort);
    int (*stop_scan)(int fd);
    int (*tune)(int fd, int freq, int band);
    int (*set_mute)(int fd, int mute);
    int (*is_rdsrx_support)(int fd, int* supt);
    int (*turn_on_off_rds)(int fd, int onoff);
    int (*get_chip_id)(int fd, int* chipid);
    int (*read_rds_data)(int fd, RDSData_Struct* rds, uint16_t* rds_status);
    int (*get_ps)(int fd, RDSData_Struct* rds, uint8_t** ps, int* ps_len);
    int (*get_rt)(int fd, RDSData_Struct* rds, uint8_t** rt, int* rt_len);
    int (*active_af)(int fd, RDSData_Struct* rds, int band, uint16_t cur_freq, uint16_t* ret_freq);
    int (*ana_switch)(int fd, int antenna);
    int (*soft_mute_tune)(int fd, fm_softmute_tune_t* para);
    int (*desense_check)(int fd, int freq, int rssi);
    int (*pre_search)(int fd);
    int (*restore_search)(int fd);
};

typedef int (*CUST_func_type)(struct CUST_cfg_ds*);
typedef void (*init_func_type)(struct fm_cbk_tbl*);

struct fmr_ds {
    int fd;
    int err;
    uint16_t cur_freq;
    uint16_t backup_freq;
    void* priv;
    void* custom_handler;
    struct CUST_cfg_ds cfg_data;
    struct fm_cbk_tbl tbl;
    CUST_func_type get_cfg;
    void* init_handler;
    init_func_type init_func;
    RDSData_Struct rds;
    struct fm_hw_info hw_info;
    fm_bool scan_stop;
};

enum fmr_err_em {
    ERR_SUCCESS = 1000,
    ERR_INVALID_BUF,
    ERR_INVALID_PARA,
    ERR_STP,
    ERR_GET_MUTEX,
    ERR_FW_NORES,
    ERR_RDS_CRC,
    ERR_INVALID_FD,
    ERR_UNSUPPORT_CHIP,
    ERR_LD_LIB,
    ERR_FIND_CUST_FNUC,
    ERR_UNINIT,
    ERR_NO_MORE_IDX,
    ERR_RDS_NO_DATA,
    ERR_UNSUPT_SHORTANA,
    ERR_MAX
};

enum fmr_rds_onoff { FMR_RDS_ON = 0, FMR_RDS_OFF, FMR_MAX };

typedef enum { FM_LONG_ANA = 0, FM_SHORT_ANA } fm_antenna_type;

#define CQI_CH_NUM_MAX 255
#define CQI_CH_NUM_MIN 0

char* FMR_strerr();
void FMR_seterr(int err);

int FMR_init(void);
int FMR_get_cfgs(int idx);
int FMR_chk_cfg_data(int idx);
int FMR_open_dev(int idx);
int FMR_close_dev(int idx);
int FMR_pwr_up(int idx, int freq);
int FMR_pwr_down(int idx, int type);
int FMR_seek(int idx, int start_freq, int dir, int* ret_freq);
int FMR_scan(int idx, uint16_t* tbl, int* num);
int FMR_stop_scan(int idx);
int FMR_tune(int idx, int freq);
int FMR_set_mute(int idx, int mute);
int FMR_is_rdsrx_support(int idx, int* supt);
int FMR_turn_on_off_rds(int idx, int onoff);
int FMR_get_chip_id(int idx, int* chipid);
int FMR_read_rds_data(int idx, uint16_t* rds_status);
int FMR_get_ps(int idx, uint8_t** ps, int* ps_len);
int FMR_get_rt(int idx, uint8_t** rt, int* rt_len);
int FMR_active_af(int idx, uint16_t* ret_freq);
int FMR_seek_Channel(int idx, int start_freq, int min_freq, int max_freq, int band_channel_no,
                     int seek_space, int dir, int* ret_freq, int* rssi_tmp);
int FMR_scan_Channels(int idx, uint16_t* scan_tbl, int* max_cnt, fm_s32 band_channel_no,
                      fm_u16 Start_Freq, fm_u8 seek_space, fm_u8 NF_Space);
fm_bool FMR_DensenseDetect(fm_s32 idx, fm_u16 ChannelNo, fm_s32 RSSI);
fm_bool FMR_SevereDensense(fm_u16 ChannelNo, fm_s32 RSSI);
int FMR_ana_switch(int idx, int antenna);
int FMR_Pre_Search(int idx);
int FMR_Restore_Search(int idx);

int COM_open_dev(const char* pname, int* fd);
int COM_close_dev(int fd);
int COM_pwr_up(int fd, int band, int freq);
int COM_pwr_down(int fd, int type);
int COM_seek(int fd, int* freq, int band, int dir, int lev);
int COM_Soft_Mute_Tune(int fd, fm_softmute_tune_t* para);
int COM_tune(int fd, int freq, int band);
int COM_set_mute(int fd, int mute);
int COM_is_fm_pwrup(int fd, int* pwrup);
int COM_is_rdsrx_support(int fd, int* supt);
int COM_turn_on_off_rds(int fd, int onoff);
int COM_get_chip_id(int fd, int* chipid);
int COM_read_rds_data(int fd, RDSData_Struct* rds, uint16_t* rds_status);
int COM_get_pi(int fd, RDSData_Struct* rds, uint16_t* pi);
int COM_get_ps(int fd, RDSData_Struct* rds, uint8_t** ps, int* ps_len);
int COM_get_rt(int fd, RDSData_Struct* rds, uint8_t** rt, int* rt_len);
int COM_active_af(int fd, RDSData_Struct* rds, int band, uint16_t cur_freq, uint16_t* ret_freq);
void COM_change_string(uint8_t* str, int len);
int COM_get_cqi(int fd, int num, char* buf, int buf_len);
int COM_ana_switch(int fd, int antenna);
int COM_is_dese_chan(int fd, int freq);
int COM_desense_check(int fd, int freq, int rssi);
int COM_pre_search(int fd);
int COM_restore_search(int fd);
void FM_interface_init(struct fm_cbk_tbl* cbk_tbl);

#define FMR_ASSERT(a)                           \
    do {                                        \
        if ((a) == NULL) {                      \
            LOGE("%s,invalid buf\n", __func__); \
            return -ERR_INVALID_BUF;            \
        }                                       \
    } while (0)

#ifdef __cplusplus
extern "C" {
#endif
int __android_log_print(int prio, const char* tag, const char* fmt, ...);
#ifdef __cplusplus
}
#endif

#ifndef LOG_TAG
#define LOG_TAG "FMLIB"
#endif

#define LOGV(...) __android_log_print(2, LOG_TAG, __VA_ARGS__)
#define LOGD(...) __android_log_print(3, LOG_TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(4, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(5, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(6, LOG_TAG, __VA_ARGS__)

FM_STATIC_ASSERT(sizeof(struct CUST_cfg_ds) == 44, "CUST_cfg_ds layout");
FM_STATIC_ASSERT(sizeof(struct fmr_ds) == 872, "fmr_ds layout");

#endif /* MTKOSS_FMR_H */
