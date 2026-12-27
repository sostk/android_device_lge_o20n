//
// SPDX-License-Identifier: Apache-2.0
//
// Aspect ratio and zoom of the HDMI inputs, like in webOS. The setting is "mode,width,height,x,y" from tuning/:
// auto, wide, 4x3 or zoom, then for zoom 0 to 15 in both directions and the position from -10 to 10.
//
#pragma once

#include <math.h>
#include <stdio.h>
#include <string.h>

#define SHAPE_PROPERTY "persist.vendor.o20n.shape"

struct Shape {
    enum Mode { kAuto, kWide, k4x3, kZoom } mode = kAuto;
    int zoomW = 0, zoomH = 0, x = 0, y = 0;
    bool operator==(const Shape&) const = default;

    static Shape parse(const char* text) {
        static const char* const names[] = {"auto", "wide", "4x3", "zoom"};
        Shape s;
        char name[8] = "";
        int end = 0;
        if (sscanf(text, "%7[a-z0-9],%d,%d,%d,%d%n", name, &s.zoomW, &s.zoomH, &s.x, &s.y, &end) != 5 || text[end]) return {};
        if (s.zoomW < 0 || s.zoomW > 15 || s.zoomH < 0 || s.zoomH > 15 || s.x < -10 || s.x > 10 || s.y < -10 || s.y > 10) return {};
        for (int i = 0; i < 4; i++) {
            if (strcmp(name, names[i])) continue;
            s.mode = Mode(i);
            return s;
        }
        return {};
    }

    struct Rect { int x, y, w, h; };

    // what is taken from a picture of that size. Each step of zoom shows 2% less of it
    Rect from(int w, int h) const {
        if (mode != kZoom) return {0, 0, w, h};
        auto part = [](int all, int zoom, int at, int* first) {
            const int size = all * (100 - 2 * zoom) / 100 / 4 * 4;    // the chip wants even numbers, colours are shared by two dots
            *first = (all - size) * (10 + at) / 20 / 2 * 2;
            return size;
        };
        Rect r;
        r.w = part(w, zoomW, x, &r.x);
        r.h = part(h, zoomH, y, &r.y);
        return r;
    }

    // where it goes, inside of "to"
    Rect at(int w, int h, const Rect& to) const {
        double shape = (double)w / h;
        if (mode == kWide || mode == kZoom) return to;
        if (mode == k4x3) shape = 4 / 3.0;
        // computers have other shapes. The 720 and 1440 wide ones of videos have no square pixels: they fill the screen
        else if (w == 720 || w == 1440 || h <= 576 || fabs(shape - 16 / 9.0) <= 0.15) return to;
        Rect r = to;
        if (shape * r.h < r.w) {
            r.w = (int)(shape * r.h / 2) * 2;
            r.x += (to.w - r.w) / 4 * 2;
        } else {
            r.h = (int)(r.w / shape / 2) * 2;
            r.y += (to.h - r.h) / 4 * 2;
        }
        return r;
    }
};
