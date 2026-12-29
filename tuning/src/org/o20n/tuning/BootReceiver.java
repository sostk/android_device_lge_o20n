package org.o20n.tuning;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

public class BootReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        if (!Intent.ACTION_LOCKED_BOOT_COMPLETED.equals(intent.getAction())) return;
        Picture.restore(context);
        Sound.send(context);
        Tidy.later(context.getApplicationContext());
    }
}
