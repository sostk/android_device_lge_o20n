package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.AudioManager;
import android.os.SystemProperties;

import java.util.StringJoiner;

/**
 * The picture modes and their values, with webOS's numbers. hwcomposer/PictureTables.cpp gives them to the chip and picks the ones
 * for HDR and Dolby Vision by itself, audio/audio_hw.c brings them there.
 */
final class Picture {
    private static final String KEY_MODE = "mode";
    static final int MIDDLE = 50;
    private static final String KEY_COMFORT = "eyeComfort";
    /** Where webOS's Eye Comfort Mode puts the colour temperature, the menu only goes down to -50. */
    private static final int COMFORT = -70;

    /** In the order of PictureTables::Levels. */
    enum Value {
        CONTRAST(R.string.contrast, 100),
        BRIGHTNESS(R.string.brightness, 100),
        COLOUR(R.string.colour, 100),
        TINT(R.string.tint, 100),
        SHARPNESS(R.string.sharpness, 50),
        SUPER_RESOLUTION(R.string.super_resolution, 3),
        NOISE(R.string.noise, 3),
        MPEG_NOISE(R.string.mpeg_noise, 3),
        GRADATION(R.string.gradation, 3),
        TEMPERATURE(R.string.temperature, 100),
        GAMMA(R.string.gamma, 3),
        LIGHT(R.string.light, 100),
        DYNAMIC_CONTRAST(R.string.dynamic_contrast, 3);

        final int title;
        final int max;

        Value(int title, int max) {
            this.title = title;
            this.max = max;
        }

        /** Off, low, medium, high. */
        boolean isStep() {
            return max == 3 && this != GAMMA;
        }

        /** The chip gets -50 to 50. */
        boolean hasMiddle() {
            return this == TINT || this == TEMPERATURE;
        }
    }

    /** webOS has other modes for each kind of picture. In the order of PictureTables::Range. */
    enum Range {
        NORMAL("", 0, Mode.STANDARD),
        HDR("HDR.", R.string.hdr, Mode.STANDARD),
        DOLBY("DOLBY.", R.string.dolby_vision, Mode.CINEMA_HOME);

        final String key;
        final int title;
        final Mode first;

        Range(String key, int title, Mode first) {
            this.key = key;
            this.title = title;
            this.first = first;
        }
    }

    /** In the order of R.array.picture_modes. webOS's values for each Range, null if it has no such mode there. */
    enum Mode {
        STANDARD(new int[] {95, 50, 55, 50, 25, 1, 1, 1, 1, 70, 2, 80, 1}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100, 1}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100, 2}),
        VIVID(new int[] {100, 50, 70, 50, 30, 2, 2, 2, 2, 100, 1, 100, 3}, new int[] {100, 50, 70, 50, 30, 2, 2, 2, 2, 100, 1, 100, 3}, new int[] {100, 50, 70, 50, 30, 2, 2, 2, 2, 100, 1, 100, 3}),
        CINEMA_HOME(null, new int[] {100, 50, 60, 50, 20, 1, 1, 1, 1, 20, 1, 100, 0}, new int[] {100, 50, 50, 50, 20, 1, 1, 1, 1, 0, 1, 100, 0}),
        CINEMA(new int[] {85, 50, 50, 50, 10, 1, 1, 0, 0, 0, 1, 80, 0}, new int[] {100, 50, 50, 50, 10, 0, 1, 1, 1, 0, 1, 100, 0}, new int[] {100, 50, 50, 50, 10, 0, 0, 0, 0, 0, 1, 100, 0}),
        SPORTS(new int[] {100, 50, 80, 50, 35, 2, 1, 2, 2, 100, 1, 100, 3}, null, null),
        GAME(new int[] {85, 50, 55, 50, 10, 1, 0, 0, 0, 50, 1, 90, 0}, new int[] {100, 50, 55, 50, 10, 0, 0, 0, 0, 50, 1, 100, 0}, new int[] {100, 50, 50, 50, 10, 0, 0, 0, 0, 0, 1, 100, 0}),
        FILMMAKER(new int[] {85, 50, 50, 50, 10, 0, 0, 0, 0, 0, 3, 80, 0}, new int[] {100, 50, 50, 50, 10, 0, 0, 0, 0, 0, 1, 100, 0}, null),
        EXPERT(new int[] {100, 50, 50, 50, 10, 0, 0, 0, 0, 0, 1, 80, 0}, null, null),
        EXPERT_DARK(new int[] {85, 50, 50, 50, 10, 0, 0, 0, 0, 0, 3, 60, 0}, null, null),
        OWN(new int[] {95, 50, 55, 50, 25, 1, 1, 1, 1, 70, 2, 80, 1}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100, 1}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100, 2});

        private final int[][] usual;

        Mode(int[]... usual) {
            this.usual = usual;
        }

        boolean in(Range range) {
            return usual[range.ordinal()] != null;
        }

        int usual(Range range, Value value) {
            return usual[range.ordinal()][value.ordinal()];
        }
    }

    private Picture() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("picture", Context.MODE_PRIVATE);
    }

    /** What is on the screen now, the settings change its values. */
    static Range range() {
        int range = SystemProperties.getInt("vendor.o20n.picture_range", 0);
        return Range.values()[Math.max(0, Math.min(Range.values().length - 1, range))];
    }

    private static String key(int port, Range range, Mode mode, Value value) {
        return Input.prefix(port) + range.key + mode.name() + "." + value.name();
    }

    private static String modeKey(int port, Range range) {
        return Input.prefix(port) + range.key + KEY_MODE;
    }

    static Mode mode(Context context, Range range) {
        String name = saved(context).getString(modeKey(Input.port(), range), "");
        for (Mode m : Mode.values()) if (m.name().equals(name) && m.in(range)) return m;
        return range.first;
    }

    static int get(Context context, Range range, Value value) {
        Mode mode = mode(context, range);
        int n = saved(context).getInt(key(Input.port(), range, mode, value), mode.usual(range, value));
        return Math.max(0, Math.min(value.max, n));
    }

    static void set(Context context, Range range, Value value, int shown) {
        saved(context).edit().putInt(key(Input.port(), range, mode(context, range), value), shown).apply();
        send(context);
    }

    static void step(Context context, Range range, int by) {
        Mode[] all = Mode.values();
        int i = mode(context, range).ordinal();
        do i = (i + by + all.length) % all.length;
        while (!all[i].in(range));
        saved(context).edit().putString(modeKey(Input.port(), range), all[i].name()).apply();
        send(context);
    }

    static void reset(Context context, Range range) {
        SharedPreferences.Editor edit = saved(context).edit();
        for (Value v : Value.values()) edit.remove(key(Input.port(), range, mode(context, range), v));
        edit.apply();
        send(context);
    }

    /** webOS's "Apply to all inputs": this mode with its values, for the apps too. */
    static void useForAll(Context context, Range range) {
        Mode mode = mode(context, range);
        SharedPreferences.Editor edit = saved(context).edit();
        for (int port = 0; port <= Input.PORTS; port++) {
            edit.putString(modeKey(port, range), mode.name());
            for (Value v : Value.values()) edit.putInt(key(port, range, mode, v), get(context, range, v));
        }
        edit.apply();
    }

    /** One switch for all inputs, apps and modes, as in webOS. */
    static boolean comfort(Context context) {
        return saved(context).getBoolean(KEY_COMFORT, false);
    }

    static void setComfort(Context context, boolean on) {
        saved(context).edit().putBoolean(KEY_COMFORT, on).apply();
        send(context);
    }

    static void copyOnce(Context context) {
        Input.copyOnce(saved(context), key -> true);
    }

    /** After a start of the TV: an update can bring other usual values. */
    static void restore(Context context) {
        send(context);
    }

    static String text(Context context) {
        return "o20n_picture=" + text(context, Range.NORMAL) + "," + text(context, Range.HDR) + ";o20n_picture_dolby=" + text(context, Range.DOLBY);
    }

    private static String text(Context context, Range range) {
        StringJoiner all = new StringJoiner(",");
        for (Value v : Value.values()) {
            int n = get(context, range, v) - (v.hasMiddle() ? MIDDLE : 0);
            all.add(Integer.toString(v == Value.TEMPERATURE && comfort(context) ? COMFORT : n));
        }
        return all.toString();
    }

    static void send(Context context) {
        context.getSystemService(AudioManager.class).setParameters(text(context));
    }
}
