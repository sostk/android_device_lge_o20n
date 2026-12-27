package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

/** The picture modes and their values. The kernel forgets them when the TV is turned off, so they are saved here. */
final class Picture {
    private static final String TAG = "Picture";
    private static final String DIR = "/sys/module/o20n_picture/parameters/";
    private static final String KEY_MODE = "mode";
    static final int MIDDLE = 50;

    /**
     * 0 to 100 on the screen, with webOS's meaning: these pairs (screen, chip) are what webOS sends to the chip on a C1, between
     * them it is a straight line. The ends weren't measured. Contrast 512, brightness 512, colour 128 and tint 128 change nothing.
     */
    enum Value {
        CONTRAST(R.string.contrast, "contrast", 512, 0, 227, 85, 471, 95, 500, 100, 514),
        BRIGHTNESS(R.string.brightness, "brightness", 512, 0, 412, 50, 512, 100, 612),
        COLOUR(R.string.colour, "saturation", 128, 0, 0, 50, 128, 55, 131, 60, 134, 70, 153, 80, 166, 100, 192),
        TINT(R.string.tint, "hue", 128, 0, 88, 50, 128, 100, 168);

        final int title;
        final String file;
        final int neutral;
        private final int[] curve;

        Value(int title, String file, int neutral, int... curve) {
            this.title = title;
            this.file = file;
            this.neutral = neutral;
            this.curve = curve;
        }

        int forChip(int shown) {
            int i = 2;
            while (i < curve.length - 2 && curve[i] < shown) i += 2;
            double part = (double) (shown - curve[i - 2]) / (curve[i] - curve[i - 2]);
            return (int) Math.round(curve[i - 1] + part * (curve[i + 1] - curve[i - 1]));
        }
    }

    /**
     * In the order of R.array.picture_modes, with webOS's values. Its Filmmaker and Expert (dark) are the same as Cinema here,
     * they only differ in things Android can't set yet.
     */
    enum Mode {
        STANDARD(95, 50, 55, 50),
        VIVID(100, 50, 70, 50),
        CINEMA(85, 50, 50, 50),
        SPORTS(100, 50, 80, 50),
        GAME(85, 50, 55, 50),
        EXPERT(100, 50, 50, 50),
        OWN(95, 50, 55, 50);

        final int[] usual;

        Mode(int... usual) {
            this.usual = usual;
        }
    }

    private Picture() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("picture", Context.MODE_PRIVATE);
    }

    private static String key(Mode mode, Value value) {
        return mode.name() + "." + value.name();
    }

    static Mode mode(Context context) {
        String name = saved(context).getString(KEY_MODE, Mode.STANDARD.name());
        for (Mode m : Mode.values()) if (m.name().equals(name)) return m;
        return Mode.STANDARD;
    }

    static int get(Context context, Value value) {
        Mode mode = mode(context);
        int shown = saved(context).getInt(key(mode, value), mode.usual[value.ordinal()]);
        return Math.max(0, Math.min(100, shown));
    }

    static boolean set(Context context, Value value, int shown) {
        int before = get(context, value);
        saved(context).edit().putInt(key(mode(context), value), shown).apply();
        // the colour follows a low contrast
        if (write(context, value) && (value != Value.CONTRAST || write(context, Value.COLOUR))) return true;
        saved(context).edit().putInt(key(mode(context), value), before).apply();
        return false;
    }

    static boolean choose(Context context, Mode mode) {
        saved(context).edit().putString(KEY_MODE, mode.name()).apply();
        return writeAll(context);
    }

    static boolean reset(Context context) {
        SharedPreferences.Editor edit = saved(context).edit();
        for (Value v : Value.values()) edit.remove(key(mode(context), v));
        edit.apply();
        return writeAll(context);
    }

    /** After a start of the TV. */
    static void restore(Context context) {
        writeAll(context);
    }

    private static boolean writeAll(Context context) {
        boolean ok = true;
        for (Value v : Value.values()) ok &= write(context, v);
        return ok;
    }

    private static boolean write(Context context, Value value) {
        int number = value.forChip(get(context, value));
        // like webOS: a contrast under 512 takes the colour down with it
        int contrast = Value.CONTRAST.forChip(get(context, Value.CONTRAST));
        if (value == Value.COLOUR && contrast < Value.CONTRAST.neutral) {
            number = number * contrast / Value.CONTRAST.neutral;
        }
        try {
            Files.write(Paths.get(DIR + value.file),
                    Integer.toString(number).getBytes(StandardCharsets.US_ASCII));
            return true;
        } catch (IOException e) {
            Log.w(TAG, "setting " + value + " failed", e);
            return false;
        }
    }
}
