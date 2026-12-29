package org.o20n.tuning;

import android.content.Intent;
import android.os.Bundle;
import android.widget.TextView;

import java.util.EnumMap;

public class SoundActivity extends RowsActivity {
    private final EnumMap<Sound.Value, TextView> mValues = new EnumMap<>(Sound.Value.class);
    private TextView mMode;
    private TextView mOutput;
    private TextView mVolumeControl;
    private TextView mDigital;
    private TextView mEarc;
    private boolean mSpeaker;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.sound, R.string.sound_hint);
    }

    @Override
    boolean ofInput() {
        return true;
    }

    @Override
    void addRows() {
        mMode = row(R.string.sound_mode, this::stepMode, () -> stepMode(1));
        mOutput = row(R.string.sound_out, null, () -> startActivity(new Intent(this, OutputActivity.class)));
        for (Sound.Value v : Sound.Value.values()) {
            mValues.put(v, row(v.title, by -> step(v, by),
                    v == Sound.Value.NIGHT || v == Sound.Value.SURROUND ? () -> step(v, Sound.get(this, v) == 0 ? 1 : -1) : null));
        }
        mVolumeControl = row(R.string.volume_control, this::stepVolumeControl, () -> stepVolumeControl(1));
        mDigital = row(R.string.digital_sound, this::stepDigital, () -> stepDigital(1));
        mEarc = row(R.string.earc, by -> earc(by > 0), () -> earc(!Outputs.earc(this)));
        row(R.string.hdmi_format, null, () -> startActivity(new Intent(this, FormatActivity.class)));
        row(R.string.reset_sound, null, () -> {
            Sound.reset(this);
            show();
        });
    }

    private void stepDigital(int by) {
        Outputs.setDigital(this, (Outputs.digital(this) + by + 3) % 3);
        show();
    }

    private void earc(boolean on) {
        Outputs.setEarc(this, on);
        show();
    }

    private void stepVolumeControl(int by) {
        Sound.VolumeControl[] all = Sound.VolumeControl.values();
        Sound.setVolumeControl(this, all[(Sound.volumeControl(this).ordinal() + by + all.length) % all.length]);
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
        Outputs.Output output = Outputs.get(this);
        // the others have their own modes or none, the sound engine is only for the speakers
        mSpeaker = output.ownSpeakers();
        mMode.setText(forSpeakers(arrows(getResources().getStringArray(R.array.sound_modes)[Sound.mode(this).ordinal()])));
        mOutput.setText(output.title);
        mVolumeControl.setText(forSpeakers(arrows(getResources().getStringArray(R.array.volume_controls)[Sound.volumeControl(this).ordinal()])));
        mDigital.setText(arrows(getResources().getStringArray(R.array.digital_sound)[Outputs.digital(this)]));
        mEarc.setText(arrows(getString(Outputs.earc(this) ? R.string.on : R.string.off)));
        mValues.forEach((v, view) -> view.setText(v == Sound.Value.SURROUND ? forSpeakers(arrows(shown(v, Sound.get(this, v)))) : arrows(shown(v, Sound.get(this, v)))));
    }

    private String forSpeakers(String text) {
        return mSpeaker ? text : getString(R.string.speakers_only, text);
    }

    private String shown(Sound.Value value, int n) {
        switch (value) {
            case BALANCE:
                return n == 0 ? getString(R.string.centre) : getString(n < 0 ? R.string.left : R.string.right, Math.abs(n));
            case NIGHT:
            case SURROUND:
                return getString(n == 0 ? R.string.off : R.string.on);
            case DELAY:
                return getString(R.string.ms, n);
            default:
                return n > 0 ? "+" + n : Integer.toString(n);
        }
    }
}
