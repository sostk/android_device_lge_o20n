package org.o20n.tuning;

import android.os.Bundle;
import android.widget.TextView;

/** webOS's "Select HDMI Input Audio Format" page */
public class FormatActivity extends RowsActivity {
    private static final int[] PORTS = {R.string.hdmi1, R.string.hdmi2, R.string.hdmi3, R.string.hdmi4};
    private final TextView[] mRows = new TextView[PORTS.length];

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.hdmi_format, R.string.hdmi_format_hint);
    }

    @Override
    void addRows() {
        for (int i = 0; i < PORTS.length; i++) {
            int port = i + 1;
            mRows[i] = row(PORTS[i], by -> set(port, by > 0), () -> set(port, !Outputs.bitstream(this, port)));
        }
    }

    private void set(int port, boolean on) {
        Outputs.setBitstream(this, port, on);
        show();
    }

    @Override
    void show() {
        for (int i = 0; i < PORTS.length; i++) {
            mRows[i].setText(arrows(getString(Outputs.bitstream(this, i + 1) ? R.string.bitstream : R.string.pcm)));
        }
    }
}
