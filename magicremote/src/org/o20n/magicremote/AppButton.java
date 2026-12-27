package org.o20n.magicremote;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.view.KeyEvent;

import java.util.Map;
import java.util.TreeMap;

/** The buttons with an app's name on them. The first app of the list that is installed opens, or the one somebody chose. */
enum AppButton {
    NETFLIX(KeyEvent.KEYCODE_VIDEO_APP_1, "Netflix", "com.netflix.ninja", "com.netflix.mediaclient"),
    PRIME(KeyEvent.KEYCODE_VIDEO_APP_2, "Prime Video",
            "com.amazon.amazonvideo.livingroom", "com.amazon.avod.thirdpartyclient"),
    DISNEY(KeyEvent.KEYCODE_VIDEO_APP_3, "Disney+", "com.disney.disneyplus"),
    YOUTUBE(KeyEvent.KEYCODE_VIDEO_APP_4, "YouTube",
            "com.google.android.youtube.tv", "com.google.android.youtube"),
    // LG's own channels, there is no Android app of them
    LG_CHANNELS(KeyEvent.KEYCODE_VIDEO_APP_5, "LG Channels");

    final int keyCode;
    final String label;
    private final String[] usual;

    AppButton(int keyCode, String label, String... usual) {
        this.keyCode = keyCode;
        this.label = label;
        this.usual = usual;
    }

    static AppButton of(int keyCode) {
        for (AppButton b : values()) if (b.keyCode == keyCode) return b;
        return null;
    }

    /** The package somebody chose, or null for the usual one. */
    String chosen(Context context) {
        return Remote.saved(context).getString("app_" + name(), null);
    }

    void choose(Context context, String packageName) {
        Remote.saved(context).edit().putString("app_" + name(), packageName).apply();
    }

    /** What the button opens, null if that isn't installed. */
    Intent intent(Context context) {
        String chosen = chosen(context);
        for (String p : chosen != null ? new String[] {chosen} : usual) {
            Intent intent = launch(context.getPackageManager(), p);
            if (intent != null) return intent;
        }
        return null;
    }

    private static Intent launch(PackageManager pm, String packageName) {
        Intent intent = pm.getLeanbackLaunchIntentForPackage(packageName);
        return intent != null ? intent : pm.getLaunchIntentForPackage(packageName);
    }

    /** Names and packages of all apps that can be opened, sorted by name. */
    static Map<String, String> apps(Context context) {
        PackageManager pm = context.getPackageManager();
        TreeMap<String, String> apps = new TreeMap<>(String.CASE_INSENSITIVE_ORDER);
        for (String category : new String[] {Intent.CATEGORY_LEANBACK_LAUNCHER, Intent.CATEGORY_LAUNCHER}) {
            Intent query = new Intent(Intent.ACTION_MAIN).addCategory(category);
            for (ResolveInfo info : pm.queryIntentActivities(query, 0)) {
                String packageName = info.activityInfo.packageName;
                if (apps.containsValue(packageName)) continue;
                String name = info.activityInfo.applicationInfo.loadLabel(pm).toString();
                apps.put(apps.containsKey(name) ? name + " (" + packageName + ")" : name, packageName);
            }
        }
        return apps;
    }
}
