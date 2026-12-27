package org.o20n.tv;

import android.os.Handler;
import android.os.Looper;

import java.util.ArrayDeque;
import java.util.List;
import java.util.function.Consumer;

/** Shows subtitles when their time has come. What is shown changes on the main thread. */
final class SubtitleOut {
    /** Lines or pictures, neither for nothing. The pictures are for a screen of width x height. */
    record Page(List<Teletext.Line> lines, List<DvbSub.Picture> pictures, int width, int height) {
        static final Page EMPTY = new Page(List.of(), List.of(), 0, 0);

        boolean empty() {
            return lines.isEmpty() && pictures.isEmpty();
        }
    }

    private record Waiting(long media, long until, Page page) {}

    /** Further away from the picture than this, the time is wrong and doesn't count. */
    private static final long WRONG_US = 15_000_000, FOREVER = Long.MAX_VALUE;
    private static final int LOOK_MS = 40, MOST = 64;
    /** Teletext has no end time. If its end gets lost, the text goes away after this. */
    private static final int TELETEXT_S = 30;

    private final Clock mClock;
    private final Consumer<Page> mShow;
    private final Teletext mTeletext;
    private final DvbSub mPictures;
    private final Handler mMain = new Handler(Looper.getMainLooper());
    private final ArrayDeque<Waiting> mQueue = new ArrayDeque<>();
    private long mUntil = FOREVER, mLength;
    private boolean mEnd;

    SubtitleOut(Clock clock, Si.Stream s, Consumer<Page> show) {
        mClock = clock;
        mShow = show;
        mTeletext = s.codec != Si.Codec.TELETEXT ? null
                : new Teletext(s.page, (pts, lines) -> wait(pts, TELETEXT_S, new Page(lines, List.of(), 0, 0)));
        mPictures = s.codec != Si.Codec.DVBSUB ? null
                : new DvbSub(s.page, s.ancillary, (pts, seconds, width, height, pictures) -> wait(pts, seconds, new Page(List.of(), pictures, width, height)));
        mMain.post(this::look);
    }

    /** One packet of the stream, from its reader. */
    void add(long pts, byte[] d, int from, int to) {
        if (mTeletext != null) mTeletext.add(pts, d, from, to);
        if (mPictures != null) mPictures.add(pts, d, from, to);
    }

    private synchronized void wait(long pts, int seconds, Page page) {
        long now = mClock.now(), media = pts < 0 ? Clock.UNSET : mClock.near(pts);
        // teletext often has no time or that of another clock: then it is for now
        if (now != Clock.UNSET && (media == Clock.UNSET || Math.abs(media - now) > WRONG_US)) media = Clock.UNSET;
        if (mQueue.size() >= MOST) mQueue.poll();
        mQueue.add(new Waiting(media, seconds * 1_000_000L, page));
    }

    void end() {
        synchronized (this) {
            mEnd = true;
            mQueue.clear();
        }
        mMain.post(() -> mShow.accept(Page.EMPTY));
    }

    private void look() {
        Page show = null;
        synchronized (this) {
            if (mEnd) return;
            long now = mClock.now();
            // When the time of the broadcast jumps back, some from before it are still here and would never come:
            // what was sent before one that is due is over.
            int due = 0, i = 0;
            for (Waiting w : mQueue) {
                i++;
                if (now != Clock.UNSET && w.media <= now) due = i;
            }
            for (; due > 0; due--) {
                Waiting w = mQueue.poll();
                show = w.page;
                mLength = w.until;
                mUntil = show.empty() ? FOREVER : now + mLength;
            }
            if (mUntil != FOREVER && now != Clock.UNSET) mUntil = Math.min(mUntil, now + mLength);
            if (show == null && now != Clock.UNSET && now > mUntil) {
                show = Page.EMPTY;
                mUntil = FOREVER;
            }
        }
        if (show != null) mShow.accept(show);
        mMain.postDelayed(this::look, LOOK_MS);
    }
}
