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

    /** 0 to 100 on the screen, 50 changes nothing. The chip's numbers are from LG's driver. */
    enum Value {
        CONTRAST(R.string.contrast, "contrast", 512, 1023, 6.0),
        BRIGHTNESS(R.string.brightness, "brightness", 512, 1023, 2.0),
        COLOUR(R.string.colour, "saturation", 128, 255, 2.56),
        TINT(R.string.tint, "hue", 128, 255, 0.8);

        final int title;
        final String file;
        final int neutral;
        final int max;
        final double step;

        Value(int title, String file, int neutral, int max, double step) {
            this.title = title;
            this.file = file;
            this.neutral = neutral;
            this.max = max;
            this.step = step;
        }

        int forChip(int shown) {
            return Math.max(0, Math.min(max, (int) Math.round(neutral + (shown - MIDDLE) * step)));
        }
    }

    /** In the order of R.array.picture_modes. */
    enum Mode {
        STANDARD(50, 50, 50, 50),
        VIVID(60, 50, 62, 50),
        CINEMA(47, 50, 48, 50),
        OWN(50, 50, 50, 50);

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

    /** After a start of the TV. If nobody has changed anything, the chip keeps its own values. */
    static void restore(Context context) {
        if (!saved(context).getAll().isEmpty()) writeAll(context);
    }

    private static boolean writeAll(Context context) {
        boolean ok = true;
        for (Value v : Value.values()) ok &= write(context, v);
        return ok;
    }

    private static boolean write(Context context, Value value) {
        int number = value.forChip(get(context, value));
        // like webOS: below the middle the contrast takes the colour down with it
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
