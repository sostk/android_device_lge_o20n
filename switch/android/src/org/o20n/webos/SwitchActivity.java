package org.o20n.webos;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.os.Bundle;
import android.os.PowerManager;
import android.util.Log;
import android.widget.Toast;

/**
 * Asks, then switches Android off. On this TV that ends in webOS: once Android has closed everything, the kernel stops answering
 * the TV's control chip, and after about 10 seconds the chip resets the whole TV, the Wi-Fi chip too (a plain restart would leave
 * that one as it is). Not with lg1k.ucom_off=1 in the boot line, then the TV really goes off.
 */
public class SwitchActivity extends Activity {
    private AlertDialog dialog;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        dialog = new AlertDialog.Builder(this)
                .setTitle(R.string.question)
                .setMessage(R.string.text)
                .setPositiveButton(R.string.yes, (d, which) -> leave())
                .setNegativeButton(R.string.no, (d, which) -> finish())
                .setOnCancelListener(d -> finish())
                .create();
        dialog.show();
        dialog.getButton(DialogInterface.BUTTON_POSITIVE).requestFocus();
    }

    @Override
    protected void onStop() {
        super.onStop();
        if (!isFinishing()) finish();
    }

    @Override
    protected void onDestroy() {
        dialog.dismiss();
        super.onDestroy();
    }

    private void leave() {
        try {
            // shutdown(confirm, reason, wait) is not in the SDK
            PowerManager.class.getMethod("shutdown", boolean.class, String.class, boolean.class)
                    .invoke(getSystemService(PowerManager.class), false, "webos", false);
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.e("SwitchToWebos", "shutdown", e);
            Toast.makeText(this, R.string.failed, Toast.LENGTH_LONG).show();
        }
        finish();
    }
}
