# HDMI

## Inputs

The INPUT button opens the list of the four HDMI inputs (`inputs/`), so does the first line behind the settings button: the newer Magic Remotes have no INPUT button. The picture goes from the plug to the screen without Android:
`hdmi/` gives Android a TV input for each port, and `hwcomposer/HdmiInput.cpp` puts the port on the TV's video plane behind the
menus. The sound goes through the decoder of the sound chip (`audio/audio_hw.c`); the bass, treble, balance and night settings
don't reach it. While a device is on the screen, the arrows, OK and BACK go to it through CEC. "HDMI Input Audio Format"
on the sound page (PCM at first) lets each port send Dolby Digital and Dolby Digital Plus, "Digital Sound Output" chooses what a
soundbar gets of it: the best it knows (Auto), stereo (PCM) or what comes (Pass Through). The speakers get it decoded.

The sockets are wired backwards: HDMI 1 on the back is port 4 of the chip (`hdmi/sockets.h`).

Copy protection (HDCP): `hdcp/o20n-hdcp.c` runs once at start. LG's library takes the TV's own keys out of the TV's secure store and the
program hands them to the HDMI driver, like webOS does. It opens that one partition only to read, and the keys are never saved or printed.
HDCP 1.4 works. HDCP 2.x, which a PlayStation 5 wants with "Enable HDCP" on, is done by LG's closed module `linux_hld_module.ko`, loaded just
before the keys (needs `CONFIG_MODULE_FORCE_LOAD`). Not tried on the TV yet.
`androidboot.o20n.hdcp=0` turns all of it off, `androidboot.o20n.hdcp=1.4` only the new kind. LG's driver writes the key's public ID to the kernel log, so don't share such a log.

The video window starts black and stays black until `V4L2_CID_BG_COLOR` 0 is sent to `/dev/video30`. The composer does that for HDMI and
for decoded video once the first picture is in place.

No picture seen on the TV yet: the kernel leaves its HDMI driver out until then,
`lg1k.kdrv_skip=DEMOD_Init` on the command line loads it
(the soundbar needs it, too).

## Soundbar, ARC and eARC

`hdmi/` is Android's HDMI service: CEC, the ports and ARC/eARC on HDMI 2. Stereo PCM only for now, and not tried with a real
soundbar yet. The kernel keeps the ports off until this service has written their EDID.

## The row on the home screen

`inputs/HomeRow.java` puts a row with a card for each input on Google's home app, with the name of what is plugged in: from CEC, else
from the picture signal (`vendor.o20n.hdmi_name.<port>`, written by `hdmi/`). Android doesn't keep that app running, so `tuning/`, which
always runs, tells it about changes. The app is privileged because only then may it show its row; hidden by the user it stays hidden.
`overlay/packages/apps/LineageCustomizer` turns on the inputs button at the top right.
