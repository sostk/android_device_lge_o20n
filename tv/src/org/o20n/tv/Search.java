package org.o20n.tv;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.BooleanSupplier;

/** The channel search: every place where a transmitter can be, and what is sent there. */
final class Search {
    interface Progress {
        void at(int step, int steps, Plan.Place place, int found);
    }

    private static final int TABLE_MS = 2500, NIT_MS = 11000;    // the NIT may take 10 s

    private final Tuner mTuner;
    private final BooleanSupplier mStop;

    Search(Tuner tuner, BooleanSupplier stop) {
        mTuner = tuner;
        mStop = stop;
    }

    List<Channel> run(Progress progress) {
        List<Channel> found = new ArrayList<>();
        Set<String> seen = new HashSet<>();
        List<Plan.Place> places = Plan.australia();
        for (int i = 0; i < places.size() && !mStop.getAsBoolean(); i++) {
            Plan.Place place = places.get(i);
            progress.at(i, places.size(), place, found.size());
            for (boolean second : new boolean[] {false}) {    // Australia has no DVB-T2 yet
                if (!mTuner.tune(place.hz, Plan.BANDWIDTH, second, mStop)) continue;
                for (Channel c : here(place.hz, second)) {
                    // the same one from a second tower: the first stays
                    if (seen.add(c.network + "/" + c.service)) found.add(c);
                }
            }
        }
        if (!mStop.getAsBoolean()) progress.at(places.size(), places.size(), places.get(places.size() - 1), found.size());
        Channel.number(found);
        return found;
    }

    private List<Channel> here(long hz, boolean second) {
        Si.Section[] pat = mTuner.table(Si.PID_PAT, Si.TABLE_PAT, -1, TABLE_MS, mStop);
        if (pat == null && !mStop.getAsBoolean()) {
            mTuner.otherWires();
            pat = mTuner.table(Si.PID_PAT, Si.TABLE_PAT, -1, TABLE_MS, mStop);
            if (pat == null) mTuner.otherWires();
        }
        if (pat == null) return List.of();
        Map<Integer, Integer> programs = Si.pat(pat);
        int transport = pat[0].id, network = 0;
        Si.Section[] sdt = mTuner.table(Si.PID_SDT, Si.TABLE_SDT, transport, TABLE_MS, mStop);
        Map<Integer, Si.Service> services = new HashMap<>();
        if (sdt != null) {
            network = Si.u16(sdt[0].data, 8);
            for (Si.Service s : Si.sdt(sdt)) services.put(s.id, s);
        }
        Si.Section[] nit = mTuner.table(Si.PID_NIT, Si.TABLE_NIT, -1, NIT_MS, mStop);
        if (nit != null) Si.numbers(nit, transport, new ArrayList<>(services.values()));

        List<Channel> out = new ArrayList<>();
        for (Map.Entry<Integer, Integer> p : programs.entrySet()) {
            Si.Service s = services.get(p.getKey());
            if (s != null && (s.hidden || s.scrambled)) continue;
            Si.Section[] pmt = mTuner.table(p.getValue(), Si.TABLE_PMT, p.getKey(), TABLE_MS, mStop);
            if (pmt == null) continue;
            boolean video = false, sound = false;
            for (Si.Stream stream : Si.pmt(pmt[0])) {
                video |= stream.video();
                sound |= !stream.video();
            }
            if (!video && !sound) continue;    // only data
            Channel c = new Channel();
            c.hz = hz;
            c.second = second;
            c.network = network;
            c.transport = transport;
            c.service = p.getKey();
            c.pmt = p.getValue();
            c.type = video ? 1 : 2;
            c.number = s == null ? 0 : s.number;
            c.name = s == null || s.name.isEmpty() ? "" + p.getKey() : s.name;
            out.add(c);
        }
        return out;
    }
}
