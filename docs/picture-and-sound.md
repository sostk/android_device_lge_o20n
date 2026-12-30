# Picture and sound

## Settings

The settings button of the remote opens a panel with picture and sound settings (`tuning/`), held down it opens Android's
settings. They are also in Android's settings under Display & Sound.

## Picture

The modes and their values are the ones of webOS, with others for HDR. `tuning/` passes them on through `audio/audio_hw.c` as
`persist.vendor.o20n.picture`, `hwcomposer/PictureTables.cpp` gives them to the driver:

- Videos and HDMI inputs: contrast, brightness, colour, tint, sharpness, super resolution, noise reduction, MPEG noise reduction and
  smooth gradation. LG's driver goes back to its own values with every new kind of signal, the kernel counts that
  (`/sys/module/o20n_picture/parameters/resets`) and everything is sent again.
- Dynamic contrast (Off, Low, Medium, High), also only for videos and HDMI inputs: about 33 times a second `hwcomposer` reads from the
  driver how bright the picture is and sends a new brightness curve and colour gain. `ContrastCurve.h` has webOS's steps and rounding,
  on a PC it gives the same numbers as webOS's own program. Its tables are in `/vendor/etc/contrast.bin`, without it the driver's
  straight curve stays. "Off" still uses a curve, a gentle one, as in webOS.
- The whole screen, menus too: OLED light, colour temperature and gamma, all three in one gamma table. webOS sets the OLED light with
  a table in the panel (PLC). This is left alone: here the picture itself gets darker, 100 is what the panel does by itself.

The tables are in `/vendor/etc/picture.bin`, made on a PC with the library of webOS, and `/vendor/etc/white-balance.txt` has the
factory's white balance of one single TV. They aren't in this repository. Without the first one the driver keeps its own values,
without the second one white isn't neutral. Another TV has other numbers, webOS tells them:
`luna-send -n 1 luna://com.webos.service.pqcontroller/getWhiteBalance '{"colorTemp":"cool"}'`, then `medium` and `warm`.

Each HDMI input has its own mode and values, and its own sound mode, the apps share one; `inputs/` tells `tuning/` which input is on
the screen. "Apply to all inputs" is webOS's too. As in webOS there is one mode for normal pictures, one
for HDR and one for Dolby Vision; the page changes the one that is on the screen (`vendor.o20n.picture_range`).

"Eye Comfort Mode" is webOS's: one switch for everything, the colour temperature goes to -70, warmer than the menu's -50 (green 0.9 and
blue 0.7 times the factory's warm white).

Not in: gamut, dynamic colour, object contrast. The new values haven't been seen on the TV yet.

## Sound

The speakers sound like in webOS, because they get the same from the same chip: its sound engine does the modes, the equalizer
("My own"), auto volume, virtual surround (Standard only) and the volume with webOS's 100 steps and its three curves
(Volume Control: Low, Medium, High). `tuning/` says what is wanted,
`audio/audio_hw.c` sends the tables of `/vendor/etc/sound.bin` (`audio/lgse.h`), which aren't in this repository. That goes for apps
and for HDMI inputs.

Optical, headphones and soundbars go around the sound engine, as in webOS: the modes change nothing there. The bands, balance, auto
volume and the delay are calculated in `audio/tone.h`, also bands added to one of LG's modes.

Not in: AI Sound, Dolby Atmos in the speakers.

## Sound outputs

"Sound Out" on the sound page has the choices of webOS: TV speakers, Bluetooth, optical, HDMI (ARC and eARC), headphones, and the TV
speakers together with Bluetooth, optical or the headphones. `tuning/` tells Android (speaker, Bluetooth or soundbar) and
`audio/audio_hw.c` (which of the TV's own outputs). Not in: WiSA speakers and LG's phone app. The sound of an HDMI input can't go to
Bluetooth, it stays on the TV or the soundbar. Apart from
the TV speakers none has been tried on the TV yet.
