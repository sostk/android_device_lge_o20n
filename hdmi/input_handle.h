/*
 * What stands for an HDMI input on its way from the HDMI service through Android to the composer: no picture, only the port.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cutils/native_handle.h>

constexpr int kInputHandleMagic = 0x68646d69;

/* 0: something else */
inline int inputPort(const native_handle_t* h) {
    if (!h || h->numFds != 0 || h->numInts != 2 || h->data[0] != kInputHandleMagic) return 0;
    return h->data[1] >= 1 && h->data[1] <= 4 ? h->data[1] : 0;
}
