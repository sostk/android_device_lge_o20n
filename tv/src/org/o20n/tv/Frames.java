package org.o20n.tv;

import java.util.Arrays;

/** Cuts a video stream into single pictures for the decoder, and reads size and shape from its headers. */
final class Frames {
    static final class Frame {
        final byte[] data;
        /** 1/90000 s, -1: none given. */
        final long pts;
        /** Decoding can start here. */
        final boolean key;

        Frame(byte[] data, long pts, boolean key) {
            this.data = data;
            this.pts = pts;
            this.key = key;
        }
    }

    static final class Shape {
        int width, height;
        /** Width of a point divided by its height. */
        float point = 1;
        boolean interlaced;

        @Override
        public boolean equals(Object o) {
            return o instanceof Shape s && s.width == width && s.height == height && s.point == point && s.interlaced == interlaced;
        }

        @Override
        public int hashCode() {
            return width * 31 + height;
        }

        @Override
        public String toString() {
            return width + "x" + height + (interlaced ? "i" : "p") + " point " + point;
        }
    }

    interface Out {
        void frame(Frame f);

        void shape(Shape s);
    }

    private final Si.Codec mCodec;
    private final Out mOut;
    private byte[] mData = new byte[256 << 10];
    private int mSize, mSeen;
    private long mPts = -1, mNextPts = -1;
    private int mNextFrom;
    private boolean mPicture, mKey;
    private Shape mShape;

    Frames(Si.Codec codec, Out out) {
        mCodec = codec;
        mOut = out;
    }

    void reset() {
        mSize = mSeen = mNextFrom = 0;
        mPts = mNextPts = -1;
        mPicture = mKey = false;
    }

    /** The content of one packet. Its time belongs to the first picture that starts in it. */
    void add(long pts, byte[] d, int from, int to) {
        int length = to - from;
        if (mSize + length > 8 << 20) reset();
        if (mSize + length > mData.length) mData = Arrays.copyOf(mData, Math.max(mSize + length, mData.length * 2));
        System.arraycopy(d, from, mData, mSize, length);
        if (pts >= 0) {
            mNextPts = pts;
            mNextFrom = mSize;
        }
        mSize += length;
        for (int i = mSeen; i + 5 < mSize; i++) {
            if (mData[i + 2] > 1 || mData[i + 2] < 0) {
                i += 2;
                mSeen = i + 1;
                continue;
            }
            mSeen = i + 1;
            if (mData[i] != 0 || mData[i + 1] != 0 || mData[i + 2] != 1) continue;
            i = unit(i, mData[i + 3] & 0xff);
            mSeen = i + 1;
        }
    }

    /** A unit starts at i. Gives the picture before it if this belongs to the next one. */
    private int unit(int i, int code) {
        boolean picture = false, before = false, key = false;
        switch (mCodec) {
            case MPEG2 -> {
                picture = code == 0;
                before = code == 0xb3 || code == 0xb8;    // sequence, group
                key = code == 0xb3;
                if (code == 0 && (mData[i + 5] >> 3 & 7) == 1) key = true;
            }
            case H264 -> {
                int type = code & 31;
                picture = (type == 1 || type == 5) && (mData[i + 4] & 0x80) != 0;    // first part of a picture
                before = type >= 6 && type <= 9;
                key = type == 7 || type == 5;
            }
            default -> {
                int type = code >> 1 & 63;
                picture = type < 32 && (mData[i + 5] & 0x80) != 0;
                before = type >= 32 && type <= 35 || type == 39;
                key = type >= 16 && type <= 21 || type == 33;
            }
        }
        if (mPicture && (picture || before)) {
            int zero = i > 0 && mData[i - 1] == 0 ? i - 1 : i;    // 00 00 00 01
            give(zero);
            i -= zero;
        }
        if (picture) {
            mPicture = true;
            if (mPts < 0 && mNextPts >= 0 && i >= mNextFrom - 4) {
                mPts = mNextPts;
                mNextPts = -1;
            }
        }
        mKey |= key;
        return i;
    }

    private void give(int end) {
        header(end);
        mOut.frame(new Frame(Arrays.copyOf(mData, end), mPts, mKey));
        System.arraycopy(mData, end, mData, 0, mSize - end);
        mSize -= end;
        mNextFrom -= end;
        mPts = -1;
        mPicture = mKey = false;
    }

    private void header(int end) {
        for (int i = 0; i + 12 < end; i++) {
            if (mData[i] != 0 || mData[i + 1] != 0 || mData[i + 2] != 1) continue;
            int code = mData[i + 3] & 0xff;
            Shape s = null;
            if (mCodec == Si.Codec.MPEG2) {
                if (code == 0) return;
                if (code == 0xb3) s = mpeg2(i, end);
            } else if (mCodec == Si.Codec.H264) {
                if ((code & 31) == 1 || (code & 31) == 5) return;
                if ((code & 31) == 7) s = sps(i + 4, end);
            } else {
                return;    // the decoder tells it
            }
            if (s == null || s.width == 0 || s.equals(mShape)) continue;
            mShape = s;
            mOut.shape(s);
        }
    }

    private Shape mpeg2(int i, int end) {
        Shape s = new Shape();
        s.width = (mData[i + 4] & 0xff) << 4 | mData[i + 5] >> 4 & 15;
        s.height = (mData[i + 5] & 15) << 8 | mData[i + 6] & 0xff;
        if (s.width == 0 || s.height == 0) return null;
        switch (mData[i + 7] >> 4 & 15) {
            case 2 -> s.point = 4f / 3 * s.height / s.width;
            case 3 -> s.point = 16f / 9 * s.height / s.width;
            case 4 -> s.point = 2.21f * s.height / s.width;
            default -> { }
        }
        for (int k = i + 8; k + 5 < end; k++) {
            if (mData[k] == 0 && mData[k + 1] == 0 && mData[k + 2] == 1) {
                if ((mData[k + 3] & 0xff) == 0xb5 && (mData[k + 4] >> 4 & 15) == 1) s.interlaced = (mData[k + 5] & 8) == 0;
                break;
            }
        }
        return s;
    }

    /** H.264, 7.3.2.1.1 */
    private Shape sps(int from, int end) {
        byte[] raw = new byte[Math.min(end - from, 512)];
        int n = 0, zeros = 0;
        for (int i = from; i < end && n < raw.length; i++) {
            if (zeros >= 2 && mData[i] == 3) {
                zeros = 0;
                continue;
            }
            if (zeros >= 2 && mData[i] == 1) break;
            zeros = mData[i] == 0 ? zeros + 1 : 0;
            raw[n++] = mData[i];
        }
        Bits b = new Bits(raw, n);
        try {
            int profile = b.get(8);
            b.get(16);
            b.ue();
            int chroma = 1;
            switch (profile) {
                case 100, 110, 122, 244, 44, 83, 86, 118, 128 -> {
                    chroma = b.ue();
                    if (chroma == 3) b.get(1);
                    b.ue();
                    b.ue();
                    b.get(1);
                    if (b.get(1) != 0) {
                        for (int i = 0; i < (chroma == 3 ? 12 : 8); i++) if (b.get(1) != 0) scaling(b, i < 6 ? 16 : 64);
                    }
                }
                default -> { }
            }
            b.ue();
            int order = b.ue();
            if (order == 0) {
                b.ue();
            } else if (order == 1) {
                b.get(1);
                b.ue();
                b.ue();
                for (int i = b.ue(); i > 0; i--) b.ue();
            }
            b.ue();
            b.get(1);
            Shape s = new Shape();
            s.width = (b.ue() + 1) * 16;
            s.height = (b.ue() + 1) * 16;
            s.interlaced = b.get(1) == 0;
            int lines = s.interlaced ? 2 : 1;
            s.height *= lines;
            if (s.interlaced) b.get(1);
            b.get(1);
            if (b.get(1) != 0) {
                int stepX = chroma == 1 || chroma == 2 ? 2 : 1, stepY = (chroma == 1 ? 2 : 1) * lines;
                s.width -= (b.ue() + b.ue()) * stepX;
                s.height -= (b.ue() + b.ue()) * stepY;
            }
            if (b.get(1) != 0 && b.get(1) != 0) {
                int shape = b.get(8);
                int[] w = {0, 1, 12, 10, 16, 40, 24, 20, 32, 80, 18, 15, 64, 160, 4, 3, 2};
                int[] h = {1, 1, 11, 11, 11, 33, 11, 11, 11, 33, 11, 11, 33, 99, 3, 2, 1};
                if (shape == 255) {
                    int x = b.get(16), y = b.get(16);
                    if (x > 0 && y > 0) s.point = (float) x / y;
                } else if (shape > 0 && shape < w.length) {
                    s.point = (float) w[shape] / h[shape];
                }
            }
            return s;
        } catch (IndexOutOfBoundsException e) {
            return null;
        }
    }

    private static void scaling(Bits b, int size) {
        int last = 8, next = 8;
        for (int i = 0; i < size; i++) {
            if (next != 0) {
                int k = b.ue();
                next = last + ((k & 1) != 0 ? (k + 1) / 2 : -(k / 2)) & 255;
            }
            if (next != 0) last = next;
        }
    }

    private static final class Bits {
        private final byte[] mD;
        private final int mEnd;
        private int mAt;

        Bits(byte[] d, int size) {
            mD = d;
            mEnd = size * 8;
        }

        int get(int n) {
            int v = 0;
            while (n-- > 0) {
                if (mAt >= mEnd) throw new IndexOutOfBoundsException();
                v = v << 1 | mD[mAt >> 3] >> 7 - (mAt & 7) & 1;
                mAt++;
            }
            return v;
        }

        int ue() {
            int zeros = 0;
            while (get(1) == 0) if (++zeros > 31) throw new IndexOutOfBoundsException();
            return zeros == 0 ? 0 : (1 << zeros) - 1 + get(zeros);
        }
    }
}
