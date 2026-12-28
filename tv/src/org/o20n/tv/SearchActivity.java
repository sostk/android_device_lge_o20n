package org.o20n.tv;

import android.app.Activity;
import android.media.tv.TvInputInfo;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.util.List;

/** The channel search. The Live TV app opens it for a new input, and later from its settings. */
public class SearchActivity extends Activity {
    private TextView mText, mFound;
    private ProgressBar mBar;
    private Button mButton;
    private volatile boolean mStop;
    private Thread mWork;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER_VERTICAL);
        page.setPadding(dp(120), dp(40), dp(120), dp(40));
        page.addView(text(R.string.search, 32, R.color.text));
        mText = text(R.string.cable, 18, R.color.dim);
        page.addView(mText);
        mBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        LinearLayout.LayoutParams wide = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(24));
        wide.topMargin = dp(20);
        page.addView(mBar, wide);
        mFound = text(R.string.none_yet, 18, R.color.text);
        page.addView(mFound);
        mButton = new Button(this);
        LinearLayout.LayoutParams small = new LinearLayout.LayoutParams(dp(220), LinearLayout.LayoutParams.WRAP_CONTENT);
        small.topMargin = dp(30);
        page.addView(mButton, small);
        setContentView(page);
        setResult(RESULT_CANCELED);
        ready();
    }

    private void ready() {
        mBar.setVisibility(View.INVISIBLE);
        mFound.setVisibility(View.INVISIBLE);
        mButton.setText(R.string.start);
        mButton.setOnClickListener(v -> search());
        mButton.requestFocus();
    }

    private void search() {
        mStop = false;
        // only while it searches: this page stands still
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        mBar.setProgress(0);
        mBar.setVisibility(View.VISIBLE);
        mFound.setText(R.string.none_yet);
        mFound.setVisibility(View.VISIBLE);
        mButton.setText(R.string.stop);
        mButton.setOnClickListener(v -> {
            mStop = true;
            mButton.setEnabled(false);
        });
        mWork = new Thread(this::work, "tv-search");
        mWork.start();
    }

    private void work() {
        Tuner tuner = Tuner.get(this, () -> mStop = true);
        List<Channel> found = List.of();
        if (tuner != null) {
            try {
                found = new Search(tuner, () -> mStop).run((step, steps, place, n) -> runOnUiThread(() -> {
                    mBar.setMax(steps);
                    mBar.setProgress(step);
                    mText.setText(getString(R.string.at, place.name, place.hz / 1e6));
                    mFound.setText(getResources().getQuantityString(R.plurals.found, n, n));
                }));
                // stopped or nothing there: the old list stays
                if (!mStop && !found.isEmpty()) Channel.save(this, input(), found);
            } catch (RuntimeException e) {
                Log.e(Tuner.TAG, "search", e);
                found = List.of();
            } finally {
                tuner.close();
            }
        }
        for (Channel c : found) Log.i(Tuner.TAG, c.number + " " + c.name + ", " + c.hz + " Hz, service " + c.service);
        int n = found.size();
        boolean stopped = mStop;
        runOnUiThread(() -> done(tuner != null, stopped, n));
    }

    private String input() {
        String given = getIntent().getStringExtra(TvInputInfo.EXTRA_INPUT_ID);
        return given != null ? given : Channel.input(this);
    }

    private void done(boolean tuner, boolean stopped, int n) {
        if (isDestroyed()) return;
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        mButton.setEnabled(true);
        if (tuner && !stopped && n > 0) {
            setResult(RESULT_OK);
            mText.setText(R.string.done);
            mFound.setText(getResources().getQuantityString(R.plurals.found, n, n));
            mButton.setText(R.string.watch);
            mButton.setOnClickListener(v -> finish());
        } else {
            ready();
            mText.setText(!tuner ? R.string.no_tuner : stopped ? R.string.stopped : R.string.nothing);
            mButton.setText(R.string.again);
        }
        mButton.requestFocus();
    }

    @Override
    protected void onStop() {
        super.onStop();
        mStop = true;
    }

    private TextView text(int text, int size, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(getColor(color));
        view.setPadding(0, dp(10), 0, 0);
        return view;
    }

    private int dp(int n) {
        return Math.round(n * getResources().getDisplayMetrics().density);
    }
}
