package org.o20n.tv;

import java.util.ArrayList;
import java.util.List;

/** Where Australian television is sent: 7 MHz each, VHF 6 to 12 and UHF 28 to 51 (the ones above went to phones). */
final class Plan {
    static final int BANDWIDTH = 7_000_000;

    static final class Place {
        final String name;
        final long hz;

        Place(String name, long hz) {
            this.name = name;
            this.hz = hz;
        }
    }

    private Plan() {}

    static List<Place> australia() {
        List<Place> out = new ArrayList<>();
        String[] vhf = {"6", "7", "8", "9", "9A", "10", "11", "12"};
        for (int i = 0; i < vhf.length; i++) out.add(new Place(vhf[i], 177_500_000L + i * 7_000_000L));
        for (int c = 28; c <= 51; c++) out.add(new Place("" + c, 529_500_000L + (c - 28) * 7_000_000L));
        return out;
    }
}
