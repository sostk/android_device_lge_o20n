//
// SPDX-License-Identifier: Apache-2.0
//
// The way through the scaler takes 60 pictures a second and no more. A video with 50 or 60 that once fell behind its sound stays
// behind for ever: the player throws every picture away, too late, and the screen stands still until the user seeks. So when
// pictures come out later than they did before, every second one is left out until the time is made up.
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

    // The decoder had nothing to do: the player waits for its data and stops its clock. What was before does not count
    void idle() { mHave = false; mBehind = false; }

    // A picture goes to the player. waited: all buffers were with the player, so it has more than enough. Times in us
    void out(int64_t time, int64_t now, bool waited) {
        const int64_t gap = now - time;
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
        // slower videos make the time up by themselves
        mLeft = mBehind && !mLeft && step > 0 && step < kFast;
        return mLeft;
    }

private:
    static constexpr int kFirst = 16;                             // pictures
    static constexpr int64_t kShort = 50000, kLong = 200000;      // with few and with many pictures at the player
    static constexpr int64_t kFast = 25000, kJump = 1000000;

    int64_t mBest = 0, mLast = 0, mMargin = kShort, mBefore = 0;
    int mCount = 0;
    bool mHave = false, mBehind = false, mLeft = false;
};

}  // namespace o20n
