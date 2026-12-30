package org.o20n.tuning;

import android.content.Context;
import android.graphics.PixelFormat;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.os.SystemProperties;
import android.util.Log;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/** As in webOS: when an HDR picture starts, in an app or on an HDMI input, a corner of the screen says for a moment which kind it is. */
final class Badge {
    private static final String TAG = "Tuning";
    private static final int LOOK_MS = 500;    // Android has no message for it, and reading it costs nothing
    private static final int SHOW_MS = 4_000;
    private static final int FADE_MS = 300;
    /** Skipping in a film or a new resolution takes the picture away for a moment, that is no new one. */
    private static final int SAME_MS = 10_000;

    private final Context mContext;
    private final WindowManager mWindows;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mFade = this::fade;
    private LinearLayout mView;
    private int mKind;
    private int mShown;
    private long mGone;

    private Badge(Context context) {
        mContext = context;
        mWindows = context.getSystemService(WindowManager.class);
    }

    static void start(Context context) {
        new Badge(context).look();
    }

    private void look() {
        int kind = SystemProperties.getInt("vendor.o20n.picture_kind", 0);
        if (kind != mKind) {
            mKind = kind;
            long now = SystemClock.elapsedRealtime();
            if (kind == 0) {
                mGone = now;
                remove();
            } else if (kind != mShown || now - mGone > SAME_MS) {
                mShown = kind;
                show(kind);
            }
        }
        mHandler.postDelayed(this::look, LOOK_MS);
    }

    /** The kinds of hwcomposer/PictureTables.h. */
    private void show(int kind) {
        remove();
        if (Dark.isOn()) return;
        Picture.Range range = kind == 3 ? Picture.Range.DOLBY : Picture.Range.HDR;
        LinearLayout view = new LinearLayout(mContext);
        view.setGravity(Gravity.CENTER_VERTICAL);
        view.setBackgroundResource(R.drawable.badge);
        view.setPadding(dp(16), dp(12), dp(20), dp(12));
        ImageView icon = new ImageView(mContext);
        icon.setImageResource(kind == 3 ? R.drawable.badge_dolby : R.drawable.badge_hdr);
        LinearLayout.LayoutParams left = new LinearLayout.LayoutParams(dp(36), dp(36));
        left.rightMargin = dp(14);
        view.addView(icon, left);
        LinearLayout lines = new LinearLayout(mContext);
        lines.setOrientation(LinearLayout.VERTICAL);
        view.addView(lines);
        TextView name = text(mContext.getString(kind == 3 ? R.string.dolby_vision : kind == 2 ? R.string.hlg : R.string.hdr), 20, R.color.text);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        lines.addView(name);
        String mode = mContext.getResources().getStringArray(R.array.picture_modes)[Picture.mode(mContext, range).ordinal()];
        lines.addView(text(mode, 14, R.color.dim));

        WindowManager.LayoutParams at = new WindowManager.LayoutParams(WindowManager.LayoutParams.WRAP_CONTENT, WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE, PixelFormat.TRANSLUCENT);
        at.gravity = Gravity.TOP | Gravity.RIGHT;
        at.x = dp(32);
        at.y = dp(28);
        at.setTitle("HDR badge");
        try {
            mWindows.addView(view, at);
        } catch (RuntimeException e) {    // this app also does the volume, it must not end for a badge
            Log.w(TAG, "no badge", e);
            return;
        }
        mView = view;
        view.setAlpha(0);
        view.animate().alpha(1).setDuration(FADE_MS);
        mHandler.postDelayed(mFade, SHOW_MS);
    }

    private void fade() {
        if (mView != null) mView.animate().alpha(0).setDuration(FADE_MS).withEndAction(this::remove);
    }

    private void remove() {
        mHandler.removeCallbacks(mFade);
        if (mView == null) return;
        LinearLayout view = mView;
        mView = null;
        view.animate().cancel();
        mWindows.removeViewImmediate(view);
    }

    private TextView text(String text, int size, int color) {
        TextView view = new TextView(mContext);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(mContext.getColor(color));
        return view;
    }

    private int dp(int n) {
        return Math.round(n * mContext.getResources().getDisplayMetrics().density);
    }
}
