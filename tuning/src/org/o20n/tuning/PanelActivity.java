package org.o20n.tuning;

import android.content.Intent;
import android.os.Bundle;
import android.provider.Settings;
import android.widget.TextView;

/** What the settings button of the remote opens. */
public class PanelActivity extends RowsActivity {
    private TextView mPicture;
    private TextView mSound;
    private TextView mStandby;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.panel, R.string.panel_hint);
    }

    @Override
    boolean ofInput() {
        return true;
    }

    @Override
    void addRows() {
        // first, so that the settings button and OK are enough: not every remote has an INPUT button
        row(R.string.inputs, null, () -> {
            startActivity(new Intent().setClassName("org.o20n.inputs", "org.o20n.inputs.InputActivity").putExtra("list", true));
            finish();
        });
        mPicture = row(R.string.picture, null, () -> startActivity(new Intent(this, PictureActivity.class)));
        mSound = row(R.string.sound, null, () -> startActivity(new Intent(this, SoundActivity.class)));
        mStandby = row(R.string.standby, null, () -> startActivity(new Intent(this, StandbyActivity.class)));
        row(R.string.all_settings, null, () -> {
            startActivity(new Intent(Settings.ACTION_SETTINGS));
            finish();
        });
    }

    @Override
    void show() {
        mPicture.setText(getResources().getStringArray(R.array.picture_modes)[Picture.mode(this, range()).ordinal()]);
        mSound.setText(getResources().getStringArray(R.array.sound_modes)[Sound.mode(this).ordinal()]);
        mStandby.setText(getResources().getStringArray(R.array.power_button)[Standby.mode(this)]);
    }
}
