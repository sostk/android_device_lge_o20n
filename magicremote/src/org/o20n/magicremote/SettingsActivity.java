package org.o20n.magicremote;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.EnumMap;

/** One row for each setting: OK or a click takes the next choice, left and right go through them. */
public class SettingsActivity extends Activity implements InputManager.InputDeviceListener {
    private static final int REFRESH_MS = 2000;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final EnumMap<Remote.Setting, TextView> mChoices = new EnumMap<>(Remote.Setting.class);
    private LinearLayout mList;
    private TextView mModel;
    private TextView mBattery;
    private TextView mFirmware;
    private final Runnable mRefresh = new Runnable() {
        @Override
        public void run() {
            showInfo();
            mHandler.postDelayed(this, REFRESH_MS);
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        mList = new LinearLayout(this);
        mList.setOrientation(LinearLayout.VERTICAL);
        mList.setPadding(dp(56), dp(40), dp(56), dp(32));
        TextView title = text(R.string.title, 32, R.color.text);
        title.setPadding(dp(20), 0, 0, dp(6));
        mList.addView(title);
        TextView hint = text(R.string.hint, 14, R.color.dim);
        hint.setPadding(dp(20), 0, 0, dp(14));
        mList.addView(hint);

        for (Remote.Setting s : Remote.Setting.values()) {
            TextView choice = row(s.title, true, v -> step(s, 1, true));
            ((View) choice.getParent()).setOnKeyListener((v, code, event) -> {
                if (code != KeyEvent.KEYCODE_DPAD_LEFT && code != KeyEvent.KEYCODE_DPAD_RIGHT) return false;
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    step(s, code == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1, false);
                }
                return true;
            });
            mChoices.put(s, choice);
        }
        row(R.string.reset, true, v -> {
            if (!Remote.reset(this)) failed();
            showChoices();
        });
        mModel = row(R.string.model, false, null);
        mBattery = row(R.string.battery, false, null);
        mFirmware = row(R.string.firmware, false, null);

        ScrollView scroll = new ScrollView(this);
        scroll.addView(mList);
        setContentView(scroll);
        showChoices();
        ((View) mChoices.get(Remote.Setting.POINTER).getParent()).requestFocus();
    }

    @Override
    protected void onStart() {
        super.onStart();
        getSystemService(InputManager.class).registerInputDeviceListener(this, mHandler);
        mRefresh.run();
    }

    @Override
    protected void onStop() {
        getSystemService(InputManager.class).unregisterInputDeviceListener(this);
        mHandler.removeCallbacks(mRefresh);
        super.onStop();
    }

    private void step(Remote.Setting s, int by, boolean around) {
        int n = s.values.length;
        int now = Remote.get(this, s);
        int next = around ? (now + by + n) % n : Math.max(0, Math.min(n - 1, now + by));
        if (next != now && !Remote.set(this, s, next)) failed();
        showChoices();
    }

    private void failed() {
        Toast.makeText(this, R.string.failed, Toast.LENGTH_SHORT).show();
    }

    private void showChoices() {
        mChoices.forEach((s, view) -> view.setText(
                "\u2039  " + getResources().getStringArray(s.names)[Remote.get(this, s)] + "  \u203a"));
    }

    private void showInfo() {
        Remote.Info info = Remote.info();
        mModel.setText(info == null ? getString(R.string.none) : info.model);
        show(mBattery, info == null || !info.batteryKnown ? null
                : getString(info.batteryLow ? R.string.low : R.string.good));
        show(mFirmware, info == null ? null : info.firmware);
    }

    private static void show(TextView view, String value) {
        ((View) view.getParent()).setVisibility(value == null ? View.GONE : View.VISIBLE);
        view.setText(value);
    }

    /** Adds a row and returns the text on its right side. */
    private TextView row(int title, boolean canFocus, View.OnClickListener click) {
        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(20), dp(9), dp(20), dp(9));
        TextView name = text(title, 18, R.color.text);
        row.addView(name, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        TextView value = text(0, 16, R.color.dim);
        row.addView(value);
        if (canFocus) {
            row.setFocusable(true);
            row.setFocusableInTouchMode(false);    // so the first click of the pointer already counts
            row.setBackgroundResource(R.drawable.row);
            row.setOnClickListener(click);
            int[][] states = {{android.R.attr.state_focused}, {}};
            name.setTextColor(new ColorStateList(states,
                    new int[] {getColor(R.color.focus_text), getColor(R.color.text)}));
            value.setTextColor(new ColorStateList(states,
                    new int[] {getColor(R.color.focus_text), getColor(R.color.dim)}));
            name.setDuplicateParentStateEnabled(true);
            value.setDuplicateParentStateEnabled(true);
        }
        mList.addView(row);
        return value;
    }

    private TextView text(int text, int size, int color) {
        TextView view = new TextView(this);
        if (text != 0) view.setText(text);
        view.setTextSize(size);
        view.setTextColor(getColor(color));
        return view;
    }

    private int dp(int n) {
        return Math.round(n * getResources().getDisplayMetrics().density);
    }

    @Override
    public void onInputDeviceAdded(int id) {
        showInfo();
    }

    @Override
    public void onInputDeviceRemoved(int id) {
        showInfo();
    }

    @Override
    public void onInputDeviceChanged(int id) {}
}
