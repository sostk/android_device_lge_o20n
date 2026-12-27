package org.o20n.tv;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Subtitles sent as a teletext page (EN 300 472, EN 300 706), such as page 801 in Australia. */
final class Teletext {
    static final int COLUMNS = 40, ROWS = 25;

    interface Out {
        /** The page came, maybe with the same as before. No lines: nothing is shown any more. */
        void page(long pts, List<Line> lines);
    }

    /** Some letters of one colour. */
    record Part(String text, int colour) {}

    /** One line on the screen: from column "from" to before "to". A tall one takes two rows. */
    record Line(int row, int from, int to, boolean tall, List<Part> parts) {}

    private static final int[] COLOURS = {0xff000000, 0xffff0000, 0xff00ff00, 0xffffff00, 0xff0000ff, 0xffff00ff, 0xff00ffff, 0xffffffff};
    /** The places in the alphabet that differ between countries, and what is there: by the number in the page's header. */
    private static final String PLACES = "#$@[\\]^_`{|}~";
    private static final String[] NATIONAL = {
        "£$@←½→↑#―¼‖¾÷",    // English
        "#$§ÄÖÜ^_°äöüß",    // German
        "#¤ÉÄÖÅÜ_éäöåü",    // Swedish, Finnish, Hungarian
        "£$é°ç→↑#ùàòèì",    // Italian
        "éïàëêùî#èâôûç",    // French, Belgian
        "ç$¡áéíóú¿üñèà",    // Portuguese, Spanish
        "#ůčťžýířéáěúš",    // Czech, Slovak
        "#$@[\\]^_`{|}~",
    };
    /** Marks that packet 26 puts on letters, from its mode 0x11 on. */
    private static final String MARKS = "\u0300\u0301\u0302\u0303\u0304\u0306\u0307\u0308\u0323\u030a\u0327\u0332\u030b\u0328\u030c";

    private final int mMagazine, mPage;
    private final Out mOut;
    private final byte[][] mRows = new byte[ROWS][];
    private final char[][] mBetter = new char[ROWS][];
    private boolean mReceiving;
    private int mNational;
    private long mPts;
    private List<Line> mShown = List.of();

    /** page: 0x801 for page 801. */
    Teletext(int page, Out out) {
        mMagazine = page >> 8 & 7;
        mPage = page & 0xff;
        mOut = out;
    }

    /** The content of one PES packet. */
    void add(long pts, byte[] d, int from, int to) {
        if (from >= to || (d[from] & 0xf0) != 0x10) return;
        boolean ours = false;
        byte[] p = new byte[42];
        for (int i = from + 1; i + 2 <= to; ) {
            int id = d[i] & 0xff, length = d[i + 1] & 0xff;
            if (i + 2 + length > to) break;
            if ((id == 2 || id == 3) && length == 44) {
                for (int k = 0; k < 42; k++) p[k] = (byte) (Integer.reverse(d[i + 4 + k]) >>> 24);
                ours |= packet(pts, p);
            }
            i += 2 + length;
        }
        // the next header can take long to come. Without anything more in a whole packet the page is complete as well
        if (mReceiving && !ours) finish();
    }

    /** true if it belongs to the page. */
    private boolean packet(long pts, byte[] p) {
        int a = hamming(p[0]), b = hamming(p[1]);
        if (a < 0 || b < 0) return false;
        int magazine = a & 7, row = a >> 3 | b << 1;
        if (row == 0) return header(pts, p, magazine);
        if (!mReceiving || magazine != mMagazine) return false;
        if (row < ROWS) mRows[row] = Arrays.copyOfRange(p, 2, 42);
        else if (row == 26) better(p);
        return true;
    }

    private boolean header(long pts, byte[] p, int magazine) {
        int[] h = new int[8];
        for (int i = 0; i < 8; i++) if ((h[i] = hamming(p[2 + i])) < 0) return false;
        int page = h[1] << 4 | h[0];
        boolean serial = (h[7] & 1) != 0;
        if (mReceiving && (serial || magazine == mMagazine)) finish();
        if (magazine != mMagazine || page != mPage) return false;
        // "erase" starts an empty page, without it the lines are changes. A subtitle that is a change is rare but allowed
        if ((h[3] & 8) != 0) clear();
        mNational = h[7] >> 1;
        mNational = (mNational & 1) << 2 | mNational & 2 | mNational >> 2;
        mPts = pts;
        mReceiving = true;
        return true;
    }

    private void clear() {
        Arrays.fill(mRows, null);
        Arrays.fill(mBetter, null);
    }

    /** When the signal was away. */
    void reset() {
        clear();
        mReceiving = false;
    }

    private void finish() {
        mReceiving = false;
        List<Line> lines = new ArrayList<>();
        for (int row = 1; row < ROWS - 1; row++) {
            if (mRows[row] == null) continue;
            int before = lines.size();
            boolean tall = line(row, lines);
            // the row under tall letters belongs to them
            if (tall && lines.size() > before) row++;
        }
        // the same text again means that it is still there
        if (lines.isEmpty() && mShown.isEmpty()) return;
        mShown = lines;
        mOut.page(mPts, lines);
    }

    /** Only what is in a "box" is meant to be over the picture. */
    private boolean line(int row, List<Line> out) {
        byte[] d = mRows[row];
        int colour = 7, from = -1, to = 0;
        boolean box = false, tall = false, graphics = false, anyTall = false;
        List<Part> parts = new ArrayList<>();
        StringBuilder text = new StringBuilder();
        int textColour = 7;
        for (int i = 0; i < COLUMNS; i++) {
            int c = parity(d[i]);
            char letter = ' ';
            if (c < 0) c = ' ';    // damaged
            if (c < 0x20) {
                if (c < 8 || c >= 0x10 && c < 0x18) {
                    colour = c & 7;
                    graphics = c >= 0x10;
                } else if (c == 0x0b) {
                    box = true;
                } else if (c == 0x0a) {
                    box = false;
                } else if (c == 0x0c) {
                    tall = false;
                } else if (c == 0x0d) {
                    tall = true;
                }
            } else if (!graphics || c >= 0x40 && c < 0x60) {
                letter = letter(c);
            }
            if (mBetter[row] != null && mBetter[row][i] != 0) letter = mBetter[row][i];
            if (!box) letter = ' ';
            if (letter == ' ' && from < 0) continue;
            if (letter != ' ') {
                if (from < 0) from = i;
                to = i + 1;
                anyTall |= tall;
                if (colour != textColour && text.length() > 0) {
                    parts.add(new Part(text.toString(), COLOURS[textColour]));
                    text.setLength(0);
                }
                textColour = colour;
            }
            text.append(letter);
        }
        if (from < 0) return false;
        parts.add(new Part(text.toString().stripTrailing(), COLOURS[textColour]));
        out.add(new Line(row, from, to, anyTall, List.copyOf(parts)));
        return anyTall;
    }

    private char letter(int c) {
        if (c == 0x7f) return '■';
        int place = PLACES.indexOf(c);
        return place < 0 ? (char) c : NATIONAL[mNational].charAt(place);
    }

    /** Packet 26 brings letters the small alphabet doesn't have. */
    private void better(byte[] p) {
        int row = 0;
        for (int i = 3; i + 3 <= 42; i += 3) {
            int t = hamming24(p, i);
            if (t < 0) continue;
            int address = t & 63, mode = t >> 6 & 31, data = t >> 11;
            if (address >= 40) {
                if (mode == 4) row = address == 40 ? 24 : address - 40;
                else if (mode == 0x1f) return;
            } else if (row > 0 && row < ROWS && (mode == 0x0f || mode >= 0x10)) {
                char c = mode == 0x0f ? g2(data) : mode == 0x10 ? (data == 0x2a ? '@' : (char) data) : marked((char) data, mode - 0x11);
                if (c <= ' ') continue;
                if (mBetter[row] == null) mBetter[row] = new char[COLUMNS];
                mBetter[row][address] = c;
            }
        }
    }

    private static char marked(char letter, int mark) {
        String s = java.text.Normalizer.normalize("" + letter + MARKS.charAt(mark), java.text.Normalizer.Form.NFC);
        return s.charAt(0);
    }

    /** The second Latin alphabet, 0x20 to 0x7f. */
    private static char g2(int c) {
        String s = " ¡¢£$¥#§¤‘“«←↑→↓°±²³×µ¶·÷’”»¼½¾¿ \u0300\u0301\u0302\u0303\u0304\u0306\u0307\u0308\u0323\u030a\u0327\u0332\u030b\u0328\u030c―¹®©™♪₠‰α   ⅛⅜⅝⅞ΩÆĐªĦ ĲĿŁØŒºÞŦŊŉĸæđðħıĳŀłøœßþŧŋ■";
        return c < 0x20 || c - 0x20 >= s.length() ? 0 : s.charAt(c - 0x20);
    }

    /** 7 bits with odd parity, -1 if damaged. */
    private static int parity(byte b) {
        return (Integer.bitCount(b & 0xff) & 1) == 1 ? b & 0x7f : -1;
    }

    private static final byte[] HAMMING = new byte[256];

    static {
        Arrays.fill(HAMMING, (byte) -1);
        for (int v = 0; v < 16; v++) {
            int d1 = v & 1, d2 = v >> 1 & 1, d3 = v >> 2 & 1, d4 = v >> 3;
            int p1 = 1 ^ d1 ^ d3 ^ d4, p2 = 1 ^ d1 ^ d2 ^ d4, p3 = 1 ^ d1 ^ d2 ^ d3, p4 = 1 ^ p1 ^ d1 ^ p2 ^ d2 ^ p3 ^ d3 ^ d4;
            int code = p1 | d1 << 1 | p2 << 2 | d2 << 3 | p3 << 4 | d3 << 5 | p4 << 6 | d4 << 7;
            HAMMING[code] = (byte) v;
            for (int bit = 0; bit < 8; bit++) HAMMING[code ^ 1 << bit] = (byte) v;    // one wrong bit can be put right
        }
    }

    private static int hamming(byte b) {
        return HAMMING[b & 0xff];
    }

    /** 18 bits out of 24, -1 if more than one is wrong. */
    private static int hamming24(byte[] p, int at) {
        int v = p[at] & 0xff | (p[at + 1] & 0xff) << 8 | (p[at + 2] & 0xff) << 16, wrong = 0;
        for (int bit = 0; bit < 23; bit++) if ((v >> bit & 1) != 0) wrong ^= bit + 1;
        wrong ^= 31;    // the five checks are odd
        boolean odd = (Integer.bitCount(v) & 1) == 1;
        if (wrong != 0) {
            if (odd || wrong > 23) return -1;
            v ^= 1 << wrong - 1;
        } else if (!odd) {
            return v >> 2 & 1 | v >> 3 & 0xe | v >> 4 & 0x7f0 | v >> 5 & 0x3f800;    // only the last check is wrong
        }
        return v >> 2 & 1 | v >> 3 & 0xe | v >> 4 & 0x7f0 | v >> 5 & 0x3f800;
    }
}
