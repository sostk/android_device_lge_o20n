# HDR and Dolby Vision

When such a picture starts, in an app or on an HDMI input, a badge in the corner says "HDR", "HLG HDR" or "Dolby Vision" and the picture mode
for 4 seconds, like webOS (`tuning/`, `Badge.java`, the icons are LG's, from the vendor repo). It reads `vendor.o20n.picture_kind`: 0 normal, 1 HDR10, 2 HLG, 3 Dolby Vision.

## HDR10 and HLG

`hdmi/` tells the devices that the TV takes them, `hwcomposer/Hdr.cpp` sets the display hardware to what comes in. The
curves and colours are LG's for the 65 inch C1, `/vendor/etc/hdr.bin`. The curve depends on the brightness the film was made for and
stays the same for the whole film, like webOS with dynamic tone mapping off.
HEVC films in Android's apps go the same way, but only with `androidboot.o20n.direct_video=1`: else Android turns them into a normal
picture. The decoder reads what kind of HDR it is from the stream (`codec2/Colours.h`), or takes what the file says. Not tried on the TV.
VP9 with 10 bit, YouTube's HDR, goes the same way with the same switch. A VP9 stream has no word for HDR10 or HLG, so there the app
says it. Without the switch the decoder only offers 8 bit, and YouTube plays normal pictures.
`androidboot.o20n.hdr=0` stops devices from sending it.

## Dolby Vision

Dolby Vision from HDMI devices, tried on the TV with a Chromecast (low latency, 4K). `androidboot.o20n.dolby_vision=0` turns it off. The maths is LG's: `dolby/o20n-dolby.c` runs
the library from webOS, which waits until `hwcomposer/Hdr.cpp` calls the picture a Dolby one and then writes the tables for the panel. It
comes with webOS' C library and can only open the devices it needs. The picture mode is Cinema Home.
Films in Android's apps: with `androidboot.o20n.direct_video=1` as well there is a decoder for `video/dolby-vision`, kinds 5 and 8 (one
layer), without copy protection. It's the HEVC decoder. `codec2/Dolby.cpp` takes the numbers for every picture out of the stream and gives
them to the display next to the picture, as webOS does. An app that wants to draw the picture itself gets it without them, kind 5 then has
wrong colours. Tried with a pretend kernel only, not on the TV.
