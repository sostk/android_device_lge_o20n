package org.o20n.magicremote;

import android.content.ComponentName;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.util.Log;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

/** The settings of the kernel's driver. It keeps them until the TV is turned off, so they are saved here too. */
final class Remote {
    private static final String TAG = "MagicRemote";
    private static final String DIR = "/sys/module/hid_lgmagic_remote/parameters/";
    /** The lowest battery number webOS doesn't complain about. */
    private static final int BATTERY_LOW = 35;

    enum Setting {
        POINTER(R.string.pointer, R.array.pointer_names, 1, new String[] {"pointer"}, new int[][] {{0}, {1}}),
        // pixels for 57 degrees
        SPEED(R.string.speed, R.array.speed_names, 2, new String[] {"sensitivity"},
                new int[][] {{1100}, {1600}, {2200}, {3000}, {4000}}),
        // degrees per second, how many swings
        SHAKE(R.string.shake, R.array.shake_names, 1, new String[] {"shake_speed", "shake_swings"},
                new int[][] {{40, 2}, {60, 3}, {120, 4}}),
        HIDE(R.string.hide, R.array.hide_names, 1, new String[] {"pointer_timeout"},
                new int[][] {{5}, {10}, {30}, {60}});

        final int title;
        final int names;
        final int usual;
        final String[] files;
        final int[][] values;

        Setting(int title, int names, int usual, String[] files, int[][] values) {
            this.title = title;
            this.names = names;
            this.usual = usual;
            this.files = files;
            this.values = values;
        }
    }

    /** What the driver says about the remote that is connected. */
    static final class Info {
        String model;
        String firmware;
        boolean batteryKnown;
        boolean batteryLow;
    }

    private Remote() {}

    static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("remote", Context.MODE_PRIVATE);
    }

    static int get(Context context, Setting s) {
        int choice = saved(context).getInt(s.name(), s.usual);
        return choice >= 0 && choice < s.values.length ? choice : s.usual;
    }

    static boolean set(Context context, Setting s, int choice) {
        if (!write(s, choice)) return false;
        saved(context).edit().putInt(s.name(), choice).apply();
        startWithTv(context);
        return true;
    }

    static boolean reset(Context context) {
        boolean ok = true;
        for (Setting s : Setting.values()) ok &= write(s, s.usual);
        saved(context).edit().clear().apply();
        startWithTv(context);
        return ok;
    }

    /** After a start of the TV: only what somebody has changed, the rest is the driver's business. */
    static void restore(Context context) {
        SharedPreferences saved = saved(context);
        for (Setting s : Setting.values()) if (saved.contains(s.name())) write(s, get(context, s));
    }

    /** BootReceiver is off until there is something to restore. Else this app would start with the TV for nothing. */
    static void startWithTv(Context context) {
        boolean needed = false;
        for (Setting s : Setting.values()) needed |= saved(context).contains(s.name());
        context.getPackageManager().setComponentEnabledSetting(new ComponentName(context, BootReceiver.class),
                needed ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED : PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
                PackageManager.DONT_KILL_APP);
    }

    private static boolean write(Setting s, int choice) {
        try {
            for (int i = 0; i < s.files.length; i++) {
                Files.write(Paths.get(DIR + s.files[i]),
                        Integer.toString(s.values[choice][i]).getBytes(StandardCharsets.US_ASCII));
            }
            return true;
        } catch (IOException e) {
            Log.w(TAG, "setting " + s + " failed", e);
            return false;
        }
    }

    /** null if no remote is connected. */
    static Info info() {
        String line;
        try {
            line = new String(Files.readAllBytes(Paths.get(DIR + "remote")), StandardCharsets.UTF_8).trim();
        } catch (IOException e) {
            Log.w(TAG, "no driver for the remote", e);
            return null;
        }
        String[] part = line.split("\\|", -1);
        if (part.length < 3) return null;
        Info info = new Info();
        int n = part.length;    // the name could have a | in it, the rest can't
        info.model = String.join("|", java.util.Arrays.copyOf(part, n - 2)).replaceFirst("^LGE ", "");
        info.firmware = part[n - 2].equals("0.0.0.0") ? null : part[n - 2];
        try {
            int battery = Integer.parseInt(part[n - 1]);
            info.batteryKnown = battery > 0;    // 0 until it has sent something
            info.batteryLow = battery <= BATTERY_LOW;
        } catch (NumberFormatException e) {
            info.batteryKnown = false;
        }
        return info;
    }
}
