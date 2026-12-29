package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.AudioManager;

import java.util.Locale;
import java.util.StringJoiner;

/**
 * The sound modes and their values. audio/audio_hw.c does the work and remembers the last ones for the next start, here
 * are the values of every mode. The order is that of audio/tone.h.
 */
final class Sound {
    private static final String KEY_MODE = "mode";
    private static final String KEY_VOLUME_CONTROL = "volume_control";

    enum Value {
        BASS(R.string.bass, -10, 10, 1, true),
        LOW(R.string.low, -10, 10, 1, true),
        MIDDLE(R.string.middle, -10, 10, 1, true),
        HIGH(R.string.high, -10, 10, 1, true),
        TREBLE(R.string.treble, -10, 10, 1, true),
        SURROUND(R.string.surround, 0, 1, 1, false),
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
        STANDARD("standard"),
        CINEMA("movie"),
        SPORTS("sports"),
        MUSIC("music"),
        GAME("game"),
        VOICE("news"),
        OWN("standard");

        /** webOS's name of it. LG's tables for the speakers do it (audio/lgse.h); in webOS other outputs have no modes. */
        final String lg;

        Mode(String lg) {
            this.lg = lg;
        }
    }

    /** webOS's volume curves for the speakers, in the order of R.array.volume_controls. */
    enum VolumeControl { LOW, MEDIUM, HIGH }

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
        String name = saved(context).getString(Input.prefix() + KEY_MODE, Mode.STANDARD.name());
        for (Mode m : Mode.values()) if (m.name().equals(name)) return m;
        return Mode.STANDARD;
    }

    static VolumeControl volumeControl(Context context) {
        String name = saved(context).getString(KEY_VOLUME_CONTROL, VolumeControl.MEDIUM.name());
        for (VolumeControl v : VolumeControl.values()) if (v.name().equals(name)) return v;
        return VolumeControl.MEDIUM;
    }

    static void setVolumeControl(Context context, VolumeControl v) {
        saved(context).edit().putString(KEY_VOLUME_CONTROL, v.name()).apply();
        send(context);
    }

    static int get(Context context, Value value) {
        return Math.max(value.min, Math.min(value.max, saved(context).getInt(key(context, value), 0)));
    }

    static void set(Context context, Value value, int n) {
        saved(context).edit().putInt(key(context, value), n).apply();
        send(context);
    }

    static void choose(Context context, Mode mode) {
        saved(context).edit().putString(Input.prefix() + KEY_MODE, mode.name()).apply();
        send(context);
    }

    static void reset(Context context) {
        SharedPreferences.Editor edit = saved(context).edit();
        for (Value v : Value.values()) edit.remove(key(context, v));
        edit.remove(KEY_VOLUME_CONTROL);
        edit.apply();
        send(context);
    }

    static void copyOnce(Context context) {
        Input.copyOnce(saved(context), KEY_MODE::equals);
    }

    static void send(Context context) {
        context.getSystemService(AudioManager.class).setParameters(text(context));
    }

    static String text(Context context) {
        Mode mode = mode(context);
        StringJoiner all = new StringJoiner(",", "o20n_tone=", "");
        // LG's part: virtual surround only in its standard mode, the equalizer only in "My own"
        StringJoiner lg = new StringJoiner(",", "o20n_sound_mode=", "");
        lg.add(mode.lg).add(Integer.toString(mode.lg.equals("standard") ? get(context, Value.SURROUND) : 0));
        lg.add(Integer.toString(get(context, Value.NIGHT)));
        for (Value v : Value.values()) {
            if (v.ofMode) lg.add(Integer.toString(mode == Mode.OWN ? get(context, v) : 0));
            if (v != Value.SURROUND) all.add(Integer.toString(get(context, v)));
        }
        return lg + ";" + all + ";o20n_volume_control=" + volumeControl(context).name().toLowerCase(Locale.ROOT);
    }
}
