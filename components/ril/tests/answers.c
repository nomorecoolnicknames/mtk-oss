// SPDX-License-Identifier: Apache-2.0
/*
 * Probe for the answers the test shim gives: CCCI sysfs contents from
 * platform/mt6735-k3.18/ril_ccci.h, binder protocol version from ril_binder.h,
 * property_get copy semantics, peer credentials and channel-node passthrough.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "ril_kernel.h"

#define PROP_VALUE_MAX 92

typedef int (*property_get_fn)(const char* key, char* value, const char* default_value);
typedef int (*property_set_fn)(const char* key, const char* value);

static void show_file(const char* label, const char* path) {
    char buf[256];
    int fd = open(path, O_RDONLY);
    ssize_t n;
    if (fd < 0) {
        printf("%s ret=-1 errno=%s\n", label, errno == ENOENT ? "ENOENT" : "other");
        return;
    }
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n < 0) n = 0;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    printf("%s \"%s\"\n", label, buf);
}

int main(void) {
    void (*enable)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "ril_shim_enable");
    property_get_fn property_get = (property_get_fn)dlsym(RTLD_DEFAULT, "property_get");
    property_set_fn property_set = (property_set_fn)dlsym(RTLD_DEFAULT, "property_set");
    char value[PROP_VALUE_MAX];
    char padded[PROP_VALUE_MAX];
    int fd, rc;
    struct ril_binder_version ver;
    int sv[2];
    struct {
        int pid;
        unsigned int uid;
        unsigned int gid;
    } cred;
    socklen_t clen = sizeof(cred);
    struct passwd* pw;

    if (!enable || !property_get || !property_set) {
        printf("no shim\n");
        return 2;
    }
    enable();

    show_file("version", RIL_CCCI_ATTR_VERSION);
    show_file("boot", RIL_CCCI_ATTR_BOOT);
    show_file("md_en", RIL_CCCI_ATTR_MD_EN);
    show_file("debug", RIL_CCCI_ATTR_DEBUG);
    show_file("kcfg_setting", RIL_CCCI_ATTR_KCFG_SETTING);
    show_file("mdsys_dump", RIL_CCCI_MDSYS_DUMP);
    show_file("missing_sysfs", RIL_CCCI_SYSFS_DIR "/not-there");

    fd = open("/dev/ril-missing-node", O_RDWR);
    printf("missing_dev ret=%d errno=%s\n", fd, fd < 0 && errno == ENOENT ? "ENOENT" : "other");
    if (fd >= 0) close(fd);

    rc = property_get("ro.mtk_enable_md1", value, "def");
    printf("prop_known rc=%d \"%s\"\n", rc, value);
    strcpy(padded, "XXXXXXXX");
    rc = property_get("ro.mtk_enable_md1", padded, "def");
    printf("prop_padding rc=%d \"%s\" after=%02x\n", rc, padded, (unsigned char)padded[2]);
    rc = property_get("ril.test.missing", value, "fallback");
    printf("prop_default rc=%d \"%s\"\n", rc, value);
    rc = property_set("ril.test.written", "yes");
    property_get("ril.test.written", value, "no");
    printf("prop_set rc=%d \"%s\"\n", rc, value);

    fd = open(RIL_BINDER_DEV, O_RDWR);
    printf("binder_open=%s\n", fd >= 0 ? "fd" : "fail");
    ver.protocol_version = -1;
    rc = fd >= 0 ? ioctl(fd, RIL_BINDER_VERSION_IOCTL, &ver) : -1;
    printf("binder_version rc=%d version=%d\n", rc, ver.protocol_version);
    if (fd >= 0) close(fd);

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0) {
        rc = getsockopt(sv[0], SOL_SOCKET, SO_PEERCRED, &cred, &clen);
        printf("peercred rc=%d uid=%u gid=%u\n", rc, cred.uid, cred.gid);
        close(sv[0]);
        close(sv[1]);
    }
    pw = getpwuid(1001);
    printf("pwuid \"%s\"\n", pw && pw->pw_name ? pw->pw_name : "(null)");
    printf("ccmni_name \"%s\"\n", RIL_CCMNI_IFNAME_FMT);
    printf("ccmni_ioctls %04x %04x %04x %04x up=%04x\n", RIL_CCMNI_SIOCGIFFLAGS,
           RIL_CCMNI_SIOCSIFFLAGS, RIL_CCMNI_SIOCSIFADDR, RIL_CCMNI_SIOCGIFINDEX, RIL_CCMNI_IFF_UP);
    printf("ccmni_ifreq size=%zu data_off=%zu in6_size=%zu in6_prefix_off=%zu "
           "in6_index_off=%zu\n",
           sizeof(struct ril_ccmni_ifreq), offsetof(struct ril_ccmni_ifreq, u),
           sizeof(struct ril_ccmni_in6_ifreq), offsetof(struct ril_ccmni_in6_ifreq, prefixlen),
           offsetof(struct ril_ccmni_in6_ifreq, ifindex));
    printf("DONE\n");
    return 0;
}
