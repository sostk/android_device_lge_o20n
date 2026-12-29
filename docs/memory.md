# Memory

LG's drivers keep 900 MB for themselves, Android gets about 2.6 GB, and everything is read from a slow USB drive. When memory is full, programs
are thrown out and read again all the time, and the TV crawls. Against that:

- **Low-memory profile**: `atv_lowram_defaults.mk`, Google's own for Android TV (`ro.config.low_ram=true`): fewer background services,
  smaller pictures of recent apps, a thriftier memory allocator, system programs compiled by profile.
- **Without a limit per app** (`ro.config.per_app_memcg=false`). The profile would switch it on, but this old kernel then throws out memory that
  is still needed: four times as many page faults that had to wait in the emulator.
- **Closing apps**: Android's `lmkd` wants a signal that 4.4 doesn't have. With the [patch](patches.md) the kernel's older one only says when to
  look, then `lmkd` decides like on new devices: too little free, or too much of the file cache read again (`ro.lmk.thrashing_limit`, 4 % a
  second. The normal 30 to 100 % is more than a USB drive can read). Apps nobody uses go first.
- **Compressed memory**: 1 GB zram with lz4, in `init-files/fstab.o20n`.
- **Processor**: background work gets a twentieth of what the app on the screen gets, `init-files/task_profiles.json`.

- **Compressed system** (optional): LZ4 in blocks of 128 KB, 1.1 GB instead of 1.9. Nearly all of Android's reads are small and a USB stick manages only
  380 of them a second. In the emulator with a drive as slow as the stick, a start reads 30 % less. Made from the finished image with
  `squash/squash.py`, `squash/check.py` compares the two. Needs kernel 336ecbab or newer. How much time the TV needs to unpack is not measured yet.

- Google Cast can't be kept from starting: voice search starts it too when its own start receivers are off. Tried and measured, no gain.
- **Files of the start in one go** (off, boot option `androidboot.o20n.preload=1`): `preload/o20n-preload` reads 350 MB in the order Android needs them,
  while memory is still free. The list comes from a recorded start, `preload/make-list.py`. Best with a compressed system that is sorted the same way
  (`-sort`).

- **Only the code that runs is compiled** for six big apps (system interface, Live TV, home screen, Settings, recommendations, remote service):
  25 MB instead of 153. Measured in QEMU at the speed of the USB drive: opening five apps the first time 72 to 84 s (five runs) instead of 84 to 91 (two runs),
  50 to 85 MB more free memory after the start, hardly any swapping. Opening them again was not clearly faster.
  - `profiles/record-use.sh` runs in the emulator (`prepare`, then the parts, then `save`), `profiles/use-profile.py` turns a recording into a list.
    Everything that ran is marked hot, because with low memory the compiler takes only hot code.
  - Our own apps have text lists that survive changes of the app. The lists of the Google apps only fit one exact version, record them again
    after an update.
  - Live TV: all of the app's own code is in the list, watching a channel can't be recorded in QEMU.

- **Programs that only help during the start** are closed 90 seconds after it (`tuning/`, `Tidy.java`). Android itself only did it when memory ran out:
  seven of them in the two seconds when a YouTube video began, and its picture stood still for four. That this was the reason is not proven.

- **Fewer programs after the start**: in the first minute some 25 small programs started, each read from the USB drive, while the processor had nothing
  to do and an app that was opened stood still for 20 seconds. `sysconfig/o20n-quiet-start.xml` lists the ones that have nothing to do on a TV. They still start
  when something asks for them. The Magic Remote's settings only start with the TV if something was changed there.

- **Few writes**: while a USB stick writes, everything that wants to read waits, sometimes for seconds. The logs of debug builds go to the stick every 2 to 5
  seconds only in the first 3 minutes, then every 15 to 60. A warning in LG's video driver wrote 3 MB of kernel log a minute while a video played, fixed in the kernel.

What was closed and why: `logcat -s lowmemorykiller`.
