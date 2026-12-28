package org.o20n.tv;

import android.content.Context;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;
import android.view.Surface;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/** Plays one channel after the other. Everything slow happens on its own thread; events come from there too. */
final class Player {
    enum Trouble { NO_TUNER, NO_SIGNAL, NO_CHANNEL }

    interface Events {
        void tracks(List<Si.Stream> streams, int sound);

        void shape(Frames.Shape shape);

        void playing(boolean video);

        /** What is over the picture from now on. */
        void subtitle(SubtitleOut.Page page);

        void trouble(Trouble t);

        /** Another app took the tuner. */
        void taken();
    }

    private static final int LOOK_MS = 500, SILENT_MS = 2500, PMT_EVERY = 10;

    private final Context mContext;
    private final Events mEvents;
    private final HandlerThread mThread = new HandlerThread("tv-control");
    private final Handler mHandler;
    /** Counts up with every wish, so that work for an old one stops. */
    private volatile int mWish;
    private Tuner mTuner;
    private Channel mChannel;
    private List<Si.Stream> mStreams = List.of();
    private int mPmtVersion, mPreferred = -1, mRound;
    private Reader mVideoReader, mSoundReader, mTextReader;
    /** The id of the wanted subtitles, null for none. */
    private String mWantedText;
    private SubtitleOut mText;
    private Clock mClock = new Clock();
    private PictureOut mPictures;
    private volatile SoundOut mSound;
    private Surface mSurface;
    private volatile float mVolume = 1;
    private volatile long mHeard;
    private boolean mTold;
    private Guide mGuide;

    Player(Context context, Events events) {
        mContext = context;
        mEvents = events;
        mThread.start();
        mHandler = new Handler(mThread.getLooper());
    }

    /** find looks for the channel, null: it isn't there. That can take long, and Android ends an app that needs 2 s to answer. */
    void play(java.util.function.Supplier<Channel> find) {
        int wish = ++mWish;
        mHandler.post(() -> {
            if (wish != mWish) return;
            Channel channel = find.get();
            if (wish != mWish) return;
            if (channel != null) {
                start(channel, wish);
            } else {
                stop();
                mEvents.trouble(Trouble.NO_CHANNEL);
            }
        });
    }

    /** Waits until the old surface is free: Android takes it away after this. */
    void surface(Surface s) {
        Runnable change = () -> {
            mSurface = s;
            if (mPictures != null) mPictures.surface(s);
        };
        if (s != null) mHandler.post(change);
        else andWait(change);
    }

    private void andWait(Runnable r) {
        java.util.concurrent.CountDownLatch done = new java.util.concurrent.CountDownLatch(1);
        if (!mHandler.postAtFrontOfQueue(() -> {
            r.run();
            done.countDown();
        })) return;
        try {
            if (!done.await(2, java.util.concurrent.TimeUnit.SECONDS)) Log.w(Tuner.TAG, "the surface is still in use");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    void volume(float v) {
        mVolume = v;
        SoundOut sound = mSound;
        if (sound != null) sound.volume(v);
    }

    /** The PID of the wanted sound. */
    void sound(int pid) {
        mHandler.post(() -> {
            mPreferred = pid;
            if (mChannel == null || mStreams.isEmpty()) return;
            stopSound();
            startSound();
            mEvents.tracks(mStreams, soundPid());
        });
    }

    /** The wanted subtitles, null for none. They stay the wish on the next channel, whose ids are others. */
    void subtitle(String id) {
        mHandler.post(() -> {
            if (java.util.Objects.equals(id, mWantedText)) return;
            mWantedText = id;
            stopText();
            startText();
        });
    }

    private void startText() {
        for (Si.Stream s : mStreams) {
            if (!s.subtitle() || !s.id().equals(mWantedText)) continue;
            mText = new SubtitleOut(mClock, s, mEvents::subtitle);
            mTextReader = new Reader("tv-read-text", s.pid, new Pes(mText::add), false);
            return;
        }
    }

    private void stopText() {
        if (mTextReader != null) mTextReader.end();
        mTextReader = null;
        if (mText != null) mText.end();
        mText = null;
    }

    void release() {
        mWish++;
        mHandler.post(() -> {
            stop();
            leaveTuner();
        });
        mThread.quitSafely();
    }

    private void taken() {
        int wish = ++mWish;
        mHandler.post(() -> {
            if (wish != mWish) return;
            stop();
            leaveTuner();
            mEvents.taken();
        });
    }

    private void leaveTuner() {
        if (mTuner != null) mTuner.close();
        mTuner = null;
    }

    private void start(Channel channel, int wish) {
        stop();
        mChannel = channel;
        mPreferred = -1;
        long began = SystemClock.elapsedRealtime();
        if (mTuner == null) mTuner = Tuner.get(mContext, this::taken);
        if (mTuner == null) {
            mEvents.trouble(Trouble.NO_TUNER);
            return;
        }
        mTold = false;
        connect(wish);
        Log.i(Tuner.TAG, channel.name + " after " + (SystemClock.elapsedRealtime() - began) + " ms: " + mStreams.size() + " streams");
        look(wish);
    }

    private boolean connect(int wish) {
        Channel c = mChannel;
        if (!mTuner.tune(c.hz, c.bandwidth, c.second, () -> wish != mWish)) {
            if (wish == mWish) trouble(Trouble.NO_SIGNAL);
            return false;
        }
        Si.Section[] pmt = mTuner.table(c.pmt, Si.TABLE_PMT, c.service, 1500, () -> wish != mWish);
        if (pmt == null && wish == mWish) {
            // it may have moved
            Si.Section[] pat = mTuner.table(Si.PID_PAT, Si.TABLE_PAT, -1, 1500, () -> wish != mWish);
            Map<Integer, Integer> programs = pat == null ? Map.of() : Si.pat(pat);
            Integer pid = programs.get(c.service);
            if (pid != null) {
                c.pmt = pid;
                pmt = mTuner.table(pid, Si.TABLE_PMT, c.service, 1500, () -> wish != mWish);
            }
        }
        if (wish != mWish) return false;
        if (pmt == null) {
            trouble(mTuner.locked() ? Trouble.NO_CHANNEL : Trouble.NO_SIGNAL);
            return false;
        }
        streams(pmt[0]);
        return true;
    }

    private void trouble(Trouble t) {
        if (!mTold) mEvents.trouble(t);
        mTold = true;
    }

    private void streams(Si.Section pmt) {
        mPmtVersion = pmt.version;
        mStreams = Si.pmt(pmt);
        mClock = new Clock();
        mHeard = SystemClock.elapsedRealtime();
        mTold = false;
        Si.Stream video = null;
        for (Si.Stream s : mStreams) if (s.video() && video == null) video = s;
        mEvents.tracks(mStreams, soundPid());
        if (video != null) startVideo(video);
        startSound();
        startText();
        if (video == null && soundPid() >= 0) mEvents.playing(false);
        if (mGuide == null) mGuide = new Guide(mContext, mTuner, mChannel.transport, mChannel.network);
    }

    private int soundPid() {
        int first = -1;
        for (Si.Stream s : mStreams) {
            if (!s.sound()) continue;
            if (s.pid == mPreferred) return s.pid;
            if (first < 0 && !s.description) first = s.pid;
        }
        return first;
    }

    private void startVideo(Si.Stream s) {
        mPictures = new PictureOut(mClock, s.codec, mSurface, soundPid() < 0, new PictureOut.Events() {
            private boolean mKnown;

            @Override
            public void firstPicture() {
                mEvents.playing(true);
            }

            @Override
            public void size(int width, int height) {
                if (s.codec != Si.Codec.HEVC || mKnown) return;    // the others tell it themselves
                mKnown = true;
                Frames.Shape shape = new Frames.Shape();
                shape.width = width;
                shape.height = height;
                mEvents.shape(shape);
            }
        });
        mPictures.start();
        PictureOut out = mPictures;
        Frames frames = new Frames(s.codec, new Frames.Out() {
            @Override
            public void frame(Frames.Frame f) {
                out.add(f);
            }

            @Override
            public void shape(Frames.Shape shape) {
                Log.i(Tuner.TAG, s.codec + " " + shape);
                mEvents.shape(shape);
            }
        });
        mVideoReader = new Reader("tv-read-video", s.pid, new Pes(frames::add), true);
    }

    private void startSound() {
        int pid = soundPid();
        for (Si.Stream s : mStreams) {
            if (s.pid != pid) continue;
            mSound = new SoundOut(mClock, s.codec, mVolume);
            mSound.start();
            mSoundReader = new Reader("tv-read-sound", pid, new Pes(mSound::add), true);
        }
    }

    private void stopSound() {
        if (mSoundReader != null) mSoundReader.end();
        if (mSound != null) mSound.end();
        join(mSound);
        mSoundReader = null;
        mSound = null;
    }

    private void stop() {
        mHandler.removeCallbacksAndMessages(this);
        if (mGuide != null) mGuide.end();
        mGuide = null;
        stopStreams();
        mStreams = List.of();
    }

    private void stopStreams() {
        stopText();
        if (mVideoReader != null) mVideoReader.end();
        mVideoReader = null;
        if (mPictures != null) mPictures.end();
        stopSound();
        join(mPictures);
        mPictures = null;
    }

    static void join(Thread t) {
        if (t == null) return;
        try {
            t.join(1500);
            if (t.isAlive()) Log.w(Tuner.TAG, t.getName() + " doesn't end");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    /** Twice a second: is there still a signal, and is the channel still made the same way? */
    private void look(int wish) {
        mHandler.postDelayed(() -> {
            if (wish != mWish || mTuner == null) return;
            if (mStreams.isEmpty()) {
                connect(wish);
            } else if (SystemClock.elapsedRealtime() - mHeard > SILENT_MS) {
                trouble(mTuner.locked() ? Trouble.NO_CHANNEL : Trouble.NO_SIGNAL);
                // from the start: the decoders don't like holes
                stopStreams();
                mStreams = List.of();
            } else if (++mRound % PMT_EVERY == 0) {
                Si.Section[] pmt = mTuner.table(mChannel.pmt, Si.TABLE_PMT, mChannel.service, 1000, () -> wish != mWish);
                if (pmt != null && wish == mWish && pmt[0].version != mPmtVersion) {
                    Log.i(Tuner.TAG, "the channel changed");
                    int before = mPreferred;
                    stopStreams();
                    mPreferred = before;
                    streams(pmt[0]);
                }
            }
            look(wish);
        }, this, LOOK_MS);
    }

    /** Takes the packets of one stream out of the demux, which has room for less than half a second. */
    private final class Reader extends Thread {
        private final ParcelFileDescriptor mDemux;
        private final Pes mPes;
        private final boolean mCounts;
        private volatile boolean mStop;

        /** counts: without this stream there is no signal. */
        Reader(String name, int pid, Pes pes, boolean counts) {
            super(name);
            mCounts = counts;
            mPes = pes;
            mDemux = mTuner.demux();
            int r = mDemux == null ? -1 : Native.packets(mDemux.getFd(), pid);
            Log.i(Tuner.TAG, "pid " + pid + ": " + r);
            if (r >= 0) start();
            else Tuner.quiet(mDemux);
        }

        void end() {
            mStop = true;
            Player.join(this);
        }

        @Override
        public void run() {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_AUDIO);
            byte[] b = new byte[64 << 10];
            int errors = 0;
            while (!mStop) {
                int n = Native.read(mDemux.getFd(), b, 100);
                if (n > 0) {
                    mPes.add(b, n);
                    if (mCounts) mHeard = SystemClock.elapsedRealtime();
                } else if (n < 0) {
                    if (errors++ % 50 == 0) Log.w(Tuner.TAG, getName() + ": " + n + ", " + errors + " times");
                    mPes.reset();
                    SystemClock.sleep(5);
                }
            }
            Native.stop(mDemux.getFd());
            Tuner.quiet(mDemux);
        }
    }
}
