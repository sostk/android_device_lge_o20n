package org.o20n.tv;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Subtitles sent as small pictures (EN 300 743). */
final class DvbSub {
    interface Out {
        /** The pictures that are shown from now on, for at most "seconds". None: nothing is shown any more. */
        void page(long pts, int seconds, int width, int height, List<Picture> pictures);
    }

    /** At x, y on a screen of the page's size. ARGB. */
    record Picture(int x, int y, int width, int height, int[] points) {}

    private record Place(int region, int x, int y) {}

    private record Use(int object, int x, int y) {}

    private static final class Region {
        int version = -1, width, height, depth, clut;
        byte[] points;
        List<Use> uses = List.of();
    }

    private static final class Clut {
        int version = -1;
        final int[] c2 = {0, 0xffffffff, 0xff000000, 0xff808080}, c4 = new int[16], c8 = new int[256];

        /** The colours that count until others are sent: chapter 10 of the standard. */
        Clut() {
            for (int i = 1; i < 16; i++) c4[i] = argb(255, (i & 1) != 0, (i & 2) != 0, (i & 4) != 0, i < 8 ? 255 : 127);
            for (int i = 1; i < 256; i++) {
                if (i < 8) {
                    c8[i] = argb(63, (i & 1) != 0, (i & 2) != 0, (i & 4) != 0, 255);
                    continue;
                }
                int r = (i & 1) != 0 ? 1 : 0, g = (i & 2) != 0 ? 1 : 0, b = (i & 4) != 0 ? 1 : 0;
                int r2 = (i & 16) != 0 ? 1 : 0, g2 = (i & 32) != 0 ? 1 : 0, b2 = (i & 64) != 0 ? 1 : 0;
                int one = (i & 0x80) == 0 ? 85 : 43, two = (i & 0x80) == 0 ? 170 : 85, base = (i & 0x88) == 0x80 ? 127 : 0;
                int a = (i & 0x88) == 8 ? 127 : 255;
                c8[i] = a << 24 | base + r * one + r2 * two << 16 | base + g * one + g2 * two << 8 | base + b * one + b2 * two;
            }
        }

        private static int argb(int a, boolean r, boolean g, boolean b, int full) {
            return a << 24 | (r ? full << 16 : 0) | (g ? full << 8 : 0) | (b ? full : 0);
        }

        int[] of(int depth) {
            return depth == 2 ? c2 : depth == 4 ? c4 : c8;
        }
    }

    private static final int MAX_POINTS = 1920 * 1080;
    private final int mPage, mAncillary;
    private final Out mOut;
    private final Map<Integer, Region> mRegions = new HashMap<>();
    private final Map<Integer, Clut> mCluts = new HashMap<>();
    private List<Place> mPlaces = List.of();
    private int mSeconds, mWidth = 720, mHeight = 576, mLeft, mTop;
    private boolean mStarted, mChanged, mEmpty = true;

    DvbSub(int page, int ancillary, Out out) {
        mPage = page;
        mAncillary = ancillary;
        mOut = out;
    }

    void reset() {
        mRegions.clear();
        mCluts.clear();
        mPlaces = List.of();
        mStarted = mChanged = false;
    }

    /** The content of one PES packet. */
    void add(long pts, byte[] d, int from, int to) {
        if (from + 2 > to || d[from] != 0x20 || d[from + 1] != 0) return;
        for (int i = from + 2; i + 6 <= to && d[i] == 0x0f; ) {
            int type = d[i + 1] & 0xff, page = Si.u16(d, i + 2), at = i + 6, end = at + Si.u16(d, i + 4);
            if (end > to) break;
            if (page == mPage || page == mAncillary) {
                try {
                    segment(type, page, d, at, end, pts);
                } catch (IndexOutOfBoundsException e) {
                    // damaged, the next one can be good again
                }
            }
            i = end;
        }
        show(pts);    // some channels leave the end mark away
    }

    private void segment(int type, int page, byte[] d, int at, int end, long pts) {
        switch (type) {
            case 0x10 -> {
                if (page == mPage) page(d, at, end);
            }
            case 0x11 -> {
                if (page == mPage) region(d, at, end);
            }
            case 0x12 -> clut(d, at, end);
            case 0x13 -> object(d, at, end);
            case 0x14 -> {
                boolean window = (d[at] & 8) != 0;
                mWidth = Si.u16(d, at + 1) + 1;
                mHeight = Si.u16(d, at + 3) + 1;
                mLeft = window ? Si.u16(d, at + 5) : 0;
                mTop = window ? Si.u16(d, at + 9) : 0;
            }
            case 0x80 -> show(pts);
            default -> {}
        }
    }

    private void page(byte[] d, int at, int end) {
        int state = d[at + 1] >> 2 & 3;
        // 1 and 2 are where a receiver may start, everything is sent again then
        if (state != 0) {
            mRegions.clear();
            mCluts.clear();
            mStarted = true;
        }
        mSeconds = d[at] & 0xff;
        List<Place> places = new ArrayList<>();
        for (int i = at + 2; i + 6 <= end; i += 6) places.add(new Place(d[i] & 0xff, Si.u16(d, i + 2), Si.u16(d, i + 4)));
        mPlaces = places;
        mChanged = true;
    }

    private void region(byte[] d, int at, int end) {
        int id = d[at] & 0xff, version = d[at + 1] >> 4 & 15;
        boolean fill = (d[at + 1] & 8) != 0;
        Region r = mRegions.computeIfAbsent(id, k -> new Region());
        if (r.version == version) return;
        int width = Si.u16(d, at + 2), height = Si.u16(d, at + 4), depth = 1 << (d[at + 6] >> 2 & 7);
        if (width * (long) height > MAX_POINTS || depth < 2 || depth > 8) {
            mRegions.remove(id);
            return;
        }
        if (r.points == null || r.width != width || r.height != height || r.depth != depth) {
            r.points = new byte[width * height];
            fill = true;
        }
        r.version = version;
        r.width = width;
        r.height = height;
        r.depth = depth;
        r.clut = d[at + 7] & 0xff;
        if (fill) {
            int with = depth == 8 ? d[at + 8] : depth == 4 ? d[at + 9] >> 4 & 15 : d[at + 9] >> 2 & 3;
            java.util.Arrays.fill(r.points, (byte) with);
        }
        List<Use> uses = new ArrayList<>();
        for (int i = at + 10; i + 6 <= end; ) {
            int kind = d[i + 2] >> 6 & 3;
            uses.add(new Use(Si.u16(d, i), Si.u16(d, i + 2) & 0xfff, Si.u16(d, i + 4) & 0xfff));
            i += kind == 1 || kind == 2 ? 8 : 6;
        }
        r.uses = uses;
        mChanged = true;
    }

    private void clut(byte[] d, int at, int end) {
        Clut c = mCluts.computeIfAbsent(d[at] & 0xff, k -> new Clut());
        int version = d[at + 1] >> 4 & 15;
        if (c.version == version) return;
        c.version = version;
        for (int i = at + 2; i + 4 <= end; ) {
            int entry = d[i] & 0xff, flags = d[i + 1] & 0xff, y, cr, cb, t;
            if ((flags & 1) != 0) {
                if (i + 6 > end) return;
                y = d[i + 2] & 0xff;
                cr = d[i + 3] & 0xff;
                cb = d[i + 4] & 0xff;
                t = d[i + 5] & 0xff;
                i += 6;
            } else {
                int v = Si.u16(d, i + 2);
                y = v >> 10 << 2;
                cr = (v >> 6 & 15) << 4;
                cb = (v >> 2 & 15) << 4;
                t = (v & 3) << 6;
                i += 4;
            }
            int colour = y == 0 ? 0 : colour(y, cr, cb, 255 - t);
            if ((flags & 0x80) != 0 && entry < 4) c.c2[entry] = colour;
            if ((flags & 0x40) != 0 && entry < 16) c.c4[entry] = colour;
            if ((flags & 0x20) != 0) c.c8[entry] = colour;
        }
        mChanged = true;
    }

    private static int colour(int y, int cr, int cb, int alpha) {
        double l = 1.164 * (y - 16), r = l + 1.596 * (cr - 128), g = l - 0.813 * (cr - 128) - 0.391 * (cb - 128), b = l + 2.018 * (cb - 128);
        return alpha << 24 | limit(r) << 16 | limit(g) << 8 | limit(b);
    }

    private static int limit(double v) {
        return (int) Math.max(0, Math.min(255, Math.round(v)));
    }

    private void object(byte[] d, int at, int end) {
        int id = Si.u16(d, at), method = d[at + 2] >> 2 & 3;
        boolean keep = (d[at + 2] & 2) != 0;    // colour 1 leaves what is there
        if (method != 0) return;    // letters by their number: nobody sends these
        int top = Si.u16(d, at + 3), bottom = Si.u16(d, at + 5), first = at + 7;
        if (first + top + bottom > end) return;
        for (Region r : mRegions.values()) {
            for (Use u : r.uses) {
                if (u.object != id) continue;
                lines(d, first, first + top, r, u, 0, keep);
                if (bottom == 0) lines(d, first, first + top, r, u, 1, keep);
                else lines(d, first + top, first + top + bottom, r, u, 1, keep);
                mChanged = true;
            }
        }
    }

    /** Every second line of an object. */
    private static void lines(byte[] d, int from, int to, Region r, Use u, int line, boolean keep) {
        // how few colours are put into the places of more colours, until the object says it differently
        int[] map24 = {0, 7, 8, 15}, map28 = {0, 0x77, 0x88, 0xff}, map48 = new int[16];
        for (int i = 0; i < 16; i++) map48[i] = i * 0x11;
        Pen pen = new Pen(d, r, u.x, u.y + line, keep);
        pen.at = from;
        while (pen.at < to) {
            switch (d[pen.at++] & 0xff) {
                case 0x10 -> pen.two(to, r.depth == 8 ? map28 : r.depth == 4 ? map24 : null);
                case 0x11 -> pen.four(to, r.depth == 8 ? map48 : null);
                case 0x12 -> pen.eight(to);
                case 0x20 -> {
                    int v = Si.u16(d, pen.at);
                    for (int i = 0; i < 4; i++) map24[i] = v >> 12 - 4 * i & 15;
                    pen.at += 2;
                }
                case 0x21 -> {
                    for (int i = 0; i < 4; i++) map28[i] = d[pen.at + i] & 0xff;
                    pen.at += 4;
                }
                case 0x22 -> {
                    for (int i = 0; i < 16; i++) map48[i] = d[pen.at + i] & 0xff;
                    pen.at += 16;
                }
                case 0xf0 -> pen.newLine();
                default -> {}
            }
        }
    }

    /** Reads runs of the same colour and draws them. */
    private static final class Pen {
        private final byte[] mData;
        private final Region mRegion;
        private final int mStart;
        private final boolean mKeep;
        private int mX, mY, mBit;
        int at;

        Pen(byte[] d, Region r, int x, int y, boolean keep) {
            mData = d;
            mRegion = r;
            mStart = mX = x;
            mY = y;
            mKeep = keep;
        }

        void newLine() {
            mX = mStart;
            mY += 2;
        }

        private int bits(int n) {
            int v = 0;
            for (; n > 0; n--) {
                v = v << 1 | mData[at] >> 7 - mBit & 1;
                if (++mBit == 8) {
                    mBit = 0;
                    at++;
                }
            }
            return v;
        }

        private void whole() {
            if (mBit != 0) at++;
            mBit = 0;
        }

        private void run(int count, int colour, int[] map) {
            if (mY < mRegion.height && !(mKeep && colour == 1)) {
                int end = Math.min(mRegion.width, mX + count);
                for (int x = mX; x < end; x++) mRegion.points[mY * mRegion.width + x] = (byte) (map == null ? colour : map[colour]);
            }
            mX += count;
        }

        void two(int to, int[] map) {
            while (at < to) {
                int c = bits(2);
                if (c != 0) {
                    run(1, c, map);
                } else if (bits(1) == 1) {
                    int n = 3 + bits(3);
                    run(n, bits(2), map);
                } else if (bits(1) == 1) {
                    run(1, 0, map);
                } else {
                    int kind = bits(2), n;
                    if (kind == 0) break;
                    if (kind == 1) {
                        run(2, 0, map);
                    } else {
                        n = kind == 2 ? 12 + bits(4) : 29 + bits(8);
                        run(n, bits(2), map);
                    }
                }
            }
            whole();
        }

        void four(int to, int[] map) {
            while (at < to) {
                int c = bits(4), n;
                if (c != 0) {
                    run(1, c, map);
                } else if (bits(1) == 0) {
                    n = bits(3);
                    if (n == 0) break;
                    run(n + 2, 0, map);
                } else if (bits(1) == 0) {
                    n = 4 + bits(2);
                    run(n, bits(4), map);
                } else {
                    int kind = bits(2);
                    if (kind < 2) {
                        run(kind + 1, 0, map);
                    } else {
                        n = kind == 2 ? 9 + bits(4) : 25 + bits(8);
                        run(n, bits(4), map);
                    }
                }
            }
            whole();
        }

        void eight(int to) {
            while (at < to) {
                int c = bits(8);
                if (c != 0) {
                    run(1, c, null);
                    continue;
                }
                boolean coloured = bits(1) == 1;
                int n = bits(7);
                if (!coloured && n == 0) break;
                run(n, coloured ? bits(8) : 0, null);
            }
        }
    }

    private void show(long pts) {
        if (!mChanged || !mStarted) return;
        mChanged = false;
        List<Picture> out = new ArrayList<>();
        for (Place p : mPlaces) {
            Region r = mRegions.get(p.region);
            if (r == null || r.points == null) continue;
            int[] colours = mCluts.computeIfAbsent(r.clut, k -> new Clut()).of(r.depth), points = new int[r.points.length];
            boolean any = false;
            for (int i = 0; i < points.length; i++) {
                points[i] = colours[r.points[i] & colours.length - 1];
                any |= points[i] >>> 24 != 0;
            }
            if (any) out.add(new Picture(mLeft + p.x, mTop + p.y, r.width, r.height, points));
        }
        if (out.isEmpty() && mEmpty) return;
        mEmpty = out.isEmpty();
        mOut.page(pts, mSeconds, mWidth, mHeight, out);
    }
}
