package org.o20n.tuning;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.provider.Settings;
import android.view.KeyEvent;

/**
 * The settings button of the remote (magicremote/overlay/res/xml/global_keys.xml), whatever app is open: it opens and
 * closes the panel, held down it opens all of Android's settings.
 */
public class ButtonReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        KeyEvent event = intent.getParcelableExtra(Intent.EXTRA_KEY_EVENT, KeyEvent.class);
        if (event == null || event.getAction() != KeyEvent.ACTION_DOWN) return;
        // not in the middle of the first setup
        if (Settings.Global.getInt(context.getContentResolver(), Settings.Global.DEVICE_PROVISIONED, 0) == 0) return;
        if (event.getRepeatCount() == 0) {
            if (RowsActivity.closeAll()) return;
            context.startActivity(new Intent(context, PanelActivity.class)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
        } else if (event.getRepeatCount() == 1) {
            RowsActivity.closeAll();
            context.startActivity(new Intent(Settings.ACTION_SETTINGS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        }
    }
}
