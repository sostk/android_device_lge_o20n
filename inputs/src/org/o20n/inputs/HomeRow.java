package org.o20n.inputs;

import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.hardware.hdmi.HdmiControlManager;
import android.hardware.hdmi.HdmiDeviceInfo;
import android.hardware.hdmi.HdmiTvClient;
import android.media.tv.TvContract;
import android.media.tv.TvInputInfo;
import android.media.tv.TvInputManager;
import android.net.Uri;
import android.os.SystemProperties;
import android.util.Log;

import java.io.IOException;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/** The row "Inputs" on the home screen: a card for each HDMI input, with the name of what is plugged in. */
final class HomeRow {
    private static final String TAG = "HdmiInputs";
    private static final String KEY = "inputs";    // overlay/packages/apps/LineageCustomizer puts it first
    private static final String COLUMN_KEY = "system_channel_key";    // Android has it, but not for apps
    private static final int ARC_PORT = 2;
    private static final int[] CARDS = {R.drawable.card1, R.drawable.card2, R.drawable.card3, R.drawable.card4};

    private final Context mContext;

    HomeRow(Context context) {
        mContext = context;
    }

    /** Our inputs, HDMI 1 first. */
    static List<TvInputInfo> inputs(Context context) {
        List<TvInputInfo> inputs = new ArrayList<>();
        for (TvInputInfo i : context.getSystemService(TvInputManager.class).getTvInputList()) {
            if (context.getPackageName().equals(i.getServiceInfo().packageName) && i.getId().contains("/HW")) inputs.add(i);
        }
        inputs.sort(Comparator.comparingInt(HomeRow::port));
        return inputs;
    }

    /** The label has it, and there is no other way to ask for it without Android's hidden calls. */
    static int port(TvInputInfo i) {
        String id = i.getId();
        return Integer.parseInt(id.substring(id.lastIndexOf("/HW") + 3));
    }

    /** Android calls a port without a signal "connected, asleep", because other TVs can't tell. This one can. */
    static boolean connected(Context context, TvInputInfo i) {
        return context.getSystemService(TvInputManager.class).getInputState(i.getId()) == TvInputManager.INPUT_STATE_CONNECTED;
    }

    /** "PlayStation 5", "Connected", "Nothing connected". */
    static String state(Context context, TvInputInfo i) {
        int port = port(i);
        if (!connected(context, i)) return context.getString(port == ARC_PORT ? R.string.soundbar : R.string.not_connected);
        HdmiControlManager hdmi = context.getSystemService(HdmiControlManager.class);
        HdmiTvClient cec = hdmi == null ? null : hdmi.getTvClient();
        List<HdmiDeviceInfo> devices = cec == null ? null : cec.getDeviceList();
        if (devices != null) {
            for (HdmiDeviceInfo d : devices) {
                // the one right behind the port: 1.0.0.0
                if (d.getPhysicalAddress() == port << 12 && !d.getDisplayName().isEmpty()) return d.getDisplayName();
            }
        }
        // without CEC: what the picture signal says, from hdmi/service.cpp
        String name = SystemProperties.get("vendor.o20n.hdmi_name." + port);
        return name.isEmpty() ? context.getString(R.string.connected) : name;
    }

    /** Not on the main thread. Writes only what is new. One at a time: several inputs change together at the start, and each would make a row. */
    void update() {
        synchronized (HomeRow.class) {
            write();
        }
    }

    private void write() {
        try {
            long row = row();
            ContentResolver resolver = mContext.getContentResolver();
            Uri programs = TvContract.buildPreviewProgramsUriForChannel(row);
            for (TvInputInfo i : inputs(mContext)) {
                int port = port(i);
                if (port < 1 || port > CARDS.length) continue;
                String title = mContext.getString(R.string.hdmi, port);
                String state = state(mContext, i);
                long id = -1;
                boolean same = false;
                try (Cursor c = resolver.query(programs, new String[] {TvContract.PreviewPrograms._ID,
                        TvContract.PreviewPrograms.COLUMN_INTERNAL_PROVIDER_ID, TvContract.PreviewPrograms.COLUMN_SHORT_DESCRIPTION},
                        null, null, null)) {
                    while (c != null && c.moveToNext()) {
                        if (!String.valueOf(port).equals(c.getString(1))) continue;
                        id = c.getLong(0);
                        same = state.equals(c.getString(2));
                    }
                }
                if (same) continue;
                ContentValues v = new ContentValues();
                v.put(TvContract.PreviewPrograms.COLUMN_TITLE, title);
                v.put(TvContract.PreviewPrograms.COLUMN_SHORT_DESCRIPTION, state);
                if (id >= 0) {
                    resolver.update(TvContract.buildPreviewProgramUri(id), v, null, null);
                    continue;
                }
                v.put(TvContract.PreviewPrograms.COLUMN_CHANNEL_ID, row);
                v.put(TvContract.PreviewPrograms.COLUMN_INTERNAL_PROVIDER_ID, String.valueOf(port));
                v.put(TvContract.PreviewPrograms.COLUMN_TYPE, TvContract.PreviewPrograms.TYPE_CLIP);
                v.put(TvContract.PreviewPrograms.COLUMN_WEIGHT, 10 - port);    // the heaviest is the first
                v.put(TvContract.PreviewPrograms.COLUMN_POSTER_ART_ASPECT_RATIO, TvContract.PreviewPrograms.ASPECT_RATIO_16_9);
                v.put(TvContract.PreviewPrograms.COLUMN_POSTER_ART_URI, new Uri.Builder()
                        .scheme(ContentResolver.SCHEME_ANDROID_RESOURCE).authority(mContext.getPackageName())
                        .path(String.valueOf(CARDS[port - 1])).build().toString());
                v.put(TvContract.PreviewPrograms.COLUMN_INTENT_URI, new Intent(mContext, InputActivity.class)
                        .putExtra(InputActivity.EXTRA_PORT, port).toUri(Intent.URI_INTENT_SCHEME));
                resolver.insert(TvContract.PreviewPrograms.CONTENT_URI, v);
            }
        } catch (RuntimeException | IOException e) {
            Log.w(TAG, "no row on the home screen: " + e);    // it tries again with the next change
        }
    }

    /** The row's number, made when it isn't there. Hidden by the user it is still there. */
    private long row() throws IOException {
        ContentResolver resolver = mContext.getContentResolver();
        long first = -1;
        List<Long> extra = new ArrayList<>();
        try (Cursor c = resolver.query(TvContract.Channels.CONTENT_URI,
                new String[] {TvContract.Channels._ID, COLUMN_KEY, TvContract.Channels.COLUMN_PACKAGE_NAME}, null, null, null)) {
            while (c != null && c.moveToNext()) {
                if (!KEY.equals(c.getString(1)) || !mContext.getPackageName().equals(c.getString(2))) continue;
                if (first < 0) first = c.getLong(0);
                else extra.add(c.getLong(0));
            }
        }
        // build 19 and older could make more than one
        for (long id : extra) resolver.delete(TvContract.buildChannelUri(id), null, null);
        if (first >= 0) return first;
        ContentValues v = new ContentValues();
        v.put(TvContract.Channels.COLUMN_TYPE, TvContract.Channels.TYPE_PREVIEW);
        v.put(COLUMN_KEY, KEY);
        v.put(TvContract.Channels.COLUMN_DISPLAY_NAME, mContext.getString(R.string.app));
        v.put(TvContract.Channels.COLUMN_BROWSABLE, 1);    // shown, until the user hides it
        v.put(TvContract.Channels.COLUMN_APP_LINK_INTENT_URI, new Intent(mContext, InputActivity.class)
                .putExtra(InputActivity.EXTRA_LIST, true).toUri(Intent.URI_INTENT_SCHEME));
        Uri row = resolver.insert(TvContract.Channels.CONTENT_URI, v);
        if (row == null) throw new IOException("the TV provider didn't take it");
        Bitmap logo = Bitmap.createBitmap(80, 80, Bitmap.Config.ARGB_8888);
        Drawable icon = mContext.getDrawable(R.drawable.input);
        icon.setBounds(0, 0, 80, 80);
        icon.draw(new Canvas(logo));
        try (OutputStream out = resolver.openOutputStream(TvContract.buildChannelLogoUri(row))) {
            logo.compress(Bitmap.CompressFormat.PNG, 100, out);
        }
        return ContentUris.parseId(row);
    }
}
