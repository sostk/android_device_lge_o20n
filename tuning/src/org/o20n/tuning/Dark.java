package org.o20n.tuning;

import android.app.ActivityManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.WindowManager;

import java.util.List;

/**
 * webOS's "Screen Off": the sound goes on. A black window over everything, a black point of an OLED gives no light. Android's own way
 * to switch the screen off would stop the app that plays. Any button ends it, but not the volume. Everything on the main thread.
 */
final class Dark extends View {
    private static final String TAG = "Dark";
    private static final int LOOK_MS = 500;

    private static Context sContext;
    private static Dark sView;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mLook = this::look;
    private String mTop;
    private boolean mPressed;

    private Dark(Context context) {
        super(context);
        setBackgroundColor(Color.BLACK);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setDefaultFocusHighlightEnabled(false);
        setPointerIcon(PointerIcon.getSystemIcon(context, PointerIcon.TYPE_NULL));
    }

    /** From the program that always runs. */
    static void start(Context context) {
        sContext = context;
        BroadcastReceiver end = new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                remove();
            }
        };
        // the power button, and the home button while the home screen is open already
        context.registerReceiver(end, new IntentFilter(Intent.ACTION_SCREEN_OFF), Context.RECEIVER_NOT_EXPORTED);
        context.registerReceiver(end, new IntentFilter(Intent.ACTION_CLOSE_SYSTEM_DIALOGS), Context.RECEIVER_EXPORTED);
    }

    static boolean isOn() {
        return sView != null;
    }

    static void show() {
        if (sView != null) return;
        Dark view = new Dark(sContext);
        WindowManager.LayoutParams at = new WindowManager.LayoutParams(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS
                        | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON,    // else the screen saver comes
                PixelFormat.OPAQUE);
        at.setTitle("Screen off");
        try {
            sContext.getSystemService(WindowManager.class).addView(view, at);
        } catch (RuntimeException e) {    // this app also does the volume, it must not end for this
            Log.w(TAG, "no black screen", e);
            return;
        }
        sView = view;
        view.requestFocus();
        view.mHandler.postDelayed(view.mLook, 2 * LOOK_MS);    // the settings are closed by then
    }

    static void remove() {
        if (sView == null) return;
        Dark view = sView;
        sView = null;
        view.mHandler.removeCallbacks(view.mLook);
        sContext.getSystemService(WindowManager.class).removeViewImmediate(view);
    }

    /** Buttons that open something don't come here. */
    private void look() {
        List<ActivityManager.RunningTaskInfo> tasks = sContext.getSystemService(ActivityManager.class).getRunningTasks(1);
        String top = tasks.isEmpty() || tasks.get(0).topActivity == null ? "" : tasks.get(0).topActivity.flattenToString();
        if (mTop != null && !mTop.equals(top)) {
            remove();
            return;
        }
        mTop = top;
        mHandler.postDelayed(mLook, LOOK_MS);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_VOLUME_UP:
            case KeyEvent.KEYCODE_VOLUME_DOWN:
            case KeyEvent.KEYCODE_VOLUME_MUTE:
                return false;
        }
        // the app below must not get the second half of it
        if (event.getAction() == KeyEvent.ACTION_DOWN) mPressed = true;
        else if (event.getAction() == KeyEvent.ACTION_UP && mPressed) remove();
        return true;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_UP) remove();
        return true;
    }

    /** Moving the pointer doesn't count, the wheel does. */
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_CLASS_POINTER) && event.getActionMasked() == MotionEvent.ACTION_SCROLL) remove();
        return super.dispatchGenericMotionEvent(event);
    }
}
