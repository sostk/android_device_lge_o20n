package org.o20n.tuning;

import android.os.Bundle;
import android.widget.TextView;

/** What the power button does. */
public class StandbyActivity extends RowsActivity {
    private TextView mMode;
    private TextView mHours;

    @Override
    protected void onCreate(Bundle state) {
        start(state, R.string.standby, Standby.canSwitchOff() ? R.string.standby_hint : R.string.standby_hint_no_off);
    }

    @Override
    void addRows() {
        mMode = row(R.string.power_button, this::stepMode, () -> stepMode(1));
        if (Standby.canSwitchOff()) mHours = row(R.string.off_after, this::stepHours, () -> stepHours(1));
    }

    private void stepMode(int by) {
        int count = Standby.canSleep() ? 3 : 2;
        check(Standby.setMode(this, (Standby.mode(this) + by + count) % count));
    }

    private void stepHours(int by) {
        int count = Standby.HOURS.length;
        Standby.setHours(this, (Standby.hours(this) + by + count) % count);
        show();
    }

    @Override
    void show() {
        mMode.setText(arrows(getResources().getStringArray(R.array.power_button)[Standby.mode(this)]));
        if (mHours == null) return;
        int hours = Standby.HOURS[Standby.hours(this)];
        mHours.setText(arrows(hours == 0 ? getString(R.string.never) : getResources().getQuantityString(R.plurals.hours, hours, hours)));
    }
}
