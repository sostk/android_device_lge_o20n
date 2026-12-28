# android_device_lge_o20n

Android TV (LineageOS 22.2, Android 15) for the LG OLED C1 from 2021, LG's platform name `o20n` (SoC LG1212, 4 x Cortex-A55).

**Early work: it starts on the TV and plays video in tests, but it is not ready for daily use.**

- The TV's bootloader and flash stay untouched. The plan is to start the kernel with kexec from webOS and keep Android on a USB drive.
- The Mali draws everything, with the open driver malisx2 and the r17 Mali driver in the kernel: about 60 pictures a second on the TV. `androidboot.hardware.vulkan=pastel` on the kernel command line lets the processor draw instead, the emulator needs that.
- 22.2 because it is the newest LineageOS that still runs on 4.4 kernels.

| Repo | Folder in the source |
|---|---|
| `android_device_lge_o20n` | `device/lge/o20n` |
| `android_kernel_lge_o20n` | `kernel/lge/o20n` |
| `proprietary_vendor_lge_o20n` | `vendor/lge/o20n` |

## Kernel command line

| Option | Why |
|---|---|
| `androidboot.hardware=o20n` | picks `init.o20n.rc` and `fstab.o20n` |
| `androidboot.boot_devices=any` | gives the USB drive's partitions their names in `/dev/block/by-name` |
| `androidboot.selinux=permissive` | the security rules aren't finished |

## Screen

The GPU (or the processor) draws the whole picture, then `gralloc/framebuffer.cpp` shows it:

| `androidboot.o20n.fb_mode=` | How |
|---|---|
| nothing, or `direct` | the Mali draws straight into screen memory, nothing is copied. The kernel needs `FBDEV_IO_SCREENBUF_ALLOC` |
| `blocks` | copied by the processor into Arm's block format, slower. The normal way with `androidboot.hardware.vulkan=pastel` |
| `raw` | copied by the processor as plain rows |

## Video

`codec2/` uses the TV's own decoder. "Right" means every picture has the right checksum.

| Format | State |
|---|---|
| H.264 | right |
| HEVC, VP9, 8 and 10 bit | right, 10 bit comes out as 8 bit, 4K as 1080p |
| AV1 8 bit | right, 4K comes out as 1080p |
| AV1 10 bit | the TV gives the wrong 8 of the 10 bits, so Android's software decoder has to do it. Needs the patch below |

`androidboot.o20n.direct_video=1` shows the pictures without a copy and in real 4K. Not tried on the TV yet.

MPEG-2 (with MPEG-1) and MPEG-4 are decoded by Android's own software. `androidboot.o20n.mpeg=1` adds the TV's decoder for them, `androidboot.o20n.mpeg=raster` the same with pictures the processor can read directly. Not tried on the TV yet.

## Patches

Changes to Android itself are in `patches/`, the name starts with the folder they belong to:

    cd frameworks/av && git apply ../../device/lge/o20n/patches/frameworks_av-no-10bit-av1.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-no-dropbox-loop.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-bootanimation-in-time.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-first-click-counts.patch
    cd frameworks/native && git apply ../../device/lge/o20n/patches/frameworks_native-pointer-follows-hand.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-magic-remote.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-picture-sound.patch
    cd system/memory/lmkd && git apply ../../../device/lge/o20n/patches/system_memory_lmkd-old-kernel.patch

`no-dropbox-loop` and `bootanimation-in-time` make the start shorter: no endless error loop before the error log service runs, and the boot animation leaves pictures out when it is late. The home screen waits for its end.

## Picture and sound

The settings button of the remote opens a panel with picture and sound settings (`tuning/`), held down it opens Android's
settings. They are also in Android's settings under Display & Sound. Picture: modes, contrast, brightness, colour and tint of
videos, set in LG's picture driver by the kernel (`kdriver/core/pe/pe_settings.c`). Sound: modes, five bands, balance, night
mode and a delay, calculated in `audio/tone.h` for the speakers and ARC/eARC.

## Magic Remote

The remote is a Bluetooth input device, the driver is `drivers/hid/hid-lgmagic.c` in the kernel (MR19 to MR25), the buttons are
in `init-files/LG_Magic_Remote.kl`. It has to be paired with Android once. Shaking it from side to side shows the pointer, the
wheel then scrolls and clicks; an arrow button or 10 seconds without movement hide it again. The power button is infrared only.
"Magic Remote" in Android's settings (`magicremote/`, only there while one is connected) has the pointer, its speed, how hard to
shake, when it hides and what the app buttons open, and shows the model, batteries and firmware. The same settings in the kernel, while it runs or as
`hid_lgmagic_remote.sensitivity=...` in its options: `sensitivity`, `shake_speed`,
`shake_swings`, `pointer_timeout` and `pointer` in `/sys/module/hid_lgmagic_remote/parameters/`.

Standby: "Standby" in the TV settings (`tuning/`) says what the power button does. "Panel dark" is what webOS does for "Screen off" (hwcomposer/Standby.cpp), Android runs on. Off by default, not tried on the TV yet. "Deep standby" is only there with `androidboot.o20n.sleep=1 o20n_standby.allow_sleep=1` and not finished: the panel stays on. "Switch off after" needs `lg1k.ucom_off=1`.

## Soundbar

`hdmi/` is Android's HDMI service: CEC, the ports and ARC/eARC on HDMI 2. Stereo PCM only for now, and not tried with a real
soundbar yet. The kernel keeps the ports off until this service has written their EDID.

## Sound outputs

"Sound Out" on the sound page has the choices of webOS: TV speakers, Bluetooth, optical, HDMI (ARC and eARC), headphones, and the TV
speakers together with Bluetooth, optical or the headphones. `tuning/` tells Android (speaker, Bluetooth or soundbar) and
`audio/audio_hw.c` (which of the TV's own outputs). Not in: WiSA speakers and LG's phone app. The sound of an HDMI input can't go to
Bluetooth, it stays on the TV or the soundbar. Apart from
the TV speakers none has been tried on the TV yet.

## HDMI inputs

The INPUT button opens the list of the four HDMI inputs (`inputs/`). The picture goes from the plug to the screen without Android:
`hdmi/` gives Android a TV input for each port, and `hwcomposer/HdmiInput.cpp` puts the port on the TV's video plane behind the
menus. The sound goes through the decoder of the sound chip (`audio/audio_hw.c`); the bass, treble, balance and night settings
don't reach it. While a device is on the screen, the arrows, OK and BACK go to it through CEC. "HDMI Input Audio Format"
on the sound page (PCM at first) lets each port send Dolby Digital and Dolby Digital Plus, "Digital Sound Output" chooses what a
soundbar gets of it: the best it knows (Auto), stereo (PCM) or what comes (Pass Through). The speakers get it decoded.

HDR10 and HLG: `hdmi/` tells the devices that the TV takes them, `hwcomposer/Hdr.cpp` sets the display hardware to what comes in. The
curves and colours are LG's for the 65 inch C1, `/vendor/etc/hdr.bin`. The curve depends on the brightness the film was made for and
stays the same for the whole film, like webOS with dynamic tone mapping off.
HEVC films in Android's apps go the same way, but only with `androidboot.o20n.direct_video=1`: else Android turns them into a normal
picture. The decoder reads what kind of HDR it is from the stream (`codec2/Colours.h`), or takes what the file says. Not tried on the TV.
`androidboot.o20n.hdr=0` stops devices from sending it.

Dolby Vision from HDMI devices, off by default, `androidboot.o20n.dolby_vision=1` turns it on. The maths is LG's: `dolby/o20n-dolby.c` runs
the library from webOS, which waits until `hwcomposer/Hdr.cpp` calls the picture a Dolby one and then writes the tables for the panel. It
comes with webOS' C library and can only open the devices it needs. The picture mode is Cinema Home.
Films in Android's apps: with `androidboot.o20n.direct_video=1` as well there is a decoder for `video/dolby-vision`, kinds 5 and 8 (one
layer), without copy protection. It's the HEVC decoder. `codec2/Dolby.cpp` takes the numbers for every picture out of the stream and gives
them to the display next to the picture, as webOS does. An app that wants to draw the picture itself gets it without them, kind 5 then has
wrong colours. Tried with a pretend kernel only, not on the TV.

Not tried on the TV yet: the kernel leaves its HDMI driver out until then,
`lg1k.kdrv_skip=DEMOD_Init` on the command line loads it
(the soundbar needs it, too).

## Antenna

`tv/` is a TV input for the antenna socket (DVB-T, Australian channels). The Live TV app of Android shows it: channels with their numbers, guide, choice of sound. The search is in Live TV under Channel sources, Antenna.

- The tuner is used through Linux's normal `/dev/dvb` devices. The drivers for it are LG's, `init-files/o20n-tuner.sh` loads them with the same values webOS uses. That is off until it has been tried on the TV: `androidboot.o20n.tuner=1 lg1k.kdrv_skip=HDMI20_Init` on the command line switches it on. So far only the loading was tested, in an emulator, and the app with a pretend tuner.
- Pictures (MPEG-2, H.264, HEVC) go to Android's decoders. Android has none for the sound of TV channels, `tv/ffmpeg` is a small part of FFmpeg 7.1.1 (LGPL 2.1) for MP2, AC-3, E-AC-3 and AAC.
- Interlaced pictures are shown as half pictures and smoothed by LG's chip, only with `androidboot.o20n.direct_video=1`. `androidboot.o20n.fields=0` switches it off. Not tried on the TV yet.
- Subtitles: teletext (page 801 in Australia) and the ones sent as pictures, chosen in Live TV under Closed captions. Teletext letters follow Android's caption size.
- Missing: recording, encrypted channels.

## Google apps

Not in this repository and not in the ROM unless `vendor/gapps_tv` is there. MindTheGapps' TV version for Android 15 (their GitLab, branch `vic`) goes there, with Play services and `privapp-permissions-google-product.xml` from the `baklava` branch: the older Play services crash at every start when the storage isn't encrypted. Google's home screen and setup are used then. Google doesn't know this TV, so a new device has to be registered once at google.com/android/uncertified before signing in works.

## USB drive

16 GB or more. `usb/write-usb.sh` makes it on a PC, `new` erases the whole drive, `update` keeps apps and settings:

    sudo usb/write-usb.sh new /dev/sdX

| Partition | What |
|---|---|
| `c1_boot` | FAT, webOS can read it: kernel, `ramdisk.img`, `start-android.sh`, `logs/` |
| `c1_system`, `c1_vendor` | the ROM |
| `c1_userdata` | apps and settings |

`start-android.sh` runs on the TV from `c1_boot` and jumps from webOS into Android with kexec. It passes the options above and refuses
kernels that could write to the TV's flash. Debug builds keep the logs of the last 3 starts in `logs/`. They can contain
serial numbers and Wi-Fi names, so look through them before sharing.

## Files from the TV

`./extract-files.py <dump>` fills `vendor/lge/o20n`. The dump folder has:

| Folder | What |
|---|---|
| `rootfs` | unpacked `rootfs.pak` of the C1 firmware 03.53.45 |
| `bsp` | `bsp` folder of the unpacked `bsppart.pak` |
| `modules` | `btmtk_usb.ko`, LG's Bluetooth driver, and `wlan_mt7668_usb.ko`, Google's version of MediaTek's Wi-Fi driver, both built from source and stripped |
| `amp` | `speakers.txt`, what LG's amplifier library sends to the speaker amplifiers of the OLED65C1. `o20n-amp start`, `mute` and `unmute` play it. init starts it when `persist.vendor.o20n.speakers` is 1 |
| `lgse` | LG's sound modes for the speakers, one file each, made from `audio_se_default_default_TVSPK_LGSE.xml` in the firmware. Used when `persist.vendor.o20n.lgsound` is 1 (from the next start), see `audio/lgse.h`. Not tried on the TV yet |
| `malisx2` | `vulkan.o20n.so`, the Mali driver built from source and stripped |
