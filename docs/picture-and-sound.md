# Picture and sound

## Settings

The settings button of the remote opens a panel with picture and sound settings (`tuning/`), held down it opens Android's
settings. They are also in Android's settings under Display & Sound. Sound: modes, five bands, balance, night mode and a delay,
calculated in `audio/tone.h` for the speakers and ARC/eARC.

## Picture

The modes and their values are the ones of webOS, with others for HDR. `tuning/` passes them on through `audio/audio_hw.c` as
`persist.vendor.o20n.picture`, `hwcomposer/PictureTables.cpp` gives them to the driver:

- Videos and HDMI inputs: contrast, brightness, colour, tint, sharpness, super resolution, noise reduction, MPEG noise reduction and
  smooth gradation. LG's driver goes back to its own values with every new kind of signal, the kernel counts that
  (`/sys/module/o20n_picture/parameters/resets`) and everything is sent again.
- The whole screen, menus too: OLED light, colour temperature and gamma, all three in one gamma table. webOS sets the OLED light with
  a table in the panel (PLC). This is left alone: here the picture itself gets darker, 100 is what the panel does by itself.

The tables are in `/vendor/etc/picture.bin`, made on a PC with the library of webOS, and `/vendor/etc/white-balance.txt` has the
factory's white balance of one single TV. Both aren't in this repository. Without the first one the driver keeps its own values,
without the second one white isn't neutral. Another TV has other numbers, webOS tells them:
`luna-send -n 1 luna://com.webos.service.pqcontroller/getWhiteBalance '{"colorTemp":"cool"}'`, then `medium` and `warm`.

Not in: gamut, dynamic contrast, dynamic colour, and a mode for each input. The new values haven't been seen on the TV yet.

## Sound outputs

"Sound Out" on the sound page has the choices of webOS: TV speakers, Bluetooth, optical, HDMI (ARC and eARC), headphones, and the TV
speakers together with Bluetooth, optical or the headphones. `tuning/` tells Android (speaker, Bluetooth or soundbar) and
`audio/audio_hw.c` (which of the TV's own outputs). Not in: WiSA speakers and LG's phone app. The sound of an HDMI input can't go to
Bluetooth, it stays on the TV or the soundbar. Apart from
the TV speakers none has been tried on the TV yet.
