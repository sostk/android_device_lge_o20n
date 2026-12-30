package org.o20n.tuning;

import android.app.AlarmManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

/** What the power button does with the TV. The kernel's part is kdriver/chip/o20/ucom/ucom_o20_standby.c. */
final class Standby {
    private static final String TAG = "Standby";
    private static final String DIR = "/sys/module/o20n_standby/parameters/";
    private static final String KEY_MODE = "mode";
    private static final String KEY_HOURS = "hours";
    static final int NOTHING = 0;    // Android's screen is off, but the panel may keep the last picture
    static final int BLACK = 1;      // the same as webOS's "Screen off"
    static final int SLEEP = 2;      // only the memory keeps its power
    static final int[] HOURS = {0, 1, 2, 4, 8};    // until the TV switches off, 0: never
    private static final int USUAL_HOURS = 3;      // number in HOURS

    private static AlarmManager.OnAlarmListener sOff;

    private Standby() {}

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("standby", Context.MODE_PRIVATE);
    }

    private static boolean read(String file) {
        try {
            return new String(Files.readAllBytes(Paths.get(DIR + file)), StandardCharsets.US_ASCII).trim().equals("1");
        } catch (IOException e) {
            return false;    // an older kernel
        }
    }

    /** The real standby is only allowed for tests so far. */
    static boolean canSleep() {
        return read("can_sleep");
    }

    /** Without this "power off" only starts the TV again, with webOS. */
    static boolean canSwitchOff() {
        return read("can_off");
    }

    static int mode(Context context) {
        int mode = saved(context).getInt(KEY_MODE, BLACK);
        return mode == SLEEP && !canSleep() ? BLACK : Math.max(NOTHING, Math.min(SLEEP, mode));
    }

    static boolean setMode(Context context, int mode) {
        if (!write(mode)) return false;
        saved(context).edit().putInt(KEY_MODE, mode).apply();
        return true;
    }

    /** Number in HOURS. */
    static int hours(Context context) {
        int n = saved(context).getInt(KEY_HOURS, USUAL_HOURS);
        return n < 0 || n >= HOURS.length ? USUAL_HOURS : n;
    }

    static void setHours(Context context, int n) {
        saved(context).edit().putInt(KEY_HOURS, n).apply();
    }

    private static boolean write(int mode) {
        try {
            Files.write(Paths.get(DIR + "mode"), Integer.toString(mode).getBytes(StandardCharsets.US_ASCII));
            return true;
        } catch (IOException e) {
            Log.w(TAG, "standby " + mode + " failed", e);
            return false;
        }
    }

    /** From the program that always runs. */
    static void start(Context context) {
        if (mode(context) != NOTHING) write(mode(context));
        IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
        filter.addAction(Intent.ACTION_SCREEN_ON);
        context.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                stopWaiting(context);
                if (Intent.ACTION_SCREEN_OFF.equals(intent.getAction())) waitForOff(context);
            }
        }, filter, Context.RECEIVER_NOT_EXPORTED);
    }

    private static void stopWaiting(Context context) {
        if (sOff != null) context.getSystemService(AlarmManager.class).cancel(sOff);
        sOff = null;
    }

    private static void waitForOff(Context context) {
        int hours = HOURS[hours(context)];
        // in the real standby the TV hardly needs power, and nothing runs that could count the hours
        if (hours == 0 || mode(context) == SLEEP || !canSwitchOff()) return;
        sOff = () -> {
            sOff = null;
            if (context.getSystemService(PowerManager.class).isInteractive()) return;
            Log.i(TAG, "off after " + hours + " hours");
            // ShutdownActivity: programs may save their things first, no question on the screen
            context.startActivity(new Intent("com.android.internal.intent.action.REQUEST_SHUTDOWN")
                    .putExtra("android.intent.extra.KEY_CONFIRM", false)
                    .putExtra("android.intent.extra.USER_REQUESTED_SHUTDOWN", true)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
        };
        context.getSystemService(AlarmManager.class).setExact(AlarmManager.ELAPSED_REALTIME_WAKEUP,
                SystemClock.elapsedRealtime() + hours * AlarmManager.INTERVAL_HOUR, TAG, sOff, new Handler(Looper.getMainLooper()));
    }
}
