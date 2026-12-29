package org.o20n.tuning;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioAttributes;
import android.media.AudioDeviceAttributes;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Handler;
import android.os.Looper;

/**
 * Android's volume for the chip: the speakers' sound engine does it (audio/audio_hw.c), as in webOS, with the same 100 steps.
 * Bluetooth and soundbars have Android's own way. Mute is Android's.
 */
final class Volume {
    private static final int LATER_MS = 500;    // Android takes a moment for another output
    private final AudioManager mManager;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mSend = this::send;

    private Volume(Context context) {
        mManager = context.getSystemService(AudioManager.class);
    }

    static Volume start(Context context) {
        Volume v = new Volume(context);
        context.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                v.send();
            }
        }, new IntentFilter(AudioManager.ACTION_VOLUME_CHANGED), Context.RECEIVER_EXPORTED);
        // the sound service has started again and knows only an old volume
        v.mManager.setAudioServerStateCallback(context.getMainExecutor(), new AudioManager.AudioServerStateCallback() {
            @Override
            public void onAudioServerUp() {
                v.outputChanged();
            }
        });
        v.outputChanged();
        return v;
    }

    void outputChanged() {
        send();
        mHandler.removeCallbacks(mSend);
        mHandler.postDelayed(mSend, LATER_MS);
    }

    private void send() {
        AudioAttributes media = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build();
        for (AudioDeviceAttributes d : mManager.getDevicesForAttributes(media)) {
            if (d.getType() != AudioDeviceInfo.TYPE_BUILTIN_SPEAKER) continue;
            int max = mManager.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
            int now = mManager.getStreamVolume(AudioManager.STREAM_MUSIC);
            // 0 while it is muted: Android is silent itself, and the volume before it comes back at once
            if (now > 0) mManager.setParameters("o20n_volume=" + (now * 100 + max / 2) / max);
            return;
        }
    }
}
