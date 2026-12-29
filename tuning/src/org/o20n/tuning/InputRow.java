package org.o20n.tuning;

import android.content.Context;
import android.content.Intent;
import android.hardware.hdmi.HdmiControlManager;
import android.hardware.hdmi.HdmiDeviceInfo;
import android.hardware.hdmi.HdmiTvClient;
import android.media.tv.TvInputManager;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemProperties;

import java.util.List;

/** Tells inputs/ that something was plugged in or out, for its row on the home screen: Android doesn't keep that app running. */
final class InputRow extends TvInputManager.TvInputCallback {
    private static final int[] WAIT_MS = {2_000, 10_000};
    private static final int NAMES_MS = 20_000;    // a device tells its name when it likes, some only when they are switched on
    private static final int PORTS = 4;

    private final Context mContext;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mTell = this::tell;
    private String mNames = "";

    private InputRow(Context context) {
        mContext = context;
    }

    static void start(Context context) {
        TvInputManager inputs = context.getSystemService(TvInputManager.class);
        if (inputs == null) return;
        InputRow row = new InputRow(context);
        inputs.registerCallback(row, row.mHandler);
        row.mHandler.postDelayed(row::names, NAMES_MS);
    }

    /** Android has no message for it. The other app is only started when a name is new. */
    private void names() {
        String names = readNames();
        if (!names.equals(mNames)) {
            mNames = names;
            tell();
        }
        mHandler.postDelayed(this::names, NAMES_MS);
    }

    /** The same two places as in inputs/ (HomeRow.state) */
    private String readNames() {
        StringBuilder names = new StringBuilder();
        for (int port = 1; port <= PORTS; port++) names.append(SystemProperties.get("vendor.o20n.hdmi_name." + port)).append('\n');
        HdmiControlManager hdmi = mContext.getSystemService(HdmiControlManager.class);
        HdmiTvClient cec = hdmi == null ? null : hdmi.getTvClient();
        List<HdmiDeviceInfo> devices = cec == null ? null : cec.getDeviceList();
        if (devices != null) {
            for (HdmiDeviceInfo d : devices) names.append(d.getPhysicalAddress()).append(' ').append(d.getDisplayName()).append('\n');
        }
        return names.toString();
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
