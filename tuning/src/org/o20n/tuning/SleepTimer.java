package org.o20n.tuning;

import android.app.AlarmManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;
import android.widget.Toast;

/** webOS's "Sleep Timer": after this time the TV does the same as with the power button. Everything on the main thread. */
final class SleepTimer {
    private static final String TAG = "SleepTimer";
    private static final int[] MINUTES = {0, 10, 20, 30, 60, 90, 120, 180, 240};    // webOS's, 0: off
    private static final long MINUTE = 60_000;

    private static int sChosen;
    private static long sEnd;
    private static AlarmManager.OnAlarmListener sWarn;
    private static AlarmManager.OnAlarmListener sSleep;

    private SleepTimer() {}

    static void start(Context context) {
        // switched off by hand or by the timer: the next evening starts without one
        context.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                set(context, 0);
            }
        }, new IntentFilter(Intent.ACTION_SCREEN_OFF), Context.RECEIVER_NOT_EXPORTED);
    }

    static void step(Context context, int by) {
        set(context.getApplicationContext(), (sChosen + by + MINUTES.length) % MINUTES.length);
    }

    static String text(Context context) {
        if (sChosen == 0) return context.getString(R.string.off);
        int left = (int) ((Math.max(0, sEnd - SystemClock.elapsedRealtime()) + MINUTE - 1) / MINUTE);
        int all = MINUTES[sChosen];
        return left < all ? context.getString(R.string.minutes_left, all, left) : context.getString(R.string.minutes, all);
    }

    private static void set(Context context, int chosen) {
        AlarmManager alarms = context.getSystemService(AlarmManager.class);
        if (sWarn != null) alarms.cancel(sWarn);
        if (sSleep != null) alarms.cancel(sSleep);
        sWarn = sSleep = null;
        sChosen = chosen;
        if (chosen == 0) return;
        sEnd = SystemClock.elapsedRealtime() + MINUTES[chosen] * MINUTE;
        sWarn = () -> {
            if (!Dark.isOn()) Toast.makeText(context, R.string.sleep_soon, Toast.LENGTH_LONG).show();
        };
        sSleep = () -> sleep(context);
        Handler main = new Handler(Looper.getMainLooper());
        alarms.setExact(AlarmManager.ELAPSED_REALTIME_WAKEUP, sEnd - MINUTE, TAG, sWarn, main);
        alarms.setExact(AlarmManager.ELAPSED_REALTIME_WAKEUP, sEnd, TAG, sSleep, main);
    }

    private static void sleep(Context context) {
        set(context, 0);
        PowerManager power = context.getSystemService(PowerManager.class);
        if (!power.isInteractive()) return;
        Log.i(TAG, "the time is over");
        try {
            // not in the interface for apps, only the system's own may call it
            PowerManager.class.getMethod("goToSleep", long.class).invoke(power, SystemClock.uptimeMillis());
        } catch (ReflectiveOperationException e) {
            Log.e(TAG, "cannot sleep", e);
        }
    }
}
