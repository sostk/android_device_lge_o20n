package org.o20n.tv;

/** Puts the packets of one stream together again (ISO 13818-1): the demux gives their bytes in pieces of any size. */
final class Pes {
    interface Out {
        /** pts is in 1/90000 s, -1 if there is none. The array is used again after this. */
        void packet(long pts, byte[] data, int from, int to);
    }

    private static final int MAX = 8 << 20;
    private final Out mOut;
    private byte[] mData = new byte[256 << 10];
    private int mSize, mSeen;

    Pes(Out out) {
        mOut = out;
    }

    void reset() {
        mSize = mSeen = 0;
    }

    void add(byte[] d, int length) {
        if (mSize + length > MAX) reset();    // never on a good signal
        if (mSize + length > mData.length) mData = java.util.Arrays.copyOf(mData, Math.max(mSize + length, mData.length * 2));
        System.arraycopy(d, 0, mData, mSize, length);
        mSize += length;
        int at = 0;
        while (true) {
            if (at == 0 && mSeen == 0 || at > 0) {
                int start = start(at);
                if (start < 0) {
                    // keep the last bytes, a start can be cut in two
                    at = Math.max(at, mSize - 3);
                    mSeen = 0;
                    break;
                }
                at = start;
                mSeen = 0;
            }
            if (mSize - at < 9) break;
            int size = Si.u16(mData, at + 4), end;
            if (size != 0) {
                end = at + 6 + size;
                if (end > mSize) break;
            } else {
                // a picture of unknown size: it ends where the next one starts
                end = start(Math.max(at + 9, at + mSeen));
                if (end < 0) {
                    mSeen = Math.max(9, mSize - at - 3);
                    break;
                }
            }
            give(at, end);
            at = end;
            mSeen = 0;
            if (at == mSize) break;
        }
        if (at > 0) {
            System.arraycopy(mData, at, mData, 0, mSize - at);
            mSize -= at;
        }
    }

    /** Sound (c0-df), pictures (e0-ef) or other sound such as Dolby (bd). These can't appear inside a picture. */
    private int start(int from) {
        for (int i = from; i + 3 < mSize; i++) {
            if (mData[i + 2] > 1 || mData[i + 2] < 0) i += 2;
            else if (mData[i] == 0 && mData[i + 1] == 0 && mData[i + 2] == 1) {
                int id = mData[i + 3] & 0xff;
                if (id == 0xbd || id == 0xfd || id >= 0xc0 && id <= 0xef) return i;
            }
        }
        return -1;
    }

    private void give(int at, int end) {
        int from = at + 9 + (mData[at + 8] & 0xff);
        if ((mData[at + 6] & 0xc0) != 0x80 || from > end) return;
        long pts = -1;
        if ((mData[at + 7] & 0x80) != 0 && from >= at + 14) {
            pts = (mData[at + 9] >> 1 & 7L) << 30 | (Si.u16(mData, at + 10) >> 1 & 0x7fffL) << 15 | Si.u16(mData, at + 12) >> 1 & 0x7fffL;
        }
        if (from < end) mOut.packet(pts, mData, from, end);
    }
}
