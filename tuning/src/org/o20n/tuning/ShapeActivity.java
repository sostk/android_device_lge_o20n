package org.o20n.tuning;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.AudioManager;
import android.os.Bundle;
import android.widget.TextView;

/** Aspect ratio of the HDMI inputs. hwcomposer/Shape.h does it and remembers it, audio/audio_hw.c brings it there. */
public class ShapeActivity extends RowsActivity {
    private static final String[] MODES = {"auto", "wide", "4x3", "zoom"};
    private static final int ZOOM = 3;

    /** In the order of Shape.h. */
    private enum Value {
        WIDTH(R.string.zoom_width, 0, 15),
        HEIGHT(R.string.zoom_height, 0, 15),
        X(R.string.zoom_x, -10, 10),
        Y(R.string.zoom_y, -10, 10);

        final int title;
        final int min;
        final int max;

        Value(int title, int min, int max) {
            this.title = title;
            this.min = min;
            this.max = max;
        }
    }

    private final TextView[] mShown = new TextView[Value.values().length];
    private TextView mMode;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.shape, R.string.shape_hint);
    }

    private static SharedPreferences saved(Context context) {
        return context.getSharedPreferences("shape", Context.MODE_PRIVATE);
    }

    static int mode(Context context) {
        return Math.max(0, Math.min(ZOOM, saved(context).getInt("mode", 0)));
    }

    private int get(Value v) {
        return Math.max(v.min, Math.min(v.max, saved(this).getInt(v.name(), 0)));
    }

    @Override
    void addRows() {
        mMode = row(R.string.shape, this::stepMode, () -> stepMode(1));
        for (Value v : Value.values()) mShown[v.ordinal()] = row(v.title, by -> step(v, by), null);
    }

    private void stepMode(int by) {
        saved(this).edit().putInt("mode", (mode(this) + by + MODES.length) % MODES.length).apply();
        send();
    }

    private void step(Value v, int by) {
        saved(this).edit().putInt(v.name(), Math.max(v.min, Math.min(v.max, get(v) + by))).putInt("mode", ZOOM).apply();
        send();
    }

    private void send() {
        StringBuilder all = new StringBuilder("o20n_shape=").append(MODES[mode(this)]);
        for (Value v : Value.values()) all.append(',').append(get(v));
        getSystemService(AudioManager.class).setParameters(all.toString());
        show();
    }

    @Override
    void show() {
        mMode.setText(arrows(getResources().getStringArray(R.array.shapes)[mode(this)]));
        for (Value v : Value.values()) mShown[v.ordinal()].setText(arrows(Integer.toString(get(v))));
    }
}
