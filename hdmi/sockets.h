/*
 * The TV's board wires the HDMI sockets backwards: HDMI 1 on the back is port 4 of the chip, HDMI 4 is port 1. Android and our own
 * parts use the number on the back, LG's drivers for picture and sound want the chip's. Both count from 1 here.
 * Only the eARC driver doesn't care, it knows its own port.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

static inline int chip_port(int socket) { return 5 - socket; }
