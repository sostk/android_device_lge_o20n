package org.o20n.tv;

/** What time of the broadcast is playing now, in microseconds. The sound sets it, the pictures follow. */
final class Clock {
    static final long UNSET = Long.MIN_VALUE;
    private static final long WRAP = 1L << 33;
    private long mMedia = UNSET, mAt, mEnd = Long.MAX_VALUE;
    private long mLast = -1;

    /** The 33 bits of a broadcast start again every 26.5 hours: this goes on counting. */
    synchronized long micros(long pts) {
        if (mLast < 0) mLast = pts + WRAP;
        long step = (pts - mLast + WRAP / 2) % WRAP;
        if (step < 0) step += WRAP;
        mLast += step - WRAP / 2;
        return mLast * 100 / 9;
    }

    /** The same for a stream that may have wrong times: they don't change anything here. UNSET before the first of the others. */
    synchronized long near(long pts) {
        if (mLast < 0) return UNSET;
        long step = (pts - mLast + WRAP / 2) % WRAP;
        if (step < 0) step += WRAP;
        return (mLast + step - WRAP / 2) * 100 / 9;
    }

    /** "media" plays at the time "at" of System.nanoTime(), and nothing after "end" is there yet. */
    synchronized void set(long media, long at, long end) {
        mMedia = media;
        mAt = at;
        mEnd = end;
    }

    synchronized void clear() {
        mMedia = UNSET;
    }

    synchronized long now() {
        return mMedia == UNSET ? UNSET : Math.min(mEnd, mMedia + (System.nanoTime() - mAt) / 1000);
    }
}
