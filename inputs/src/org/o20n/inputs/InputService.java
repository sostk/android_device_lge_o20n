package org.o20n.inputs;

import android.content.ComponentName;
import android.content.Context;
import android.media.tv.TvInputHardwareInfo;
import android.media.tv.TvInputInfo;
import android.media.tv.TvInputManager;
import android.media.tv.TvInputService;
import android.media.tv.TvStreamConfig;
import android.net.Uri;
import android.util.Log;
import android.view.Surface;

import java.util.HashMap;
import java.util.Map;

/** The HDMI inputs for Android's TV input framework. The picture goes from the plug to the screen without any app. */
public class InputService extends TvInputService {
    private static final String TAG = "HdmiInputs";
    /** Device number by input id. */
    private final Map<String, Integer> mDevices = new HashMap<>();

    @Override
    public TvInputInfo onHardwareAdded(TvInputHardwareInfo hardware) {
        if (hardware.getType() != TvInputHardwareInfo.TV_INPUT_TYPE_HDMI) return null;
        TvInputInfo info = new TvInputInfo.Builder(this, new ComponentName(this, InputService.class))
                .setTvInputHardwareInfo(hardware)
                .setLabel(getString(R.string.hdmi, hardware.getHdmiPortId()))
                .build();
        mDevices.put(info.getId(), hardware.getDeviceId());
        return info;
    }

    @Override
    public String onHardwareRemoved(TvInputHardwareInfo hardware) {
        for (Map.Entry<String, Integer> e : mDevices.entrySet()) {
            if (e.getValue() != hardware.getDeviceId()) continue;
            mDevices.remove(e.getKey());
            return e.getKey();
        }
        return null;
    }

    @Override
    public Session onCreateSession(String inputId) {
        // Android gives the numbers only once. When this app was started again, mDevices is empty, but the id has the number
        int at = inputId.lastIndexOf("/HW");
        return at < 0 ? null : new HdmiSession(this, inputId, Integer.parseInt(inputId.substring(at + 3)));
    }

    private static final class HdmiSession extends Session {
        private final TvInputManager mManager;
        private final int mDevice;
        private TvInputManager.Hardware mHardware;
        private TvStreamConfig[] mConfigs = {};
        private Surface mSurface;
        private boolean mTuned;

        HdmiSession(Context context, String inputId, int device) {
            super(context);
            mManager = context.getSystemService(TvInputManager.class);
            mDevice = device;
            TvInputInfo info = mManager.getTvInputInfo(inputId);
            mHardware = mManager.acquireTvInputHardware(device, info, new TvInputManager.HardwareCallback() {
                @Override
                public void onReleased() {
                    mHardware = null;    // another app has the input now
                    notifyVideoUnavailable(TvInputManager.VIDEO_UNAVAILABLE_REASON_UNKNOWN);
                }

                @Override
                public void onStreamConfigChanged(TvStreamConfig[] configs) {
                    mConfigs = configs;
                    // what was open ended with the old configs. Android only forgets it with this call: without it
                    // connect() fails, and a device that wakes up stays black
                    if (mHardware != null) mHardware.setSurface(null, null);
                    connect();
                }
            });
            if (mHardware == null) Log.e(TAG, "device " + device + " isn't free");
        }

        private void connect() {
            if (mHardware == null) return;
            boolean ok;
            if (mSurface == null || !mTuned) ok = mHardware.setSurface(null, null);
            else ok = mConfigs.length > 0 && mHardware.setSurface(mSurface, mConfigs[0]);
            Log.i(TAG, "device " + mDevice + (mSurface != null && mTuned ? " on: " : " off: ") + ok);
            if (!mTuned) return;
            if (ok && mSurface != null) notifyVideoAvailable();
            else notifyVideoUnavailable(TvInputManager.VIDEO_UNAVAILABLE_REASON_UNKNOWN);
        }

        @Override
        public boolean onSetSurface(Surface surface) {
            mSurface = surface;
            connect();
            return true;
        }

        @Override
        public boolean onTune(Uri channel) {
            mTuned = true;
            connect();
            return mHardware != null;
        }

        /** The sound: InputActivity. */
        @Override
        public void onSetStreamVolume(float volume) {}

        @Override
        public void onSetCaptionEnabled(boolean enabled) {}

        @Override
        public void onRelease() {
            if (mHardware == null) return;
            mHardware.setSurface(null, null);
            mManager.releaseTvInputHardware(mDevice, mHardware);
            mHardware = null;
        }
    }
}
