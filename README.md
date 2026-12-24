# android_device_lge_o20n

Android TV (LineageOS 22.2, Android 15) for the LG OLED C1 from 2021, LG's platform name `o20n` (SoC LG1212, 4 x Cortex-A55).

**Early work: nothing here has been built or started on a TV yet.**

- The TV's bootloader and flash stay untouched. The plan is to start the kernel with kexec from webOS and keep Android on a USB drive.
- There is no Mali driver for Android on this TV, so the processor draws everything for now. Expect it to be slow.
- 22.2 because it is the newest LineageOS that still runs on 4.4 kernels.

| Repo | Folder in the source |
|---|---|
| `android_device_lge_o20n` | `device/lge/o20n` |
| `android_kernel_lge_o20n` | `kernel/lge/o20n` |
| `proprietary_vendor_lge_o20n` | `vendor/lge/o20n` |
