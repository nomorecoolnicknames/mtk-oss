// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libbwc.so: exercises the profile tables and helper,
 * throughput math, getters/setters, Profile_Change, band control, DDR parsing,
 * MMDVFS query/set and the unsupported-property helpers.
 *
 * The platform headers (media_bwc.h) and the profile table extracted from the
 * phone's stock library (media_stock_generated.h) drive the loop bounds and
 * the MMDVFS argument protocol, so the same source builds for every platform.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "media_bwc.h"
#include "media_stock_generated.h"

typedef enum { BWC_PROFILE_NONE = 0 } BWC_PROFILE_TYPE;
typedef enum { BWC_VCODEC_NONE = 0 } BWC_VCODEC_TYPE;

static_assert(MEDIA_BWC_PROFILE_COUNT ==
                      (int)(sizeof(media_bwc_profiles) / sizeof(media_bwc_profiles[0])),
              "profile count matches the extracted table");

/* Camera-mode argument types of the platform MMDVFS protocol, from the
 * platform header's X-macro list. */
enum {
#define MEDIA_T_CAM_ARG(type, bit) MEDIA_T_CAM_##type = type,
    MEDIA_MMDVFS_CAMERA_ARGS(MEDIA_T_CAM_ARG)
#undef MEDIA_T_CAM_ARG
};

class BWC_SIZE {
  public:
    long width; /* long in the stock ABI, see src/bwc.cpp */
    long height;
    int LoadFromProperty(const char*);
    int SetToProperty(const char*) const;
};

class BWC_INT {
  public:
    int value;
    int LoadFromProperty(const char*);
    int SetToProperty(const char*) const;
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

class BWC {
  public:
    int Profile_Change(BWC_PROFILE_TYPE, bool);
    int SensorSize_Set(const BWC_SIZE&);
    BWC_SIZE SensorSize_Get();
    int VideoRecordSize_Set(const BWC_SIZE&);
    BWC_SIZE VideoRecordSize_Get();
    int DisplaySize_Set(const BWC_SIZE&);
    BWC_SIZE DisplaySize_Get();
    int TvOutSize_Set(const BWC_SIZE&);
    BWC_SIZE TvOutSize_Get();
    int Fps_Set(int);
    int Fps_Get();
    int VideoEncodeCodec_Set(BWC_VCODEC_TYPE);
    int VideoEncodeCodec_Get();
    int VideoDecodeCodec_Set(BWC_VCODEC_TYPE);
    int VideoDecodeCodec_Get();
    int _Profile_Set(BWC_PROFILE_TYPE);
    int _Profile_Add(BWC_PROFILE_TYPE);
    int _Profile_Remove(BWC_PROFILE_TYPE);
    int _Profile_Get();
    int property_name_str_get(const char*, char*);
    int smi_bw_ctrl_set(BWC_PROFILE_TYPE, BWC_VCODEC_TYPE, bool);
#ifdef MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER
    /* The MT6757 stock library's emi_bw_ctrl_set takes a caller-supplied
     * buffer; the MT6735 one has an internal buffer. */
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE, BWC_VCODEC_TYPE, bool, char*);
#else
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE, BWC_VCODEC_TYPE, bool);
#endif
    int emi_ddr_type_get();
#ifdef MEDIA_BWC_DDR_TYPE_STRING_GET
    int emi_ddr_type_string_get(char*, int);
#endif
};

class BWC_MONITOR {
  public:
    int state;
    BWC_MONITOR();
    ~BWC_MONITOR();
    int query_hwc_max_pixel();
    int get_smi_bw_state();
    int start();
    int stop();
};

class BWCProfile;
class BWCProfileAdapter;

class BWCProfileHelper {
  public:
    BWCProfileHelper();
    BWCProfileHelper(BWCProfileAdapter*, BWCProfileAdapter*);
    int getSMIProfile(int);
    char* getEmiProfileStr(int);
    char* getName(int);
};

extern BWCProfileHelper profileHelper;

class BWCHelper {
  public:
    int set_bwc_mm_property(int, int, int);
    int get_bwc_mm_property(MTK_SMI_BWC_MM_INFO_USER*);
    int profile_add(MTK_SMI_BWC_MM_INFO_USER*, BWC_PROFILE_TYPE);
    int profile_remove(MTK_SMI_BWC_MM_INFO_USER*, BWC_PROFILE_TYPE);
    int profile_get(MTK_SMI_BWC_MM_INFO_USER*);
};

extern "C" int mmdvfs_query(int, ...);
extern "C" int mmdvfs_set(int, ...);
#ifdef MEDIA_BWC_MMDVFS_V2_EXPORTS
/* MMDVFS v2 helpers exported only by the MT6757 stock library. */
extern "C" int mmdvfs_get_current_step(void);
extern "C" int mmdvfs_get_current_mmclk(void);
extern "C" int mmdvfs_get_current_mmclk_step(void);
extern "C" int mmdvfs_platform_config(int, int);
extern "C" int mmdvfs_resovle_step_from_cmd(int);
extern "C" int mmdvfs_resovle_mmclk_from_cmd(int);
extern "C" int mmdvfs_direct_mmclk_step_set(int, int, int);
#endif
const char* BwcProfileType_GetStr(BWC_PROFILE_TYPE);

static void p2(const char* name, BWC_SIZE s) {
    printf("%s -> %ld,%ld\n", name, s.width, s.height);
}

int main(int argc, char** argv) {
    const char* scen = argc > 1 ? argv[1] : "normal";
    BWC b;
    BWCHelper h;
    BWC_MONITOR mon;

    int ms = mon.get_smi_bw_state();
    int mq = mon.query_hwc_max_pixel();
    printf("monitor state=%d query=%d ctorstate=%d\n", ms, mq, mon.state);

    for (int i = -1; i < MEDIA_BWC_PROFILE_COUNT + 3; i++)
        printf("profile[%d]=%s\n", i, BwcProfileType_GetStr((BWC_PROFILE_TYPE)i));

    if (!strcmp(scen, "normal")) {
        for (int i = -1; i < MEDIA_BWC_PROFILE_COUNT + 1; i++) {
            char* name = profileHelper.getName(i);
            char* emi = profileHelper.getEmiProfileStr(i);
            printf("helper[%d] smi=%d name=%s emi=%s\n", i, profileHelper.getSMIProfile(i),
                   name ? name : "(null)", emi ? emi : "(null)");
        }
    }

    BWC_SETTING st;
    memset(&st, 0, sizeof(st));
    st.sensor_size[0] = 640;
    st.sensor_size[1] = 480;
    st.vr_size[0] = 640;
    st.vr_size[1] = 480;
    st.disp_size[0] = 320;
    st.disp_size[1] = 240;
    st.tv_size[0] = 1280;
    st.tv_size[1] = 720;
    st.fps = 30;
    st.venc_codec_type = 1;
    st.vdec_codec_type = 2;
    printf("vr=%lu vt=%lu\n", st.CalcThroughput_VR(), st.CalcThroughput_VT());
    st.tv_size[0] = st.tv_size[1] = 0;
    printf("vr_notv=%lu vt_notv=%lu\n", st.CalcThroughput_VR(), st.CalcThroughput_VT());
    /* 4K at 120: past 32 bits, so it wraps for 32-bit callers only. */
    st.sensor_size[0] = st.vr_size[0] = st.tv_size[0] = 4096;
    st.sensor_size[1] = st.vr_size[1] = st.tv_size[1] = 2160;
    st.fps = 120;
    printf("vr_4k=%lu vt_4k=%lu\n", st.CalcThroughput_VR(), st.CalcThroughput_VT());

    if (!strcmp(scen, "setget")) {
        int r1, r2;
        BWC_SIZE s;
        s.width = 640;
        s.height = 480;
        printf("sensor_set=%d\n", b.SensorSize_Set(s));
        p2("sensor_get", b.SensorSize_Get());
        s.width = 800;
        s.height = 600;
        printf("vr_set=%d\n", b.VideoRecordSize_Set(s));
        p2("vr_get", b.VideoRecordSize_Get());
        s.width = 240;
        s.height = 320;
        printf("disp_set=%d\n", b.DisplaySize_Set(s));
        p2("disp_get", b.DisplaySize_Get());
        s.width = 1280;
        s.height = 720;
        printf("tv_set=%d\n", b.TvOutSize_Set(s));
        p2("tv_get", b.TvOutSize_Get());
        r1 = b.Fps_Set(30);
        r2 = b.Fps_Get();
        printf("fps_set=%d fps_get=%d\n", r1, r2);
        r1 = b.VideoEncodeCodec_Set((BWC_VCODEC_TYPE)2);
        r2 = b.VideoEncodeCodec_Get();
        printf("venc_set=%d venc_get=%d\n", r1, r2);
        r1 = b.VideoDecodeCodec_Set((BWC_VCODEC_TYPE)1);
        r2 = b.VideoDecodeCodec_Get();
        printf("vdec_set=%d vdec_get=%d\n", r1, r2);
        MTK_SMI_BWC_MM_INFO_USER info;
        memset(&info, 0, sizeof(info));
        r1 = h.get_bwc_mm_property(&info);
        printf("get_prop=%d sensor=%d,%d\n", r1, info.sensor_size[0], info.sensor_size[1]);
        printf("set_prop=%d\n", h.set_bwc_mm_property(3, 111, 222));
        printf("profile_add=%d\n", h.profile_add(&info, (BWC_PROFILE_TYPE)5));
        printf("profile_get=%d\n", h.profile_get(&info));
        printf("profile_remove=%d\n", h.profile_remove(&info, (BWC_PROFILE_TYPE)5));
        printf("_profile_add=%d\n", b._Profile_Add((BWC_PROFILE_TYPE)3));
        printf("_profile_get=%d\n", b._Profile_Get());
        printf("_profile_remove=%d\n", b._Profile_Remove((BWC_PROFILE_TYPE)3));
    }

    if (!strcmp(scen, "change")) {
        for (int i = 0; i < MEDIA_BWC_PROFILE_COUNT; i++) {
            printf("change %d on=%d\n", i, b.Profile_Change((BWC_PROFILE_TYPE)i, true));
            printf("change %d off=%d\n", i, b.Profile_Change((BWC_PROFILE_TYPE)i, false));
        }
        printf("change bad on=%d\n", b.Profile_Change((BWC_PROFILE_TYPE)99, true));
        printf("change bad off=%d\n", b.Profile_Change((BWC_PROFILE_TYPE)99, false));
    }

    if (!strcmp(scen, "ddr")) {
        printf("ddr=%d\n", b.emi_ddr_type_get());
#ifdef MEDIA_BWC_DDR_TYPE_STRING_GET
        /* The MT6757 stock library exports emi_ddr_type_string_get; probe
         * the buffer content, a small size and the NULL path. */
        char db[128];
        memset(db, 0, sizeof(db));
        int r = b.emi_ddr_type_string_get(db, (int)sizeof(db));
        printf("ddr_str=%d buf=%s\n", r, db);
        memset(db, 0, sizeof(db));
        r = b.emi_ddr_type_string_get(db, 8);
        printf("ddr_str_small=%d buf=%s\n", r, db);
        printf("ddr_str_null=%d\n", b.emi_ddr_type_string_get(nullptr, 128));
#endif
    }

    if (!strcmp(scen, "ctrl")) {
        for (int i = 0; i < MEDIA_BWC_PROFILE_COUNT; i++)
            printf("smi %d=%d\n", i,
                   b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)i, (BWC_VCODEC_TYPE)1, (i & 1) == 0));
#ifdef MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER
        char eb[128];
        for (int i = 0; i < MEDIA_BWC_PROFILE_COUNT; i++) {
            memset(eb, 0, sizeof(eb));
            int r = b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)i, (BWC_VCODEC_TYPE)1, (i & 1) == 0, eb);
            printf("emi %d=%d buf=%s\n", i, r, eb);
        }
        printf("smi bad=%d\n", b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)-1, (BWC_VCODEC_TYPE)0, true));
        memset(eb, 0, sizeof(eb));
        printf("emi bad=%d\n",
               b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)-1, (BWC_VCODEC_TYPE)0, true, eb));
        printf("emi nullbuf=%d\n",
               b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)0, (BWC_VCODEC_TYPE)0, true, nullptr));
#else
        for (int i = 0; i < MEDIA_BWC_PROFILE_COUNT; i++)
            printf("emi %d=%d\n", i,
                   b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)i, (BWC_VCODEC_TYPE)1, (i & 1) == 0));
        printf("smi bad=%d\n", b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)-1, (BWC_VCODEC_TYPE)0, true));
        printf("emi bad=%d\n", b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)-1, (BWC_VCODEC_TYPE)0, true));
#endif
    }

    if (!strcmp(scen, "mmdvfs")) {
        int r;
        r = mmdvfs_query(7, MEDIA_MMDVFS_ARG_SENSOR_SIZE, 640 * 480, MEDIA_MMDVFS_ARG_SENSOR_FPS, 30,
                         MEDIA_T_CAM_2, 1, MEDIA_MMDVFS_ARG_VENC_SIZE, 1280 * 720,
                         MEDIA_MMDVFS_ARG_END);
        printf("query7=%d\n", r);
        r = mmdvfs_query(5, MEDIA_MMDVFS_ARG_SENSOR_SIZE, 0, MEDIA_MMDVFS_ARG_END);
        printf("query5=%d\n", r);
        r = mmdvfs_query(15, MEDIA_T_CAM_2, 1, MEDIA_MMDVFS_ARG_END);
        printf("query15=%d\n", r);
#ifdef MEDIA_MMDVFS_V2_MODEL
        /* Argument type 12 is unknown to the MT6757 parse loop (its cases
         * stop at 10); the MT6735 loop does not know type 6 either. */
        r = mmdvfs_query(9, 12, 123, MEDIA_T_CAM_3, 1, MEDIA_MMDVFS_ARG_END);
#else
        r = mmdvfs_query(9, 6, 123, MEDIA_T_CAM_3, 1, MEDIA_MMDVFS_ARG_END);
#endif
        printf("query9_bad=%d\n", r);
        r = mmdvfs_set(9, MEDIA_MMDVFS_ARG_SENSOR_SIZE, 320 * 240, MEDIA_MMDVFS_ARG_SENSOR_FPS, 30,
                       MEDIA_T_CAM_3, 1, MEDIA_MMDVFS_ARG_VENC_SIZE, 320 * 240,
                       MEDIA_MMDVFS_ARG_END);
        printf("set9=%d\n", r);
        r = mmdvfs_set(8, MEDIA_MMDVFS_ARG_SENSOR_SIZE, 0, MEDIA_MMDVFS_ARG_END);
        printf("set8=%d\n", r);
        r = mmdvfs_query(8, MEDIA_MMDVFS_ARG_END);
        printf("query8=%d\n", r);
#ifdef MEDIA_MMDVFS_V2_MODEL
        /* The v2 kernel refuses SET for a scenario whose concurrency bit is
         * off (mmdvfs_mgr_v2.c handle_cmd); turn profiles 9 and 8 on
         * through the SMI CONFIG ioctl and repeat the sets. */
        printf("conc9=%d\n", b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)9, (BWC_VCODEC_TYPE)1, true));
        printf("conc8=%d\n", b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)8, (BWC_VCODEC_TYPE)1, true));
        r = mmdvfs_set(9, MEDIA_MMDVFS_ARG_SENSOR_SIZE, 320 * 240, MEDIA_MMDVFS_ARG_SENSOR_FPS, 30,
                       MEDIA_T_CAM_3, 1, MEDIA_MMDVFS_ARG_VENC_SIZE, 320 * 240,
                       MEDIA_MMDVFS_ARG_END);
        printf("set9_conc=%d\n", r);
        r = mmdvfs_set(8, MEDIA_MMDVFS_ARG_SENSOR_SIZE, 0, MEDIA_MMDVFS_ARG_END);
        printf("set8_conc=%d\n", r);
        /* Camera argument types 6-9 exist only in the MT6757 protocol. */
        r = mmdvfs_query(9, MEDIA_T_CAM_6, 1, MEDIA_T_CAM_7, 1, MEDIA_T_CAM_8, 0, MEDIA_T_CAM_9, 1,
                         MEDIA_MMDVFS_ARG_END);
        printf("query9_cams=%d\n", r);
        /* MMDVFS v2 helper exports. */
        printf("cur_step=%d\n", mmdvfs_get_current_step());
        printf("cur_mmclk=%d\n", mmdvfs_get_current_mmclk());
        printf("cur_both=%d\n", mmdvfs_get_current_mmclk_step());
        printf("resovle_step=%d\n", mmdvfs_resovle_step_from_cmd(0x1234));
        printf("resovle_mmclk=%d\n", mmdvfs_resovle_mmclk_from_cmd(0x1234));
        printf("plat_cfg=%d\n", mmdvfs_platform_config(1, 0));
        printf("direct_set=%d\n", mmdvfs_direct_mmclk_step_set(1, 1, 1));
        printf("direct_set_bad=%d\n",
               mmdvfs_direct_mmclk_step_set(MEDIA_MMDVFS_SCEN_COUNT, 1, 1));
        printf("cur_after=%d\n", mmdvfs_get_current_mmclk_step());
#endif
    }

    if (!strcmp(scen, "helpers")) {
        char buf[32];
        BWC_SIZE s = {1, 2};
        BWC_INT v;
        printf("size_load=%d size_set=%d int_load=%d int_set=%d\n", s.LoadFromProperty("x"),
               s.SetToProperty("x"), v.LoadFromProperty("x"), v.SetToProperty("x"));
        printf("prop_name=%d\n", b.property_name_str_get("x", buf));
        printf("_profile_set=%d\n", b._Profile_Set((BWC_PROFILE_TYPE)2));
    }
    return 0;
}
