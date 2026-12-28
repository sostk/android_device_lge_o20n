# HDMI

## Inputs

The INPUT button opens the list of the four HDMI inputs (`inputs/`). The picture goes from the plug to the screen without Android:
`hdmi/` gives Android a TV input for each port, and `hwcomposer/HdmiInput.cpp` puts the port on the TV's video plane behind the
menus. The sound goes through the decoder of the sound chip (`audio/audio_hw.c`); the bass, treble, balance and night settings
don't reach it. While a device is on the screen, the arrows, OK and BACK go to it through CEC. "HDMI Input Audio Format"
on the sound page (PCM at first) lets each port send Dolby Digital and Dolby Digital Plus, "Digital Sound Output" chooses what a
soundbar gets of it: the best it knows (Auto), stereo (PCM) or what comes (Pass Through). The speakers get it decoded.

Not tried on the TV yet: the kernel leaves its HDMI driver out until then,
`lg1k.kdrv_skip=DEMOD_Init` on the command line loads it
(the soundbar needs it, too).

## Soundbar, ARC and eARC

`hdmi/` is Android's HDMI service: CEC, the ports and ARC/eARC on HDMI 2. Stereo PCM only for now, and not tried with a real
soundbar yet. The kernel keeps the ports off until this service has written their EDID.
