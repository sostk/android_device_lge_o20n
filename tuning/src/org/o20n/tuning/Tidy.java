package org.o20n.tuning;

import android.app.ActivityManager;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;

/** Closes programs that only had something to do during the start. Otherwise Android does it when memory runs out: just when a video begins. */
final class Tidy {
    private static final int WAIT_MS = 90_000;    // the start is over by then
    private static final String[] DONE = {
        "com.android.externalstorage",
        "com.android.keychain",
        "com.android.managedprovisioning",
        "com.google.android.onetimeinitializer",
        "org.lineageos.tvcustomizer",
        "org.o20n.magicremote",
        "org.protonaosp.deviceconfig",
    };

    private Tidy() {}

    static void later(Context context) {
        ActivityManager programs = context.getSystemService(ActivityManager.class);
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            // Android leaves a program alone that is in use, and starts it again when something needs it
            for (String name : DONE) programs.killBackgroundProcesses(name);
        }, WAIT_MS);
    }
}
