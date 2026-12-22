// SPDX-License-Identifier: Apache-2.0
/*
 * Open replacement for libbwc.so (bandwidth control). The C++ API, profile
 * tables, SMI/EMI sysfs protocol and MMDVFS parser are specified in SPEC.md
 * part 2.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>

#include <android/log.h>

#include "media_bwc.h"
#include "media_defaults.h"
#include "media_stock_generated.h"
#include "mtkoss_config.h"

/* Every 64-bit stock library returns the real results; only the 32-bit MT6757
 * one loses them (setter_return, _Profile_Add). */
#ifdef __LP64__
#undef MEDIA_BWC_SETTER_RETURNS_HELPER_RESULT
#define MEDIA_BWC_SETTER_RETURNS_HELPER_RESULT 1
#undef MEDIA_BWC_PROFILE_ADD_RETURNS_LOG
#define MEDIA_BWC_PROFILE_ADD_RETURNS_LOG 1
#endif

#define MEDIA_CONFIG_KEY_MONITOR_SMI_BW_STATE "monitor_smi_bw_state"
#define MEDIA_CONFIG_KEY_MONITOR_HWC_MAX_PIXEL "monitor_hwc_max_pixel"

typedef enum {
    BWCPT_NONE = 0,
    BWCPT_VIDEO_NORMAL,
    BWCPT_CAMERA_PREVIEW,
    BWCPT_CAMERA_ZSD,
    BWCPT_CAMERA_CAPTURE,
    BWCPT_CAMERA_ICFP,
    BWCPT_VIDEO_SWDEC_PLAYBACK,
    BWCPT_VIDEO_PLAYBACK,
    BWCPT_VIDEO_TELEPHONY,
    BWCPT_VIDEO_RECORD,
    BWCPT_VIDEO_RECORD_CAMERA,
    BWCPT_VIDEO_RECORD_SLOWMOTION,
    BWCPT_VIDEO_SNAPSHOT,
    BWCPT_VIDEO_LIVE_PHOTO,
    BWCPT_VIDEO_WIFI_DISPLAY,
    BWCPT_FORCE_MMDVFS,
    BWCPT_CNT = 16
} BWC_PROFILE_TYPE;

typedef enum {
    BWC_VCODEC_NONE = 0,
    BWC_VCODEC_AVC = 1,
    BWC_VCODEC_MPEG4 = 2,
    BWC_VCODEC_H263 = 3,
    BWC_VCODEC_VP8 = 4,
    BWC_VCODEC_VP9 = 5,
    BWC_VCODEC_HEVC = 6
} BWC_VCODEC_TYPE;

/* Sizes are long in the stock ABI: 4 bytes for 32-bit callers, 8 for 64-bit. */
class BWC_SIZE {
  public:
    long width;
    long height;
    int LoadFromProperty(const char* name);
    int SetToProperty(const char* name) const;
};

struct BWC_SETTING {
    long sensor_size[2];
    long vr_size[2];
    long disp_size[2];
    long tv_size[2];
    int fps;
    int venc_codec_type;
    int vdec_codec_type;

    unsigned long CalcThroughput_VR() const;
    unsigned long CalcThroughput_VT() const;
    void DumpInfo();
};

class BWC_INT {
  public:
    int m_value;
    BWC_INT() : m_value(0) {}
    int LoadFromProperty(const char* name);
    int SetToProperty(const char* name) const;
};

int BWC_INT::LoadFromProperty(const char* name) {
    (void)name;
    return __android_log_print(
            ANDROID_LOG_WARN, nullptr,
            "[BWC W](%lu): BWC_INT::LoadFromProperty is not supported on this platform\n",
            (unsigned long)gettid());
}

int BWC_INT::SetToProperty(const char* name) const {
    (void)name;
    return __android_log_print(
            ANDROID_LOG_WARN, nullptr,
            "[BWC W](%lu): BWC_INT::SetToProperty is not supported on this platform\n",
            (unsigned long)gettid());
}

int BWC_SIZE::LoadFromProperty(const char* name) {
    (void)name;
    return __android_log_print(
            ANDROID_LOG_WARN, nullptr,
            "[BWC W](%lu): BWC_SIZE::LoadFromProperty is not supported on this platform\n",
            (unsigned long)gettid());
}

int BWC_SIZE::SetToProperty(const char* name) const {
    (void)name;
    return __android_log_print(
            ANDROID_LOG_WARN, nullptr,
            "[BWC W](%lu): BWC_SIZE::SetToProperty is not supported on this platform\n",
            (unsigned long)gettid());
}

/* BWCProfile and the two profile tables. */
class BWCProfile {
  public:
    int m_profile;
    int m_smi;
    char* m_emi;
    char* m_name;

    BWCProfile();
#ifdef MEDIA_BWC_PROFILE_CTOR_CONST
    BWCProfile(int profile, const char* name, int smi, const char* emi);
#else
    BWCProfile(int profile, char* name, int smi, char* emi);
#endif
    int getBwcProfile();
    int getSMIProfile();
    char* getEmiProfileStr();
    char* getName();
};

BWCProfile::BWCProfile() : m_profile(0), m_smi(0), m_emi(nullptr), m_name(nullptr) {}

#ifdef MEDIA_BWC_PROFILE_CTOR_CONST
BWCProfile::BWCProfile(int profile, const char* name, int smi, const char* emi)
    : m_profile(profile), m_smi(smi), m_emi((char*)emi), m_name((char*)name) {}
#else
BWCProfile::BWCProfile(int profile, char* name, int smi, char* emi)
    : m_profile(profile), m_smi(smi), m_emi(emi), m_name(name) {}
#endif

int BWCProfile::getBwcProfile() {
    return m_profile;
}
int BWCProfile::getSMIProfile() {
    return m_smi;
}
char* BWCProfile::getEmiProfileStr() {
    return m_emi;
}
char* BWCProfile::getName() {
    return m_name;
}

class BWCProfileAdapter {
  public:
    BWCProfile* m_profiles;
    int m_count;

    BWCProfileAdapter();
    BWCProfileAdapter(BWCProfile* profiles, int count);
    BWCProfile* getProfile(int profile);
    int getSMIProfile(int profile);
    char* getEmiProfileStr(int profile);
    char* getName(int profile);
    void dump();
    void init(BWCProfile* profiles, int count);
};

BWCProfileAdapter::BWCProfileAdapter() : m_profiles(nullptr), m_count(0) {}

BWCProfileAdapter::BWCProfileAdapter(BWCProfile* profiles, int count)
    : m_profiles(profiles), m_count(count) {}

void BWCProfileAdapter::init(BWCProfile* profiles, int count) {
    m_profiles = profiles;
    m_count = count;
}

BWCProfile* BWCProfileAdapter::getProfile(int profile) {
    if (!m_profiles) return nullptr;
    for (int i = 0; i < m_count; i++) {
        BWCProfile* p = &m_profiles[i];
        if (p->getBwcProfile() == profile) return p;
    }
    return nullptr;
}

int BWCProfileAdapter::getSMIProfile(int profile) {
    BWCProfile* p = getProfile(profile);
    return p ? p->getSMIProfile() : -1;
}

char* BWCProfileAdapter::getEmiProfileStr(int profile) {
    BWCProfile* p = getProfile(profile);
    return p ? p->getEmiProfileStr() : nullptr;
}

char* BWCProfileAdapter::getName(int profile) {
    BWCProfile* p = getProfile(profile);
    return p ? p->getName() : nullptr;
}

void BWCProfileAdapter::dump() {
    if (!m_profiles) return;
    for (int i = 0; i < m_count; i++) {
        BWCProfile* p = &m_profiles[i];
        __android_log_print(ANDROID_LOG_INFO, nullptr, "%d %d %s %s", p->getBwcProfile(),
                            p->getSMIProfile(), p->getName() ? p->getName() : "",
                            p->getEmiProfileStr() ? p->getEmiProfileStr() : "");
    }
}

class BWCProfileHelper {
  public:
    BWCProfileAdapter* m_default;
    BWCProfileAdapter* m_platform;
    BWCProfileHelper();
    BWCProfileHelper(BWCProfileAdapter* a, BWCProfileAdapter* b);
    int getSMIProfile(int profile);
    char* getEmiProfileStr(int profile);
    char* getName(int profile);
    void init(BWCProfileAdapter* a, BWCProfileAdapter* b);
};

BWCProfileHelper::BWCProfileHelper() : m_default(nullptr), m_platform(nullptr) {}

BWCProfileHelper::BWCProfileHelper(BWCProfileAdapter* a, BWCProfileAdapter* b)
    : m_default(a), m_platform(b) {}

void BWCProfileHelper::init(BWCProfileAdapter* a, BWCProfileAdapter* b) {
    m_default = a;
    m_platform = b;
}

int BWCProfileHelper::getSMIProfile(int profile) {
    if (!m_default) return -1;
    if (!m_platform) return 0;
    int r = m_platform->getSMIProfile(profile);
    if (r >= 0) return r;
    return m_default->getSMIProfile(profile);
}

char* BWCProfileHelper::getEmiProfileStr(int profile) {
    if (!m_default) return nullptr;
    if (m_platform) {
        char* s = m_platform->getEmiProfileStr(profile);
        if (s) return s;
    }
    return m_default->getEmiProfileStr(profile);
}

char* BWCProfileHelper::getName(int profile) {
    if (!m_default) return nullptr;
    if (m_platform) {
        char* s = m_platform->getName(profile);
        if (s) return s;
    }
    return m_default->getName(profile);
}

/* Global objects exported by the stock library. The table sizes come from
 * the generated header (the stock library's exported profileSetting /
 * defaultProfileSetting symbol sizes). */
BWCProfile profileSetting[MEDIA_BWC_PROFILE_COUNT];
BWCProfile defaultProfileSetting[MEDIA_BWC_PROFILE_COUNT];
BWCProfileAdapter profileAdaptor;
BWCProfileAdapter defaultProfileAdaptor;
BWCProfileHelper profileHelper;
int total_bwc_profiles = MEDIA_BWC_PROFILE_COUNT;
int total_default_bwc_profiles = MEDIA_BWC_PROFILE_COUNT;

struct BWCProfileInit {
    BWCProfileInit() {
        for (int i = 0; i < MEDIA_BWC_PROFILE_COUNT; i++) {
            const struct media_bwc_profile* p = &media_bwc_profiles[i];
            profileSetting[i].m_profile = p->platform_id;
            profileSetting[i].m_smi = p->platform_smi;
            profileSetting[i].m_emi = (char*)p->platform_emi;
            profileSetting[i].m_name = (char*)p->platform_name;
            defaultProfileSetting[i].m_profile = p->default_id;
            defaultProfileSetting[i].m_smi = p->default_smi;
            defaultProfileSetting[i].m_emi = (char*)p->default_emi;
            defaultProfileSetting[i].m_name = (char*)p->default_name;
        }
        profileAdaptor.init(profileSetting, total_bwc_profiles);
        defaultProfileAdaptor.init(defaultProfileSetting, total_default_bwc_profiles);
        /* default adapter first, platform adapter second (SPEC.md part 2). */
        profileHelper.init(&defaultProfileAdaptor, &profileAdaptor);
    }
} g_bwc_profile_init;

const char* BwcProfileType_GetStr(BWC_PROFILE_TYPE profile) {
    char* s = profileHelper.getName((int)profile);
    if (s) return s;
    __android_log_print(
            ANDROID_LOG_ERROR, nullptr, "[BWC E](%lu): %s(): %s@%d: Invalid profile_type = %d\n",
            (unsigned long)gettid(), "BwcProfileType_GetStr",
            "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 71,
            (int)profile);
    return "Unknown profile.";
}

/* BWC_SETTING. */
unsigned long BWC_SETTING::CalcThroughput_VR() const {
    unsigned long a = (unsigned long)sensor_size[0] * (unsigned long)sensor_size[1];
    unsigned long b = (unsigned long)vr_size[0] * (unsigned long)vr_size[1];
    unsigned long c = (unsigned long)disp_size[0] * (unsigned long)disp_size[1];
    unsigned long tv = (unsigned long)tv_size[0] * (unsigned long)tv_size[1];
    unsigned long r1 = a + b + c;
    unsigned long r2 = r1 << 1;
    if (tv != 0) r2 += tv;
    unsigned long out = (unsigned long)fps * r2;
    return (unsigned long)((float)out * 1.5f);
}

unsigned long BWC_SETTING::CalcThroughput_VT() const {
    unsigned long a = (unsigned long)sensor_size[0] * (unsigned long)sensor_size[1];
    unsigned long b = (unsigned long)vr_size[0] * (unsigned long)vr_size[1];
    unsigned long c = (unsigned long)disp_size[0] * (unsigned long)disp_size[1];
    unsigned long tv = (unsigned long)tv_size[0] * (unsigned long)tv_size[1];
    unsigned long r4 = a + b;
    unsigned long ip = b + (r4 << 1);
    unsigned long r3 = ip + (c << 1);
    if (tv != 0) r3 += tv << 1;
    unsigned long out = r3 * (unsigned long)fps;
    return (unsigned long)((float)out * 1.5f);
}

void BWC_SETTING::DumpInfo() {
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): BWC_SETTING::DumpInfo--------\n",
                        (unsigned long)gettid());
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6ld x %6ld\n",
                        (unsigned long)gettid(), "sensor_size", sensor_size[0], sensor_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6ld x %6ld\n",
                        (unsigned long)gettid(), "vr_size", vr_size[0], vr_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6ld x %6ld\n",
                        (unsigned long)gettid(), "disp_size", disp_size[0], disp_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6ld x %6ld\n",
                        (unsigned long)gettid(), "tv_size", tv_size[0], tv_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d\n",
                        (unsigned long)gettid(), "fps", fps);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d\n",
                        (unsigned long)gettid(), "venc_codec_type", venc_codec_type);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d\n",
                        (unsigned long)gettid(), "vdec_codec_type", vdec_codec_type);
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): ------------------------------\n\n",
                        (unsigned long)gettid());
}

/* BWCHelper. */
class BWCHelper {
  public:
    int set_bwc_mm_property(int property, int value1, int value2);
    int get_bwc_mm_property(MTK_SMI_BWC_MM_INFO_USER* info);
    int profile_add(MTK_SMI_BWC_MM_INFO_USER* info, BWC_PROFILE_TYPE profile);
    int profile_remove(MTK_SMI_BWC_MM_INFO_USER* info, BWC_PROFILE_TYPE profile);
    int profile_get(MTK_SMI_BWC_MM_INFO_USER* info);
};

int BWCHelper::set_bwc_mm_property(int property, int value1, int value2) {
    int fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (fd == -1) {
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: Open SMI(/dev/MTK_SMI) driver file failed.:%s\n",
                (unsigned long)gettid(), "set_bwc_mm_property",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 306,
                strerror(errno));
        return -1;
    }
    MTK_SMI_BWC_INFO_SET cfg;
    cfg.property = property;
    cfg.value1 = value1;
    cfg.value2 = value2;
    if (ioctl(fd, MEDIA_BWC_IOC_SMI_BWC_INFO_SET, &cfg) < 0) {
        int e = errno;
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: MTK_IOC_SMI_BWC_INFO_SET failed.:%s\n",
                (unsigned long)gettid(), "set_bwc_mm_property",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 315,
                strerror(e));
        close(fd);
        return -1;
    }
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): set_bwc_mm_property: property_id=%d, value1=%d, "
                        "value2=%d \n",
                        (unsigned long)gettid(), property, value1, value2);
    int rc = close(fd);
    if (rc != -1) return 0;
    __android_log_print(
            ANDROID_LOG_ERROR, nullptr,
            "[BWC E](%lu): %s(): %s@%d: Close SMI(/dev/MTK_SMI) driver file failed.:%s\n",
            (unsigned long)gettid(), "set_bwc_mm_property",
            "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 327,
            strerror(errno));
    return -1;
}

int BWCHelper::get_bwc_mm_property(MTK_SMI_BWC_MM_INFO_USER* info) {
    int fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (fd == -1) {
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: Open SMI(/dev/MTK_SMI) driver file failed.:%s\n",
                (unsigned long)gettid(), "get_bwc_mm_property",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 343,
                strerror(errno));
        return -1;
    }
    if (ioctl(fd, MEDIA_BWC_IOC_SMI_BWC_INFO_GET, info) < 0) {
        int e = errno;
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: MTK_IOC_SMI_BWC_INFO_GET failed.:%s\n",
                (unsigned long)gettid(), "get_bwc_mm_property",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 349,
                strerror(e));
        close(fd);
        return -1;
    }
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): get_bwc_mm_property success\n",
                        (unsigned long)gettid());
    int rc = close(fd);
    if (rc != -1) return 0;
    __android_log_print(
            ANDROID_LOG_ERROR, nullptr,
            "[BWC E](%lu): %s(): %s@%d: Close SMI(/dev/MTK_SMI) driver file failed.:%s\n",
            (unsigned long)gettid(), "get_bwc_mm_property",
            "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 360,
            strerror(errno));
    return -1;
}

/* Profile ids outside 0..31: a 32-bit ARM lsl yields bit mask 0, the AArch64
 * one takes the shift modulo 32 (SPEC.md part 2). */
static uint32_t profile_bit(int profile) {
#ifdef __LP64__
    return 1u << ((unsigned)profile & 31);
#else
    return (profile >= 0 && profile < 32) ? (1u << profile) : 0;
#endif
}

int BWCHelper::profile_add(MTK_SMI_BWC_MM_INFO_USER* info, BWC_PROFILE_TYPE profile) {
    uint32_t bit = profile_bit((int)profile);
    info->concurrent_profile = (int32_t)((uint32_t)info->concurrent_profile | bit);
    return set_bwc_mm_property(MEDIA_SMI_BWC_INFO_CON_PROFILE, info->concurrent_profile, 0);
}

int BWCHelper::profile_remove(MTK_SMI_BWC_MM_INFO_USER* info, BWC_PROFILE_TYPE profile) {
    uint32_t bit = profile_bit((int)profile);
    info->concurrent_profile = (int32_t)((uint32_t)info->concurrent_profile & ~bit);
    return set_bwc_mm_property(MEDIA_SMI_BWC_INFO_CON_PROFILE, info->concurrent_profile, 0);
}

int BWCHelper::profile_get(MTK_SMI_BWC_MM_INFO_USER* info) {
    return info->concurrent_profile;
}

/* BWC. */
class BWC {
  public:
    typedef enum { MODEM_SPEED_PROFILE_NONE = 0 } MODEM_SPEED_PROFILE;

    int Profile_Change(BWC_PROFILE_TYPE profile, bool enable);
    int SensorSize_Set(const BWC_SIZE& size);
    BWC_SIZE SensorSize_Get();
    int VideoRecordSize_Set(const BWC_SIZE& size);
    BWC_SIZE VideoRecordSize_Get();
    int DisplaySize_Set(const BWC_SIZE& size);
    BWC_SIZE DisplaySize_Get();
    int TvOutSize_Set(const BWC_SIZE& size);
    BWC_SIZE TvOutSize_Get();
    int Fps_Set(int fps);
    int Fps_Get();
    int VideoEncodeCodec_Set(BWC_VCODEC_TYPE codec);
    int VideoEncodeCodec_Get();
    int VideoDecodeCodec_Set(BWC_VCODEC_TYPE codec);
    int VideoDecodeCodec_Get();
    int _Profile_Set(BWC_PROFILE_TYPE profile);
    int _Profile_Add(BWC_PROFILE_TYPE profile);
    int _Profile_Remove(BWC_PROFILE_TYPE profile);
    int _Profile_Get();
    int property_name_str_get(const char* name, char* out);
    int smi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on);
#ifdef MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on, char* buf);
#else
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on);
#endif
#ifdef MEDIA_BWC_DDR_TYPE_STRING_GET
    int emi_ddr_type_string_get(char* buf, int size);
#endif
    int emi_ddr_type_get();
    int modem_speed_profile_set(MODEM_SPEED_PROFILE profile);
};

int BWC::Profile_Change(BWC_PROFILE_TYPE profile, bool enable) {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    helper.get_bwc_mm_property(&info);

#ifdef MEDIA_BWC_DDR_TYPE_STRING_GET
    /* MT6757 stock flow (stock libbwc.so Profile_Change at 0x68f0): the DDR
     * type is read through emi_ddr_type_string_get into a zeroed buffer
     * (the value is only logged), the codec comes straight from
     * info.video_encode_codec, and emi_bw_ctrl_set builds its command in a
     * caller-supplied zeroed buffer. There is no BWC_SETTING copy and no
     * DumpInfo call. The smi/emi return values only gate log lines. */
    char ddr_buf[128];
    char emi_buf[128];
    memset(ddr_buf, 0, sizeof(ddr_buf));
    memset(emi_buf, 0, sizeof(emi_buf));
    emi_ddr_type_string_get(ddr_buf, (int)sizeof(ddr_buf));
    BWC_VCODEC_TYPE codec = (BWC_VCODEC_TYPE)info.video_encode_codec;
    smi_bw_ctrl_set(profile, codec, enable);
    emi_bw_ctrl_set(profile, codec, enable, emi_buf);
#else
    BWC_SETTING setting;
    for (int i = 0; i < 2; i++) {
        setting.sensor_size[i] = info.sensor_size[i];
        setting.vr_size[i] = info.video_record_size[i];
        setting.disp_size[i] = info.display_size[i];
        setting.tv_size[i] = info.tv_out_size[i];
    }
    setting.fps = info.fps;
    setting.venc_codec_type = info.video_encode_codec;
    setting.vdec_codec_type = info.video_decode_codec;
    setting.DumpInfo();

    int ddr = emi_ddr_type_get();
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): DDR Type = %d\n",
                        (unsigned long)gettid(), ddr);

    smi_bw_ctrl_set(profile, (BWC_VCODEC_TYPE)setting.venc_codec_type, enable);
    emi_bw_ctrl_set(profile, (BWC_VCODEC_TYPE)setting.venc_codec_type, enable);
#endif

    if (enable)
        helper.profile_add(&info, profile);
    else
        helper.profile_remove(&info, profile);

    const char* name = BwcProfileType_GetStr(profile);
    int cur = helper.profile_get(&info);
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): Profile_Change:[%s]:%s,current concurrency is 0x%x\n",
                        (unsigned long)gettid(), name ? name : "", enable ? " ON" : " OFF", cur);
    return 0;
}

/* Return value of the BWC::*_Set wrappers. The MT6735 stock library
 * returns the BWCHelper::set_bwc_mm_property result; the MT6757 stock
 * wrappers discard it — their stack-canary epilogue overwrites r0 with the
 * canary difference, so they return 0 even when the property set fails
 * (stock SensorSize_Set 0x6a36-0x6a46, Fps_Set 0x6c36-0x6c46). */
static int setter_return(BWCHelper& helper, int property, int value1, int value2) {
#ifdef MEDIA_BWC_SETTER_RETURNS_HELPER_RESULT
    return helper.set_bwc_mm_property(property, value1, value2);
#else
    helper.set_bwc_mm_property(property, value1, value2);
    return 0;
#endif
}

int BWC::SensorSize_Set(const BWC_SIZE& size) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_SENSOR_SIZE, (int)size.width,
                         (int)size.height);
}

BWC_SIZE BWC::SensorSize_Get() {
    BWC_SIZE out = {0, 0};
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) {
        out.width = info.sensor_size[0];
        out.height = info.sensor_size[1];
    }
    return out;
}

int BWC::VideoRecordSize_Set(const BWC_SIZE& size) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE, (int)size.width,
                         (int)size.height);
}

BWC_SIZE BWC::VideoRecordSize_Get() {
    BWC_SIZE out = {0, 0};
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) {
        out.width = info.video_record_size[0];
        out.height = info.video_record_size[1];
    }
    return out;
}

int BWC::DisplaySize_Set(const BWC_SIZE& size) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_DISP_SIZE, (int)size.width,
                         (int)size.height);
}

BWC_SIZE BWC::DisplaySize_Get() {
    BWC_SIZE out = {0, 0};
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) {
        out.width = info.display_size[0];
        out.height = info.display_size[1];
    }
    return out;
}

int BWC::TvOutSize_Set(const BWC_SIZE& size) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_TV_OUT_SIZE, (int)size.width,
                         (int)size.height);
}

BWC_SIZE BWC::TvOutSize_Get() {
    BWC_SIZE out = {0, 0};
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) {
        out.width = info.tv_out_size[0];
        out.height = info.tv_out_size[1];
    }
    return out;
}

int BWC::Fps_Set(int fps) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_FPS, fps, 0);
}

int BWC::Fps_Get() {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) return info.fps;
    return 0;
}

int BWC::VideoEncodeCodec_Set(BWC_VCODEC_TYPE codec) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC, (int)codec, 0);
}

int BWC::VideoEncodeCodec_Get() {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) return info.video_encode_codec;
    return 0;
}

int BWC::VideoDecodeCodec_Set(BWC_VCODEC_TYPE codec) {
    BWCHelper helper;
    return setter_return(helper, MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC, (int)codec, 0);
}

int BWC::VideoDecodeCodec_Get() {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    if (helper.get_bwc_mm_property(&info) == 0) return info.video_decode_codec;
    return 0;
}

int BWC::_Profile_Set(BWC_PROFILE_TYPE) {
    return __android_log_print(
            ANDROID_LOG_WARN, nullptr,
            "[BWC W](%lu): BWC::_Profile_Set is not supported on this platform, use "
            "Profile_Change instead.\n",
            (unsigned long)gettid());
}

int BWC::_Profile_Add(BWC_PROFILE_TYPE profile) {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    helper.get_bwc_mm_property(&info);
    helper.profile_add(&info, profile);
#ifdef MEDIA_BWC_PROFILE_ADD_RETURNS_LOG
    return __android_log_print(
            ANDROID_LOG_INFO, nullptr,
            "[BWC INFO](%lu): BWC::_Profile_Add should not be used outside BWC lib\n",
            (unsigned long)gettid());
#else
    /* MT6757 stock (0x6dec-0x6e00): the log result is overwritten by the
     * stack-canary epilogue, which leaves the canary difference (0) in r0. */
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): BWC::_Profile_Add should not be used outside BWC lib\n",
                        (unsigned long)gettid());
    return 0;
#endif
}

int BWC::_Profile_Remove(BWC_PROFILE_TYPE profile) {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    helper.get_bwc_mm_property(&info);
    helper.profile_remove(&info, profile);
#ifdef MEDIA_BWC_PROFILE_ADD_RETURNS_LOG
    return __android_log_print(
            ANDROID_LOG_INFO, nullptr,
            "[BWC INFO](%lu): BWC::_Profile_Remove should not be used outside BWC lib\n",
            (unsigned long)gettid());
#else
    /* MT6757 stock (0x6e64-0x6e78): same canary epilogue, returns 0. */
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): BWC::_Profile_Remove should not be used outside BWC lib\n",
                        (unsigned long)gettid());
    return 0;
#endif
}

int BWC::_Profile_Get() {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    helper.get_bwc_mm_property(&info);
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): BWC::_Profile_Get should not be used outside BWC lib\n",
                        (unsigned long)gettid());
    return helper.profile_get(&info);
}

int BWC::property_name_str_get(const char*, char*) {
    __android_log_print(
            ANDROID_LOG_WARN, nullptr,
            "[BWC W](%lu): BWC::property_name_str_get is not supported on this platform\n",
            (unsigned long)gettid());
    return 0;
}

/* Scenario number for the running kernel. The profile tables carry the numbers
 * of the kernel the stock library was built for; where the platform kernel
 * numbers the scenarios differently its header lists the stock ones. */
static int kernel_scenario(int stock) {
#ifdef MEDIA_BWC_STOCK_SCENARIOS
    switch (stock) {
#define MEDIA_BWC_SCENARIO_CASE(number, name) \
    case number: \
        return MEDIA_SMI_BWC_SCEN_##name;
        MEDIA_BWC_STOCK_SCENARIOS(MEDIA_BWC_SCENARIO_CASE)
#undef MEDIA_BWC_SCENARIO_CASE
        default:
            break;
    }
#endif
    return stock;
}

int BWC::smi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on) {
    (void)codec;
    int fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (fd == -1) {
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: Open SMI(/dev/MTK_SMI) driver file failed.:%s\n",
                (unsigned long)gettid(), "smi_bw_ctrl_set",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 114,
                strerror(errno));
        return -1;
    }
    int smi = profileHelper.getSMIProfile((int)profile);
    if (smi == -1) {
        __android_log_print(ANDROID_LOG_ERROR, nullptr,
                            "[BWC E](%lu): %s(): %s@%d: Given profile type:%d cannot find bwc "
                            "mapping profile\n",
                            (unsigned long)gettid(), "smi_bw_ctrl_set",
                            "vendor/mediatek/proprietary/hardware/bwc/common/"
                            "bandwidth_control_port.cpp",
                            123, (int)profile);
        close(fd);
        return -1;
    }
    MTK_SMI_BWC_CONFIG cfg;
    cfg.scenario = kernel_scenario(smi);
    cfg.b_on_off = on ? 1 : 0;
    if (ioctl(fd, MEDIA_BWC_IOC_SMI_BWC_CONFIG, &cfg) < 0) {
        int e = errno;
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: MTK_IOC_SMI_BWC_CONFIG failed.:%s\n",
                (unsigned long)gettid(), "smi_bw_ctrl_set",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 129,
                strerror(e));
        close(fd);
        return -1;
    }
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): smi_bw_ctrl_set: scen %d, turn %s\n",
                        (unsigned long)gettid(), smi, on ? " ON" : " OFF");
    close(fd);
    return 0;
}

#ifdef MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER
/* MT6757 stock (libbwc.so 0x7070): the caller supplies the command buffer.
 * A NULL buffer or an unmapped profile returns -1; the sysfs open failure
 * path has no fsync and the success path has no info log, both unlike the
 * MT6735 stock library. The log strings are the stock ones (tag "BWC");
 * they are not observable in the differential test. */
int BWC::emi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on, char* buf) {
    (void)codec;
    if (!buf) {
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "String hanlder is unavailable\n");
        return -1;
    }
    char* emi = profileHelper.getEmiProfileStr((int)profile);
    if (!emi) {
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "Invalid profile_type = %d\n", (int)profile);
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "emi_ctrl_str_generate failed!\n");
        return -1;
    }
    strcpy(buf, emi);
    strcat(buf, on ? " ON" : " OFF");
    int fd = open(MEDIA_BWC_EMI_SCENARIO_PATH, O_WRONLY);
    if (fd == -1) {
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "fail to open mem_bw_ctrl driver file\n");
        return -1;
    }
    (void)write(fd, buf, strlen(buf));
    close(fd);
    return 0;
}
#else
int BWC::emi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on) {
    (void)codec;
    char* emi = profileHelper.getEmiProfileStr((int)profile);
    if (!emi) {
        __android_log_print(
                ANDROID_LOG_ERROR, nullptr,
                "[BWC E](%lu): %s(): %s@%d: Invalid profile_type = %d\n", (unsigned long)gettid(),
                "emi_bw_ctrl_set",
                "vendor/mediatek/proprietary/hardware/bwc/common/bandwidth_control_port.cpp", 161,
                (int)profile);
        __android_log_print(ANDROID_LOG_ERROR, nullptr,
                            "[BWC E](%lu): %s(): %s@%d: emi_ctrl_str_generate failed!\n",
                            (unsigned long)gettid(), "emi_bw_ctrl_set",
                            "vendor/mediatek/proprietary/hardware/bwc/common/"
                            "bandwidth_control_port.cpp",
                            183);
        return -1;
    }
    char buf[128];
    strncpy(buf, emi, 127);
    buf[127] = 0;
    strncat(buf, on ? " ON" : " OFF", 127 - strlen(buf));
    int fd = open(MEDIA_BWC_EMI_SCENARIO_PATH, O_WRONLY);
    if (fd == -1) {
        __android_log_print(ANDROID_LOG_ERROR, nullptr,
                            "[BWC E](%lu): %s(): %s@%d: fail to open mem_bw_ctrl driver file\n",
                            (unsigned long)gettid(), "emi_bw_ctrl_set",
                            "vendor/mediatek/proprietary/hardware/bwc/common/"
                            "bandwidth_control_port.cpp",
                            191);
        fsync(1);
        return -1;
    }
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): emi_bw_ctrl_set: %s\n",
                        (unsigned long)gettid(), buf);
    (void)write(fd, buf, strlen(buf));
    close(fd);
    return 0;
}
#endif /* MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER */

#ifdef MEDIA_BWC_DDR_TYPE_STRING_GET
/* MT6757 stock (libbwc.so 0x7144): reads at most size-1 bytes one at a
 * time into the caller's buffer, stops at a newline, a carriage return or
 * a short read, NUL-terminates at the stop position and returns close()'s
 * result. The error paths return the log call's result, the only value the
 * stock library has at hand there. */
int BWC::emi_ddr_type_string_get(char* buf, int size) {
    if (!buf)
        return __android_log_print(ANDROID_LOG_ERROR, "BWC", "String hanlder is unavailable\n");
    int fd = open(MEDIA_BWC_DDR_TYPE_PATH, O_RDONLY);
    if (fd == -1)
        return __android_log_print(ANDROID_LOG_ERROR, "BWC",
                                   "fail to open ddr_type_file driver file\n");
    int idx = 0;
    while (idx < size - 1) {
        if (read(fd, buf + idx, 1) < 1) break;
        if (buf[idx] == '\n' || buf[idx] == '\r') break;
        idx++;
    }
    buf[idx] = 0;
    return close(fd);
}
#endif /* MEDIA_BWC_DDR_TYPE_STRING_GET */

int BWC::emi_ddr_type_get() {
    char buf[128];
#ifdef MEDIA_BWC_DDR_TYPE_STRING_GET
    /* MT6757 stock (0x71d0): the parse reads through
     * emi_ddr_type_string_get and does not check its result; on open
     * failure the buffer stays zeroed and the strncmp chain below returns
     * -1. */
    memset(buf, 0, sizeof(buf));
    emi_ddr_type_string_get(buf, (int)sizeof(buf));
#else
    int fd = open(MEDIA_BWC_DDR_TYPE_PATH, O_RDONLY);
    if (fd == -1) {
        __android_log_print(ANDROID_LOG_ERROR, nullptr,
                            "[BWC E](%lu): %s(): %s@%d: fail to open ddr_type_file driver file\n",
                            (unsigned long)gettid(), "emi_ddr_type_get",
                            "vendor/mediatek/proprietary/hardware/bwc/common/"
                            "bandwidth_control_port.cpp",
                            219);
        fsync(1);
        return -1;
    }
    int n = 0;
    while (n < 127) {
        char c;
        int r = (int)read(fd, &c, 1);
        if (r <= 0) break;
        if (c == '\n' || c == '\r') break;
        buf[n++] = c;
    }
    buf[n] = 0;
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): Read DDR type string:%s\n",
                        (unsigned long)gettid(), buf);
    close(fd);
#endif /* MEDIA_BWC_DDR_TYPE_STRING_GET */
    if (!strncmp(buf, "LPDDR2", 128)) return 0;
    if (!strncmp(buf, "DDR3", 128)) return 1;
    if (!strncmp(buf, "LPDDR3", 128)) return 2;
    if (!strncmp(buf, "mDDR", 128)) return 3;
    return -1;
}

int BWC::modem_speed_profile_set(MODEM_SPEED_PROFILE) {
    return 0;
}

/* BWC_MONITOR. */
class BWC_MONITOR {
  public:
    int m_state;
    BWC_MONITOR();
    ~BWC_MONITOR();
    int query_hwc_max_pixel();
    int get_smi_bw_state();
    int start();
    int stop();
};

static int media_config_int(const char* key, int def) {
    struct mtkoss_config* cfg = mtkoss_config_load("media");
    int value = (int)mtkoss_config_int(cfg, key, def);
    mtkoss_config_free(cfg);
    return value;
}

BWC_MONITOR::BWC_MONITOR() {
    m_state = -1;
    start();
}

BWC_MONITOR::~BWC_MONITOR() {
    stop();
}

int BWC_MONITOR::start() {
    return 0;
}
int BWC_MONITOR::stop() {
    return 0;
}

int BWC_MONITOR::get_smi_bw_state() {
    return media_config_int(MEDIA_CONFIG_KEY_MONITOR_SMI_BW_STATE,
                            MEDIA_DEFAULT_MONITOR_SMI_BW_STATE);
}

int BWC_MONITOR::query_hwc_max_pixel() {
    int s = get_smi_bw_state();
    if (s) return s;
    return media_config_int(MEDIA_CONFIG_KEY_MONITOR_HWC_MAX_PIXEL,
                            MEDIA_DEFAULT_MONITOR_HWC_MAX_PIXEL);
}

/* mmdvfs_query / mmdvfs_set (C linkage, varargs pairs type,value ... 8). */
static int g_bwc_fd = -1;
static int g_camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;

static void parse_mmdvfs_args(va_list& ap, MTK_MMDVFS_CMD* cmd) {
    for (;;) {
        int type = va_arg(ap, int);
        if (type == MEDIA_MMDVFS_ARG_END) break;
        int val = va_arg(ap, int);
        switch (type) {
            case MEDIA_MMDVFS_ARG_SENSOR_SIZE:
                cmd->sensor_size = (unsigned int)val;
                break;
            case MEDIA_MMDVFS_ARG_SENSOR_FPS:
                cmd->sensor_fps = (unsigned int)val;
                break;
            case MEDIA_MMDVFS_ARG_VENC_SIZE:
                cmd->venc_size = (unsigned int)val;
                break;
#define MEDIA_MMDVFS_CAMERA_CASE(arg, bit) \
    case arg: \
        cmd->camera_mode &= ~(bit); \
        if (val) cmd->camera_mode |= (bit); \
        break;
            MEDIA_MMDVFS_CAMERA_ARGS(MEDIA_MMDVFS_CAMERA_CASE)
#undef MEDIA_MMDVFS_CAMERA_CASE
            default:
                __android_log_print(ANDROID_LOG_ERROR, nullptr,
                                    "[BWC E](%lu): %s(): %s@%d: unknown parameter %d\n",
                                    (unsigned long)gettid(), "mmdvfs_parse_arg",
                                    "vendor/mediatek/proprietary/hardware/bwc/common/"
                                    "bandwidth_control_port.cpp",
                                    455, type);
                break;
        }
    }
}

extern "C" int mmdvfs_query(int profile, ...) {
    MTK_MMDVFS_CMD cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    va_list ap;
    va_start(ap, profile);
    parse_mmdvfs_args(ap, &cmd);
    va_end(ap);

    int smi = profileHelper.getSMIProfile(profile);
    if (smi == -1) smi = 0;
    cmd.scen = (MTK_SMI_BWC_SCEN)kernel_scenario(smi);
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;
    if (g_bwc_fd == -1) g_bwc_fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (ioctl(g_bwc_fd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd) < 0) {
        int e = errno;
        __android_log_print(ANDROID_LOG_ERROR, nullptr,
                            "[BWC E](%lu): %s(): %s@%d: MTK_IOC_MMDVFS_CMD failed.:%s\n",
                            (unsigned long)gettid(), "mmdvfs_query",
                            "vendor/mediatek/proprietary/hardware/bwc/common/"
                            "bandwidth_control_port.cpp",
                            487, strerror(e));
        close(g_bwc_fd);
        g_bwc_fd = -1;
    }
    return (int)cmd.ret;
}

extern "C" int mmdvfs_set(int profile, ...) {
    MTK_MMDVFS_CMD cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.camera_mode = (unsigned int)g_camera_mode;
    va_list ap;
    va_start(ap, profile);
    parse_mmdvfs_args(ap, &cmd);
    va_end(ap);
    g_camera_mode = (int)cmd.camera_mode;

    int smi = profileHelper.getSMIProfile(profile);
    if (smi == -1) smi = 0;
    cmd.scen = (MTK_SMI_BWC_SCEN)kernel_scenario(smi);
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;
    if (g_bwc_fd == -1) g_bwc_fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (ioctl(g_bwc_fd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd) < 0) {
        int e = errno;
        __android_log_print(ANDROID_LOG_ERROR, nullptr,
                            "[BWC E](%lu): %s(): %s@%d: MTK_IOC_MMDVFS_CMD failed.:%s\n",
                            (unsigned long)gettid(), "mmdvfs_set",
                            "vendor/mediatek/proprietary/hardware/bwc/common/"
                            "bandwidth_control_port.cpp",
                            522, strerror(e));
        close(g_bwc_fd);
        g_bwc_fd = -1;
        return -1;
    }
    return (int)cmd.ret;
}

#ifdef MEDIA_BWC_MMDVFS_V2_EXPORTS
/* MMDVFS v2 helpers exported by the MT6757 stock library (SPEC.md part 2,
 * stock libbwc.so 0x761c-0x7a00). All of them share the g_bwc_fd / ioctl
 * pattern of mmdvfs_query/mmdvfs_set. */

extern "C" int mmdvfs_get_current_mmclk_step(void) {
    MTK_MMDVFS_CMD cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_GET;
    if (g_bwc_fd == -1) g_bwc_fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (ioctl(g_bwc_fd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd) < 0) {
        int e = errno;
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "MTK_IOC_MMDVFS_CMD failed.:%s\n",
                            strerror(e));
        close(g_bwc_fd);
        g_bwc_fd = -1;
    }
    /* The stock library returns cmd.ret on both paths (0x76b8 loads it
     * after the failure branch rejoins). */
    return (int)cmd.ret;
}

extern "C" int mmdvfs_get_current_step(void) {
    /* stock 0x76f8: uxtb of mmdvfs_get_current_mmclk_step(). */
    return (int)(unsigned char)mmdvfs_get_current_mmclk_step();
}

extern "C" int mmdvfs_get_current_mmclk(void) {
    /* stock 0x7702: ubfx(r0, 8, 8) of mmdvfs_get_current_mmclk_step(). */
    return (int)(((unsigned int)mmdvfs_get_current_mmclk_step() >> MEDIA_MMDVFS_STEP_FIELD_LEN) &
                 MEDIA_MMDVFS_STEP_FIELD_MASK);
}

extern "C" int mmdvfs_resovle_step_from_cmd(int cmd) {
    /* stock 0x761c: uxtb of the argument. */
    return (int)(unsigned char)cmd;
}

extern "C" int mmdvfs_resovle_mmclk_from_cmd(int cmd) {
    /* stock 0x7620: ubfx(r0, 8, 8) of the argument. */
    return (int)(((unsigned int)cmd >> MEDIA_MMDVFS_STEP_FIELD_LEN) & MEDIA_MMDVFS_STEP_FIELD_MASK);
}

extern "C" int mmdvfs_platform_config(int boost_disable, int ddr_type) {
    MTK_MMDVFS_CMD cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_CONFIG;
    cmd.boost_disable = (unsigned int)boost_disable;
    cmd.ddr_type = (unsigned int)ddr_type;
    if (g_bwc_fd == -1) g_bwc_fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (ioctl(g_bwc_fd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd) < 0) {
        int e = errno;
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "MTK_IOC_MMDVFS_CMD failed.:%s\n",
                            strerror(e));
        close(g_bwc_fd);
        g_bwc_fd = -1;
    }
    /* The stock library never loads cmd.ret on this path; the observed
     * return value is 0 on both the success and the ioctl-failure path
     * (stock 0x77a6-0x77b6 leaves the stack-canary difference in r0). */
    return 0;
}

extern "C" int mmdvfs_direct_mmclk_step_set(int scen, int step, int mmclk) {
    MTK_MMDVFS_CMD cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_STEP_SET;
    cmd.scen = (MTK_SMI_BWC_SCEN)scen;
    /* stock 0x7950-0x7956: step field = (arg1 & 0xff) | ((arg2 & 0xff) << 8). */
    cmd.step = ((unsigned int)step & MEDIA_MMDVFS_STEP_FIELD_MASK) |
               (((unsigned int)mmclk & MEDIA_MMDVFS_STEP_FIELD_MASK) << MEDIA_MMDVFS_STEP_FIELD_LEN);
    if (g_bwc_fd == -1) g_bwc_fd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    if (ioctl(g_bwc_fd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd) < 0) {
        int e = errno;
        __android_log_print(ANDROID_LOG_ERROR, "BWC", "MTK_IOC_MMDVFS_CMD failed.:%s\n",
                            strerror(e));
        close(g_bwc_fd);
        g_bwc_fd = -1;
        return -1;
    }
    return (int)cmd.ret;
}
#endif /* MEDIA_BWC_MMDVFS_V2_EXPORTS */
