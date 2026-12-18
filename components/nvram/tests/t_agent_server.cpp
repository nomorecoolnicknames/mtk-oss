// SPDX-License-Identifier: Apache-2.0
/*
 * Drive the nvram_agent_binder transaction handler directly: the stock binary
 * is dlopen'd and its constructor and onTransact are called at known offsets;
 * the replacement comes from libagent_server_repl.so.  Both receive the same
 * Parcel data; the script compares replies and files.  The real binder
 * transport and ServiceManager are not exercised.
 */
#include <android/log.h>
#include <binder/Parcel.h>
#include <binder/ProcessState.h>
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utils/String16.h>

#include "mtkoss_config.h"
#include "nvram_platform.h"

using namespace android;

static char g_stock_binder[512];

/* The stock handler waits for service.nvram_init to become "Ready". */
extern "C" int property_get(const char* key, char* value, const char* def) {
    if (strcmp(key, NVRAM_PROP_NVRAM_INIT) == 0) {
        strcpy(value, "Ready");
        return 5;
    }
    if (strcmp(key, NVRAM_PROP_HARDWARE) == 0) {
        struct mtkoss_config* cfg = mtkoss_config_load("nvram");
        strcpy(value, mtkoss_config_str(cfg, "hardware", NVRAM_DEFAULT_HARDWARE));
        mtkoss_config_free(cfg);
        return 6;
    }
    if (strcmp(key, NVRAM_PROP_CRYPTO_STATE) == 0) {
        strcpy(value, "unencrypted");
        return 11;
    }
    if (strcmp(key, NVRAM_PROP_COMBO_CHIPID) == 0) {
        struct mtkoss_config* cfg = mtkoss_config_load("nvram");
        strcpy(value, mtkoss_config_str(cfg, "combo_chipid", NVRAM_DEFAULT_COMBO_CHIPID));
        mtkoss_config_free(cfg);
        return 6;
    }
    if (strcmp(key, NVRAM_PROP_VOLD_DECRYPT) == 0) {
        strcpy(value, "");
        return 0;
    }
    if (def) {
        strcpy(value, def);
        return (int)strlen(value);
    }
    value[0] = 0;
    return 0;
}

struct Agent {
    bool stock;
    void* self;
    int (*onTransact)(void*, uint32_t, const Parcel&, Parcel*, uint32_t);
};

static uint64_t fnv64(const unsigned char* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

static void fill_pattern(char* p, size_t n, int seed) {
    for (size_t i = 0; i < n; i++) p[i] = (char)((i * 37 + seed * 17 + 11) & 0xff);
}

static int call_txn(Agent& a, uint32_t code, Parcel& data, Parcel& reply) {
    data.setDataPosition(0);
    reply.setDataPosition(0);
    int r = a.onTransact(a.self, code, data, &reply, 0);
    reply.setDataPosition(0);
    return r;
}

static void print_status_reply(const char* label, int tr, Parcel& reply, bool has_ret) {
    int32_t status = -999;
    if (reply.dataSize() >= 4) status = reply.readInt32();
    if (has_ret && status >= 0 && reply.dataSize() >= reply.dataPosition() + 4)
        printf("%s transact=%d status=%d ret=%d\n", label, tr, status, reply.readInt32());
    else
        printf("%s transact=%d status=%d\n", label, tr, status);
}

static void print_read_reply(const char* label, int tr, Parcel& reply) {
    int32_t status = -999;
    if (reply.dataSize() >= 4) status = reply.readInt32();
    if (status >= 0 && reply.dataSize() >= reply.dataPosition() + 4) {
        int32_t size = reply.readInt32();
        if (size > 0 && size < (64 * 1024 * 1024) &&
            reply.dataSize() >= reply.dataPosition() + (size_t)size) {
            char* buf = (char*)malloc((size_t)size);
            reply.read(buf, (size_t)size);
            printf("%s transact=%d status=%d size=%d hash=%016llx\n", label, tr, status, size,
                   (unsigned long long)fnv64((unsigned char*)buf, size));
            free(buf);
        } else {
            printf("%s transact=%d status=%d size=%d\n", label, tr, status, size);
        }
    } else {
        printf("%s transact=%d status=%d\n", label, tr, status);
    }
}

static void op_read(Agent& a, int lid) {
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeInt32(lid);
    int tr = call_txn(a, 1, data, reply);
    char label[64];
    snprintf(label, sizeof label, "readFile lid=%d", lid);
    print_read_reply(label, tr, reply);
}

static void op_write(Agent& a, int lid, int size, int seed) {
    char* buf = (char*)malloc((size_t)size);
    fill_pattern(buf, (size_t)size, seed);
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeInt32(lid);
    data.writeInt32(size);
    data.write(buf, (size_t)size);
    int tr = call_txn(a, 2, data, reply);
    char label[80];
    snprintf(label, sizeof label, "writeFile lid=%d size=%d seed=%d bufhash=%016llx", lid, size,
             seed, (unsigned long long)fnv64((unsigned char*)buf, (size_t)size));
    print_status_reply(label, tr, reply, true);
    free(buf);
}

static void op_write_raw(Agent& a, int lid, int size) {
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeInt32(lid);
    data.writeInt32(size);
    int tr = call_txn(a, 2, data, reply);
    char label[80];
    snprintf(label, sizeof label, "writeFile raw lid=%d size=%d", lid, size);
    print_status_reply(label, tr, reply, true);
}

static void op_write_ex(Agent& a, int lid, int rec_no, int size, int seed) {
    char* buf = (char*)malloc((size_t)size);
    fill_pattern(buf, (size_t)size, seed);
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeInt32(lid);
    data.writeInt32(rec_no);
    data.writeInt32(size);
    data.write(buf, (size_t)size);
    int tr = call_txn(a, 6, data, reply);
    char label[96];
    snprintf(label, sizeof label, "writeFileEx lid=%d rec=%d size=%d seed=%d bufhash=%016llx", lid,
             rec_no, size, seed, (unsigned long long)fnv64((unsigned char*)buf, (size_t)size));
    print_status_reply(label, tr, reply, true);
    free(buf);
}

static void op_write_ex_raw(Agent& a, int lid, int rec_no, int size) {
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeInt32(lid);
    data.writeInt32(rec_no);
    data.writeInt32(size);
    int tr = call_txn(a, 6, data, reply);
    char label[96];
    snprintf(label, sizeof label, "writeFileEx raw lid=%d rec=%d size=%d", lid, rec_no, size);
    print_status_reply(label, tr, reply, true);
}

static void op_read_name(Agent& a, const char* name) {
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeString16(String16(name));
    int tr = call_txn(a, 3, data, reply);
    char label[128];
    snprintf(label, sizeof label, "readFileByName name=%s", name);
    print_read_reply(label, tr, reply);
}

static void op_write_name(Agent& a, const char* name, int size, int seed) {
    char* buf = (char*)malloc((size_t)size);
    fill_pattern(buf, (size_t)size, seed);
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeString16(String16(name));
    data.writeInt32(size);
    data.write(buf, (size_t)size);
    int tr = call_txn(a, 4, data, reply);
    char label[160];
    snprintf(label, sizeof label, "writeFileByName name=%s size=%d seed=%d bufhash=%016llx", name,
             size, seed, (unsigned long long)fnv64((unsigned char*)buf, (size_t)size));
    print_status_reply(label, tr, reply, true);
    free(buf);
}

static void op_get_size(Agent& a, int lid) {
    Parcel data, reply;
    data.writeInterfaceToken(String16("NvRAMAgent"));
    data.writeInt32(lid);
    int tr = call_txn(a, 5, data, reply);
    int32_t status = -999;
    if (reply.dataSize() >= 4) status = reply.readInt32();
    if (status >= 0 && reply.dataSize() >= reply.dataPosition() + 8) {
        int32_t size = reply.readInt32();
        int32_t num = reply.readInt32();
        printf("getFileDesSize lid=%d transact=%d status=%d size=%d num=%d\n", lid, tr, status,
               size, num);
    } else {
        printf("getFileDesSize lid=%d transact=%d status=%d\n", lid, tr, status);
    }
}

static void op_unknown(Agent& a, int code) {
    Parcel data, reply;
    data.setDataPosition(0);
    reply.setDataPosition(0);
    int tr = a.onTransact(a.self, (uint32_t)code, data, &reply, 0);
    reply.setDataPosition(0);
    printf("unknown code=%d transact=%d replysize=%zu", code, tr, reply.dataSize());
    if (reply.dataSize() >= 4) printf(" first=%d", reply.readInt32());
    printf("\n");
}

static void run_reads(Agent& a) {
    op_read(a, 1);
    op_read(a, 2);
    op_read(a, 53);
}

static void run_diff(Agent& a) {
    run_reads(a);
    op_get_size(a, 2);
    op_get_size(a, 7);
    op_read(a, 7);

    op_write(a, 2, 76, 3);
    op_read(a, 2);
    op_write(a, 7, 4096, 4);
    op_read(a, 7);
    op_write_ex(a, 7, 1, 4096, 5);
    op_read(a, 7);
    op_write_ex(a, 7, 2, 4096, 6);
    op_read(a, 7);

    op_read_name(a, "APRDCL/AUXADC");
    op_read_name(a, "BT_Addr");
    op_write_name(a, "APRDCL/AUXADC", 76, 7);
    op_read(a, 2);

    /* Failure paths: wrong record size, the -1 size sentinel, bad lid. */
    op_write(a, 2, 4, 8);
    op_write_ex(a, 2, 0, 4, 9);
    op_write_raw(a, 2, -1);
    op_write_ex_raw(a, 7, 0, -1);
    op_read(a, 999);
    op_get_size(a, 999);
    op_unknown(a, 99);
}

static void run_identity(Agent& a) {
    run_reads(a);
    op_write(a, 1, 64, 21);
    op_write(a, 53, 512, 22);
    op_write_ex(a, 1, 0, 64, 23);
    op_write_ex(a, 53, 0, 512, 24);
    op_write_name(a, "BT_Addr", 64, 25);
    op_write_name(a, "PRODUCT_INFO", 1024, 26);
    op_write_raw(a, 59, 1024);
    /* Control: a calibration record still accepts a write. */
    op_write_name(a, "APRDCL/AUXADC", 76, 27);
    op_read(a, 2);
}

static void* find_stock_base() {
    struct find_ctx {
        const char* want;
        void* base;
    } ctx = {g_stock_binder, NULL};
    dl_iterate_phdr(
            [](struct dl_phdr_info* info, size_t, void* arg) -> int {
                struct find_ctx* c = (struct find_ctx*)arg;
                if (info->dlpi_name && strstr(info->dlpi_name, "nvram_agent_binder")) {
                    c->base = (void*)info->dlpi_addr;
                    return 1;
                }
                return 0;
            },
            &ctx);
    return ctx.base;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s <stock|repl> <repl.so> <mode>\n", argv[0]);
        return 2;
    }
    const char* who = argv[1];
    const char* repl_so = argv[2];
    const char* mode = argv[3];
    Agent agent;

    if (strcmp(who, "stock") == 0) {
        const char* root = getenv("MTKOSS_SYSROOT");
        if (!root) {
            fprintf(stderr, "MTKOSS_SYSROOT not set\n");
            return 1;
        }
        snprintf(g_stock_binder, sizeof g_stock_binder, "%s/system/bin/nvram_agent_binder", root);
        void* h = dlopen(g_stock_binder, RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            fprintf(stderr, "stock dlopen failed: %s\n", dlerror());
            return 1;
        }
        void* base = find_stock_base();
        if (!base) {
            fprintf(stderr, "stock base not found: %s\n", g_stock_binder);
            return 1;
        }
        static unsigned char obj[64] __attribute__((aligned(16)));
        memset(obj, 0, sizeof obj);
        void (*ctor)(void*) = (void (*)(void*))((char*)base + 0x3684 + 1);
        ctor(obj);
        printf("stock base=%p ctor=%p\n", base, (void*)ctor);
        agent.stock = true;
        agent.self = obj;
        agent.onTransact = (int (*)(void*, uint32_t, const Parcel&, Parcel*, uint32_t))(
                (char*)base + 0x2850 + 1);
    } else {
        void* h = dlopen(repl_so, RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            fprintf(stderr, "repl dlopen failed: %s\n", dlerror());
            return 1;
        }
        void* (*newfn)() = (void* (*)())dlsym(h, "nvram_agent_new");
        int (*transact)(void*, uint32_t, const Parcel&, Parcel*, uint32_t) =
                (int (*)(void*, uint32_t, const Parcel&, Parcel*, uint32_t))dlsym(
                        h, "nvram_agent_onTransact");
        if (!newfn || !transact) {
            fprintf(stderr, "repl symbols: %s\n", dlerror());
            return 1;
        }
        agent.stock = false;
        agent.self = newfn();
        agent.onTransact = transact;
    }

    if (strcmp(mode, "diff") == 0)
        run_diff(agent);
    else if (strcmp(mode, "reads") == 0)
        run_reads(agent);
    else if (strcmp(mode, "identity") == 0)
        run_identity(agent);
    else {
        fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    return 0;
}
