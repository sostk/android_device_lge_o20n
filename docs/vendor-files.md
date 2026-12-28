# Files from the TV

`./extract-files.py <dump>` fills `vendor/lge/o20n`. The dump folder has:

| Folder | What |
|---|---|
| `rootfs` | unpacked `rootfs.pak` of the C1 firmware 03.53.45 |
| `bsp` | `bsp` folder of the unpacked `bsppart.pak` |
| `modules` | `btmtk_usb.ko`, LG's Bluetooth driver, and `wlan_mt7668_usb.ko`, Google's version of MediaTek's Wi-Fi driver, both built from source and stripped |
| `amp` | `speakers.txt`, what LG's amplifier library sends to the speaker amplifiers of the OLED65C1. `o20n-amp start`, `mute` and `unmute` play it. init starts it when `persist.vendor.o20n.speakers` is 1 |
| `lgse` | LG's sound modes for the speakers, one file each, made from `audio_se_default_default_TVSPK_LGSE.xml` in the firmware. Used when `persist.vendor.o20n.lgsound` is 1 (from the next start), see `audio/lgse.h`. Not tried on the TV yet |
| `malisx2` | `vulkan.o20n.so`, the Mali driver built from source and stripped |
