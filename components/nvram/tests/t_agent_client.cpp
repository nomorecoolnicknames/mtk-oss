// SPDX-License-Identifier: Apache-2.0
/*
 * Drive libnvramagentclient.so, stock or replacement, through dlopen/dlsym and
 * its vtables.  A local BBinder records proxy parcels; the exported
 * sNvRAMAgentService slot is injected in wrappers mode.  The real binder
 * transport and ServiceManager lookup are not exercised.
 */
#include "NvRAMAgentClient.h"

#include <binder/Binder.h>
#include <binder/Parcel.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <utils/String16.h>

using namespace android;

static char g_stock_client[512];
#define BOOT_MODE NVRAM_BOOT_MODE_PATH

static uint64_t fnv64(const unsigned char* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

static void fill_pattern(char* p, size_t n, int seed) {
    for (size_t i = 0; i < n; i++) p[i] = (char)((i * 41 + seed * 13 + 7) & 0xff);
}

class FakeBinder : public BBinder {
  public:
    FakeBinder() : BBinder() {}

  protected:
    virtual status_t onTransact(uint32_t code, const Parcel& data, Parcel* reply,
                                uint32_t flags = 0) {
        (void)flags;
        bool iface = data.enforceInterface(String16("NvRAMAgent"));
        switch (code) {
            case 1: {
                int32_t lid = data.readInt32();
                printf("fake code=1 iface=%d lid=%d\n", iface ? 1 : 0, lid);
                reply->writeInt32(0);
                reply->writeInt32(4);
                reply->write("ABCD", 4);
                break;
            }
            case 2: {
                int32_t lid = data.readInt32();
                int32_t size = data.readInt32();
                char* buf = (char*)malloc(size > 0 ? (size_t)size : 1);
                data.read(buf, (size_t)size);
                printf("fake code=2 iface=%d lid=%d size=%d hash=%016llx\n", iface ? 1 : 0, lid,
                       size,
                       (unsigned long long)fnv64((unsigned char*)buf,
                                                 (size_t)(size > 0 ? size : 0)));
                free(buf);
                reply->writeInt32(0);
                reply->writeInt32(size);
                break;
            }
            case 3: {
                size_t len = 0;
                const char16_t* s = data.readString16Inplace(&len);
                char name[256] = {0};
                for (size_t i = 0; i < len && i < sizeof name - 1; i++)
                    name[i] = (char)(s ? s[i] : 0);
                printf("fake code=3 iface=%d name=%s\n", iface ? 1 : 0, name);
                reply->writeInt32(0);
                reply->writeInt32(3);
                reply->write("XYZ", 3);
                break;
            }
            case 4: {
                size_t len = 0;
                const char16_t* s = data.readString16Inplace(&len);
                char name[256] = {0};
                for (size_t i = 0; i < len && i < sizeof name - 1; i++)
                    name[i] = (char)(s ? s[i] : 0);
                int32_t size = data.readInt32();
                char* buf = (char*)malloc(size > 0 ? (size_t)size : 1);
                data.read(buf, (size_t)size);
                printf("fake code=4 iface=%d name=%s size=%d hash=%016llx\n", iface ? 1 : 0, name,
                       size,
                       (unsigned long long)fnv64((unsigned char*)buf,
                                                 (size_t)(size > 0 ? size : 0)));
                free(buf);
                reply->writeInt32(0);
                reply->writeInt32(1);
                break;
            }
            case 5: {
                int32_t lid = data.readInt32();
                printf("fake code=5 iface=%d lid=%d\n", iface ? 1 : 0, lid);
                reply->writeInt32(0);
                reply->writeInt32(64);
                reply->writeInt32(3);
                break;
            }
            case 6: {
                int32_t lid = data.readInt32();
                int32_t rec = data.readInt32();
                int32_t size = data.readInt32();
                char* buf = (char*)malloc(size > 0 ? (size_t)size : 1);
                data.read(buf, (size_t)size);
                printf("fake code=6 iface=%d lid=%d rec=%d size=%d hash=%016llx\n", iface ? 1 : 0,
                       lid, rec, size,
                       (unsigned long long)fnv64((unsigned char*)buf,
                                                 (size_t)(size > 0 ? size : 0)));
                free(buf);
                reply->writeInt32(0);
                reply->writeInt32(size);
                break;
            }
            default:
                printf("fake code=%u iface=%d default\n", code, iface ? 1 : 0);
                reply->writeInt32(-1);
                break;
        }
        return 0;
    }
};

struct Lib {
    void* h;
    sp<INvRAMAgent> (*asInterface)(const sp<IBinder>&);
    void* (*create)();
    char* (*readFile)(void*, int, int*);
    int (*writeFile)(void*, int, int, char*);
    int (*writeFileEx)(void*, int, int, int, char*);
    char* (*readFileByName)(void*, char*, int*);
    int (*writeFileByName)(void*, char*, int, char*);
    int (*getFileDesSize)(void*, int, int*, int*);
    sp<INvRAMAgent>* serviceSlot;
};

template <typename T>
static T resolve(void* h, const char* name) {
    void* p = dlsym(h, name);
    if (!p) fprintf(stderr, "dlsym %s: %s\n", name, dlerror());
    return (T)p;
}

static bool load_lib(Lib& l, const char* path) {
    memset(&l, 0, sizeof l);
    l.h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!l.h) {
        fprintf(stderr, "dlopen %s: %s\n", path, dlerror());
        return false;
    }
    l.asInterface = resolve<sp<INvRAMAgent> (*)(const sp<IBinder>&)>(
            l.h, "_ZN11INvRAMAgent11asInterfaceERKN7android2spINS0_7IBinderEEE");
    l.create = resolve<void* (*)()>(l.h, "_ZN16NvRAMAgentClient6createEv");
    l.readFile = resolve<char* (*)(void*, int, int*)>(l.h, "_ZN16NvRAMAgentClient8readFileEiRi");
    l.writeFile =
            resolve<int (*)(void*, int, int, char*)>(l.h, "_ZN16NvRAMAgentClient9writeFileEiiPc");
    l.writeFileEx = resolve<int (*)(void*, int, int, int, char*)>(
            l.h, "_ZN16NvRAMAgentClient11writeFileExEiiiPc");
    l.readFileByName = resolve<char* (*)(void*, char*, int*)>(
            l.h, "_ZN16NvRAMAgentClient14readFileByNameEPcRi");
    l.writeFileByName = resolve<int (*)(void*, char*, int, char*)>(
            l.h, "_ZN16NvRAMAgentClient15writeFileByNameEPciS0_");
    l.getFileDesSize = resolve<int (*)(void*, int, int*, int*)>(
            l.h, "_ZN16NvRAMAgentClient14getFileDesSizeEiRiS0_");
    l.serviceSlot = resolve<sp<INvRAMAgent>*>(l.h, "_ZN16NvRAMAgentClient18sNvRAMAgentServiceE");
    return l.asInterface && l.create && l.readFile && l.writeFile && l.writeFileEx &&
           l.readFileByName && l.writeFileByName && l.getFileDesSize && l.serviceSlot;
}

static void set_boot_mode(const char* value) {
    int fd = open(BOOT_MODE, O_WRONLY | O_TRUNC);
    if (fd >= 0) {
        if (write(fd, value, strlen(value)) < 0) {
        }
        close(fd);
    }
}

static void print_buf(const char* label, char* buf, int size) {
    if (buf)
        printf("%s nonnull size=%d hash=%016llx\n", label, size,
               (unsigned long long)fnv64((unsigned char*)buf, (size_t)(size > 0 ? size : 0)));
    else
        printf("%s null size=%d\n", label, size);
}

static void run_proxy(Lib& l, sp<INvRAMAgent>& proxy) {
    int size = 77;
    char* buf = proxy->readFile(2, &size);
    print_buf("proxy readFile lid=2", buf, size);
    free(buf);

    char data[16];
    fill_pattern(data, sizeof data, 1);
    printf("proxy writeFile lid=2 ret=%d\n", proxy->writeFile(2, (int)sizeof data, data));
    printf("proxy writeFileEx lid=7 ret=%d\n", proxy->writeFileEx(7, 1, (int)sizeof data, data));

    int sz = -1, num = -1;
    int ret = proxy->getFileDesSize(2, &sz, &num);
    printf("proxy getFileDesSize lid=2 ret=%d size=%d num=%d\n", ret, sz, num);

    int untouched = 1234;
    buf = proxy->readFileByName((char*)"AUXADC", &untouched);
    printf("proxy readFileByName ret=%s untouched=%d\n", buf ? "nonnull" : "null", untouched);
    free(buf);

    printf("proxy writeFileByName ret=%d\n",
           proxy->writeFileByName((char*)"AUXADC", (int)sizeof data, data));
}

static void run_wrappers(Lib& l, sp<INvRAMAgent>& proxy) {
    if (l.serviceSlot) *l.serviceSlot = proxy;
    set_boot_mode("0");

    void* client = l.create();
    printf("wrapper create=%s\n", client ? "nonnull" : "null");
    if (!client) {
        printf("wrapper create failed\n");
        return;
    }

    char data[16];
    fill_pattern(data, sizeof data, 2);

    int size = 77;
    char* buf = l.readFile(client, 2, &size);
    print_buf("wrapper readFile lid=2", buf, size);
    free(buf);

    printf("wrapper writeFile lid=2 ret=%d\n", l.writeFile(client, 2, (int)sizeof data, data));
    printf("wrapper writeFileEx lid=7 ret=%d\n",
           l.writeFileEx(client, 7, 1, (int)sizeof data, data));

    int sz = -1, num = -1;
    int ret = l.getFileDesSize(client, 2, &sz, &num);
    printf("wrapper getFileDesSize lid=2 ret=%d size=%d num=%d\n", ret, sz, num);

    int untouched = 1234;
    buf = l.readFileByName(client, (char*)"AUXADC", &untouched);
    printf("wrapper readFileByName ret=%s untouched=%d size=%d\n", buf ? "nonnull" : "null",
           untouched, buf ? 0 : 0);
    free(buf);

    printf("wrapper writeFileByName ret=%d\n",
           l.writeFileByName(client, (char*)"AUXADC", (int)sizeof data, data));

    /* Direct read path: boot mode 1 skips the binder and reads libnvram. */
    set_boot_mode("1");
    size = 77;
    buf = l.readFile(client, 2, &size);
    print_buf("wrapper direct readFile lid=2", buf, size);
    free(buf);
    set_boot_mode("0");
}

static void run_identity(Lib& l, sp<INvRAMAgent>& proxy) {
    if (l.serviceSlot) *l.serviceSlot = proxy;
    set_boot_mode("0");
    void* client = l.create();
    if (!client) return;
    char data[16];
    fill_pattern(data, sizeof data, 3);
    printf("wrapper writeFile identity lid=1 ret=%d\n",
           l.writeFile(client, 1, (int)sizeof data, data));
    printf("wrapper writeFileEx identity lid=53 ret=%d\n",
           l.writeFileEx(client, 53, 0, (int)sizeof data, data));
    printf("wrapper writeFileByName identity ret=%d\n",
           l.writeFileByName(client, (char*)"BT_Addr", (int)sizeof data, data));
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <stock|repl> <repl.so> [mode]\n", argv[0]);
        return 2;
    }
    const char* who = argv[1];
    const char* repl_path = argv[2];
    const char* mode = argc > 3 ? argv[3] : "proxy";
    Lib l;
    const char* path = repl_path;
    if (strcmp(who, "stock") == 0) {
        const char* root = getenv("MTKOSS_SYSROOT");
        if (!root) {
            fprintf(stderr, "MTKOSS_SYSROOT not set\n");
            return 1;
        }
        snprintf(g_stock_client, sizeof g_stock_client, "%s/system/lib/libnvramagentclient.so",
                 root);
        path = g_stock_client;
    }
    if (!load_lib(l, path)) return 1;

    sp<FakeBinder> fake = new FakeBinder();
    sp<IBinder> as_binder = fake;
    sp<INvRAMAgent> proxy = l.asInterface(as_binder);
    if (proxy == NULL) {
        fprintf(stderr, "asInterface returned NULL\n");
        return 1;
    }
    printf("asInterface=%s\n", proxy != NULL ? "nonnull" : "null");

    if (strcmp(mode, "proxy") == 0) {
        run_proxy(l, proxy);
    } else if (strcmp(mode, "wrappers") == 0) {
        run_wrappers(l, proxy);
    } else if (strcmp(mode, "identity") == 0) {
        run_identity(l, proxy);
    } else {
        fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    return 0;
}
