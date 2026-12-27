package org.o20n.inputs;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.os.Handler;
import android.os.Looper;

/**
 * The sound of an HDMI input. LG's sound chip takes it from the plug, audio/audio_hw.c only connects it. That works while the chip
 * plays something for Android, so there is silence from here. Android's volume doesn't reach that sound: it is sent along.
 */
final class Sound {
    private static final int LOOK_MS = 200;
    private final AudioManager mManager;
    private final AudioFocusRequest mFocus;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private AudioTrack mSilence;
    private int mPort;
    private String mSent = "";
    private final Runnable mLook = new Runnable() {
        @Override
        public void run() {
            send();
            mHandler.postDelayed(this, LOOK_MS);
        }
    };

    Sound(Context context) {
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
        if (mSilence == null) {
            mManager.requestAudioFocus(mFocus);    // the music of another app stops
            byte[] second = new byte[48000 * 4];
            mSilence = new AudioTrack.Builder().setAudioAttributes(attributes())
                    .setAudioFormat(new AudioFormat.Builder().setSampleRate(48000)
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                    .setTransferMode(AudioTrack.MODE_STATIC).setBufferSizeInBytes(second.length).build();
            mSilence.write(second, 0, second.length);
            mSilence.setLoopPoints(0, 48000, -1);
            mSilence.play();
        }
        mHandler.removeCallbacks(mLook);
        mLook.run();
    }

    void stop() {
        mHandler.removeCallbacks(mLook);
        mPort = 0;
        send();
        if (mSilence != null) mSilence.release();
        mSilence = null;
        mManager.abandonAudioFocusRequest(mFocus);
    }

    /** o20n_input: port (0 is off), volume in hundredths of a dB below full, or -1 for silence. */
    private void send() {
        int stream = AudioManager.STREAM_MUSIC;
        int index = mManager.getStreamVolume(stream), volume = -1;
        if (index > 0 && !mManager.isStreamMute(stream)) {
            float db = mManager.getStreamVolumeDb(stream, index, android.media.AudioDeviceInfo.TYPE_BUILTIN_SPEAKER);
            volume = Math.max(0, Math.min(9600, Math.round(-db * 100)));
        }
        String now = "o20n_input=" + mPort + "," + (mPort == 0 ? -1 : volume);
        if (now.equals(mSent)) return;
        mSent = now;
        mManager.setParameters(now);
    }
}
