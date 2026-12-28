# Picture and sound

## Settings

The settings button of the remote opens a panel with picture and sound settings (`tuning/`), held down it opens Android's
settings. They are also in Android's settings under Display & Sound. Picture: modes, contrast, brightness, colour and tint of
videos, set in LG's picture driver by the kernel (`kdriver/core/pe/pe_settings.c`). Sound: modes, five bands, balance, night
mode and a delay, calculated in `audio/tone.h` for the speakers and ARC/eARC.

## Sound outputs

"Sound Out" on the sound page has the choices of webOS: TV speakers, Bluetooth, optical, HDMI (ARC and eARC), headphones, and the TV
speakers together with Bluetooth, optical or the headphones. `tuning/` tells Android (speaker, Bluetooth or soundbar) and
`audio/audio_hw.c` (which of the TV's own outputs). Not in: WiSA speakers and LG's phone app. The sound of an HDMI input can't go to
Bluetooth, it stays on the TV or the soundbar. Apart from
the TV speakers none has been tried on the TV yet.
