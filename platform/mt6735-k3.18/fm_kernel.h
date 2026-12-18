// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI of the MediaTek MT6735/MT6737 FM driver on the 3.18 kernel.
 * Line references are to drivers/misc/mediatek/fmradio/ in the kernel tree:
 *   core/fm_module.c, core/fm_main.c, inc/fm_ioctl.h, inc/fm_main.h,
 *   inc/fm_rds.h, inc/fm_interface.h, inc/fm_typedef.h, inc/fm_config.h,
 *   mt6627/inc/mt6627_fm_cust_cfg.h.
 */
#ifndef MTKOSS_FM_KERNEL_H
#define MTKOSS_FM_KERNEL_H

#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>

typedef int8_t fm_s8;
typedef int16_t fm_s16;
typedef int32_t fm_s32;
typedef int64_t fm_s64;
typedef uint8_t fm_u8;
typedef uint16_t fm_u16;
typedef uint32_t fm_u32;
typedef uint64_t fm_u64;

typedef enum fm_bool { fm_false = 0, fm_true = 1 } fm_bool;

/* Device nodes: FM_NAME "fm" is the char device name (fm_main.h:13,
 * device_create at fm_module.c:1442) and the proc entry name
 * (FM_PROC_FILE at fm_module.c:18, proc_create at fm_module.c:1480). */
#define FM_NAME "fm"
#define FM_DEVICE_NAME "/dev/fm"
#define FM_PROC_PATH "/proc/fm"

/* fm_main.h:51: RDS_SUPPORT returns this enabled value. */
#define FM_RDS_ENABLE 0x01

/* Driver error codes returned by ioctls (fm_main.h:55-62). */
#define FM_SUCCESS 0
#define FM_FAILED 1
#define FM_EPARM 2
#define FM_BADSTATUS 3
#define FM_TUNE_FAILED 4
#define FM_SEEK_FAILED 5
#define FM_BUSY 6
#define FM_SCAN_FAILED 7

/* Bands (fm_config.h:11-16), spaces (fm_config.h:48-56) and seek
 * directions (fm_config.h:65-66). The reference kernel leaves
 * CONFIG_MTK_FM_50KHZ_SUPPORT unset, so FM_SPACE_DEFAULT is 100 kHz
 * (fm_config.h:56). */
#define FM_BAND_UNKNOWN 0
#define FM_BAND_UE 1
#define FM_BAND_JAPAN 2
#define FM_BAND_JAPANW 3
#define FM_BAND_SPECIAL 4
#define FM_BAND_DEFAULT FM_BAND_UE

#define FM_UE_FREQ_MIN 875
#define FM_UE_FREQ_MAX 1080
#define FM_JP_FREQ_MIN 760
#define FM_JP_FREQ_MAX 1080

/* Frequencies used by the JNI policy layer are in 10 kHz units
 * (fm_main.c:703-712 multiplies the band limits by 10 when the 50 kHz
 * option is off). */
#define FM_UE_FREQ_MIN_10K 8750
#define FM_UE_FREQ_MAX_10K 10800
#define FM_JP_FREQ_MIN_10K 7600
#define FM_JP_FREQ_MAX_10K 9600
#define FM_JPW_FREQ_MAX_10K 10800
#define FM_FREQ_MIN_10K 7600
#define FM_FREQ_MAX_10K 10800

#define FM_SPACE_UNKNOWN 0
#define FM_SPACE_100K 1
#define FM_SPACE_200K 2
#define FM_SPACE_50K 5
#define FM_SPACE_DEFAULT FM_SPACE_100K

#define FM_SEEK_UP 0
#define FM_SEEK_DOWN 1
#define FM_SEEKTH_LEVEL_DEFAULT 4
/* parm.space value 1 used by the stock JNI (FM_SPACE_100K, fm_config.h:49). */
#define FM_SEEK_SPACE FM_SPACE_100K

/* Scan sort order (mt6627_fm_cust_cfg.h:5-10). */
#define FM_SCAN_SORT_NON 0
#define FM_SCAN_SORT_UP 1
#define FM_SCAN_SORT_DOWN 2
#define FM_SCAN_SORT_MAX 3

/* hilo field values used by the stock JNI (fm_tune_parm.hilo; the kernel
 * treats 0 as no automatic hi/lo, mt6627_fm_cust_cfg.h:43-44). */
#define FM_AUTO_HILO_OFF 0
#define FM_AUTO_HILO_ON 1

/* fm_main.h:64-70 */
struct fm_tune_parm {
    fm_u8 err;
    fm_u8 band;
    fm_u8 space;
    fm_u8 hilo;
    fm_u16 freq;
};

/* fm_main.h:72-80 */
struct fm_seek_parm {
    fm_u8 err;
    fm_u8 band;
    fm_u8 space;
    fm_u8 hilo;
    fm_u8 seekdir;
    fm_u8 seekth;
    fm_u16 freq;
};

/* fm_main.h:93-101 */
struct fm_scan_parm {
    fm_u8 err;
    fm_u8 band;
    fm_u8 space;
    fm_u8 hilo;
    fm_u16 freq;
    fm_u16 ScanTBL[16];
    fm_u16 ScanTBLSize;
};

/* fm_main.h:104-114 */
struct fm_cqi {
    fm_s32 ch;
    fm_s32 rssi;
    fm_s32 reserve;
};

struct fm_cqi_req {
    fm_u16 ch_num;
    fm_s32 buf_size;
    fm_s8* cqi_buf;
};

/* fm_main.h:116-119 */
struct fm_ch_rssi {
    fm_u16 freq;
    fm_s32 rssi;
};

/* fm_main.h:121-129 */
enum fm_scan_cmd_t {
    FM_SCAN_CMD_INIT = 0,
    FM_SCAN_CMD_START,
    FM_SCAN_CMD_GET_NUM,
    FM_SCAN_CMD_GET_CH,
    FM_SCAN_CMD_GET_RSSI,
    FM_SCAN_CMD_GET_CH_RSSI,
    FM_SCAN_CMD_MAX
};

/* fm_main.h:131-154 (the same layout is exchanged by SCAN_NEW/SEEK_NEW/
 * TUNE_NEW, though the stock JNI uses the software scan path). */
struct fm_scan_t {
    enum fm_scan_cmd_t cmd;
    int ret;
    uint16_t lower;
    uint16_t upper;
    int space;
    int num;
    void* priv;
    int sr_size;
    union {
        uint16_t* ch_buf;
        int* rssi_buf;
        struct fm_ch_rssi* ch_rssi_buf;
    } sr;
};

struct fm_seek_t {
    int ret;
    uint16_t freq;
    uint16_t lower;
    uint16_t upper;
    int space;
    int dir;
    int th;
    void* priv;
};

struct fm_tune_t {
    int ret;
    uint16_t freq;
    uint16_t lower;
    uint16_t upper;
    int space;
    void* priv;
};

/* fm_main.h:299-303 */
struct fm_softmute_tune_t {
    fm_s32 rssi;
    fm_u16 freq;
    fm_bool valid;
};

/* fm_main.h:176-179 */
struct fm_rssi_req {
    uint16_t num;
    uint16_t read_cnt;
    struct fm_ch_rssi cr[16 * 16];
};

/* fm_interface.h:38-44 */
struct fm_hw_info {
    int chip_id;
    int eco_ver;
    int rom_ver;
    int patch_ver;
    int reserve;
};

/* fm_main.h:304-308 */
struct fm_search_threshold_t {
    fm_s32 th_type;
    fm_s32 th_val;
    fm_s32 reserve;
};

/* fm_interface.h:50-94: I2S setting and audio info. */
struct fm_i2s_setting {
    int onoff;
    int mode;
    int sample;
};

typedef enum { FM_I2S_ON = 0, FM_I2S_OFF, FM_I2S_STATE_ERR } fm_i2s_state_e;

typedef enum { FM_I2S_MASTER = 0, FM_I2S_SLAVE, FM_I2S_MODE_ERR } fm_i2s_mode_e;

typedef enum { FM_I2S_32K = 0, FM_I2S_44K, FM_I2S_48K, FM_I2S_SR_ERR } fm_i2s_sample_e;

typedef struct fm_i2s_info {
    int status;
    int mode;
    int rate;
} fm_i2s_info_t;

typedef enum { FM_AUD_ANALOG = 0, FM_AUD_I2S = 1, FM_AUD_MRGIF = 2, FM_AUD_ERR } fm_audio_path_e;

typedef enum { FM_I2S_PAD_CONN = 0, FM_I2S_PAD_IO = 1, FM_I2S_PAD_ERR } fm_i2s_pad_sel_e;

typedef struct fm_audio_info {
    fm_audio_path_e aud_path;
    fm_i2s_info_t i2s_info;
    fm_i2s_pad_sel_e i2s_pad;
} fm_audio_info_t;

/* fm_main.h:234-237 */
typedef struct {
    int freq;
    int rssi;
} fm_desense_check_t;

/* RDS data structures (fm_rds.h:66-153), 688 bytes on the wire. */
typedef struct {
    uint8_t TP;
    uint8_t TA;
    uint8_t Music;
    uint8_t Stereo;
    uint8_t Artificial_Head;
    uint8_t Compressed;
    uint8_t Dynamic_PTY;
    uint8_t Text_AB;
    uint32_t flag_status;
} RDSFlag_Struct;

typedef struct {
    uint16_t Month;
    uint16_t Day;
    uint16_t Year;
    uint16_t Hour;
    uint16_t Minute;
    uint8_t Local_Time_offset_signbit;
    uint8_t Local_Time_offset_half_hour;
} CT_Struct;

typedef struct {
    int16_t AF_Num;
    int16_t AF[2][25];
    uint8_t Addr_Cnt;
    uint8_t isMethod_A;
    uint8_t isAFNum_Get;
} AF_Info;

typedef struct {
    uint8_t PS[4][8];
    uint8_t Addr_Cnt;
} PS_Info;

typedef struct {
    uint8_t TextData[4][64];
    uint8_t GetLength;
    uint8_t isRTDisplay;
    uint8_t TextLength;
    uint8_t isTypeA;
    uint8_t BufCnt;
    uint16_t Addr_Cnt;
} RT_Info;

/* fm_rds.h:111-115, 117-134 */
struct rds_raw_data {
    int dirty;
    int len;
    uint8_t data[146];
};

struct rds_group_cnt {
    unsigned int total;
    unsigned int groupA[16];
    unsigned int groupB[16];
};

enum rds_group_cnt_opcode {
    RDS_GROUP_CNT_READ = 0,
    RDS_GROUP_CNT_WRITE,
    RDS_GROUP_CNT_RESET,
    RDS_GROUP_CNT_MAX
};

struct rds_group_cnt_req {
    int err;
    enum rds_group_cnt_opcode op;
    struct rds_group_cnt gc;
};

typedef struct {
    CT_Struct CT;
    RDSFlag_Struct RDSFlag;
    uint16_t PI;
    uint8_t Switch_TP;
    uint8_t PTY;
    AF_Info AF_Data;
    AF_Info AFON_Data;
    uint8_t Radio_Page_Code;
    uint16_t Program_Item_Number_Code;
    uint8_t Extend_Country_Code;
    uint16_t Language_Code;
    PS_Info PS_Data;
    uint8_t PS_ON[8];
    RT_Info RT_Data;
    uint16_t event_status;
    struct rds_group_cnt gc;
} RDSData_Struct;

/* fm_rds.h:157-166, 168-183 */
#define RDS_FLAG_IS_TP 0x0001
#define RDS_FLAG_IS_TA 0x0002
#define RDS_FLAG_IS_MUSIC 0x0004
#define RDS_FLAG_IS_STEREO 0x0008
#define RDS_FLAG_IS_ARTIFICIAL_HEAD 0x0010
#define RDS_FLAG_IS_COMPRESSED 0x0020
#define RDS_FLAG_IS_DYNAMIC_PTY 0x0040
#define RDS_FLAG_TEXT_AB 0x0080

#define RDS_EVENT_FLAGS 0x0001
#define RDS_EVENT_PI_CODE 0x0002
#define RDS_EVENT_PTY_CODE 0x0004
#define RDS_EVENT_PROGRAMNAME 0x0008
#define RDS_EVENT_UTCDATETIME 0x0010
#define RDS_EVENT_LOCDATETIME 0x0020
#define RDS_EVENT_LAST_RADIOTEXT 0x0040
#define RDS_EVENT_AF 0x0080
#define RDS_EVENT_AF_LIST 0x0100
#define RDS_EVENT_AFON_LIST 0x0200
#define RDS_EVENT_TAON 0x0400
#define RDS_EVENT_TAON_OFF 0x0800
#define RDS_EVENT_RDS 0x2000
#define RDS_EVENT_NO_RDS 0x4000
#define RDS_EVENT_RDS_TIMER 0x8000

/* Register / test parameter structures (fm_main.h:251-273). */
struct fm_ctl_parm {
    uint8_t err;
    uint8_t addr;
    uint16_t val;
    uint16_t rw_flag;
};

struct fm_em_parm {
    uint16_t group_idx;
    uint16_t item_idx;
    uint32_t item_value;
};

struct fm_top_rw_parm {
    uint8_t err;
    uint8_t rw_flag;
    uint16_t addr;
    uint32_t val;
};

struct fm_host_rw_parm {
    uint8_t err;
    uint8_t rw_flag;
    uint32_t addr;
    uint32_t val;
};

/* Ioctl requests, fm_ioctl.h:7-91. */
#define FM_IOC_MAGIC 0xf5

#define FM_IOCTL_POWERUP _IOWR(FM_IOC_MAGIC, 0, struct fm_tune_parm*)
#define FM_IOCTL_POWERDOWN _IOWR(FM_IOC_MAGIC, 1, int32_t*)
#define FM_IOCTL_TUNE _IOWR(FM_IOC_MAGIC, 2, struct fm_tune_parm*)
#define FM_IOCTL_SEEK _IOWR(FM_IOC_MAGIC, 3, struct fm_seek_parm*)
#define FM_IOCTL_SETVOL _IOWR(FM_IOC_MAGIC, 4, uint32_t*)
#define FM_IOCTL_GETVOL _IOWR(FM_IOC_MAGIC, 5, uint32_t*)
#define FM_IOCTL_MUTE _IOWR(FM_IOC_MAGIC, 6, uint32_t*)
#define FM_IOCTL_GETRSSI _IOWR(FM_IOC_MAGIC, 7, int32_t*)
#define FM_IOCTL_SCAN _IOWR(FM_IOC_MAGIC, 8, struct fm_scan_parm*)
#define FM_IOCTL_STOP_SCAN _IO(FM_IOC_MAGIC, 9)
#define FM_IOCTL_GETCHIPID _IOWR(FM_IOC_MAGIC, 10, uint16_t*)
#define FM_IOCTL_EM_TEST _IOWR(FM_IOC_MAGIC, 11, struct fm_em_parm*)
#define FM_IOCTL_RW_REG _IOWR(FM_IOC_MAGIC, 12, struct fm_ctl_parm*)
#define FM_IOCTL_GETMONOSTERO _IOWR(FM_IOC_MAGIC, 13, uint16_t*)
#define FM_IOCTL_GETCURPAMD _IOWR(FM_IOC_MAGIC, 14, uint16_t*)
#define FM_IOCTL_GETGOODBCNT _IOWR(FM_IOC_MAGIC, 15, uint16_t*)
#define FM_IOCTL_GETBADBNT _IOWR(FM_IOC_MAGIC, 16, uint16_t*)
#define FM_IOCTL_GETBLERRATIO _IOWR(FM_IOC_MAGIC, 17, uint16_t*)
#define FM_IOCTL_RDS_ONOFF _IOWR(FM_IOC_MAGIC, 18, uint16_t*)
#define FM_IOCTL_RDS_SUPPORT _IOWR(FM_IOC_MAGIC, 19, int32_t*)
#define FM_IOCTL_POWERUP_TX _IOWR(FM_IOC_MAGIC, 20, struct fm_tune_parm*)
#define FM_IOCTL_TUNE_TX _IOWR(FM_IOC_MAGIC, 21, struct fm_tune_parm*)
#define FM_IOCTL_RDS_TX _IOWR(FM_IOC_MAGIC, 22, struct fm_rds_tx_parm*)
#define FM_IOCTL_RDS_SIM_DATA _IOWR(FM_IOC_MAGIC, 23, uint32_t*)
#define FM_IOCTL_IS_FM_POWERED_UP _IOWR(FM_IOC_MAGIC, 24, uint32_t*)
#define FM_IOCTL_TX_SUPPORT _IOWR(FM_IOC_MAGIC, 25, int32_t*)
#define FM_IOCTL_RDSTX_SUPPORT _IOWR(FM_IOC_MAGIC, 26, int32_t*)
#define FM_IOCTL_RDSTX_ENABLE _IOWR(FM_IOC_MAGIC, 27, int32_t*)
#define FM_IOCTL_TX_SCAN _IOWR(FM_IOC_MAGIC, 28, struct fm_tx_scan_parm*)
#define FM_IOCTL_OVER_BT_ENABLE _IOWR(FM_IOC_MAGIC, 29, int32_t*)
#define FM_IOCTL_ANA_SWITCH _IOWR(FM_IOC_MAGIC, 30, int32_t*)
#define FM_IOCTL_GETCAPARRAY _IOWR(FM_IOC_MAGIC, 31, int32_t*)
#define FM_IOCTL_I2S_SETTING _IOWR(FM_IOC_MAGIC, 33, struct fm_i2s_setting*)
#define FM_IOCTL_RDS_GROUPCNT _IOWR(FM_IOC_MAGIC, 34, struct rds_group_cnt_req*)
#define FM_IOCTL_RDS_GET_LOG _IOWR(FM_IOC_MAGIC, 35, struct rds_raw_data*)
#define FM_IOCTL_SCAN_GETRSSI _IOWR(FM_IOC_MAGIC, 36, struct fm_rssi_req*)
#define FM_IOCTL_SETMONOSTERO _IOWR(FM_IOC_MAGIC, 37, int32_t)
#define FM_IOCTL_RDS_BC_RST _IOWR(FM_IOC_MAGIC, 38, int32_t*)
#define FM_IOCTL_CQI_GET _IOWR(FM_IOC_MAGIC, 39, struct fm_cqi_req*)
#define FM_IOCTL_GET_HW_INFO _IOWR(FM_IOC_MAGIC, 40, struct fm_hw_info*)
#define FM_IOCTL_GET_I2S_INFO _IOWR(FM_IOC_MAGIC, 41, fm_i2s_info_t*)
#define FM_IOCTL_IS_DESE_CHAN _IOWR(FM_IOC_MAGIC, 42, int32_t*)
#define FM_IOCTL_TOP_RDWR _IOWR(FM_IOC_MAGIC, 43, struct fm_top_rw_parm*)
#define FM_IOCTL_HOST_RDWR _IOWR(FM_IOC_MAGIC, 44, struct fm_host_rw_parm*)
#define FM_IOCTL_PRE_SEARCH _IOWR(FM_IOC_MAGIC, 45, int32_t)
#define FM_IOCTL_RESTORE_SEARCH _IOWR(FM_IOC_MAGIC, 46, int32_t)
#define FM_IOCTL_SET_SEARCH_THRESHOLD _IOWR(FM_IOC_MAGIC, 47, struct fm_search_threshold_t*)
#define FM_IOCTL_GET_AUDIO_INFO _IOWR(FM_IOC_MAGIC, 48, fm_audio_info_t*)
#define FM_IOCTL_SCAN_NEW _IOWR(FM_IOC_MAGIC, 60, struct fm_scan_t*)
#define FM_IOCTL_SEEK_NEW _IOWR(FM_IOC_MAGIC, 61, struct fm_seek_t*)
#define FM_IOCTL_TUNE_NEW _IOWR(FM_IOC_MAGIC, 62, struct fm_tune_t*)
#define FM_IOCTL_SOFT_MUTE_TUNE _IOWR(FM_IOC_MAGIC, 63, struct fm_softmute_tune_t*)
#define FM_IOCTL_DESENSE_CHECK _IOWR(FM_IOC_MAGIC, 64, fm_desense_check_t*)
#define FM_IOCTL_DUMP_REG _IO(FM_IOC_MAGIC, 0xFF)

/* The 12 de-sense frequencies checked by mt6627_is_dese_chan()
 * (mt6627_fm_lib.c:1737-1740); frequencies 640..1080 are multiplied by 10
 * first (mt6627_fm_lib.c:1760-1781). */
#define FM_DESE_CHAN_FREQ_COUNT 12
#define FM_DESE_CHAN_FREQS \
    { 6910, 7680, 7800, 9210, 9220, 9230, 9600, 9980, 9990, 10400, 10750, 10760 }

#if defined(__cplusplus)
#define FM_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define FM_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#else
#define FM_STATIC_ASSERT(cond, msg)
#endif

FM_STATIC_ASSERT(sizeof(struct fm_tune_parm) == 6, "fm_tune_parm layout");
FM_STATIC_ASSERT(sizeof(struct fm_seek_parm) == 8, "fm_seek_parm layout");
FM_STATIC_ASSERT(sizeof(struct fm_softmute_tune_t) == 12, "fm_softmute_tune_t layout");
FM_STATIC_ASSERT(sizeof(fm_desense_check_t) == 8, "fm_desense_check_t layout");
FM_STATIC_ASSERT(sizeof(fm_audio_info_t) == 20, "fm_audio_info_t layout");
FM_STATIC_ASSERT(sizeof(RDSData_Struct) == 688, "rds_t layout");
FM_STATIC_ASSERT(offsetof(RDSData_Struct, PI) == 0x18, "rds_t.PI");
FM_STATIC_ASSERT(offsetof(RDSData_Struct, PS_Data) + 3 * 8 == 0x110, "rds_t.PS[3]");
FM_STATIC_ASSERT(offsetof(RDSData_Struct, RT_Data) + 3 * 64 == 0x1e2, "rds_t.TextData[3]");
FM_STATIC_ASSERT(offsetof(RDSData_Struct, RT_Data) + offsetof(RT_Info, TextLength) == 0x224,
                 "rds_t.TextLength");
FM_STATIC_ASSERT(offsetof(RDSData_Struct, event_status) == 0x22a, "rds_t.event_status");

#endif /* MTKOSS_FM_KERNEL_H */
