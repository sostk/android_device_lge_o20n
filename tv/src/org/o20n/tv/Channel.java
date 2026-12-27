package org.o20n.tv;

import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.media.tv.TvContract;
import android.net.Uri;
import android.util.Log;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** A channel as it is kept in Android's own list. */
final class Channel {
    long id = -1;
    long hz;
    int bandwidth = Plan.BANDWIDTH;
    boolean second;    // DVB-T2
    int network, transport, service, pmt, number, type;
    String name = "";

    private String place() {
        return hz + ";" + bandwidth + ";" + (second ? 2 : 1) + ";" + pmt;
    }

    private String key() {
        return network + "/" + transport + "/" + service + "/" + hz;
    }

    private ContentValues values(String input) {
        ContentValues v = new ContentValues();
        v.put(TvContract.Channels.COLUMN_INPUT_ID, input);
        v.put(TvContract.Channels.COLUMN_TYPE, second ? TvContract.Channels.TYPE_DVB_T2 : TvContract.Channels.TYPE_DVB_T);
        v.put(TvContract.Channels.COLUMN_SERVICE_TYPE, type == 2 || type == 10 ? TvContract.Channels.SERVICE_TYPE_AUDIO
                : TvContract.Channels.SERVICE_TYPE_AUDIO_VIDEO);
        v.put(TvContract.Channels.COLUMN_ORIGINAL_NETWORK_ID, network);
        v.put(TvContract.Channels.COLUMN_TRANSPORT_STREAM_ID, transport);
        v.put(TvContract.Channels.COLUMN_SERVICE_ID, service);
        v.put(TvContract.Channels.COLUMN_DISPLAY_NUMBER, "" + number);
        v.put(TvContract.Channels.COLUMN_DISPLAY_NAME, name);
        v.put(TvContract.Channels.COLUMN_INTERNAL_PROVIDER_DATA, place().getBytes(StandardCharsets.UTF_8));
        return v;
    }

    static String input(Context context) {
        return TvContract.buildInputId(new ComponentName(context, AntennaService.class));
    }

    /** All channels of the antenna. */
    static List<Channel> all(Context context) {
        return all(context, TvContract.buildChannelsUriForInput(input(context)));
    }

    /** Not for the whole list: that has the channels of other apps too. */
    static List<Channel> all(Context context, Uri where) {
        List<Channel> out = new ArrayList<>();
        String[] columns = {TvContract.Channels._ID, TvContract.Channels.COLUMN_ORIGINAL_NETWORK_ID,
                TvContract.Channels.COLUMN_TRANSPORT_STREAM_ID, TvContract.Channels.COLUMN_SERVICE_ID,
                TvContract.Channels.COLUMN_DISPLAY_NAME, TvContract.Channels.COLUMN_DISPLAY_NUMBER,
                TvContract.Channels.COLUMN_INTERNAL_PROVIDER_DATA};
        try (Cursor c = context.getContentResolver().query(where, columns, null, null, null)) {
            while (c != null && c.moveToNext()) {
                Channel channel = new Channel();
                channel.id = c.getLong(0);
                channel.network = c.getInt(1);
                channel.transport = c.getInt(2);
                channel.service = c.getInt(3);
                channel.name = c.getString(4);
                byte[] place = c.getBlob(6);
                if (place == null) continue;
                String[] p = new String(place, StandardCharsets.UTF_8).split(";");
                try {
                    channel.number = Integer.parseInt(c.getString(5));
                    channel.hz = Long.parseLong(p[0]);
                    channel.bandwidth = Integer.parseInt(p[1]);
                    channel.second = p[2].equals("2");
                    channel.pmt = Integer.parseInt(p[3]);
                } catch (NumberFormatException | ArrayIndexOutOfBoundsException e) {
                    Log.w(Tuner.TAG, "channel " + channel.id + " is damaged");
                    continue;
                }
                out.add(channel);
            }
        }
        return out;
    }

    /** Puts the result of a search in the list. Channels that are still there keep their place, so favourites stay. */
    static void save(Context context, String input, List<Channel> found) {
        ContentResolver resolver = context.getContentResolver();
        List<Channel> old = all(context, TvContract.buildChannelsUriForInput(input));
        Set<String> kept = new HashSet<>();
        for (Channel c : found) {
            for (Channel o : old) if (o.key().equals(c.key())) c.id = o.id;
            ContentValues v = c.values(input);
            if (c.id >= 0) {
                resolver.update(TvContract.buildChannelUri(c.id), v, null, null);
            } else {
                // only the new ones: the others may be hidden because somebody wants it
                v.put(TvContract.Channels.COLUMN_BROWSABLE, 1);
                c.id = ContentUris.parseId(resolver.insert(TvContract.Channels.CONTENT_URI, v));
            }
            kept.add(c.key());
        }
        for (Channel o : old) if (!kept.contains(o.key())) resolver.delete(TvContract.buildChannelUri(o.id), null, null);
    }

    /** The same channel can come from two towers, and some have no number: every number only once, like on webOS. */
    static void number(List<Channel> found) {
        Set<Integer> used = new HashSet<>();
        int spare = 350;    // where Australian TVs put the ones without a free number
        for (Channel c : found) if (c.number > 0 && !used.add(c.number)) c.number = 0;
        for (Channel c : found) {
            if (c.number > 0) continue;
            while (!used.add(spare)) spare++;
            c.number = spare;
        }
    }
}
