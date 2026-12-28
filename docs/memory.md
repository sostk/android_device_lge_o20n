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

What was closed and why: `logcat -s lowmemorykiller`.
