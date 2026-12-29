# Files from the TV

`./extract-files.py <dump>` fills `vendor/lge/o20n`. The dump folder has:

| Folder | What |
|---|---|
| `rootfs` | unpacked `rootfs.pak` of the C1 firmware 03.53.45 |
| `bsp` | `bsp` folder of the unpacked `bsppart.pak` |
| `modules` | `btmtk_usb.ko`, LG's Bluetooth driver, and `wlan_mt7668_usb.ko`, Google's version of MediaTek's Wi-Fi driver, both built from source and stripped |
| `amp` | `speakers.txt`, what LG's amplifier library sends to the speaker amplifiers of the OLED65C1. `o20n-amp start`, `mute` and `unmute` play it. init starts it when `persist.vendor.o20n.speakers` is 1 |
| `lgse` | `sound.bin`, LG's sound modes, equalizer and volume for the speakers of the OLED65C1: everything the sound library of webOS sends to the chip for each of them, recorded on a PC. `audio/lgse.h` describes the file. `persist.vendor.o20n.lgsound` 0 does without it. Not tried on the TV yet |
| `malisx2` | `vulkan.o20n.so`, the Mali driver built from source and stripped |
