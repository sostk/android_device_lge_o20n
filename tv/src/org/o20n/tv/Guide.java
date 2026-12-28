package org.o20n.tv;

import android.content.ContentProviderOperation;
import android.content.Context;
import android.content.OperationApplicationException;
import android.database.Cursor;
import android.media.tv.TvContract;
import android.net.Uri;
import android.os.RemoteException;
import android.util.Log;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

/** What is on, now and in the next days: collects it while a channel plays and puts it in Android's list. */
final class Guide extends Thread {
    private static final int WRITE_MS = 5000;
    private static final long KEEP_MS = 86_400_000L;

    private final Context mContext;
    private final Tuner mTuner;
    private final int mTransport, mNetwork;
    /** Events by channel and start. */
    private final Map<Channel, TreeMap<Long, Si.Event>> mEvents = new HashMap<>();
    private final Map<Channel, Boolean> mNew = new HashMap<>();
    private volatile boolean mStop;

    /** Transport and network of the channel that plays: its own tables don't always repeat them right. */
    Guide(Context context, Tuner tuner, int transport, int network) {
        super("tv-guide");
        mContext = context;
        mTuner = tuner;
        mTransport = transport;
        mNetwork = network;
        start();
    }

    void end() {
        mStop = true;
        Player.join(this);
    }

    @Override
    public void run() {
        android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
        Map<String, Channel> channels = new HashMap<>();
        for (Channel c : Channel.all(mContext)) channels.put(c.network + "/" + c.transport + "/" + c.service, c);
        while (!mStop) {
            long began = android.os.SystemClock.elapsedRealtime();
            // tables 40 to 7f of this PID: all are EIT (4e to 6f)
            mTuner.sections(Si.PID_EIT, 0x40, 0xc0, WRITE_MS, () -> mStop, s -> {
                if (s.table < Si.TABLE_EIT_NOW || s.table > 0x6f || s.length < 18) return true;
                boolean here = s.table == 0x4e || s.table >= 0x50 && s.table < 0x60;
                int transport = here ? mTransport : Si.u16(s.data, 8), network = here ? mNetwork : Si.u16(s.data, 10);
                Channel c = channels.get(network + "/" + transport + "/" + s.id);
                if (c != null) for (Si.Event e : Si.eit(s)) add(c, e);
                return true;
            });
            for (Channel c : new ArrayList<>(mNew.keySet())) {
                if (mStop) return;
                write(c);
                mNew.remove(c);
            }
            // no filter left, or the tuner is gone: it came back at once
            if (!mStop && android.os.SystemClock.elapsedRealtime() - began < WRITE_MS / 2) android.os.SystemClock.sleep(500);
        }
    }

    private void add(Channel c, Si.Event e) {
        TreeMap<Long, Si.Event> events = mEvents.computeIfAbsent(c, k -> new TreeMap<>());
        Si.Event old = events.get(e.start);
        if (old != null && old.end == e.end && old.title.equals(e.title) && old.text.equals(e.text) && old.more.length() >= e.more.length()) return;
        // the plan changed: what overlaps is out
        for (Map.Entry<Long, Si.Event> o = events.lowerEntry(e.end); o != null && o.getValue().end > e.start; o = events.lowerEntry(o.getKey())) {
            events.remove(o.getKey());
        }
        events.put(e.start, e);
        mNew.put(c, true);
    }

    private record Old(long id, long start, long end, String title, String text) {}

    private void write(Channel c) {
        Uri mine = TvContract.buildProgramsUriForChannel(c.id);
        List<Old> old = new ArrayList<>();
        String[] columns = {TvContract.Programs._ID, TvContract.Programs.COLUMN_START_TIME_UTC_MILLIS,
                TvContract.Programs.COLUMN_END_TIME_UTC_MILLIS, TvContract.Programs.COLUMN_TITLE, TvContract.Programs.COLUMN_SHORT_DESCRIPTION};
        try (Cursor q = mContext.getContentResolver().query(mine, columns, null, null, null)) {
            while (q != null && q.moveToNext()) old.add(new Old(q.getLong(0), q.getLong(1), q.getLong(2), q.getString(3), q.getString(4)));
        }
        ArrayList<ContentProviderOperation> work = new ArrayList<>();
        long now = System.currentTimeMillis();
        TreeMap<Long, Si.Event> events = new TreeMap<>(mEvents.get(c));
        for (Old o : old) {
            Si.Event same = events.get(o.start / 1000);
            if (same != null && same.end == o.end / 1000 && same.title.equals(o.title) && same.text.equals(o.text)) {
                events.remove(o.start / 1000);
                continue;
            }
            Map.Entry<Long, Si.Event> before = mEvents.get(c).lowerEntry(o.end / 1000);
            boolean replaced = before != null && before.getValue().end > o.start / 1000;
            if (replaced || o.end < now - KEEP_MS) {
                work.add(ContentProviderOperation.newDelete(TvContract.buildProgramUri(o.id)).build());
            }
        }
        for (Si.Event e : events.values()) {
            work.add(ContentProviderOperation.newInsert(TvContract.Programs.CONTENT_URI)
                    .withValue(TvContract.Programs.COLUMN_CHANNEL_ID, c.id)
                    .withValue(TvContract.Programs.COLUMN_START_TIME_UTC_MILLIS, e.start * 1000)
                    .withValue(TvContract.Programs.COLUMN_END_TIME_UTC_MILLIS, e.end * 1000)
                    .withValue(TvContract.Programs.COLUMN_TITLE, e.title)
                    .withValue(TvContract.Programs.COLUMN_SHORT_DESCRIPTION, e.text)
                    .withValue(TvContract.Programs.COLUMN_LONG_DESCRIPTION, e.more.isEmpty() ? null : e.more)
                    .build());
        }
        try {
            for (int i = 0; i < work.size(); i += 100) {
                mContext.getContentResolver().applyBatch(TvContract.AUTHORITY, new ArrayList<>(work.subList(i, Math.min(work.size(), i + 100))));
            }
            if (!work.isEmpty()) Log.i(Tuner.TAG, "guide of " + c.name + ": " + work.size() + " changes");
        } catch (RemoteException | OperationApplicationException e) {
            Log.e(Tuner.TAG, "guide of " + c.name, e);
        }
    }
}
