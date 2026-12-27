/*
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cutils/native_handle.h>
#include <hardware/gralloc.h>
#include <stdint.h>

struct private_handle_t : public native_handle {
    static constexpr int kMagic = 0x6f32306e;  // "o20n"
    static constexpr int kNumFds = 1;

    // fds
    int fd;  // dma-buf
    // ints
    int magic;
    int format;
    int width;
    int height;
    int stride;  // pixels
    int size;    // bytes
    int cached;
    int usage;
    int id;  // of this buffer, not used again for a long time
    uint64_t base __attribute__((aligned(8)));  // address in this process, 0 when not mapped

    static constexpr int numIntsExpected();
    static private_handle_t* from(buffer_handle_t h);
};

constexpr int private_handle_t::numIntsExpected() {
    return (sizeof(private_handle_t) - sizeof(native_handle)) / sizeof(int) - kNumFds;
}

inline private_handle_t* private_handle_t::from(buffer_handle_t h) {
    if (!h || h->version != sizeof(native_handle) || h->numFds != kNumFds ||
        h->numInts != numIntsExpected()) {
        return nullptr;
    }
    auto* p = static_cast<private_handle_t*>(const_cast<native_handle*>(h));
    return p->magic == kMagic ? p : nullptr;
}

int fb_device_open(const hw_module_t* module, hw_device_t** device);
