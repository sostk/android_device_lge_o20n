package org.o20n.tuning;

import android.content.Context;
import android.content.Intent;
import android.media.tv.TvInputManager;
import android.os.Handler;
import android.os.Looper;

/** Tells inputs/ that something was plugged in or out, for its row on the home screen: Android doesn't keep that app running. */
final class InputRow extends TvInputManager.TvInputCallback {
    private static final int[] WAIT_MS = {2_000, 10_000, 40_000};    // a device tells its name some time after it is plugged in

    private final Context mContext;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mTell = this::tell;

    private InputRow(Context context) {
        mContext = context;
    }

    static void start(Context context) {
        TvInputManager inputs = context.getSystemService(TvInputManager.class);
        if (inputs == null) return;
        InputRow row = new InputRow(context);
        inputs.registerCallback(row, row.mHandler);
    }

    @Override
    public void onInputStateChanged(String id, int state) {
        changed();
    }

    @Override
    public void onInputAdded(String id) {
        changed();
    }

    private void changed() {
        mHandler.removeCallbacks(mTell);
        for (int ms : WAIT_MS) mHandler.postDelayed(mTell, ms);
    }

    private void tell() {
        mContext.sendBroadcast(new Intent().setClassName("org.o20n.inputs", "org.o20n.inputs.RowReceiver"));
    }
}
