/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The two symbols libcam_utils.so imports for android::GraphicBuffer but the Android 11 platform no
 * longer exports in the Android 6 shape. The camera sensor path never constructs a GraphicBuffer;
 * this stub exists so the stock library can be loaded at all, and it aborts if it is ever called so
 * a test can never quietly pass through it.
 */
void ct07_graphic_buffer_ctor(void *self, unsigned int w, unsigned int h, int format,
                              unsigned int usage)
    __asm__("_ZN7android13GraphicBufferC1Ejjij");
void ct07_graphic_buffer_ctor(void *self, unsigned int w, unsigned int h, int format,
                              unsigned int usage)
{
    (void)self;
    (void)w;
    (void)h;
    (void)format;
    (void)usage;
    __builtin_trap(); /* see the note above about libc */
}

void ct07_graphic_buffer_ctor_handle(void *self, unsigned int w, unsigned int h, int format,
                                     unsigned int usage, unsigned int stride,
                                     void *handle, unsigned char owns)
    __asm__("_ZN7android13GraphicBufferC1EjjijjP13native_handleb");
void ct07_graphic_buffer_ctor_handle(void *self, unsigned int w, unsigned int h, int format,
                                     unsigned int usage, unsigned int stride,
                                     void *handle, unsigned char owns)
{
    (void)self;
    (void)w;
    (void)h;
    (void)format;
    (void)usage;
    (void)stride;
    (void)handle;
    (void)owns;
    __builtin_trap(); /* see the note above about libc */
}
