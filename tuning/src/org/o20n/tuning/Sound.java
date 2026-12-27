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
        STANDARD("standard", 0, 0, 0, 0, 0),
        CINEMA("movie", 4, 1, 0, 2, 2),
        SPORTS("sports", 2, 1, 1, 2, 1),
        MUSIC("music", 3, 0, -1, 1, 3),
        GAME("game", 2, 0, 0, 1, 1),
        VOICE("news", -4, -1, 3, 4, 0),
        OWN("standard", 0, 0, 0, 0, 0);

        /** webOS's name of it, audio/lgse.h has LG's tables for the speakers. */
        final String lg;
        final int[] usual;

        Mode(String lg, int... usual) {
            this.lg = lg;
            this.usual = usual;
        }
    }

    private Sound() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("sound", Context.MODE_PRIVATE);
    }

    private static String key(Context context, Value value) {
        if (value == Value.DELAY) return delayKey(Outputs.get(context));
        return value.ofMode ? mode(context).name() + "." + value.name() : value.name();
    }

    /** Like webOS: one delay for the TV's own sound, one for soundbars and amplifiers, one for the TV beside Bluetooth. */
    private static String delayKey(Outputs.Output output) {
        switch (output) {
            case OPTICAL_OUT:
            case ARC:
                return "DELAY.DIGITAL";
            case BLUETOOTH_TV:
                return "DELAY.BLUETOOTH";
            default:
                return "DELAY";
        }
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

    static void send(Context context) {
        StringJoiner all = new StringJoiner(",", "o20n_tone=", "");
        for (Value v : Value.values()) all.add(Integer.toString(get(context, v)));
        StringJoiner mode = new StringJoiner(",", "o20n_sound_mode=", "");
        mode.add(mode(context).lg);
        for (int band : mode(context).usual) mode.add(Integer.toString(band));
        context.getSystemService(AudioManager.class).setParameters(mode + ";" + all);
    }
}
