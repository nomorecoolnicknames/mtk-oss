// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libbwc.so: exercises the profile tables and helper,
 * throughput math, getters/setters, Profile_Change, band control, DDR parsing,
 * MMDVFS query/set and the unsupported-property helpers.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { BWC_PROFILE_NONE = 0 } BWC_PROFILE_TYPE;
typedef enum { BWC_VCODEC_NONE = 0 } BWC_VCODEC_TYPE;

typedef struct {
    int flag;
    int concurrent_profile;
    int sensor_size[2];
    int video_record_size[2];
    int display_size[2];
    int tv_out_size[2];
    int fps;
    int video_encode_codec;
    int video_decode_codec;
    int hw_ovl_limit;
} MTK_SMI_BWC_MM_INFO_USER;

class BWC_SIZE {
  public:
    int width;
    int height;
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
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE, BWC_VCODEC_TYPE, bool);
    int emi_ddr_type_get();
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
const char* BwcProfileType_GetStr(BWC_PROFILE_TYPE);

static void p2(const char* name, BWC_SIZE s) {
    printf("%s -> %d,%d\n", name, s.width, s.height);
}

int main(int argc, char** argv) {
    const char* scen = argc > 1 ? argv[1] : "normal";
    BWC b;
    BWCHelper h;
    BWC_MONITOR mon;

    int ms = mon.get_smi_bw_state();
    int mq = mon.query_hwc_max_pixel();
    printf("monitor state=%d query=%d ctorstate=%d\n", ms, mq, mon.state);

    for (int i = -1; i < 19; i++)
        printf("profile[%d]=%s\n", i, BwcProfileType_GetStr((BWC_PROFILE_TYPE)i));

    if (!strcmp(scen, "normal")) {
        for (int i = -1; i < 17; i++) {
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
    printf("vr=%u vt=%u\n", st.CalcThroughput_VR(), st.CalcThroughput_VT());
    st.tv_size[0] = st.tv_size[1] = 0;
    printf("vr_notv=%u vt_notv=%u\n", st.CalcThroughput_VR(), st.CalcThroughput_VT());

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
        for (int i = 0; i < 16; i++) {
            printf("change %d on=%d\n", i, b.Profile_Change((BWC_PROFILE_TYPE)i, true));
            printf("change %d off=%d\n", i, b.Profile_Change((BWC_PROFILE_TYPE)i, false));
        }
        printf("change bad on=%d\n", b.Profile_Change((BWC_PROFILE_TYPE)99, true));
        printf("change bad off=%d\n", b.Profile_Change((BWC_PROFILE_TYPE)99, false));
    }

    if (!strcmp(scen, "ddr")) {
        printf("ddr=%d\n", b.emi_ddr_type_get());
    }

    if (!strcmp(scen, "ctrl")) {
        for (int i = 0; i < 16; i++)
            printf("smi %d=%d\n", i,
                   b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)i, (BWC_VCODEC_TYPE)1, (i & 1) == 0));
        for (int i = 0; i < 16; i++)
            printf("emi %d=%d\n", i,
                   b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)i, (BWC_VCODEC_TYPE)1, (i & 1) == 0));
        printf("smi bad=%d\n", b.smi_bw_ctrl_set((BWC_PROFILE_TYPE)-1, (BWC_VCODEC_TYPE)0, true));
        printf("emi bad=%d\n", b.emi_bw_ctrl_set((BWC_PROFILE_TYPE)-1, (BWC_VCODEC_TYPE)0, true));
    }

    if (!strcmp(scen, "mmdvfs")) {
        int r;
        r = mmdvfs_query(7, 0, 640 * 480, 1, 30, 2, 1, 7, 1280 * 720, 8);
        printf("query7=%d\n", r);
        r = mmdvfs_query(5, 0, 0, 8);
        printf("query5=%d\n", r);
        r = mmdvfs_query(15, 2, 1, 8);
        printf("query15=%d\n", r);
        r = mmdvfs_query(9, 6, 123, 3, 1, 8);
        printf("query9_bad=%d\n", r);
        r = mmdvfs_set(9, 0, 320 * 240, 1, 30, 3, 1, 7, 320 * 240, 8);
        printf("set9=%d\n", r);
        r = mmdvfs_set(8, 0, 0, 8);
        printf("set8=%d\n", r);
        r = mmdvfs_query(8, 8);
        printf("query8=%d\n", r);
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
