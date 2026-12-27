package org.o20n.inputs;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.provider.Settings;
import android.view.KeyEvent;

/** The INPUT button, whatever app is open. */
public class ButtonReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        KeyEvent event = intent.getParcelableExtra(Intent.EXTRA_KEY_EVENT, KeyEvent.class);
        if (event == null || event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() != 0) return;
        // not in the middle of the first setup
        if (Settings.Global.getInt(context.getContentResolver(), Settings.Global.DEVICE_PROVISIONED, 0) == 0) return;
        context.startActivity(new Intent(context, InputActivity.class).putExtra(InputActivity.EXTRA_LIST, true)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
    }
}
