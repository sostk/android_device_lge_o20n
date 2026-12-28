# android_device_lge_o20n

Android TV (LineageOS 22.2, Android 15) for the LG OLED C1 from 2021, started from a USB drive. The TV's own bootloader and flash
stay untouched: webOS starts the kernel with kexec, and switching the TV off and on brings webOS back.

**Early work: it starts on the TV and plays video, but it is not ready for daily use.**

## Hardware

| | |
|---|---|
| Platform | `o20n`, SoC LG1212 |
| Processor | 4 x Cortex-A55 |
| GPU | Mali-G51, open driver malisx2 with the r17 driver in the kernel |
| Memory | about 2.6 GB for Android, LG's drivers keep 900 MB for themselves |
| Wi-Fi, Bluetooth | MediaTek MT7668, USB |
| Ports | 4 x HDMI (HDMI 2 with eARC), USB, optical, headphones, antenna |
| Kernel | LG's 4.4.84. 22.2 is the newest LineageOS that still runs on 4.4 |

## Building

| Repo | Folder in the source |
|---|---|
| `android_device_lge_o20n` | `device/lge/o20n` |
| `android_kernel_lge_o20n` | `kernel/lge/o20n` |
| `proprietary_vendor_lge_o20n` | `vendor/lge/o20n` |

1. Get the LineageOS 22.2 source and the three repos above.
2. Apply the [patches](docs/patches.md). [Google apps](docs/google-apps.md) are optional.
3. Build the ROM:

       source build/envsetup.sh
       lunch lineage_o20n-bp1a-userdebug
       m systemimage vendorimage ramdisk

4. Build the kernel on its own with gcc for aarch64, the ROM build doesn't do it: LG's settings plus
   `arch/arm64/configs/o20n_android.config`, the target is `Image`.

## Running

The USB drive needs 16 GB or more. `usb/write-usb.sh` makes it on a PC, `new` erases the whole drive, `update` keeps apps and settings:

    sudo usb/write-usb.sh new /dev/sdX

| Partition | What |
|---|---|
| `c1_boot` | FAT, webOS can read it: kernel, `ramdisk.img`, `start-android.sh`, `logs/` |
| `c1_system`, `c1_vendor` | the ROM |
| `c1_userdata` | apps and settings |

Then as root on the TV, in the folder of `c1_boot`, with somebody next to the TV:

    sh start-android.sh load && sh start-android.sh go AT-THE-TV

It jumps from webOS into Android with kexec, passes the options below and refuses kernels that could write to the TV's flash. Debug builds keep the logs of the last 3 starts in `logs/`. They can contain
serial numbers and Wi-Fi names, so look through them before sharing.

### Kernel command line

| Option | Why |
|---|---|
| `androidboot.hardware=o20n` | picks `init.o20n.rc` and `fstab.o20n` |
| `androidboot.boot_devices=any` | gives the USB drive's partitions their names in `/dev/block/by-name` |
| `androidboot.selinux=permissive` | the security rules aren't finished |

## More

- [Screen and video](docs/screen-and-video.md)
- [HDR and Dolby Vision](docs/hdr.md)
- [Picture and sound](docs/picture-and-sound.md)
- [HDMI and soundbar](docs/hdmi.md)
- [Antenna](docs/antenna.md)
- [Magic Remote](docs/magic-remote.md)
- [Standby](docs/standby.md)
- [Memory](docs/memory.md)
- [Google apps](docs/google-apps.md)
- [Patches to Android](docs/patches.md)
- [Files from the TV](docs/vendor-files.md)
