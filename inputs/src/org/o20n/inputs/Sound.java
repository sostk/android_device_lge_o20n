package org.o20n.inputs;

import android.content.Context;
import android.content.Intent;
import android.media.AudioAttributes;
import android.media.AudioDescriptor;
import android.media.AudioDeviceInfo;
import android.media.AudioFocusRequest;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.os.Binder;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.util.Objects;

/**
 * The sound of an HDMI input. LG's sound chip takes it from the plug, audio/audio_hw.c only connects it. That works while the chip
 * plays something for Android, so there is silence from here. Android's volume doesn't reach that sound: it is sent along.
 */
final class Sound {
    private static final String TAG = "HdmiInputs";
    private static final int LOOK_MS = 200, AGAIN_MS = 2000;
    private final Context mContext;
    private final Binder mPage = new Binder();
    private final AudioManager mManager;
    private final AudioFocusRequest mFocus;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private AudioTrack mSilence;
    private int mPort;
    private String mSent = "";
    private final Runnable mLook = new Runnable() {
        @Override
        public void run() {
            // while Android's sound service starts again there is no track: the picture goes on, the sound comes back later
            boolean plays = play();
            if (plays) keepOnChip();
            send();
            mHandler.postDelayed(this, plays ? LOOK_MS : AGAIN_MS);
        }
    };

    Sound(Context context) {
        mContext = context;
        mManager = context.getSystemService(AudioManager.class);
        mFocus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(attributes()).setOnAudioFocusChangeListener(change -> { }).build();
    }

    private static AudioAttributes attributes() {
        return new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build();
    }

    void start(int port) {
        mPort = port;
        tellTuning();
        if (mSilence == null) mManager.requestAudioFocus(mFocus);    // the music of another app stops
        mHandler.removeCallbacks(mLook);
        mLook.run();
    }

    /** Each input has its own picture and sound mode. If this app is ended, the binder tells it. */
    private void tellTuning() {
        Bundle page = new Bundle();
        page.putBinder("page", mPage);
        mContext.sendBroadcast(new Intent("org.o20n.tuning.INPUT").setPackage("org.o20n.tuning")
                .addFlags(Intent.FLAG_RECEIVER_FOREGROUND | Intent.FLAG_RECEIVER_REGISTERED_ONLY)
                .putExtras(page).putExtra("port", mPort));
    }

    private boolean play() {
        if (mSilence != null) return true;
        byte[] second = new byte[48000 * 4];
        try {
            mSilence = new AudioTrack.Builder().setAudioAttributes(attributes())
                    .setAudioFormat(new AudioFormat.Builder().setSampleRate(48000)
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                    .setTransferMode(AudioTrack.MODE_STATIC).setBufferSizeInBytes(second.length).build();
            mSilence.write(second, 0, second.length);
            mSilence.setLoopPoints(0, 48000, -1);
            mSilence.play();
            return true;
        } catch (UnsupportedOperationException | IllegalStateException e) {
            Log.w(TAG, "no sound yet", e);
            if (mSilence != null) mSilence.release();
            mSilence = null;
            return false;
        }
    }

    void stop() {
        mHandler.removeCallbacks(mLook);
        mPort = 0;
        tellTuning();
        send();
        if (mSilence != null) mSilence.release();
        mSilence = null;
        mManager.abandonAudioFocusRequest(mFocus);
    }

    /** The best format of a soundbar on ARC or eARC: 0 stereo, 1 Dolby Digital, 2 also Dolby Digital Plus. */
    private int soundbar() {
        int best = 0;
        for (AudioDeviceInfo device : mManager.getDevices(AudioManager.GET_DEVICES_OUTPUTS)) {
            int type = device.getType();
            if (type != AudioDeviceInfo.TYPE_HDMI_ARC && type != AudioDeviceInfo.TYPE_HDMI_EARC) continue;
            for (AudioDescriptor d : device.getAudioDescriptors()) {
                byte[] sad = d.getDescriptor();
                if (d.getStandard() != AudioDescriptor.STANDARD_EDID || sad.length < 1) continue;
                int format = sad[0] >> 3 & 15;    // CTA-861: 2 is Dolby Digital, 10 Dolby Digital Plus
                if (format == 10) best = 2;
                else if (format == 2) best = Math.max(best, 1);
            }
        }
        return best;
    }

    /** Only the chip itself can play the input: with Bluetooth chosen it stays on the soundbar or the TV. */
    private void keepOnChip() {
        AudioDeviceInfo speaker = null, soundbar = null;
        boolean bluetooth = false;
        for (AudioDeviceInfo device : mManager.getDevices(AudioManager.GET_DEVICES_OUTPUTS)) {
            switch (device.getType()) {
                case AudioDeviceInfo.TYPE_BUILTIN_SPEAKER -> speaker = device;
                case AudioDeviceInfo.TYPE_HDMI_ARC, AudioDeviceInfo.TYPE_HDMI_EARC -> soundbar = device;
                case AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, AudioDeviceInfo.TYPE_BLE_HEADSET, AudioDeviceInfo.TYPE_BLE_SPEAKER -> bluetooth = true;
                default -> { }
            }
        }
        AudioDeviceInfo wanted = !bluetooth ? null : soundbar != null ? soundbar : speaker;
        if (!Objects.equals(wanted, mSilence.getPreferredDevice())) mSilence.setPreferredDevice(wanted);
    }

    /** o20n_input: port (0 is off), volume in hundredths of a dB below full, or -1 for silence, and soundbar(). */
    private void send() {
        int stream = AudioManager.STREAM_MUSIC;
        int index = mManager.getStreamVolume(stream), volume = -1;
        // what Android does for this output itself: nothing for the TV's own (tuning/ tells the chip), silence until it is known
        AudioDeviceInfo output = mSilence == null ? null : mSilence.getRoutedDevice();
        if (index > 0 && output != null && !mManager.isStreamMute(stream)) {
            float db = mManager.getStreamVolumeDb(stream, index, output.getType());
            volume = Math.max(0, Math.min(9600, Math.round(-db * 100)));
        }
        String now = "o20n_input=" + mPort + "," + (mPort == 0 ? "-1,0" : volume + "," + soundbar());
        if (now.equals(mSent)) return;
        mSent = now;
        mManager.setParameters(now);
    }
}
