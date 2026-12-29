package org.o20n.inputs;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Looks after the row on the home screen: after the start, and when tuning/ (it always runs) says that an input changed. */
public class RowReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        PendingResult result = goAsync();
        new Thread(() -> {
            try {
                new HomeRow(context.getApplicationContext()).update();
            } finally {
                result.finish();
            }
        }, "row").start();
    }
}
