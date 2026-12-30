package org.o20n.tuning;

import android.app.Application;
import android.media.AudioDeviceCallback;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;

/** Always runs (persistent): keeps the chosen sound output when a Bluetooth device or a soundbar comes or goes. */
public class App extends Application {
    @Override
    public void onCreate() {
        super.onCreate();
        Picture.copyOnce(this);
        Sound.copyOnce(this);
        Input.start(this);
        Standby.start(this);
        InputRow.start(this);
        Dark.start(this);
        SleepTimer.start(this);
        Badge.start(this);
        Volume volume = Volume.start(this);
        // also called once right away
        getSystemService(AudioManager.class).registerAudioDeviceCallback(new AudioDeviceCallback() {
            @Override
            public void onAudioDevicesAdded(AudioDeviceInfo[] devices) {
                Outputs.route(App.this);
                volume.outputChanged();
            }

            @Override
            public void onAudioDevicesRemoved(AudioDeviceInfo[] devices) {
                Outputs.route(App.this);
                volume.outputChanged();
            }
        }, null);
    }
}
