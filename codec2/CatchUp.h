//
// SPDX-License-Identifier: Apache-2.0
//
// The way through the scaler takes 60 pictures a second and no more. A video with 50 or 60 that once fell behind its sound stays
// behind for ever: the player throws every picture away, too late, and the screen stands still until the user seeks. So when
// pictures come out later than they did before, every second one is left out until the time is made up.
//
// Played faster, 60 pictures a second become 90 or 120. Then some are left out all the time. The player says how many it wants
// (its "operating rate", the video's rate times the speed).
//
// How late the player finds them nobody tells us. What we know is when a picture came out and which time it has in the video.
//
#pragma once

#include <algorithm>
#include <stdint.h>

namespace o20n {

class CatchUp {
public:
    void start() { *this = {}; }

    // What the player says, any time. 0: nothing
    void rate(float wanted) {
        // more than four times 60 is no film that somebody watches, but an app that wants to be done soon: it needs every picture
        const float now = wanted > kScaler + 1 && wanted <= 4 * kScaler ? wanted : 0;
        if (now == mRate) return;
        mRate = now;
        mHave = mBehind = false;
    }

    // The decoder had nothing to do: the player waits for its data and stops its clock. What was before does not count
    void idle() { mHave = false; mBehind = false; }

    // A picture goes to the player, after leaveOut() was asked. waited: all buffers were with the player, so it has more than enough. Times in us
    void out(int64_t time, int64_t now, bool waited) {
        const int64_t gap = now - mPlayed;
        // the buffers do not run out that early, then it was the surface that was not ready
        if (mCount < kFirst) { mCount++; waited = false; }
        if (!mHave || waited || time < mLast || time - mLast > kJump) {
            mBest = gap;
            mMargin = waited ? kLong : kShort;
            mBehind = false;
            mHave = true;
        }
        mLast = time;
        mBest = std::min(mBest, gap);
        const int64_t late = gap - mBest;
        if (late > mMargin) mBehind = true;
        else if (late <= mMargin / 4) mBehind = false;
    }

    // Asked for every picture before it goes to the scaler, in the order they are shown
    bool leaveOut(int64_t time) {
        const int64_t step = time - mBefore;
        mBefore = time;
        const bool fast = step > 0 && step < kFast;
        // files often have whole milliseconds, so the middle of many
        if (fast) mStep = mStep ? mStep + (step - mStep) / 16 : step;
        const float speed = mRate && mStep ? std::max(1.f, mRate * mStep / 1e6f) : 1;
        // slower videos make the time up by themselves, and their rate can be the one of another size of the same video
        mPlayed += fast ? int64_t(step / speed) : step;
        if (!fast) { mShare = 0; return false; }
        mShare += (mRate ? kScaler / mRate : 1) * (mBehind ? .5f : 1);
        if (mShare < 1) return true;
        mShare = std::min(mShare - 1, 1.f);
        return false;
    }

private:
    static constexpr int kFirst = 16;                             // pictures
    static constexpr int64_t kShort = 50000, kLong = 200000;      // with few and with many pictures at the player
    static constexpr int64_t kFast = 25000, kJump = 1000000;
    static constexpr float kScaler = 60;                          // pictures a second

    int64_t mBest = 0, mLast = 0, mMargin = kShort, mBefore = 0;
    int64_t mPlayed = 0;                                          // the time in the video, as long as it takes to play
    float mRate = 0, mStep = 0, mShare = 0;                       // mShare: from 1 on a picture is shown
    int mCount = 0;
    bool mHave = false, mBehind = false;
};

}  // namespace o20n
