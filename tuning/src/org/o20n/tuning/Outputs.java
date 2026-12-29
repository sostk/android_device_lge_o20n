package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.hardware.hdmi.HdmiControlManager;
import android.media.AudioDeviceAttributes;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.media.audiopolicy.AudioProductStrategy;

import java.util.ArrayList;
import java.util.List;

/**
 * Where the sound goes, the same choices as in webOS. Two parts do it: Android chooses between "speaker", Bluetooth and
 * the soundbar, and audio/audio_hw.c what "speaker" is: the TV's own speakers, the optical output, the headphones.
 */
final class Outputs {
    // the bits of audio_hw.c
    private static final int SPEAKERS = 0x01;
    private static final int OPTICAL = 0x02;
    private static final int HEADPHONES = 0x10;

    private static final String KEY_OUTPUT = "output";
    private static final String KEY_HEADPHONES = "headphones_db";
    private static final String KEY_DIGITAL = "digital";
    private static final String KEY_EARC = "earc";
    private static final String KEY_FORMATS = "hdmi_formats";
    static final int HEADPHONES_MAX_DB = 60;

    enum Output {
        TV(R.string.out_tv, SPEAKERS, false, true),
        BLUETOOTH(R.string.out_bluetooth, SPEAKERS, true, false),
        OPTICAL_OUT(R.string.out_optical, OPTICAL, false, true),
        ARC(R.string.out_arc, SPEAKERS, false, false),
        PHONES(R.string.out_headphones, HEADPHONES, false, true),
        BLUETOOTH_TV(R.string.out_bluetooth_tv, SPEAKERS, true, true),
        OPTICAL_TV(R.string.out_optical_tv, OPTICAL | SPEAKERS, false, true),
        PHONES_TV(R.string.out_headphones_tv, HEADPHONES | SPEAKERS, false, true);

        final int title;
        final int local;
        final boolean bluetooth;
        /** Android's "speaker" plays */
        final boolean speaker;

        Output(int title, int local, boolean bluetooth, boolean speaker) {
            this.title = title;
            this.local = local;
            this.bluetooth = bluetooth;
            this.speaker = speaker;
        }

        /** The TV's own speakers play, LG's sound engine works for them */
        boolean ownSpeakers() {
            return speaker && (local & SPEAKERS) != 0;
        }

        boolean headphones() {
            return (local & HEADPHONES) != 0;
        }
    }

    private Outputs() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("sound", Context.MODE_PRIVATE);
    }

    private static AudioManager audio(Context context) {
        return context.getSystemService(AudioManager.class);
    }

    /** Null as long as nobody has chosen: Android then takes what was connected. */
    private static Output chosen(Context context) {
        String name = saved(context).getString(KEY_OUTPUT, "");
        for (Output o : Output.values()) if (o.name().equals(name)) return o;
        return null;
    }

    static Output get(Context context) {
        Output chosen = chosen(context);
        if (chosen != null) return chosen;
        if (bluetooth(context) != null) return Output.BLUETOOTH;
        return soundbar(context) != null ? Output.ARC : Output.TV;
    }

    static void choose(Context context, Output output) {
        saved(context).edit().putString(KEY_OUTPUT, output.name()).apply();
        sendLocal(context, output);
        soundbarOnOff(context, output);
        route(context);
        Sound.send(context);    // each kind of output has its own delay
    }

    private static AudioDeviceInfo find(Context context, int... types) {
        for (int type : types) {
            for (AudioDeviceInfo d : audio(context).getDevices(AudioManager.GET_DEVICES_OUTPUTS)) if (d.getType() == type) return d;
        }
        return null;
    }

    static AudioDeviceInfo bluetooth(Context context) {
        return find(context, AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, AudioDeviceInfo.TYPE_BLE_HEADSET, AudioDeviceInfo.TYPE_BLE_SPEAKER);
    }

    static AudioDeviceInfo soundbar(Context context) {
        return find(context, AudioDeviceInfo.TYPE_HDMI_EARC, AudioDeviceInfo.TYPE_HDMI_ARC);
    }

    /** Tells Android. Again whenever something is connected or gone (App). What is missing is replaced by the TV. */
    static void route(Context context) {
        Output output = chosen(context);
        if (output == null) return;
        List<AudioDeviceAttributes> devices = new ArrayList<>();
        AudioDeviceInfo other = output.bluetooth ? bluetooth(context) : output == Output.ARC ? soundbar(context) : null;
        if (output.speaker || other == null) {
            devices.add(new AudioDeviceAttributes(AudioDeviceAttributes.ROLE_OUTPUT, AudioDeviceInfo.TYPE_BUILTIN_SPEAKER, ""));
        }
        if (other != null) devices.add(new AudioDeviceAttributes(other));
        for (AudioProductStrategy s : AudioManager.getAudioProductStrategies()) {
            if (!audio(context).getPreferredDevicesForStrategy(s).equals(devices)) {
                audio(context).setPreferredDevicesForStrategy(s, devices);
            }
        }
    }

    private static void sendLocal(Context context, Output output) {
        audio(context).setParameters("o20n_output=" + output.local + "," + headphones(context));
    }

    /** With another output chosen the soundbar must know that it is out: its volume would still follow the remote. */
    private static void soundbarOnOff(Context context, Output output) {
        HdmiControlManager hdmi = context.getSystemService(HdmiControlManager.class);
        if (hdmi == null) return;
        boolean on = output == Output.ARC;
        if (on) hdmi.setHdmiCecEnabled(HdmiControlManager.HDMI_CEC_CONTROL_ENABLED);
        hdmi.setSystemAudioControl(on ? HdmiControlManager.SYSTEM_AUDIO_CONTROL_ENABLED : HdmiControlManager.SYSTEM_AUDIO_CONTROL_DISABLED);
        hdmi.setEarcEnabled(on && earc(context) ? HdmiControlManager.EARC_FEATURE_ENABLED : HdmiControlManager.EARC_FEATURE_DISABLED);
    }

    /** How many dB the headphones are below full, on top of Android's volume. */
    static int headphones(Context context) {
        return saved(context).getInt(KEY_HEADPHONES, 12);
    }

    static void setHeadphones(Context context, int db) {
        saved(context).edit().putInt(KEY_HEADPHONES, Math.max(0, Math.min(HEADPHONES_MAX_DB, db))).apply();
        sendLocal(context, get(context));
    }

    /** In the order of audio_hw.c and R.array.digital_sound. */
    static int digital(Context context) {
        return saved(context).getInt(KEY_DIGITAL, 0);
    }

    static void setDigital(Context context, int n) {
        saved(context).edit().putInt(KEY_DIGITAL, n).apply();
        audio(context).setParameters("o20n_digital=" + n);
    }

    static boolean earc(Context context) {
        return saved(context).getBoolean(KEY_EARC, true);
    }

    static void setEarc(Context context, boolean on) {
        saved(context).edit().putBoolean(KEY_EARC, on).apply();
        if (get(context) == Output.ARC) {
            context.getSystemService(HdmiControlManager.class)
                    .setEarcEnabled(on ? HdmiControlManager.EARC_FEATURE_ENABLED : HdmiControlManager.EARC_FEATURE_DISABLED);
        }
    }

    /** May the device at this HDMI port (from 1) send Dolby? hdmi/ tells it. */
    static boolean bitstream(Context context, int port) {
        return (saved(context).getInt(KEY_FORMATS, 0) >> port - 1 & 1) != 0;
    }

    static void setBitstream(Context context, int port, boolean on) {
        int bit = 1 << port - 1, now = saved(context).getInt(KEY_FORMATS, 0);
        now = on ? now | bit : now & ~bit;
        saved(context).edit().putInt(KEY_FORMATS, now).apply();
        audio(context).setParameters("o20n_hdmi_dolby=" + now);
    }
}
