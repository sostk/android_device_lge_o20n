package org.o20n.tuning;

import android.content.Intent;
import android.os.Bundle;
import android.widget.TextView;

import java.util.EnumMap;

public class PictureActivity extends RowsActivity {
    private final EnumMap<Picture.Value, TextView> mValues = new EnumMap<>(Picture.Value.class);
    private TextView mMode;
    private TextView mShape;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.picture, R.string.picture_hint);
    }

    @Override
    void addRows() {
        mMode = row(R.string.picture_mode, this::stepMode, () -> stepMode(1));
        for (Picture.Value v : Picture.Value.values()) mValues.put(v, row(v.title, by -> step(v, by), null));
        mShape = row(R.string.shape, null, () -> startActivity(new Intent(this, ShapeActivity.class)));
        row(R.string.reset, null, () -> check(Picture.reset(this)));
    }

    private void stepMode(int by) {
        Picture.Mode[] all = Picture.Mode.values();
        check(Picture.choose(this, all[(Picture.mode(this).ordinal() + by + all.length) % all.length]));
    }

    private void step(Picture.Value value, int by) {
        int now = Picture.get(this, value);
        int next = Math.max(0, Math.min(100, now + by));
        if (next != now) check(Picture.set(this, value, next));
    }

    @Override
    void show() {
        mMode.setText(arrows(getResources().getStringArray(R.array.picture_modes)[Picture.mode(this).ordinal()]));
        mShape.setText(getResources().getStringArray(R.array.shapes)[ShapeActivity.mode(this)]);
        mValues.forEach((v, view) -> view.setText(arrows(shown(v, Picture.get(this, v)))));
    }

    private String shown(Picture.Value value, int n) {
        if (value != Picture.Value.TINT) return Integer.toString(n);
        if (n == Picture.MIDDLE) return "0";
        return getString(n < Picture.MIDDLE ? R.string.red : R.string.green, Math.abs(n - Picture.MIDDLE));
    }
}
