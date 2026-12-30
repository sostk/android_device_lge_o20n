package org.o20n.tuning;

import android.content.Intent;
import android.os.Bundle;
import android.widget.TextView;
import android.widget.Toast;

import java.util.EnumMap;

public class PictureActivity extends RowsActivity {
    private final EnumMap<Picture.Value, TextView> mValues = new EnumMap<>(Picture.Value.class);
    private TextView mMode;
    private TextView mShape;
    private TextView mComfort;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.picture, R.string.picture_hint);
    }

    @Override
    boolean ofRange() {
        return true;
    }

    @Override
    boolean ofInput() {
        return true;
    }

    @Override
    void addRows() {
        mMode = row(R.string.picture_mode, this::stepMode, () -> stepMode(1));
        addRow(Picture.Value.LIGHT);
        for (Picture.Value v : Picture.Value.values()) {
            if (v != Picture.Value.LIGHT && v != Picture.Value.DYNAMIC_CONTRAST) addRow(v);
            if (v == Picture.Value.CONTRAST) addRow(Picture.Value.DYNAMIC_CONTRAST);
        }
        mComfort = row(R.string.eye_comfort, by -> switchComfort(), this::switchComfort);
        mShape = row(R.string.shape, null, () -> startActivity(new Intent(this, ShapeActivity.class)));
        row(R.string.use_for_all, null, () -> {
            Picture.useForAll(this, range());
            Toast.makeText(this, R.string.used_for_all, Toast.LENGTH_SHORT).show();
        });
        row(R.string.reset, null, () -> {
            Picture.reset(this, range());
            show();
        });
    }

    private void addRow(Picture.Value v) {
        mValues.put(v, row(v.title, by -> step(v, by), null));
    }

    private void stepMode(int by) {
        Picture.step(this, range(), by);
        show();
    }

    private void switchComfort() {
        Picture.setComfort(this, !Picture.comfort(this));
        show();
    }

    private void step(Picture.Value value, int by) {
        if (value == Picture.Value.TEMPERATURE && Picture.comfort(this)) return;    // grey in webOS
        int now = Picture.get(this, range(), value);
        int next = Math.max(0, Math.min(value.max, now + by));
        if (next == now) return;
        Picture.set(this, range(), value, next);
        show();
    }

    @Override
    void show() {
        mMode.setText(arrows(getResources().getStringArray(R.array.picture_modes)[Picture.mode(this, range()).ordinal()]));
        mShape.setText(getResources().getStringArray(R.array.shapes)[ShapeActivity.mode(this)]);
        mValues.forEach((v, view) -> view.setText(arrows(shown(v, Picture.get(this, range(), v)))));
        boolean comfort = Picture.comfort(this);
        mComfort.setText(arrows(getString(comfort ? R.string.on : R.string.off)));
        if (comfort) mValues.get(Picture.Value.TEMPERATURE).setText(R.string.eye_comfort);
    }

    private String shown(Picture.Value value, int n) {
        if (value.isStep()) return getResources().getStringArray(R.array.steps)[n];
        if (value == Picture.Value.GAMMA) return getResources().getStringArray(R.array.gammas)[n];
        if (!value.hasMiddle()) return Integer.toString(n);
        if (n == Picture.MIDDLE) return "0";
        boolean less = n < Picture.MIDDLE;
        int side = value == Picture.Value.TINT ? (less ? R.string.red : R.string.green) : (less ? R.string.warm : R.string.cool);
        return getString(side, Math.abs(n - Picture.MIDDLE));
    }
}
