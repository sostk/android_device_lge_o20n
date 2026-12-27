package org.o20n.tv;

/** jni/native.c. Errors are negative numbers of Linux. */
final class Native {
    static final int LOCKED = 0x10, GAVE_UP = 0x20;
    static final int EBUSY = 16, EOVERFLOW = 75;

    static {
        System.loadLibrary("o20ntv");
    }

    private Native() {}

    static native int tune(int frontend, long hz, int bandwidth, boolean second);

    static native int status(int frontend);

    static native int[] signal(int frontend);

    static native int source(int demux, boolean wires);

    static native int sections(int demux, int pid, int table, int mask);

    static native int packets(int demux, int pid);

    static native int stop(int demux);

    static native int read(int demux, byte[] buffer, int ms);

    static native long soundOpen(int codec);

    static native void soundClose(long sound);

    static native void soundReset(long sound);

    static native int soundDecode(long sound, byte[] data, int size, long pts, short[] out, long[] info);
}
