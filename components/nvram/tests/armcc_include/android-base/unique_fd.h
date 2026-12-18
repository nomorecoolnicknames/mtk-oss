// SPDX-License-Identifier: Apache-2.0
/* Minimal stand-in for android-base/unique_fd.h, used only by tests/build.sh.
 * The Android 11 tree's Parcel.h includes this header, but the partial tree on
 * the build host does not check out system/libbase.  Nothing in the NVRAM agent
 * sources uses unique_fd; the declaration in Parcel.h just needs the type. */
#ifndef ANDROID_BASE_UNIQUE_FD_H
#define ANDROID_BASE_UNIQUE_FD_H
namespace android {
namespace base {
class unique_fd {
  public:
    unique_fd() : fd_(-1) {}
    explicit unique_fd(int fd) : fd_(fd) {}
    int get() const { return fd_; }

  private:
    int fd_;
};
}  // namespace base
}  // namespace android
#endif
