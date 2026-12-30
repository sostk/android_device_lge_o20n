package org.o20n.tuning;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.HashSet;
import java.util.Set;
import java.util.function.IntConsumer;

/** A page with one row for each setting, on the right side so the video stays visible. */
abstract class RowsActivity extends Activity {
    private static final Set<RowsActivity> sOpen = new HashSet<>();
    private static final int LOOK_MS = 1000;
    private LinearLayout mList;

    /** False if no page was in front. All on the main thread. */
    static boolean closeAll() {
        boolean inFront = false;
        for (RowsActivity page : sOpen) {
            inFront |= page.mInFront;
            page.finish();
        }
        return inFront;
    }

    /** Another input or none: the pages show its settings. */
    static void inputChanged() {
        for (RowsActivity page : sOpen) if (page.mInFront) page.refresh();
    }

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mLook = this::look;
    private Picture.Range mRange = Picture.Range.NORMAL;
    private boolean mInFront;
    private int mTitle;
    private TextView mTop;

    /** Every HDMI input has its own settings on this page: its title says which one it is. */
    boolean ofInput() {
        return false;
    }

    boolean ofRange() {
        return false;
    }

    /** The kind of picture that this page shows the settings of. */
    Picture.Range range() {
        return mRange;
    }

    private void refresh() {
        mRange = Picture.range();
        String title = getString(mTitle);
        if (ofInput() && Input.port() != 0) title = getString(R.string.of_input, title, Input.port());
        if (ofRange() && mRange.title != 0) title += ", " + getString(mRange.title);
        mTop.setText(title);
        show();
    }

    /** Android has no message for a property of another process. */
    private void look() {
        if (Picture.range() != mRange) refresh();
        mHandler.postDelayed(mLook, LOOK_MS);
    }

    @Override
    protected void onResume() {
        super.onResume();
        mInFront = true;
        refresh();    // another page could have changed something
        if (ofInput()) mHandler.postDelayed(mLook, LOOK_MS);
    }

    @Override
    protected void onPause() {
        mInFront = false;
        mHandler.removeCallbacks(mLook);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        sOpen.remove(this);
        super.onDestroy();
    }

    abstract void addRows();

    abstract void show();

    void start(Bundle state, int title, int hint) {
        super.onCreate(state);
        sOpen.add(this);
        mList = new LinearLayout(this);
        mList.setOrientation(LinearLayout.VERTICAL);
        mList.setPadding(dp(16), dp(28), dp(16), dp(20));
        mTitle = title;
        mTop = text(title, 28, R.color.text);
        mTop.setPadding(dp(20), 0, 0, dp(6));
        mList.addView(mTop);
        TextView below = text(hint, 14, R.color.dim);
        below.setPadding(dp(20), 0, 0, dp(14));
        mList.addView(below);
        addRows();
        ScrollView scroll = new ScrollView(this);
        scroll.addView(mList);
        scroll.setBackgroundResource(R.color.back);
        FrameLayout page = new FrameLayout(this);
        page.setOnClickListener(v -> finish());    // the pointer beside the panel
        page.setFocusable(false);
        page.addView(scroll, new FrameLayout.LayoutParams(dp(400), FrameLayout.LayoutParams.MATCH_PARENT, Gravity.END));
        setContentView(page);
        mList.getChildAt(2).requestFocus();
    }

    void check(boolean ok) {
        if (!ok) Toast.makeText(this, R.string.failed, Toast.LENGTH_SHORT).show();
        show();
    }

    static String arrows(String text) {
        return "\u2039  " + text + "  \u203a";
    }

    /** Adds a row and returns the text on its right side. side: -1 for left, 1 for right, held down it goes on. */
    TextView row(int title, IntConsumer side, Runnable click) {
        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(20), dp(7), dp(20), dp(7));
        TextView name = text(title, 16, R.color.text);
        row.addView(name, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        TextView value = text(0, 15, R.color.dim);
        row.addView(value);
        row.setFocusable(true);
        row.setFocusableInTouchMode(false);    // so the first click of the pointer already counts
        row.setBackgroundResource(R.drawable.row);
        if (click != null) row.setOnClickListener(v -> click.run());
        if (side != null) {
            row.setOnKeyListener((v, code, event) -> {
                if (code != KeyEvent.KEYCODE_DPAD_LEFT && code != KeyEvent.KEYCODE_DPAD_RIGHT) return false;
                if (event.getAction() == KeyEvent.ACTION_DOWN) side.accept(code == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1);
                return true;
            });
        }
        row.setOnFocusChangeListener((v, focused) -> {
            name.setTextColor(getColor(focused ? R.color.focus_text : R.color.text));
            value.setTextColor(getColor(focused ? R.color.focus_text : R.color.dim));
        });
        mList.addView(row);
        return value;
    }

    void heading(int title) {
        TextView view = text(title, 13, R.color.dim);
        view.setPadding(dp(20), dp(10), dp(20), dp(2));
        mList.addView(view);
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
}
