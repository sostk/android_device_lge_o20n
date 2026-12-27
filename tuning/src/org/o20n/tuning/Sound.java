package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.AudioManager;

import java.util.StringJoiner;

/**
 * The sound modes and their values. audio/audio_hw.c does the work and remembers the last ones for the next start, here
 * are the values of every mode. The order is that of audio/tone.h.
 */
final class Sound {
    private static final String KEY_MODE = "mode";
    private static final String KEY_OPTICAL = "optical";
    private static final String KEY_HDMI_DOLBY = "hdmi_dolby";

    enum Value {
        BASS(R.string.bass, -10, 10, 1, true),
        LOW(R.string.low, -10, 10, 1, true),
        MIDDLE(R.string.middle, -10, 10, 1, true),
        HIGH(R.string.high, -10, 10, 1, true),
        TREBLE(R.string.treble, -10, 10, 1, true),
        BALANCE(R.string.balance, -10, 10, 1, false),
        NIGHT(R.string.night, 0, 1, 1, false),
        DELAY(R.string.delay, 0, 300, 10, false);

        final int title;
        final int min;
        final int max;
        final int step;
        /** Every mode has its own, the others are the same in all of them. */
        final boolean ofMode;

        Value(int title, int min, int max, int step, boolean ofMode) {
            this.title = title;
            this.min = min;
            this.max = max;
            this.step = step;
            this.ofMode = ofMode;
        }
    }

    /** In the order of R.array.sound_modes. */
    enum Mode {
        STANDARD(0, 0, 0, 0, 0),
        CINEMA(4, 1, 0, 2, 2),
        MUSIC(3, 0, -1, 1, 3),
        VOICE(-4, -1, 3, 4, 0),
        OWN(0, 0, 0, 0, 0);

        final int[] usual;

        Mode(int... usual) {
            this.usual = usual;
        }
    }

    private Sound() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("sound", Context.MODE_PRIVATE);
    }

    private static String key(Context context, Value value) {
        return value.ofMode ? mode(context).name() + "." + value.name() : value.name();
    }

    static Mode mode(Context context) {
        String name = saved(context).getString(KEY_MODE, Mode.STANDARD.name());
        for (Mode m : Mode.values()) if (m.name().equals(name)) return m;
        return Mode.STANDARD;
    }

    static int get(Context context, Value value) {
        int usual = value.ofMode ? mode(context).usual[value.ordinal()] : 0;
        return Math.max(value.min, Math.min(value.max, saved(context).getInt(key(context, value), usual)));
    }

    static void set(Context context, Value value, int n) {
        saved(context).edit().putInt(key(context, value), n).apply();
        send(context);
    }

    static void choose(Context context, Mode mode) {
        saved(context).edit().putString(KEY_MODE, mode.name()).apply();
        send(context);
    }

    static void reset(Context context) {
        SharedPreferences.Editor edit = saved(context).edit();
        for (Value v : Value.values()) edit.remove(key(context, v));
        edit.apply();
        send(context);
    }

    /** The optical output instead of the speakers. A soundbar on HDMI goes before both. */
    static boolean optical(Context context) {
        return saved(context).getBoolean(KEY_OPTICAL, false);
    }

    static void setOptical(Context context, boolean on) {
        saved(context).edit().putBoolean(KEY_OPTICAL, on).apply();
        context.getSystemService(AudioManager.class).setParameters("o20n_optical=" + (on ? 1 : 0));
    }

    /** May HDMI devices send Dolby? Not one of the values: it belongs to the inputs, hdmi/ tells the devices. */
    static boolean hdmiDolby(Context context) {
        return saved(context).getBoolean(KEY_HDMI_DOLBY, false);
    }

    static void setHdmiDolby(Context context, boolean on) {
        saved(context).edit().putBoolean(KEY_HDMI_DOLBY, on).apply();
        context.getSystemService(AudioManager.class).setParameters("o20n_hdmi_dolby=" + (on ? 1 : 0));
    }

    private static void send(Context context) {
        StringJoiner all = new StringJoiner(",", "o20n_tone=", "");
        for (Value v : Value.values()) all.add(Integer.toString(get(context, v)));
        context.getSystemService(AudioManager.class).setParameters(all.toString());
    }
}
