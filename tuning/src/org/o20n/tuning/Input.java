package org.o20n.tuning;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.util.Log;

import java.util.Map;
import java.util.function.Predicate;

/**
 * Which HDMI input is on the screen, inputs/ tells it. As in webOS each input has its own picture mode, values of the picture modes
 * and sound mode; all apps together count as one more. Everything on the main thread.
 */
final class Input {
    private static final String TAG = "Tuning";
    private static final String ACTION = "org.o20n.tuning.INPUT";
    private static final String PERMISSION = "org.o20n.tuning.permission.INPUT";
    private static final String KEY_COPIED = "inputs";
    static final int PORTS = 4;

    /** 0: no input, the apps. */
    private static int sPort;
    /** Of the HDMI page that is open: when that app ends in any way, the apps' settings come back. */
    private static IBinder sPage;

    private Input() {}

    static void start(Context context) {
        Handler main = new Handler(Looper.getMainLooper());
        context.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                Bundle extras = intent.getExtras();
                IBinder page = extras == null ? null : extras.getBinder("page");
                int port = intent.getIntExtra("port", 0);
                if (page == null || port < 0 || port > PORTS) return;
                if (port == 0) {
                    if (page.equals(sPage)) change(context, 0, null);    // else a newer page is open already
                    return;
                }
                try {
                    if (!page.equals(sPage)) page.linkToDeath(() -> main.post(() -> {
                        if (page.equals(sPage)) change(context, 0, null);
                    }), 0);
                    change(context, port, page);
                } catch (RemoteException e) {
                    Log.w(TAG, "the HDMI page has gone already");
                }
            }
        }, new IntentFilter(ACTION), PERMISSION, main, Context.RECEIVER_EXPORTED);
    }

    private static void change(Context context, int port, IBinder page) {
        String picture = Picture.text(context);
        String sound = Sound.text(context);
        sPort = port;
        sPage = page;
        // the chip is silent for a moment when the sound mode changes, so only if there is something new
        if (!Picture.text(context).equals(picture)) Picture.send(context);
        if (!Sound.text(context).equals(sound)) Sound.send(context);
        RowsActivity.inputChanged();
    }

    static int port() {
        return sPort;
    }

    static String prefix() {
        return prefix(sPort);
    }

    static String prefix(int port) {
        return port == 0 ? "" : "HDMI" + port + ".";
    }

    /** Once: until now there was one choice for everything, the inputs start with that. */
    static void copyOnce(SharedPreferences saved, Predicate<String> which) {
        if (saved.contains(KEY_COPIED)) return;
        SharedPreferences.Editor edit = saved.edit();
        for (Map.Entry<String, ?> e : saved.getAll().entrySet()) {
            if (!which.test(e.getKey())) continue;
            for (int port = 1; port <= PORTS; port++) {
                String key = prefix(port) + e.getKey();
                if (e.getValue() instanceof Integer) edit.putInt(key, (Integer) e.getValue());
                else if (e.getValue() instanceof String) edit.putString(key, (String) e.getValue());
            }
        }
        edit.putBoolean(KEY_COPIED, true).apply();
    }
}
