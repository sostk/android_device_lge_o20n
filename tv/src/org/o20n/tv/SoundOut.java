package org.o20n.tv;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTimestamp;
import android.media.AudioTrack;
import android.util.Log;

import java.util.ArrayDeque;
import java.util.concurrent.LinkedBlockingDeque;
import java.util.concurrent.TimeUnit;

/** Decodes and plays the sound of a channel, and keeps the clock. */
final class SoundOut extends Thread {
    /** So much sound is there before it starts, and is kept: the reserve for a bad moment. */
    private static final long START_US = 350_000, GAP_US = 40_000, JUMP_US = 700_000, DRIFT_US = 120_000;
    private static final int MAX_PACKETS = 400;

    private record Packet(byte[] data, long pts) {}

    private record Piece(long frame, long media) {}

    private final Clock mClock;
    private final long mSound;
    private final LinkedBlockingDeque<Packet> mQueue = new LinkedBlockingDeque<>();
    private final ArrayDeque<Piece> mPieces = new ArrayDeque<>();
    private final short[] mPcm = new short[2 * 48000];
    private AudioTrack mTrack;
    private int mRate, mSpeed;
    private long mWritten, mNext;
    private volatile long mNewest = Clock.UNSET;
    private volatile float mVolume = 1;
    private volatile boolean mStop;
    private double mReserve;
    private long mTarget, mStarted;

    SoundOut(Clock clock, Si.Codec codec, float volume) {
        super("tv-sound");
        mClock = clock;
        mVolume = volume;
        mSound = Native.soundOpen(switch (codec) {
            case MP2 -> 0;
            case AC3 -> 1;
            case EAC3 -> 2;
            case AAC -> 3;
            default -> 4;
        });
    }

    void add(long pts, byte[] d, int from, int to) {
        if (mStop) return;
        if (mQueue.size() > MAX_PACKETS) mQueue.clear();
        if (pts >= 0) mNewest = mClock.micros(pts);
        mQueue.add(new Packet(java.util.Arrays.copyOfRange(d, from, to), pts));
    }

    void volume(float v) {
        mVolume = v;
        AudioTrack t = mTrack;
        if (t != null) {
            try {
                t.setVolume(v);
            } catch (IllegalStateException e) {
                Log.w(Tuner.TAG, "volume", e);
            }
        }
    }

    void end() {
        mStop = true;
        interrupt();
    }

    @Override
    public void run() {
        android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_AUDIO);
        long[] info = new long[2];
        try {
            while (!mStop) {
                Packet p = mQueue.poll(50, TimeUnit.MILLISECONDS);
                if (p == null) {
                    tick();
                    continue;
                }
                int n = Native.soundDecode(mSound, p.data, p.data.length, p.pts, mPcm, info);
                if (n > 0) play(n, (int) info[0], info[1] < 0 ? mNext : mClock.micros(info[1]), info[1] < 0);
            }
        } catch (InterruptedException e) {
            // end()
        } finally {
            if (mTrack != null) mTrack.release();
            Native.soundClose(mSound);
            mClock.clear();
        }
    }

    private void play(int n, int rate, long media, boolean unknown) throws InterruptedException {
        if (mTrack == null || rate != mRate) {
            if (unknown) return;
            if (!open(rate)) return;
        }
        int from = 0;
        long off = media - mNext;
        if (mPieces.isEmpty()) {
            begin(media);
        } else if (Math.abs(off) > JUMP_US) {
            // the broadcast jumped: go on with the new time
            Log.i(Tuner.TAG, "sound jumps by " + off / 1000 + " ms");
            begin(media);
        } else if (off > GAP_US) {
            short[] silence = new short[2 * (int) (off * mRate / 1_000_000)];
            write(silence, 0, silence.length / 2);
        } else if (off < -GAP_US) {
            from = (int) Math.min(n, -off * mRate / 1_000_000);
        }
        write(mPcm, from, n - from);
    }

    /** False while Android's sound service starts again: this packet is lost, the next one tries again. */
    private boolean open(int rate) throws InterruptedException {
        if (mTrack != null) mTrack.release();
        mTrack = null;
        AudioFormat format = new AudioFormat.Builder().setSampleRate(rate).setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build();
        int least = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
        try {
            mTrack = new AudioTrack.Builder().setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                            .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                    .setAudioFormat(format).setBufferSizeInBytes(Math.max(2 * least, rate * 4 / 2)).build();
        } catch (UnsupportedOperationException e) {
            Log.w(Tuner.TAG, "no sound yet", e);
            Thread.sleep(500);
            return false;
        }
        mTrack.setVolume(mVolume);
        mRate = mSpeed = rate;
        mWritten = 0;
        mPieces.clear();
        mStarted = 0;
        return true;
    }

    /** A new stretch of sound starts here, with some of it already waiting. */
    private void begin(long media) throws InterruptedException {
        for (int i = 0; i < 40 && !mStop && mNewest - media < START_US && mNewest - media > -JUMP_US; i++) {
            Thread.sleep(25);
            if (i % 4 == 0) tick();
        }
        mPieces.add(new Piece(mWritten, media));
        while (mPieces.size() > 20) mPieces.poll();
        mNext = media;
        mTarget = 0;
        mReserve = 0;
        mStarted = System.nanoTime();
    }

    private void write(short[] pcm, int from, int frames) {
        while (frames > 0 && !mStop && mTrack != null) {
            int part = Math.min(frames, mRate / 20);
            int n = mTrack.write(pcm, 2 * from, 2 * part, AudioTrack.WRITE_BLOCKING);
            if (mTrack.getPlayState() != AudioTrack.PLAYSTATE_PLAYING) mTrack.play();
            if (n <= 0) {
                Log.w(Tuner.TAG, "sound stopped: " + n);
                mTrack.release();
                mTrack = null;    // e.g. the output changed: again with the next packet
                mClock.clear();
                return;
            }
            n /= 2;
            from += n;
            frames -= n;
            mWritten += n;
            mNext += n * 1_000_000L / mRate;
            tick();
        }
    }

    private final AudioTimestamp mStamp = new AudioTimestamp();

    private void tick() {
        if (mTrack == null || mPieces.isEmpty()) return;
        long frame, at;
        if (mTrack.getTimestamp(mStamp) && mStamp.framePosition > 0) {
            frame = mStamp.framePosition;
            at = mStamp.nanoTime;
        } else {
            frame = mTrack.getPlaybackHeadPosition() & 0xffffffffL;
            at = System.nanoTime();
            if (frame == 0) return;
        }
        Piece now = null, next = null;
        for (Piece p : mPieces) {
            if (p.frame <= frame) now = p;
            else if (next == null) next = p;
        }
        if (now == null) return;
        long media = now.media + (frame - now.frame) * 1_000_000L / mRate;
        long end = now.media + ((next == null ? mWritten : next.frame) - now.frame) * 1_000_000L / mRate;
        mClock.set(media, at, end);
        drift(at);
    }

    /** The clock of the transmitter and of this TV are never quite the same: play a little faster or slower to keep the reserve. */
    private void drift(long at) {
        long now = mClock.now(), reserve = mNewest - now;
        if (now == Clock.UNSET || Math.abs(reserve) > 5_000_000) return;
        mReserve = mReserve == 0 ? reserve : mReserve + (reserve - mReserve) * 0.01;
        if (System.nanoTime() - mStarted < 8_000_000_000L) return;
        if (mTarget == 0) {
            mTarget = Math.max(200_000, (long) mReserve);
            Log.i(Tuner.TAG, "sound reserve " + mTarget / 1000 + " ms");
        }
        double off = mReserve - mTarget;
        int speed = off > DRIFT_US ? mRate + mRate / 400 : off < -DRIFT_US ? mRate - mRate / 400 : Math.abs(off) < DRIFT_US / 4 ? mRate : mSpeed;
        if (speed == mSpeed) return;
        mSpeed = speed;
        mTrack.setPlaybackRate(speed);
        Log.i(Tuner.TAG, "sound reserve " + (long) mReserve / 1000 + " ms, speed " + speed);
    }
}
