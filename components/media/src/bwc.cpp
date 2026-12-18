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

class BWC_SIZE {
  public:
    int width;
    int height;
    int LoadFromProperty(const char* name);
    int SetToProperty(const char* name) const;
};

struct BWC_SETTING {
    int sensor_size[2];
    int vr_size[2];
    int disp_size[2];
    int tv_size[2];
    int fps;
    int venc_codec_type;
    int vdec_codec_type;

    uint32_t CalcThroughput_VR() const;
    uint32_t CalcThroughput_VT() const;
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
    BWCProfile(int profile, char* name, int smi, char* emi);
    int getBwcProfile();
    int getSMIProfile();
    char* getEmiProfileStr();
    char* getName();
};

BWCProfile::BWCProfile() : m_profile(0), m_smi(0), m_emi(nullptr), m_name(nullptr) {}

BWCProfile::BWCProfile(int profile, char* name, int smi, char* emi)
    : m_profile(profile), m_smi(smi), m_emi(emi), m_name(name) {}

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

/* Global objects exported by the stock library. */
BWCProfile profileSetting[16];
BWCProfile defaultProfileSetting[16];
BWCProfileAdapter profileAdaptor;
BWCProfileAdapter defaultProfileAdaptor;
BWCProfileHelper profileHelper;
int total_bwc_profiles = 16;
int total_default_bwc_profiles = 16;

static_assert(MEDIA_BWC_PROFILE_COUNT == 16, "stock profile table has 16 entries");

struct BWCProfileInit {
    BWCProfileInit() {
        for (int i = 0; i < MEDIA_BWC_PROFILE_COUNT; i++) {
            const struct media_bwc_profile* p = &media_bwc_profiles[i];
            profileSetting[i].m_profile = p->id;
            profileSetting[i].m_smi = p->platform_smi;
            profileSetting[i].m_emi = (char*)p->platform_emi;
            profileSetting[i].m_name = (char*)p->name;
            defaultProfileSetting[i].m_profile = p->id;
            defaultProfileSetting[i].m_smi = p->default_smi;
            defaultProfileSetting[i].m_emi = (char*)p->default_emi;
            defaultProfileSetting[i].m_name = (char*)p->name;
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
uint32_t BWC_SETTING::CalcThroughput_VR() const {
    uint32_t a = (uint32_t)sensor_size[0] * (uint32_t)sensor_size[1];
    uint32_t b = (uint32_t)vr_size[0] * (uint32_t)vr_size[1];
    uint32_t c = (uint32_t)disp_size[0] * (uint32_t)disp_size[1];
    uint32_t tv = (uint32_t)tv_size[0] * (uint32_t)tv_size[1];
    uint32_t r1 = a + b + c;
    uint32_t r2 = r1 << 1;
    if (tv != 0) r2 += tv;
    uint32_t out = (uint32_t)fps * r2;
    return (uint32_t)((float)out * 1.5f);
}

uint32_t BWC_SETTING::CalcThroughput_VT() const {
    uint32_t a = (uint32_t)sensor_size[0] * (uint32_t)sensor_size[1];
    uint32_t b = (uint32_t)vr_size[0] * (uint32_t)vr_size[1];
    uint32_t c = (uint32_t)disp_size[0] * (uint32_t)disp_size[1];
    uint32_t tv = (uint32_t)tv_size[0] * (uint32_t)tv_size[1];
    uint32_t r4 = a + b;
    uint32_t ip = b + (r4 << 1);
    uint32_t r3 = ip + (c << 1);
    if (tv != 0) r3 += tv << 1;
    uint32_t out = r3 * (uint32_t)fps;
    return (uint32_t)((float)out * 1.5f);
}

void BWC_SETTING::DumpInfo() {
    __android_log_print(ANDROID_LOG_INFO, nullptr,
                        "[BWC INFO](%lu): BWC_SETTING::DumpInfo--------\n",
                        (unsigned long)gettid());
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d x %6d\n",
                        (unsigned long)gettid(), "sensor_size", sensor_size[0], sensor_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d x %6d\n",
                        (unsigned long)gettid(), "vr_size", vr_size[0], vr_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d x %6d\n",
                        (unsigned long)gettid(), "disp_size", disp_size[0], disp_size[1]);
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): %20s = %6d x %6d\n",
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

/* ARM lsl by a profile id outside 0..31 yields bit mask 0 (SPEC.md part 2). */
static uint32_t profile_bit(int profile) {
    return (profile >= 0 && profile < 32) ? (1u << profile) : 0;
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
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE profile, BWC_VCODEC_TYPE codec, bool on);
    int emi_ddr_type_get();
    int modem_speed_profile_set(MODEM_SPEED_PROFILE profile);
};

int BWC::Profile_Change(BWC_PROFILE_TYPE profile, bool enable) {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    helper.get_bwc_mm_property(&info);

    BWC_SETTING setting;
    memcpy(&setting, &info.sensor_size[0], sizeof(setting));
    setting.DumpInfo();

    int ddr = emi_ddr_type_get();
    __android_log_print(ANDROID_LOG_INFO, nullptr, "[BWC INFO](%lu): DDR Type = %d\n",
                        (unsigned long)gettid(), ddr);

    smi_bw_ctrl_set(profile, (BWC_VCODEC_TYPE)setting.venc_codec_type, enable);
    emi_bw_ctrl_set(profile, (BWC_VCODEC_TYPE)setting.venc_codec_type, enable);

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

int BWC::SensorSize_Set(const BWC_SIZE& size) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_SENSOR_SIZE, size.width, size.height);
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
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE, size.width,
                                      size.height);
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
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_DISP_SIZE, size.width, size.height);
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
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_TV_OUT_SIZE, size.width, size.height);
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
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_FPS, fps, 0);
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
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC, (int)codec, 0);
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
    return helper.set_bwc_mm_property(MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC, (int)codec, 0);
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
    return __android_log_print(
            ANDROID_LOG_INFO, nullptr,
            "[BWC INFO](%lu): BWC::_Profile_Add should not be used outside BWC lib\n",
            (unsigned long)gettid());
}

int BWC::_Profile_Remove(BWC_PROFILE_TYPE profile) {
    MTK_SMI_BWC_MM_INFO_USER info;
    memset(&info, 0, sizeof(info));
    BWCHelper helper;
    helper.get_bwc_mm_property(&info);
    helper.profile_remove(&info, profile);
    return __android_log_print(
            ANDROID_LOG_INFO, nullptr,
            "[BWC INFO](%lu): BWC::_Profile_Remove should not be used outside BWC lib\n",
            (unsigned long)gettid());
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
    cfg.scenario = smi;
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

int BWC::emi_ddr_type_get() {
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
    char buf[128];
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
        if (type == 8) break;
        int val = va_arg(ap, int);
        switch (type) {
            case 0:
                cmd->sensor_size = (unsigned int)val;
                break;
            case 1:
                cmd->sensor_fps = (unsigned int)val;
                break;
            case 2:
                cmd->camera_mode &= ~MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP;
                if (val) cmd->camera_mode |= MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP;
                break;
            case 3:
                cmd->camera_mode &= ~MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB;
                if (val) cmd->camera_mode |= MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB;
                break;
            case 4:
                cmd->camera_mode &= ~MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0;
                if (val) cmd->camera_mode |= MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0;
                break;
            case 5:
                cmd->camera_mode &= ~MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR;
                if (val) cmd->camera_mode |= MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR;
                break;
            case 7:
                cmd->venc_size = (unsigned int)val;
                break;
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
    cmd.scen = (MTK_SMI_BWC_SCEN)smi;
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
    cmd.scen = (MTK_SMI_BWC_SCEN)smi;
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
