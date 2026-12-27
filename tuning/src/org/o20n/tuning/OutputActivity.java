package org.o20n.tuning;

import android.content.Intent;
import android.media.AudioDeviceInfo;
import android.os.Bundle;
import android.provider.Settings;
import android.widget.TextView;

import java.util.EnumMap;

/** webOS's "Sound Out" page. WiSA speakers and LG's phone app are missing: only LG's own programs can do them. */
public class OutputActivity extends RowsActivity {
    private final EnumMap<Outputs.Output, TextView> mRows = new EnumMap<>(Outputs.Output.class);
    private TextView mHeadphones;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.sound_out, R.string.sound_out_hint);
    }

    @Override
    void addRows() {
        for (Outputs.Output o : Outputs.Output.values()) {
            if (o == Outputs.Output.BLUETOOTH) heading(R.string.wireless);
            if (o == Outputs.Output.OPTICAL_OUT) heading(R.string.wired);
            if (o == Outputs.Output.BLUETOOTH_TV) heading(R.string.multiple);
            mRows.put(o, row(o.title, null, () -> choose(o)));
        }
        mHeadphones = row(R.string.headphones_volume, by -> {
            Outputs.setHeadphones(this, Outputs.headphones(this) - 3 * by);
            show();
        }, null);
    }

    private void choose(Outputs.Output output) {
        if (output.bluetooth && Outputs.bluetooth(this) == null) {
            // to connect one: Android's page for remotes and accessories
            Intent connect = new Intent("com.google.android.intent.action.CONNECT_INPUT");
            startActivity(connect.resolveActivity(getPackageManager()) != null ? connect : new Intent(Settings.ACTION_SETTINGS));
            return;
        }
        Outputs.choose(this, output);
        show();
    }

    @Override
    void show() {
        Outputs.Output now = Outputs.get(this);
        AudioDeviceInfo bluetooth = Outputs.bluetooth(this);
        mRows.forEach((o, view) -> {
            String text = o == now ? "\u2713" : "";
            if (o.bluetooth) text = (bluetooth == null ? getString(R.string.not_connected) : bluetooth.getProductName()) + "  " + text;
            if (o == Outputs.Output.ARC && Outputs.soundbar(this) == null && o == now) text = getString(R.string.not_connected) + "  " + text;
            view.setText(text);
        });
        int db = Outputs.headphones(this);
        mHeadphones.setText(arrows(getString(R.string.db, -db)));
    }
}
