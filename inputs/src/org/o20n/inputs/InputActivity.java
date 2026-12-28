package org.o20n.inputs;

import android.app.Activity;
import android.content.Intent;
import android.hardware.hdmi.HdmiControlManager;
import android.hardware.hdmi.HdmiDeviceInfo;
import android.hardware.hdmi.HdmiTvClient;
import android.media.tv.TvContract;
import android.media.tv.TvInputInfo;
import android.media.tv.TvInputManager;
import android.media.tv.TvView;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/** The picture of an HDMI input, and over it the list to choose one. */
public class InputActivity extends Activity {
    static final String EXTRA_LIST = "list";
    private static final String KEY_LAST = "last";
    private static final int ARC_PORT = 2;
    private static final int LIST_MS = 20_000;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final List<TextView> mStates = new ArrayList<>();
    private final TvInputManager.TvInputCallback mChanges = new TvInputManager.TvInputCallback() {
        @Override
        public void onInputStateChanged(String id, int state) {
            showStates();
        }

        @Override
        public void onInputAdded(String id) {
            makeList();
        }
    };
    private TvInputManager mManager;
    private HdmiTvClient mCec;
    private TvView mPicture;
    private Sound mSound;
    private LinearLayout mList;
    private TextView mMessage;
    private List<TvInputInfo> mInputs = new ArrayList<>();
    /** What is on the screen, 0: nothing. */
    private int mPort;
    private boolean mFailed;
    /** A list that stands still is bad for an OLED panel. */
    private final Runnable mCloseList = () -> {
        if (mList.getVisibility() == View.VISIBLE && hasPicture()) toggleList();
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        mManager = getSystemService(TvInputManager.class);
        HdmiControlManager hdmi = getSystemService(HdmiControlManager.class);
        mCec = hdmi == null ? null : hdmi.getTvClient();
        mSound = new Sound(this);

        FrameLayout page = new FrameLayout(this);
        mPicture = new TvView(this);
        mPicture.setFocusable(false);
        mPicture.setCallback(new TvView.TvInputCallback() {
            @Override
            public void onConnectionFailed(String id) {
                mFailed = true;
                showStates();
            }

            @Override
            public void onDisconnected(String id) {
                mFailed = true;
                showStates();
            }

            @Override
            public void onVideoAvailable(String id) {
                mFailed = false;
                showStates();
            }
        });
        page.addView(mPicture);
        mMessage = text("", 24, R.color.text);
        mMessage.setGravity(Gravity.CENTER);
        page.addView(mMessage);
        mList = new LinearLayout(this);
        mList.setOrientation(LinearLayout.VERTICAL);
        mList.setBackgroundResource(R.color.back);
        mList.setPadding(dp(16), dp(28), dp(16), dp(20));
        page.addView(mList, new FrameLayout.LayoutParams(dp(400), FrameLayout.LayoutParams.MATCH_PARENT, Gravity.END));
        page.setOnClickListener(v -> toggleList());
        page.setFocusable(false);
        setContentView(page);
        makeList();
        if (state != null) mPort = state.getInt(KEY_LAST);
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putInt(KEY_LAST, mPort);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        // INPUT again: down the list, like on webOS
        if (!intent.getBooleanExtra(EXTRA_LIST, false)) return;
        if (mList.getVisibility() != View.VISIBLE) toggleList();
        else next();
    }

    @Override
    protected void onStart() {
        super.onStart();
        mManager.registerCallback(mChanges, mHandler);
        makeList();
        if (mPort != 0) open(mPort);
    }

    @Override
    protected void onStop() {
        mManager.unregisterCallback(mChanges);
        mHandler.removeCallbacks(mCloseList);
        mPicture.reset();
        mSound.stop();
        super.onStop();
    }

    private void open(int port) {
        TvInputInfo input = input(port);
        if (input == null) return;
        mPort = port;
        mFailed = false;
        // wakes the device up and tells it that it is on the screen
        if (mCec != null) mCec.portSelect(port, result -> { });
        mPicture.tune(input.getId(), TvContract.buildChannelUriForPassthroughInput(input.getId()));
        mSound.start(port);
        showStates();
    }

    private void choose(int port) {
        if (port != mPort) open(port);
        toggleList();
    }

    private void toggleList() {
        boolean show = mList.getVisibility() != View.VISIBLE;
        mList.setVisibility(show ? View.VISIBLE : View.GONE);
        if (show) focus();
        waitForList();
    }

    private void waitForList() {
        mHandler.removeCallbacks(mCloseList);
        mHandler.postDelayed(mCloseList, LIST_MS);
    }

    @Override
    public void onUserInteraction() {
        super.onUserInteraction();
        waitForList();
    }

    private boolean hasPicture() {
        TvInputInfo now = mPort == 0 ? null : input(mPort);
        return now != null && !mFailed && connected(now);
    }

    private void focus() {
        for (int i = 0; i < mInputs.size(); i++) {
            if (port(mInputs.get(i)) == Math.max(1, mPort)) mList.getChildAt(i + 1).requestFocus();
        }
    }

    private void next() {
        View now = mList.getFocusedChild();
        int i = now == null ? 0 : mList.indexOfChild(now);
        if (mList.getChildCount() > 1) mList.getChildAt(i + 1 < mList.getChildCount() ? i + 1 : 1).requestFocus();
    }

    private TvInputInfo input(int port) {
        for (TvInputInfo i : mInputs) if (port(i) == port) return i;
        return null;
    }

    /** The label has it, and there is no other way to ask for it without Android's hidden calls. */
    private static int port(TvInputInfo i) {
        String id = i.getId();
        return Integer.parseInt(id.substring(id.lastIndexOf("/HW") + 3));
    }

    private void makeList() {
        List<TvInputInfo> inputs = new ArrayList<>();
        for (TvInputInfo i : mManager.getTvInputList()) {
            if (getPackageName().equals(i.getServiceInfo().packageName) && i.getId().contains("/HW")) inputs.add(i);
        }
        inputs.sort(Comparator.comparingInt(InputActivity::port));
        if (inputs.size() == mInputs.size() && mList.getChildCount() > 0) {
            showStates();
            return;
        }
        mInputs = inputs;
        mList.removeAllViews();
        mStates.clear();
        TextView title = text(getString(R.string.title), 28, R.color.text);
        title.setPadding(dp(20), 0, 0, dp(14));
        mList.addView(title);
        for (TvInputInfo i : inputs) {
            int port = port(i);
            LinearLayout row = new LinearLayout(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(20), dp(9), dp(20), dp(9));
            TextView name = text(i.loadLabel(this).toString(), 16, R.color.text);
            row.addView(name, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
            TextView value = text("", 15, R.color.dim);
            row.addView(value);
            row.setFocusable(true);
            row.setFocusableInTouchMode(false);    // so the first click of the pointer already counts
            row.setBackgroundResource(R.drawable.row);
            row.setOnClickListener(v -> choose(port));
            row.setOnFocusChangeListener((v, focused) -> {
                name.setTextColor(getColor(focused ? R.color.focus_text : R.color.text));
                value.setTextColor(getColor(focused ? R.color.focus_text : R.color.dim));
            });
            mList.addView(row);
            mStates.add(value);
        }
        showStates();
        focus();
    }

    /** Android calls a port without a signal "connected, asleep", because other TVs can't tell. This one can. */
    private boolean connected(TvInputInfo i) {
        return mManager.getInputState(i.getId()) == TvInputManager.INPUT_STATE_CONNECTED;
    }

    private void showStates() {
        List<HdmiDeviceInfo> devices = mCec == null ? List.of() : mCec.getDeviceList();
        for (int n = 0; n < mInputs.size(); n++) {
            TvInputInfo i = mInputs.get(n);
            int port = port(i);
            String what = getString(!connected(i) ? R.string.not_connected : R.string.connected);
            if (!connected(i) && port == ARC_PORT) what = getString(R.string.soundbar);
            if (connected(i) && devices != null) {
                for (HdmiDeviceInfo d : devices) {
                    // the one right behind the port: 1.0.0.0
                    if (d.getPhysicalAddress() == port << 12 && !d.getDisplayName().isEmpty()) what = d.getDisplayName();
                }
            }
            mStates.get(n).setText(what);
        }
        TvInputInfo now = mPort == 0 ? null : input(mPort);
        String message = now == null ? "" : mFailed ? getString(R.string.failed, mPort)
                : connected(now) ? "" : getString(R.string.unplugged, mPort);
        mMessage.setText(message);
        // without a picture there is only text, which stands still: then the screen may go off
        if (hasPicture()) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    /** While the list is closed, the remote controls the device. */
    private boolean toDevice(int code, boolean down) {
        if (mList.getVisibility() == View.VISIBLE || mPort == 0 || mCec == null || !hasDevice()) return false;
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT,
                    KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER,
                    KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_MENU, KeyEvent.KEYCODE_INFO, KeyEvent.KEYCODE_GUIDE,
                    KeyEvent.KEYCODE_MEDIA_PLAY, KeyEvent.KEYCODE_MEDIA_PAUSE, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE,
                    KeyEvent.KEYCODE_MEDIA_STOP, KeyEvent.KEYCODE_MEDIA_REWIND, KeyEvent.KEYCODE_MEDIA_FAST_FORWARD,
                    KeyEvent.KEYCODE_MEDIA_NEXT, KeyEvent.KEYCODE_MEDIA_PREVIOUS,
                    KeyEvent.KEYCODE_CHANNEL_UP, KeyEvent.KEYCODE_CHANNEL_DOWN -> {
                mCec.sendKeyEvent(code, down);
                return true;
            }
            default -> {
                return code >= KeyEvent.KEYCODE_0 && code <= KeyEvent.KEYCODE_9 && send(code, down);
            }
        }
    }

    private boolean send(int code, boolean down) {
        mCec.sendKeyEvent(code, down);
        return true;
    }

    private boolean hasDevice() {
        List<HdmiDeviceInfo> devices = mCec.getDeviceList();
        if (devices == null) return false;
        for (HdmiDeviceInfo d : devices) if (d.getPhysicalAddress() >> 12 == mPort) return true;
        return false;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int code = event.getKeyCode();
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
        if (toDevice(code, down)) return true;
        boolean open = mList.getVisibility() == View.VISIBLE;
        // no device that listens: OK opens the list. BACK closes it, or this app when there is no picture
        if (!open && (code == KeyEvent.KEYCODE_DPAD_CENTER || code == KeyEvent.KEYCODE_ENTER)
                || open && code == KeyEvent.KEYCODE_BACK && mPort != 0) {
            if (!down) toggleList();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private TextView text(String text, int size, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(getColor(color));
        return view;
    }

    private int dp(int n) {
        return Math.round(n * getResources().getDisplayMetrics().density);
    }
}
