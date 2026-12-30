//
// SPDX-License-Identifier: Apache-2.0
//
// Dynamic contrast as webOS does it: about 33 times a second it looks how bright the picture is and bends the brightness curve to
// fit. This is only the calculation, with webOS's steps and rounding; port/picture/test compares it with webOS's own program.
//
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

// contrast.bin, made with LG's own library for the 65 inch C1
struct ContrastFile {
    static constexpr int kPoints = 32, kRows = 7, kSteps = 5, kLevels = 4;
    struct Steps { uint16_t from[kSteps], to[kSteps]; };
    struct Table {
        uint16_t dark, bright;                                      // how many pixels, of 1024, count as the ends
        Steps black, white, colour;
        uint8_t below, above;                                       // how much of the change is used, of 255
        uint8_t control[14];                                        // for the chip as it is: on, 0, six short numbers for the colours
        uint16_t face[4][4];                                        // x, strength, x, strength
        float most, over, part, partAt[kSteps], partTo[kSteps], weight[kPoints];
        uint8_t local[28], localTable[1680];                        // for the chip as they are
        uint16_t rowAt[kRows], rows[kPoints][kRows], x[kPoints];    // the curve for some average brightnesses
        uint16_t zero;
    };
    char name[8];
    int32_t speedAt[kSteps], speed[kSteps], countAt[kSteps], count[kSteps];
    uint16_t spikePart, spikeEnd;                                   // one brightness that is much too common
    Table tables[5][kLevels];                                       // normal, Dolby Vision, HDR10, HLG, HLG with over 60 a second

    const Table& table(int hdr, bool fast, int level) const { return tables[hdr == 3 && fast ? 4 : hdr][level]; }
    bool good(size_t size) const { return size == sizeof(ContrastFile) && !memcmp(name, "O20NDC01", 8); }
};
static_assert(sizeof(ContrastFile::Table) == 292 + 28 + 1680 + 526 + 2);

class ContrastCurve {
public:
    static constexpr int kPoints = ContrastFile::kPoints, kBins = 64;
    // what the driver counts in every picture
    struct Seen {
        uint32_t average;   // 0 to 1023
        int32_t min, max, peakLow, peakHigh;
        uint32_t skin, saturation, difference, motion, texture, bin[kBins], colour[32], hue[32];    // of bin only the first 32 are filled
    };
    // what it wants
    struct Curve {
        uint32_t y[kPoints], x[kPoints];
        uint16_t tone[2][33];       // another curve, for HDR. Straight, HDR has its own way here
        uint16_t face[4][4];
        bool operator==(const Curve& o) const { return !memcmp(this, &o, sizeof(o)); }
    };
    static_assert(sizeof(Seen) == 552 && sizeof(Curve) == 420);

    void use(const ContrastFile* file, const ContrastFile::Table* table, int level) {
        mFile = file;
        mTable = table;
        mLevel = level;
    }

    // hdr: HDR10 or HLG. gain: for the colours, in percent
    void next(const Seen& seen, bool hdr, Curve* out, int* gain) {
        const ContrastFile::Table& t = *mTable;
        uint32_t bin[kPoints], total = 0;
        for (int i = 0; i < kPoints; i++) total += bin[i] = seen.bin[i];
        if (total > kMostPixels) {
            const float f = float(kMostPixels) / float(total);
            total = 0;
            for (uint32_t& b : bin) total += b = uint32_t(float(b) * f);
        }
        const int average = seen.average, change = abs(average - mAverage);
        mAverage = average;

        // where the picture starts and ends
        uint32_t sum = 0;
        for (int i = 0; i < kPoints; i++) sum += bin[i] * (i * 32 + 80);
        const uint32_t mean = total ? sum / total : 0;
        const uint32_t d = total * (t.dark - 1u), b = t.bright * total;
        const uint32_t black = std::min(mean, (level(bin, (d + total) >> 10) >> 1) + (level(bin, d >> 10) >> 2) + (level(bin, (d + 2 * total) >> 10) >> 2));
        int white = std::max(mean, (level(bin, (b + total * 3) >> 10) >> 1) + (level(bin, b >> 10) >> 1)) + 4;
        if (white > 1022) white = 1023;
        if (white <= int(black)) white = black + 1;

        const int most = std::max_element(bin, bin + kPoints) - bin;
        uint32_t even[kPoints];
        std::copy(bin, bin + kPoints, even);
        if (most < mFile->spikeEnd && (total * mFile->spikePart) >> 7 <= bin[most])
            even[most] = !most ? bin[1] : most == kPoints - 1 ? bin[most - 1] : (bin[most - 1] + bin[most + 1]) >> 1;

        // the more the picture changes, the faster it follows
        const int speed = std::clamp(between(change, mFile->speedAt, mFile->speed, ContrastFile::kSteps), 1, 100);
        const int before = mCount;
        mCount = mLevel == mLastLevel ? between(change, mFile->countAt, mFile->count, ContrastFile::kSteps) : 1;
        if (before < mCount) mCount = before + 1;
        auto follow = [speed](int& now, int next) { now = int((double(now) * (100. - speed) + double(next) * speed) / 100. + (next < now ? 0 : 0.99)); };

        int curve[kPoints], x[kPoints];
        std::copy(t.x, t.x + kPoints, x);
        rows(average, curve);
        white = between(white, x, curve, kPoints);
        follow(mBlack, step(t.black, black));
        follow(mWhite, step(t.white, white));
        follow(mColour, step(t.colour, average));
        follow(mSlow, average);

        // LG's curve for this brightness, pulled apart to the ends of the picture
        rows(mSlow, curve);
        const int stretch = mBlack < white ? white * 1000 / (white - mBlack) : 1000;
        for (int i = 1; i <= 28; i++) {
            int v = curve[i] - 64 - mBlack;
            v = v + 64 >= 941 ? 876 : v;
            curve[i] = v < 0 ? 64 : limit(v * stretch / 1000 + 64);
        }
        for (int i = 1; i <= 28; i++) curve[i] = limit(mWhite * (curve[i] - 64) / 100 + 64);
        spread(even, curve);
        for (int i = 0; i < kPoints; i++) {
            const int off = abs(curve[i] - x[i]), use = int(float(off) * float(curve[i] > x[i] ? t.above : t.below) / 255.f + 0.5);
            curve[i] = curve[i] > x[i] ? x[i] + use : x[i] - use;
        }
        if (flat(bin, total) && mSlow <= (hdr ? 64 : 70)) std::copy(x, x + kPoints, curve);    // a test picture

        // no jumps
        for (int i = 0; i < kPoints; i++) {
            for (int n = kOld - 1; n; n--) mOld[n][i] = mOld[n - 1][i];
            mOld[0][i] = curve[i];
            if (mCount > 0) {
                int all = 0;
                for (int n = 0; n < mCount; n++) all += mOld[n][i];
                curve[i] = all / mCount;
            }
            const int by = (curve[i] - mLast[i]) / 2;
            if (abs(by) > 1) curve[i] = mLast[i] + by;
            mLast[i] = curve[i];
            out->y[i] = curve[i];
            out->x[i] = x[i];
        }
        mLastLevel = mLevel;

        for (auto& line : out->tone) for (int i = 0; i < 33; i++) line[i] = i < 17 ? i * 32 : i == 29 ? 940 : i * 32 - 1;
        uint32_t skin = 0, hues = 0;
        for (int i = 0; i < 32; i++) {
            hues += seen.hue[i];
            if (i >= 2 && i <= 4) skin += seen.hue[i];
        }
        const float faces = hues ? 1.f - float(skin) / float(hues) : 1.f;
        for (int k = 0; k < 4; k++) for (int i = 0; i < 4; i++) out->face[k][i] = k % 2 ? uint16_t(float(t.face[k][i]) * faces) : t.face[k][i];
        *gain = mColour;
    }

private:
    static constexpr uint32_t kMostPixels = 1920 * 1080;
    static constexpr int kOld = 5;

    static int limit(int v) { return std::clamp(v, 64, 940); }

    template <typename T, typename U>
    static int between(int v, const T* from, const U* to, int n) {
        if (v >= int(from[n - 1])) return to[n - 1];
        if (v <= int(from[0])) return to[0];
        int i = 0;
        while (v >= int(from[i + 1])) i++;
        return int(to[i]) + (((int(to[i + 1]) - int(to[i])) * (v - int(from[i])) * 32 / (int(from[i + 1]) - int(from[i]))) >> 5);
    }

    static int step(const ContrastFile::Steps& s, int v) { return between(v, s.from, s.to, ContrastFile::kSteps); }

    // how bright the first "count" pixels are, from the darkest on
    static uint32_t level(const uint32_t* bin, uint32_t count) {
        for (int i = 0; i < kPoints; i++) {
            if (count < bin[i]) return i * 32 + (((count << 8) / bin[i]) >> 3);
            count -= bin[i];
        }
        return 1024;
    }

    void rows(int average, int* curve) const {
        for (int i = 0; i < kPoints; i++) curve[i] = between(average, mTable->rowAt, mTable->rows[i], ContrastFile::kRows);
    }

    // more room for the brightnesses that are seen a lot
    void spread(const uint32_t* bin, int* curve) {
        const ContrastFile::Table& t = *mTable;
        const float v = mAverage;
        float part = t.partTo[0];
        if (v > t.partAt[ContrastFile::kSteps - 1]) part = t.partTo[ContrastFile::kSteps - 1];
        else if (v >= t.partAt[0]) {
            int i = 1;
            while (i < ContrastFile::kSteps - 1 && !(v < t.partAt[i])) i++;
            part = ((t.partTo[i] - t.partTo[i - 1]) * (v - t.partAt[i - 1])) / (t.partAt[i] - t.partAt[i - 1]) + t.partTo[i - 1];
        }
        uint32_t count = 1;
        for (int i = 1; i <= 29; i++) count += bin[i];
        float share[30], sum = 1;
        for (int i = 1; i <= 29; i++) {
            const float p = float(bin[i]) / float(count);
            sum += share[i] = (1.f - p) * p * float(count);
        }
        for (int i = 1; i <= 29; i++) {
            float p = share[i] / sum;
            if (p > t.most) p = (p - t.most) / t.over + t.most;
            mShare[i] = share[i] = float(double(mShare[i] * 0.95f) + double(t.weight[i] * p * t.part * part) * (1. - 0.95f));
        }
        int up[29] = {curve[1]};
        for (int i = 1; i <= 28; i++) up[i] = int((share[i] + share[i] + share[i + 1]) * 32.f) + curve[i + 1] + up[i - 1] - curve[i];
        if (up[28] <= 64) return;
        const float fit = float(curve[29] - 64) / (float(up[28]) - 64.f);
        for (int i = 1; i <= 28; i++) curve[i + 1] = limit(int(64.f + float(up[i] - 64) * fit));
    }

    // nearly everything is in two places
    static bool flat(const uint32_t* bin, uint32_t total) {
        int a = 0, c = 1, e = 0, f = 1;
        uint32_t most = 0;
        for (int i = 0; i < kPoints - 1; i++)
            if (bin[i] + bin[i + 1] > most) most = bin[i] + bin[i + 1], a = i, c = i + 1;
        most = 0;
        for (int i = 0; i < kPoints; i++) {
            if (i == a || i == c) continue;
            const int n = i + 1 == a ? c + 1 : i + 1;
            const uint32_t both = bin[i] + (n < kPoints ? bin[n] : 0);
            if (both > most) most = both, e = i, f = n;
        }
        uint32_t sum = 0;
        for (int i = 0; i < kPoints; i++)
            if (i == a || i == c || i == e || i == f) sum += bin[i];
        return sum >= 1023 * (total >> 10);
    }

    const ContrastFile* mFile = nullptr;
    const ContrastFile::Table* mTable = nullptr;
    int mLevel = 0, mLastLevel = 4;
    // webOS starts with these, too
    int mAverage = 512, mBlack = 0, mWhite = 100, mColour = 100, mSlow = 512, mCount = 1;
    int mOld[kOld][kPoints] = {};
    int mLast[kPoints] = {32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 480, 512,
                          544, 576, 608, 640, 672, 704, 736, 768, 800, 832, 864, 896, 928, 936, 992, 1023};
    float mShare[kPoints] = {};
};
