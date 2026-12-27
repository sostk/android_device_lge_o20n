package org.o20n.magicremote;

import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.provider.Settings;
import android.util.Log;
import android.view.KeyEvent;

/** Android sends the app buttons here (overlay/res/xml/global_keys.xml), whatever app is open. */
public class ButtonReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        KeyEvent event = intent.getParcelableExtra(Intent.EXTRA_KEY_EVENT, KeyEvent.class);
        if (event == null || event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() != 0) return;
        AppButton button = AppButton.of(event.getKeyCode());
        if (button == null) return;
        // not in the middle of the first setup
        if (Settings.Global.getInt(context.getContentResolver(), Settings.Global.DEVICE_PROVISIONED, 0) == 0) return;
        Intent app = button.intent(context);
        if (app != null) {
            try {
                context.startActivity(app.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                return;
            } catch (ActivityNotFoundException | SecurityException e) {
                Log.w("MagicRemote", "can't open " + app, e);
            }
        }
        // not installed: let them choose another one
        context.startActivity(new Intent(context, SettingsActivity.class)
                .putExtra(SettingsActivity.EXTRA_BUTTON, button.name())
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP));
    }
}
