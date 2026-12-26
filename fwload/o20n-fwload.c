/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * o20n-fwload <device> <file>: gives a processor inside the chip its firmware and starts it, for example the video decoder:
 *   o20n-fwload /dev/fwload_vdec /vendor/firmware/vdec.bin
 * The numbers are from kdriver/core/fwload/fwload.h in the kernel.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct fwload_image2 {
    char name[32];
    uint64_t data;
    uint32_t size;
};

#define FWLOAD_IOCTL_LOAD2 _IOW('F', 4, struct fwload_image2)
#define FWLOAD_IOCTL_RUN _IO('F', 5)

static int fail(const char* what) {
    fprintf(stderr, "o20n-fwload: %s: %s\n", what, strerror(errno));
    return 1;
}

int main(int argc, char** argv) {
    struct fwload_image2 image = {.name = "rom"};
    struct stat st;

    if (argc != 3) {
        fprintf(stderr, "usage: o20n-fwload <device> <file>\n");
        return 2;
    }

    int file = open(argv[2], O_RDONLY | O_CLOEXEC);
    if (file < 0 || fstat(file, &st)) return fail(argv[2]);
    if (st.st_size <= 0 || st.st_size > 64 * 1024 * 1024) {
        fprintf(stderr, "o20n-fwload: %s: strange size\n", argv[2]);
        return 1;
    }
    void* data = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, file, 0);
    if (data == MAP_FAILED) return fail(argv[2]);

    int device = open(argv[1], O_RDWR | O_CLOEXEC);
    if (device < 0) return fail(argv[1]);
    image.data = (uintptr_t)data;
    image.size = st.st_size;
    if (ioctl(device, FWLOAD_IOCTL_LOAD2, &image) < 0) return fail("load");
    if (ioctl(device, FWLOAD_IOCTL_RUN) < 0) return fail("run");
    return 0;
}
