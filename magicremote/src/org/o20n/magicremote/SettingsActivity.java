package org.o20n.magicremote;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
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

import java.util.ArrayList;
import java.util.EnumMap;
import java.util.List;
import java.util.Map;

/**
 * One row for each setting: OK or a click takes the next choice, left and right go through them. The app buttons have a
 * list to choose from.
 */
public class SettingsActivity extends Activity implements InputManager.InputDeviceListener {
    /** The name of an AppButton whose app isn't installed. */
    static final String EXTRA_BUTTON = "button";
    private static final int REFRESH_MS = 2000;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final EnumMap<Remote.Setting, TextView> mChoices = new EnumMap<>(Remote.Setting.class);
    private final EnumMap<AppButton, TextView> mApps = new EnumMap<>(AppButton.class);
    private AlertDialog mDialog;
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
        Remote.startWithTv(this);    // settings from an older version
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
        for (AppButton b : AppButton.values()) {
            TextView app = row(R.string.app_button, true, v -> chooseApp(b, R.string.app_button));
            ((TextView) ((LinearLayout) app.getParent()).getChildAt(0)).setText(getString(R.string.app_button, b.label));
            mApps.put(b, app);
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
        if (state == null) askForButton(getIntent());
    }

    @Override
    protected void onStart() {
        super.onStart();
        getSystemService(InputManager.class).registerInputDeviceListener(this, mHandler);
        showChoices();    // an app could be new or gone
        mRefresh.run();
    }

    @Override
    protected void onDestroy() {
        if (mDialog != null) mDialog.dismiss();
        super.onDestroy();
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
        mApps.forEach((b, view) -> view.setText(appName(b)));
    }

    /** From ButtonReceiver: its app isn't installed. */
    private void askForButton(Intent intent) {
        String name = intent.getStringExtra(EXTRA_BUTTON);
        for (AppButton b : AppButton.values()) {
            if (!b.name().equals(name)) continue;
            ((View) mApps.get(b).getParent()).requestFocus();
            chooseApp(b, R.string.no_app);
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        askForButton(intent);
    }

    private void chooseApp(AppButton button, int title) {
        Map<String, String> apps = AppButton.apps(this);
        List<String> names = new ArrayList<>(apps.keySet());
        List<String> packages = new ArrayList<>(apps.values());
        names.add(0, getString(R.string.app_usual));
        packages.add(0, null);
        if (mDialog != null) mDialog.dismiss();
        mDialog = new AlertDialog.Builder(this)
                .setTitle(getString(title, button.label))
                .setSingleChoiceItems(names.toArray(new String[0]), packages.indexOf(button.chosen(this)),
                        (dialog, which) -> {
                            button.choose(this, packages.get(which));
                            showChoices();
                            dialog.dismiss();
                        })
                .show();
    }

    private String appName(AppButton button) {
        Intent intent = button.intent(this);
        if (intent == null) return getString(R.string.app_missing);
        PackageManager pm = getPackageManager();
        try {
            return pm.getApplicationInfo(intent.getComponent().getPackageName(), 0).loadLabel(pm).toString();
        } catch (PackageManager.NameNotFoundException e) {
            return getString(R.string.app_missing);
        }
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
            row.setOnFocusChangeListener((v, focused) -> {
                name.setTextColor(getColor(focused ? R.color.focus_text : R.color.text));
                value.setTextColor(getColor(focused ? R.color.focus_text : R.color.dim));
            });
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
