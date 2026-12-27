package org.o20n.tv;

import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

/** The tables of a DVB broadcast (EN 300 468): which channels there are, what they consist of and what is on. */
final class Si {
    static final int PID_PAT = 0, PID_NIT = 0x10, PID_SDT = 0x11, PID_EIT = 0x12;
    static final int TABLE_PAT = 0, TABLE_PMT = 2, TABLE_NIT = 0x40, TABLE_SDT = 0x42, TABLE_EIT_NOW = 0x4e, TABLE_EIT_LATER = 0x50;
    /** Seconds from 1970 to modified Julian date 0. */
    private static final long MJD_1970 = 40587;

    private Si() {}

    /** A checked section. */
    static final class Section {
        final byte[] data;
        final int length, table, id, version, number, last;

        private Section(byte[] data, int length) {
            this.data = data;
            this.length = length;
            table = data[0] & 0xff;
            id = u16(data, 3);
            version = data[5] >> 1 & 31;
            number = data[6] & 0xff;
            last = data[7] & 0xff;
        }

        /** null if it is damaged or not valid yet. */
        static Section of(byte[] d, int size) {
            if (size < 12) return null;
            int length = 3 + (u16(d, 1) & 0xfff);
            if (length < 12 || length > size || (d[1] & 0x80) == 0 || (d[5] & 1) == 0 || crc(d, length) != 0) return null;
            return new Section(d.clone(), length);
        }

        /** Where the content ends: before the checksum. */
        int end() {
            return length - 4;
        }
    }

    /** All sections of one table. A new version starts again. */
    static final class Table {
        private Section[] mSections;
        private int mVersion = -1;

        /** true when this one makes the table complete. */
        boolean add(Section s) {
            if (mSections == null || mVersion != s.version || mSections.length != s.last + 1) {
                mSections = new Section[s.last + 1];
                mVersion = s.version;
            }
            if (s.number > s.last || mSections[s.number] != null) return false;
            mSections[s.number] = s;
            return complete();
        }

        boolean complete() {
            if (mSections == null) return false;
            for (Section s : mSections) if (s == null) return false;
            return true;
        }

        Section[] sections() {
            return mSections;
        }
    }

    static final class Service {
        int id, type, number;
        boolean scrambled, hidden;
        String name = "";
    }

    enum Codec { MPEG2, H264, HEVC, MP2, AC3, EAC3, AAC, LATM, TELETEXT, DVBSUB }

    static final class Stream {
        int pid;
        Codec codec;
        String language = "";
        /** For people who can't see the picture. */
        boolean description;
        /** Of subtitles: the page, and a second one that can hold what several languages share. */
        int page, ancillary;
        /** Subtitles that also say what can be heard. */
        boolean hearing;

        boolean video() {
            return codec.ordinal() <= Codec.HEVC.ordinal();
        }

        boolean subtitle() {
            return codec.ordinal() >= Codec.TELETEXT.ordinal();
        }

        boolean sound() {
            return !video() && !subtitle();
        }

        /** The same as long as the channel is made the same way. */
        String id() {
            return subtitle() ? pid + "/" + Integer.toHexString(page) : "" + pid;
        }
    }

    static final class Event {
        int service, id;
        long start, end;    // seconds since 1970
        String title = "", text = "", more = "";
    }

    static int u16(byte[] d, int i) {
        return (d[i] & 0xff) << 8 | d[i + 1] & 0xff;
    }

    static int crc(byte[] d, int length) {
        int crc = -1;
        for (int i = 0; i < length; i++) {
            crc ^= d[i] << 24;
            for (int b = 0; b < 8; b++) crc = crc < 0 ? crc << 1 ^ 0x04c11db7 : crc << 1;
        }
        return crc;
    }

    /** Service number and PID of its PMT. */
    static Map<Integer, Integer> pat(Section[] sections) {
        Map<Integer, Integer> out = new TreeMap<>();
        for (Section s : sections) {
            for (int i = 8; i + 4 <= s.end(); i += 4) {
                int service = u16(s.data, i);
                if (service != 0) out.put(service, u16(s.data, i + 2) & 0x1fff);
            }
        }
        return out;
    }

    interface Descriptor {
        void on(int tag, int at, int length);
    }

    /** The descriptors from "from" to "to". Damaged ones end it. */
    private static void descriptors(byte[] d, int from, int to, Descriptor to2) {
        for (int i = from; i + 2 <= to; ) {
            int length = d[i + 1] & 0xff;
            if (i + 2 + length > to) return;
            to2.on(d[i] & 0xff, i + 2, length);
            i += 2 + length;
        }
    }

    static List<Stream> pmt(Section s) {
        List<Stream> out = new ArrayList<>();
        byte[] d = s.data;
        int end = s.end();
        for (int i = 12 + (u16(d, 10) & 0xfff); i + 5 <= end; ) {
            Stream stream = new Stream();
            int type = d[i] & 0xff;
            stream.pid = u16(d, i + 1) & 0x1fff;
            int from = i + 5, to = Math.min(end, from + (u16(d, i + 3) & 0xfff));
            i = from + (u16(d, i + 3) & 0xfff);
            stream.codec = switch (type) {
                case 1, 2 -> Codec.MPEG2;
                case 0x1b -> Codec.H264;
                case 0x24 -> Codec.HEVC;
                case 3, 4 -> Codec.MP2;
                case 0x0f -> Codec.AAC;
                case 0x11 -> Codec.LATM;
                case 0x81 -> Codec.AC3;    // of ATSC, but Australian channels have it too
                case 0x87 -> Codec.EAC3;
                default -> null;
            };
            List<Stream> subtitles = new ArrayList<>();
            int[] teletext = {-1};
            descriptors(d, from, to, (tag, at, length) -> {
                if (type == 6 && tag == 0x56) {
                    teletext[0] = length >= 3 ? at : 0;
                    for (int k = at; k + 5 <= at + length; k += 5) {
                        int kind = d[k + 3] >> 3 & 31, magazine = d[k + 3] & 7;
                        if (kind != 2 && kind != 5) continue;    // a page to read
                        subtitles.add(subtitle(d, k, stream.pid, Codec.TELETEXT, (magazine == 0 ? 8 : magazine) << 8 | d[k + 4] & 0xff, 0, kind == 5));
                    }
                }
                if (type == 6 && tag == 0x59) {
                    for (int k = at; k + 8 <= at + length; k += 8) {
                        subtitles.add(subtitle(d, k, stream.pid, Codec.DVBSUB, u16(d, k + 4), u16(d, k + 6), (d[k + 3] & 0xf0) == 0x20));
                    }
                }
                if (type == 6 && tag == 0x6a) stream.codec = Codec.AC3;
                if (type == 6 && tag == 0x7a) stream.codec = Codec.EAC3;
                if (type == 6 && tag == 0x7c && stream.codec == null) stream.codec = Codec.AAC;
                if (tag == 0x0a && length >= 4) {
                    stream.language = new String(d, at, 3, StandardCharsets.ISO_8859_1).trim();
                    stream.description = d[at + 3] == 3;
                }
            });
            if (teletext[0] >= 0 && subtitles.isEmpty()) {
                // teletext that doesn't say where its subtitles are: in Australia always here
                byte[] english = {'e', 'n', 'g'};
                subtitles.add(subtitle(teletext[0] > 0 ? d : english, teletext[0], stream.pid, Codec.TELETEXT, 0x801, 0, false));
            }
            out.addAll(subtitles);
            if (stream.codec != null) out.add(stream);
        }
        return out;
    }

    private static Stream subtitle(byte[] d, int language, int pid, Codec codec, int page, int ancillary, boolean hearing) {
        Stream s = new Stream();
        s.pid = pid;
        s.codec = codec;
        s.language = new String(d, language, 3, StandardCharsets.ISO_8859_1).trim();
        s.page = page;
        s.ancillary = ancillary;
        s.hearing = hearing;
        return s;
    }

    static List<Service> sdt(Section[] sections) {
        List<Service> out = new ArrayList<>();
        for (Section s : sections) {
            byte[] d = s.data;
            for (int i = 11; i + 5 <= s.end(); ) {
                Service service = new Service();
                service.id = u16(d, i);
                service.scrambled = (d[i + 3] & 0x10) != 0;
                int to = Math.min(s.end(), i + 5 + (u16(d, i + 3) & 0xfff));
                descriptors(d, i + 5, to, (tag, at, length) -> {
                    if (tag != 0x48 || length < 3) return;
                    service.type = d[at] & 0xff;
                    int name = at + 2 + (d[at + 1] & 0xff);
                    if (name >= at + length) return;
                    service.name = text(d, name + 1, Math.min(d[name] & 0xff, at + length - name - 1)).trim();
                });
                out.add(service);
                i += 5 + (u16(d, i + 3) & 0xfff);
            }
        }
        return out;
    }

    /** The channel numbers of the remote for the services of this transport stream. */
    static void numbers(Section[] nit, int transport, List<Service> services) {
        for (Section s : nit) {
            byte[] d = s.data;
            int i = 10 + (u16(d, 8) & 0xfff) + 2;
            while (i + 6 <= s.end()) {
                int to = Math.min(s.end(), i + 6 + (u16(d, i + 4) & 0xfff));
                if (u16(d, i) == transport) {
                    descriptors(d, i + 6, to, (tag, at, length) -> {
                        for (int k = at; tag == 0x83 && k + 4 <= at + length; k += 4) {
                            for (Service service : services) {
                                if (service.id != u16(d, k)) continue;
                                service.number = u16(d, k + 2) & 0x3ff;
                                service.hidden = (d[k + 2] & 0x80) == 0;
                            }
                        }
                    });
                }
                i += 6 + (u16(d, i + 4) & 0xfff);
            }
        }
    }

    static List<Event> eit(Section s) {
        List<Event> out = new ArrayList<>();
        byte[] d = s.data;
        for (int i = 14; i + 12 <= s.end(); ) {
            Event e = new Event();
            e.service = s.id;
            e.id = u16(d, i);
            long day = u16(d, i + 2);
            int to = Math.min(s.end(), i + 12 + (u16(d, i + 10) & 0xfff));
            if (day != 0xffff) {
                e.start = (day - MJD_1970) * 86400 + bcdTime(d, i + 4);
                e.end = e.start + bcdTime(d, i + 7);
                StringBuilder more = new StringBuilder();
                descriptors(d, i + 12, to, (tag, at, length) -> {
                    if (tag == 0x4d && length >= 5 && e.title.isEmpty()) {
                        int title = d[at + 3] & 0xff, text = at + 4 + title;
                        if (text >= at + length) return;
                        e.title = text(d, at + 4, title);
                        e.text = text(d, text + 1, Math.min(d[text] & 0xff, at + length - text - 1));
                    } else if (tag == 0x4e && length >= 6) {
                        int text = at + 5 + (d[at + 4] & 0xff);
                        if (text < at + length) more.append(text(d, text + 1, Math.min(d[text] & 0xff, at + length - text - 1)));
                    }
                });
                e.more = more.toString();
                if (e.end > e.start) out.add(e);
            }
            i += 12 + (u16(d, i + 10) & 0xfff);
        }
        return out;
    }

    private static int bcdTime(byte[] d, int i) {
        return bcd(d[i]) * 3600 + bcd(d[i + 1]) * 60 + bcd(d[i + 2]);
    }

    private static int bcd(byte b) {
        return (b >> 4 & 15) * 10 + (b & 15);
    }

    /** Text with DVB's sign for the alphabet in front (EN 300 468, annex A). */
    static String text(byte[] d, int at, int length) {
        if (length <= 0) return "";
        int first = d[at] & 0xff, skip = 1;
        Charset set = StandardCharsets.ISO_8859_1;
        if (first >= 0x20) {
            skip = 0;
        } else if (first == 0x10 && length >= 3) {
            set = iso(u16(d, at + 1));
            skip = 3;
        } else if (first <= 0x0b) {
            set = iso(first + 4);
        } else if (first == 0x11) {
            set = StandardCharsets.UTF_16BE;
        } else if (first == 0x15) {
            set = StandardCharsets.UTF_8;
        }
        String raw = new String(d, at + skip, length - skip, set);
        StringBuilder out = new StringBuilder(raw.length());
        boolean wide = set == StandardCharsets.UTF_16BE || set == StandardCharsets.UTF_8;
        for (int i = 0; i < raw.length(); i++) {
            char c = raw.charAt(i);
            if (wide && c >= 0xe080 && c <= 0xe09f) c -= 0xe000;
            if (c == 0x8a || c == '\n') out.append('\n');
            else if (skip == 0 && c >= 0xc1 && c <= 0xcf && i + 1 < raw.length()) out.append(accent(c, raw.charAt(++i)));
            else if (c >= 0x20 && (c < 0x7f || c > 0x9f)) out.append(c);
        }
        return out.toString();
    }

    private static Charset iso(int part) {
        String name = "ISO-8859-" + part;
        return Charset.isSupported(name) ? Charset.forName(name) : StandardCharsets.ISO_8859_1;
    }

    /** Without a sign it is ISO 6937: the accent comes before its letter. */
    private static String accent(char accent, char letter) {
        String marks = "\u0300\u0301\u0302\u0303\u0304\u0306\u0307\u0308\0\u030a\u0327\0\u030b\u0328\u030c";
        char mark = marks.charAt(accent - 0xc1);
        return mark == 0 ? "" + letter
                : java.text.Normalizer.normalize("" + letter + mark, java.text.Normalizer.Form.NFC);
    }
}
