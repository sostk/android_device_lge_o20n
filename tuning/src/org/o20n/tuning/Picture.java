package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.AudioManager;

/**
 * The picture modes and their values, with webOS's numbers. hwcomposer/PictureTables.cpp gives them to the chip and picks the ones
 * for HDR by itself, audio/audio_hw.c brings them there.
 */
final class Picture {
    private static final String KEY_MODE = "mode";
    static final int MIDDLE = 50;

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
        LIGHT(R.string.light, 100);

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

    /** In the order of R.array.picture_modes. webOS has no HDR for sports and other names for some, those get the closest one. */
    enum Mode {
        STANDARD(new int[] {95, 50, 55, 50, 25, 1, 1, 1, 1, 70, 2, 80}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100}),
        VIVID(new int[] {100, 50, 70, 50, 30, 2, 2, 2, 2, 100, 1, 100}, new int[] {100, 50, 70, 50, 30, 2, 2, 2, 2, 100, 1, 100}),
        CINEMA(new int[] {85, 50, 50, 50, 10, 1, 1, 0, 0, 0, 1, 80}, new int[] {100, 50, 50, 50, 10, 1, 0, 0, 0, 0, 1, 100}),
        SPORTS(new int[] {100, 50, 80, 50, 35, 2, 1, 2, 2, 100, 1, 100}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100}),
        GAME(new int[] {85, 50, 55, 50, 10, 1, 0, 0, 0, 50, 1, 90}, new int[] {100, 50, 55, 50, 10, 0, 0, 0, 0, 50, 1, 100}),
        FILMMAKER(new int[] {85, 50, 50, 50, 10, 0, 0, 0, 0, 0, 3, 80}, new int[] {100, 50, 50, 50, 10, 0, 0, 0, 0, 0, 1, 100}),
        EXPERT(new int[] {100, 50, 50, 50, 10, 1, 0, 0, 0, 0, 1, 80}, new int[] {100, 50, 50, 50, 10, 1, 0, 0, 0, 0, 1, 100}),
        EXPERT_DARK(new int[] {85, 50, 50, 50, 10, 1, 0, 0, 0, 0, 3, 35}, new int[] {100, 50, 50, 50, 10, 1, 0, 0, 0, 0, 1, 100}),
        OWN(new int[] {95, 50, 55, 50, 25, 1, 1, 1, 1, 70, 2, 80}, new int[] {100, 50, 65, 50, 25, 1, 1, 1, 1, 70, 1, 100});

        final int[] usual;
        final int[] usualHdr;

        Mode(int[] usual, int[] usualHdr) {
            this.usual = usual;
            this.usualHdr = usualHdr;
        }
    }

    private Picture() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("picture", Context.MODE_PRIVATE);
    }

    private static String key(Mode mode, Value value) {
        return Input.prefix() + mode.name() + "." + value.name();
    }

    static Mode mode(Context context) {
        String name = saved(context).getString(Input.prefix() + KEY_MODE, Mode.STANDARD.name());
        for (Mode m : Mode.values()) if (m.name().equals(name)) return m;
        return Mode.STANDARD;
    }

    private static int within(Value value, int n) {
        return Math.max(0, Math.min(value.max, n));
    }

    static int get(Context context, Value value) {
        Mode mode = mode(context);
        return within(value, saved(context).getInt(key(mode, value), mode.usual[value.ordinal()]));
    }

    static void set(Context context, Value value, int shown) {
        saved(context).edit().putInt(key(mode(context), value), shown).apply();
        send(context);
    }

    static void choose(Context context, Mode mode) {
        saved(context).edit().putString(Input.prefix() + KEY_MODE, mode.name()).apply();
        send(context);
    }

    static void reset(Context context) {
        SharedPreferences.Editor edit = saved(context).edit();
        for (Value v : Value.values()) edit.remove(key(mode(context), v));
        edit.apply();
        send(context);
    }

    /** webOS's "Apply to all inputs": this mode with its values, for the apps too. */
    static void useForAll(Context context) {
        Mode mode = mode(context);
        SharedPreferences.Editor edit = saved(context).edit();
        for (int port = 0; port <= Input.PORTS; port++) {
            edit.putString(Input.prefix(port) + KEY_MODE, mode.name());
            for (Value v : Value.values()) edit.putInt(Input.prefix(port) + mode.name() + "." + v.name(), get(context, v));
        }
        edit.apply();
    }

    static void copyOnce(Context context) {
        Input.copyOnce(saved(context), key -> true);
    }

    /** After a start of the TV: an update can bring other usual values. */
    static void restore(Context context) {
        send(context);
    }

    /** HDR has its own usual values. What was changed by hand is changed there by the same amount. */
    static String text(Context context) {
        Mode mode = mode(context);
        StringBuilder all = new StringBuilder();
        for (int hdr = 0; hdr < 2; hdr++) {
            for (Value v : Value.values()) {
                int i = v.ordinal();
                int n = get(context, v);
                if (hdr == 1) n = within(v, mode.usualHdr[i] + n - mode.usual[i]);
                if (v.hasMiddle()) n -= MIDDLE;
                if (all.length() > 0) all.append(',');
                all.append(n);
            }
        }
        return all.toString();
    }

    static void send(Context context) {
        context.getSystemService(AudioManager.class).setParameters("o20n_picture=" + text(context));
    }
}
