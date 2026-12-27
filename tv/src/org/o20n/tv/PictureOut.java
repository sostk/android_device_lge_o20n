package org.o20n.tv;

import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaFormat;
import android.util.Log;
import android.view.Surface;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.ArrayDeque;
import java.util.Arrays;

/** Decodes the pictures of a channel and shows each at its time. */
final class PictureOut extends Thread {
    interface Events {
        void firstPicture();

        /** Without a header that says it: from the decoder. */
        void size(int width, int height);
    }

    private static final long FEED_US = 800_000, LATE_US = 80_000, JUMP_US = 3_000_000, ALONE_US = 500_000, BEHIND_US = 700_000;
    private static final long PATIENCE_NS = 3_000_000_000L, STILL_NS = 250_000_000L;
    private static final int MAX_BYTES = 24 << 20;

    private record Input(Frames.Frame frame, long media) {}

    private final Clock mClock;
    private final Events mEvents;
    private final String mMime;
    private final boolean mAlone;
    private final ArrayDeque<Input> mQueue = new ArrayDeque<>();
    private final MediaCodec.BufferInfo mInfo = new MediaCodec.BufferInfo();
    private int mBytes;
    private boolean mWaitKey = true, mShown, mSurfaceNew = true;
    private Surface mSurface;
    private MediaCodec mDecoder;
    private int mReady = -1;
    private long mReadyMedia, mReadySince, mLast = Clock.UNSET;
    private volatile boolean mStop;
    private int mPictures, mDropped, mSkipped;
    private long mReport, mReleased;

    /** alone: there is no sound that would set the clock. */
    PictureOut(Clock clock, Si.Codec codec, Surface surface, boolean alone, Events events) {
        super("tv-picture");
        mClock = clock;
        mEvents = events;
        mSurface = surface;
        mAlone = alone;
        mMime = switch (codec) {
            case MPEG2 -> MediaFormat.MIMETYPE_VIDEO_MPEG2;
            case H264 -> MediaFormat.MIMETYPE_VIDEO_AVC;
            default -> MediaFormat.MIMETYPE_VIDEO_HEVC;
        };
    }

    synchronized void add(Frames.Frame f) {
        if (mStop) return;
        if (mBytes > MAX_BYTES) {
            Log.w(Tuner.TAG, "too many pictures waiting");
            mQueue.clear();
            mBytes = 0;
            mWaitKey = true;
        }
        if (mWaitKey && !f.key) return;
        mWaitKey = false;
        // nearly every picture brings its time. This is only for a gap
        long media = f.pts >= 0 ? mClock.micros(f.pts) : mLast == Clock.UNSET ? Clock.UNSET : mLast + 40_000;
        if (media == Clock.UNSET) return;
        mLast = media;
        mQueue.add(new Input(f, media));
        mBytes += f.data.length;
        notifyAll();
    }

    /** Returns when the old one isn't used any more. */
    void surface(Surface s) {
        synchronized (this) {
            mSurface = s;
            mSurfaceNew = true;
            notifyAll();
            long end = System.nanoTime() + 1_000_000_000L;
            while (mSurfaceNew && isAlive() && System.nanoTime() < end) {
                try {
                    wait(50);
                } catch (InterruptedException e) {
                    return;
                }
            }
        }
    }

    void end() {
        mStop = true;
        synchronized (this) {
            notifyAll();
        }
    }

    @Override
    public void run() {
        android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_DISPLAY);
        while (!mStop) {
            try {
                if (takeSurface()) loop();
            } catch (IllegalStateException | IOException | IllegalArgumentException e) {
                Log.e(Tuner.TAG, "picture decoder", e);
                close();
                synchronized (this) {
                    mSurfaceNew = true;    // open it again
                }
                android.os.SystemClock.sleep(200);
            }
        }
        close();
        synchronized (this) {
            mSurfaceNew = false;
            notifyAll();
        }
    }

    /** false: there is nothing to show it on. */
    private boolean takeSurface() throws IOException {
        Surface s;
        synchronized (this) {
            if (!mSurfaceNew) {
                if (mDecoder != null) return true;
                try {
                    wait(100);
                } catch (InterruptedException e) {
                    mStop = true;
                }
                if (mDecoder == null) drop();
                return false;
            }
            s = mSurface;
        }
        try {
            if (s == null || !s.isValid()) {
                close();
            } else if (mDecoder != null) {
                mDecoder.setOutputSurface(s);
            } else {
                open(s);
            }
        } finally {
            synchronized (this) {
                mSurfaceNew = mSurface != s;
                notifyAll();
            }
        }
        return mDecoder != null;
    }

    private synchronized void drop() {
        mQueue.clear();
        mBytes = 0;
        mWaitKey = true;
    }

    private void open(Surface s) throws IOException {
        MediaFormat f = MediaFormat.createVideoFormat(mMime, 1920, 1080);
        f.setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 2 << 20);
        f.setInteger(MediaFormat.KEY_FRAME_RATE, 25);
        f.setInteger(MediaFormat.KEY_PRIORITY, 0);
        // Android's order: the TV's own decoder comes first, the software only if that one doesn't start
        for (MediaCodecInfo codec : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
            if (codec.isEncoder() || !Arrays.asList(codec.getSupportedTypes()).contains(mMime)) continue;
            try {
                mDecoder = MediaCodec.createByCodecName(codec.getName());
                mDecoder.configure(f, s, null, 0);
                mDecoder.start();
                break;
            } catch (IllegalStateException | IOException | IllegalArgumentException e) {
                Log.w(Tuner.TAG, codec.getName() + " doesn't start: " + e);
                close();
            }
        }
        if (mDecoder == null) throw new IOException("no decoder for " + mMime);
        mShown = false;
        synchronized (this) {
            // the ones that wait may start in the middle
            while (!mQueue.isEmpty() && !mQueue.peek().frame.key) mBytes -= mQueue.poll().frame.data.length;
            if (mQueue.isEmpty()) mWaitKey = true;
        }
        Log.i(Tuner.TAG, "picture decoder " + mDecoder.getName());
    }

    private void close() {
        if (mDecoder != null) mDecoder.release();
        mDecoder = null;
        mReady = -1;
    }

    private void loop() {
        boolean fed = feed();
        if (mReady < 0) take(fed ? 0 : 5000);
        if (mReady >= 0) show(fed);
        if (System.nanoTime() - mReport > 10_000_000_000L) {
            if (mReport != 0) {
                Log.i(Tuner.TAG, "pictures " + mPictures + " in 10 s, late " + mDropped + ", not decoded " + mSkipped);
            }
            mReport = System.nanoTime();
            mPictures = mDropped = mSkipped = 0;
        }
    }

    private boolean feed() {
        Input in;
        synchronized (this) {
            in = mQueue.peek();
        }
        if (in == null) return false;
        long now = mClock.now();
        if (now != Clock.UNSET && in.media < now - BEHIND_US && in.media > now - JUMP_US && skip()) return true;
        if (now != Clock.UNSET && in.media > now + FEED_US && in.media < now + JUMP_US) return false;
        int i = mDecoder.dequeueInputBuffer(0);
        if (i < 0) return false;
        synchronized (this) {
            in = mQueue.poll();
            if (in != null) mBytes -= in.frame.data.length;
        }
        ByteBuffer b = mDecoder.getInputBuffer(i);
        if (in == null || b == null || in.frame.data.length > b.capacity()) {
            mDecoder.queueInputBuffer(i, 0, 0, 0, 0);
            return false;
        }
        b.put(in.frame.data);
        mDecoder.queueInputBuffer(i, 0, in.frame.data.length, in.media, in.frame.key ? MediaCodec.BUFFER_FLAG_KEY_FRAME : 0);
        return true;
    }

    /** The decoder can't keep up: go on with the next picture that needs no other, if there is one. */
    private synchronized boolean skip() {
        int n = 0;
        for (Input in : mQueue) {
            if (n > 0 && in.frame.key) break;
            n++;
        }
        if (n == mQueue.size()) return false;
        mSkipped += n;
        while (n-- > 0) mBytes -= mQueue.poll().frame.data.length;
        return true;
    }

    private void take(long wait) {
        int i = mDecoder.dequeueOutputBuffer(mInfo, wait);
        if (i == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
            MediaFormat f = mDecoder.getOutputFormat();
            int w = f.getInteger(MediaFormat.KEY_WIDTH), h = f.getInteger(MediaFormat.KEY_HEIGHT);
            if (f.containsKey("crop-right")) w = f.getInteger("crop-right") + 1 - f.getInteger("crop-left");
            if (f.containsKey("crop-bottom")) h = f.getInteger("crop-bottom") + 1 - f.getInteger("crop-top");
            mEvents.size(w, h);
        }
        if (i < 0) return;
        mReady = i;
        mReadyMedia = mInfo.presentationTimeUs;
        mReadySince = System.nanoTime();
    }

    private void show(boolean busy) {
        long now = mClock.now();
        if (!mShown) {
            // the first one at once, then it waits for the sound
            if (mAlone && now == Clock.UNSET) mClock.set(mReadyMedia - ALONE_US, System.nanoTime(), Long.MAX_VALUE);
            release(System.nanoTime());
            mShown = true;
            mEvents.firstPicture();
            return;
        }
        long left = now == Clock.UNSET ? Long.MAX_VALUE : mReadyMedia - now;
        if (Math.abs(left) > JUMP_US) {
            if (now != Clock.UNSET && left > 0 && newestNear(now)) {
                // the broadcast jumped back and the sound is there already: these are the last ones from before
                release(System.nanoTime());
                return;
            }
            // no sound yet, or the broadcast jumped and the sound hasn't got there: wait, but not forever
            if (System.nanoTime() - mReadySince < PATIENCE_NS) {
                if (!busy) android.os.SystemClock.sleep(5);
                return;
            }
            mClock.set(mReadyMedia, System.nanoTime(), Long.MAX_VALUE);
            left = 0;
        }
        if (left < -LATE_US && System.nanoTime() - mReleased < STILL_NS) {
            mDecoder.releaseOutputBuffer(mReady, false);
            mReady = -1;
            mDropped++;
        } else if (left < 30_000) {
            release(System.nanoTime() + Math.max(0, left) * 1000);
        } else if (!busy) {
            android.os.SystemClock.sleep(Math.min(10, (left - 25_000) / 1000));
        }
    }

    private synchronized boolean newestNear(long now) {
        return mLast != Clock.UNSET && Math.abs(mLast - now) < JUMP_US;
    }

    private void release(long at) {
        mDecoder.releaseOutputBuffer(mReady, at);
        mReady = -1;
        mReleased = System.nanoTime();
        mPictures++;
    }
}
