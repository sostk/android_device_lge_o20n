package org.o20n.tv;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.tv.DvbDeviceInfo;
import android.media.tv.TvInputManager;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;

import java.io.IOException;
import java.util.List;
import java.util.function.BooleanSupplier;

/** The TV has one tuner. Whoever asks last gets it: get() stops the one before. */
final class Tuner {
    static final String TAG = "AntennaTv";
    private static final String KEY_WIRES = "parallel";
    /** TvInputManager.DVB_DEVICE_*, which aren't in the system API. */
    private static final int DEMUX = 0, FRONTEND = 2;
    private static final int LOCK_MS = 4000, GIVE_UP_MS = 800, ADAPTERS = 8;
    private static Tuner sNow;

    private final Context mContext;
    private final TvInputManager mManager;
    private final SharedPreferences mSaved;
    private final Runnable mTaken;
    private ParcelFileDescriptor mFront;
    private DvbDeviceInfo mDemuxPlace;
    private boolean mClosed;
    private long mHz;

    private Tuner(Context context, Runnable taken) {
        mContext = context;
        mManager = context.getSystemService(TvInputManager.class);
        mSaved = context.getSharedPreferences("tuner", Context.MODE_PRIVATE);
        mTaken = taken;
    }

    /** null: there is no tuner. taken runs when somebody else takes it, and has to call close(). */
    static Tuner get(Context context, Runnable taken) {
        Tuner before;
        synchronized (Tuner.class) {
            before = sNow;
        }
        if (before != null) {
            before.mTaken.run();
            before.close();
        }
        Tuner tuner = new Tuner(context.getApplicationContext(), taken);
        synchronized (Tuner.class) {
            if (!tuner.open()) return null;
            sNow = tuner;
        }
        return tuner;
    }

    static boolean exists(Context context) {
        return !context.getSystemService(TvInputManager.class).getDvbDeviceList().isEmpty();
    }

    private boolean open() {
        List<DvbDeviceInfo> fronts = mManager.getDvbDeviceList();
        if (fronts.isEmpty()) return false;
        // the one before may still be closing
        for (int i = 0; i < 20 && mFront == null; i++) {
            if (i > 0) SystemClock.sleep(100);
            mFront = mManager.openDvbDevice(fronts.get(0), FRONTEND);
        }
        if (mFront == null) Log.e(TAG, "the tuner can't be opened");
        return mFront != null;
    }

    synchronized void close() {
        if (mClosed) return;
        mClosed = true;
        quiet(mFront);
        synchronized (Tuner.class) {
            if (sNow == this) sNow = null;
        }
    }

    static void quiet(ParcelFileDescriptor f) {
        try {
            if (f != null) f.close();
        } catch (IOException e) {
            Log.w(TAG, e);
        }
    }

    /** Waits for the signal. */
    boolean tune(long hz, int bandwidth, boolean second, BooleanSupplier stop) {
        synchronized (this) {
            if (mClosed) return false;
            if (hz == mHz && locked()) return true;
            int r = Native.tune(mFront.getFd(), hz, bandwidth, second);
            mHz = r < 0 ? 0 : hz;
            if (r < 0) {
                Log.e(TAG, "tune " + hz + ": " + r);
                return false;
            }
        }
        long began = SystemClock.elapsedRealtime();
        for (long ms = 0; ms < LOCK_MS && !stop.getAsBoolean(); ms = SystemClock.elapsedRealtime() - began) {
            int s = status();
            if ((s & Native.LOCKED) != 0) return true;
            if ((s & Native.GAVE_UP) != 0 && ms > GIVE_UP_MS) return false;
            SystemClock.sleep(30);
        }
        return false;
    }

    boolean locked() {
        return (status() & Native.LOCKED) != 0;
    }

    private synchronized int status() {
        return mClosed ? 0 : Math.max(0, Native.status(mFront.getFd()));
    }

    /** See Native.signal() */
    synchronized int[] signal() {
        return mClosed ? new int[] {-1, -1, 0, 0} : Native.signal(mFront.getFd());
    }

    /** A new filter of the demux, null if there is none left. The demux belongs to the chip and not to the tuner. */
    ParcelFileDescriptor demux() {
        ParcelFileDescriptor f = null;
        if (mDemuxPlace != null) f = mManager.openDvbDevice(mDemuxPlace, DEMUX);
        for (int i = 0; i < ADAPTERS && f == null && mDemuxPlace == null; i++) {
            DvbDeviceInfo place = new DvbDeviceInfo(i, 0);
            f = mManager.openDvbDevice(place, DEMUX);
            if (f == null) continue;
            mDemuxPlace = place;
            int r = Native.source(f.getFd(), mSaved.getBoolean(KEY_WIRES, true));
            Log.i(TAG, "demux of adapter " + i + ", source: " + r);
        }
        return f;
    }

    /** Signal but no data: try the other way the demodulator can be connected, and keep what works. */
    void otherWires() {
        boolean wires = !mSaved.getBoolean(KEY_WIRES, true);
        mSaved.edit().putBoolean(KEY_WIRES, wires).apply();
        ParcelFileDescriptor f = demux();
        if (f == null) return;
        Log.w(TAG, "no data, now " + (wires ? "parallel: " : "serial: ") + Native.source(f.getFd(), wires));
        quiet(f);
    }

    interface OnSection {
        /** false: enough. */
        boolean on(Si.Section s);
    }

    /** Gives sections until on() has enough. false after ms or on stop. */
    boolean sections(int pid, int table, int mask, int ms, BooleanSupplier stop, OnSection on) {
        ParcelFileDescriptor f = demux();
        if (f == null) return false;
        try {
            int r = Native.sections(f.getFd(), pid, table, mask);
            if (r < 0) {
                Log.e(TAG, "sections of " + pid + ": " + r);
                return false;
            }
            byte[] b = new byte[8192];
            long end = SystemClock.elapsedRealtime() + ms;
            while (!stop.getAsBoolean()) {
                long left = end - SystemClock.elapsedRealtime();
                if (left <= 0) return false;
                int n = Native.read(f.getFd(), b, (int) Math.min(left, 100));
                if (n < 0 && n != -Native.EOVERFLOW) {
                    Log.w(TAG, "reading sections of " + pid + ": " + n);
                    SystemClock.sleep(20);
                }
                Si.Section s = n > 0 ? Si.Section.of(b, n) : null;
                if (s != null && !on.on(s)) return true;
            }
            return false;
        } finally {
            Native.stop(f.getFd());
            quiet(f);
        }
    }

    /** A complete table, null if it didn't come. */
    Si.Section[] table(int pid, int table, int id, int ms, BooleanSupplier stop) {
        Si.Table t = new Si.Table();
        boolean ok = sections(pid, table, 0xff, ms, stop, s -> !(s.table == table && (id < 0 || s.id == id) && t.add(s)));
        return ok ? t.sections() : null;
    }
}
