# Antenna

`tv/` is a TV input for the antenna socket (DVB-T, Australian channels). The Live TV app of Android shows it: channels with their numbers, guide, choice of sound. The search is in Live TV under Channel sources, Antenna.

- The tuner is used through Linux's normal `/dev/dvb` devices. The drivers for it are LG's, `init-files/o20n-tuner.sh` loads them with the same values webOS uses. That is off until it has been tried on the TV: `androidboot.o20n.tuner=1 lg1k.kdrv_skip=HDMI20_Init` on the command line switches it on. So far only the loading was tested, in an emulator, and the app with a pretend tuner.
- Pictures (MPEG-2, H.264, HEVC) go to Android's decoders. Android has none for the sound of TV channels, `tv/ffmpeg` is a small part of FFmpeg 7.1.1 (LGPL 2.1) for MP2, AC-3, E-AC-3 and AAC.
- Interlaced pictures are shown as half pictures and smoothed by LG's chip, only with `androidboot.o20n.direct_video=1`. `androidboot.o20n.fields=0` switches it off. Not tried on the TV yet.
- Subtitles: teletext (page 801 in Australia) and the ones sent as pictures, chosen in Live TV under Closed captions. Teletext letters follow Android's caption size.
- Missing: recording, encrypted channels.
