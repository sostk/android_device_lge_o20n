package org.o20n.tuning;

import android.os.Bundle;
import android.widget.TextView;

import java.util.EnumMap;

public class SoundActivity extends RowsActivity {
    private final EnumMap<Sound.Value, TextView> mValues = new EnumMap<>(Sound.Value.class);
    private TextView mMode;
    private TextView mDolby;
    private TextView mOptical;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.sound, R.string.sound_hint);
    }

    @Override
    void addRows() {
        mMode = row(R.string.sound_mode, this::stepMode, () -> stepMode(1));
        for (Sound.Value v : Sound.Value.values()) {
            mValues.put(v, row(v.title, by -> step(v, by),
                    v == Sound.Value.NIGHT ? () -> step(v, Sound.get(this, v) == 0 ? 1 : -1) : null));
        }
        mOptical = row(R.string.optical, by -> optical(by > 0), () -> optical(!Sound.optical(this)));
        mDolby = row(R.string.hdmi_dolby, by -> dolby(by > 0), () -> dolby(!Sound.hdmiDolby(this)));
        row(R.string.reset_sound, null, () -> {
            Sound.reset(this);
            show();
        });
    }

    private void optical(boolean on) {
        Sound.setOptical(this, on);
        show();
    }

    private void dolby(boolean on) {
        Sound.setHdmiDolby(this, on);
        show();
    }

    private void stepMode(int by) {
        Sound.Mode[] all = Sound.Mode.values();
        Sound.choose(this, all[(Sound.mode(this).ordinal() + by + all.length) % all.length]);
        show();
    }

    private void step(Sound.Value value, int by) {
        int now = Sound.get(this, value);
        int next = Math.max(value.min, Math.min(value.max, now + by * value.step));
        if (next == now) return;
        Sound.set(this, value, next);
        show();
    }

    @Override
    void show() {
        mMode.setText(arrows(getResources().getStringArray(R.array.sound_modes)[Sound.mode(this).ordinal()]));
        mOptical.setText(arrows(getString(Sound.optical(this) ? R.string.on : R.string.off)));
        mDolby.setText(arrows(getString(Sound.hdmiDolby(this) ? R.string.on : R.string.off)));
        mValues.forEach((v, view) -> view.setText(arrows(shown(v, Sound.get(this, v)))));
    }

    private String shown(Sound.Value value, int n) {
        switch (value) {
            case BALANCE:
                return n == 0 ? getString(R.string.centre) : getString(n < 0 ? R.string.left : R.string.right, Math.abs(n));
            case NIGHT:
                return getString(n == 0 ? R.string.off : R.string.on);
            case DELAY:
                return getString(R.string.ms, n);
            default:
                return n > 0 ? "+" + n : Integer.toString(n);
        }
    }
}
