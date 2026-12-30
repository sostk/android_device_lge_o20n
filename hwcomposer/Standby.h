//
// SPDX-License-Identifier: Apache-2.0
//
// The power button's standby: Android runs on and the panel gets pure black, which is no light at all on an OLED. It is what webOS
// does for "Screen off". The panel keeps its voltages, and its own cleaning still needs the TV to be really off.
//
#pragma once

class Standby {
public:
    // from Android, whenever the screen goes on or off. Only with 1 or 2 in
    // /sys/module/o20n_standby/parameters/mode, which the settings write (tuning/)
    void screen(bool on);

    // true once after every real standby: the chip has forgotten all values then
    bool slept();

private:
    bool black(bool on);
    static int wakes();
    int mWakes = wakes();
    int mBlack = -1;    // -1: not known, the service may have started again while the panel was black
};
