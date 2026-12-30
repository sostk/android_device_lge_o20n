# Screen and video

## Screen

The Mali draws everything, about 60 pictures a second on the TV. `androidboot.hardware.vulkan=pastel` on the kernel command line lets the
processor draw instead, the emulator needs that.

The GPU (or the processor) draws the whole picture, then `gralloc/framebuffer.cpp` shows it:

| `androidboot.o20n.fb_mode=` | How |
|---|---|
| nothing, or `direct` | the Mali draws straight into screen memory, nothing is copied. The kernel needs `FBDEV_IO_SCREENBUF_ALLOC` |
| `blocks` | copied by the processor into Arm's block format, slower. The normal way with `androidboot.hardware.vulkan=pastel` |
| `raw` | copied by the processor as plain rows |

### 50 Hz

Videos with 25 or 50 pictures a second jerk on a 60 Hz screen, because every fifth picture stays longer. With `androidboot.o20n.panel_clock=1`
Android can choose between 60 and 50 Hz, and it chooses 50 when an app says that its video has such a rate (`Surface.setFrameRate`). The kernel needs `/dev/o20n_panel`:

- it passes 50 on to LG's driver with the same function that LG uses for a 50 Hz HDMI input. The panel then runs at 100 instead of 120
- it tells when the panel starts a new picture. Android's timing follows that, not a timer

If the panel doesn't do what it was told, a timer takes over and `logcat -s panelclock.o20n` says so. Not tried on the TV yet, so it is off.
Android's setting `min_refresh_rate` must not be 60, else it never chooses 50.

## Video

`codec2/` uses the TV's own decoder. "Right" means every picture has the right checksum.

| Format | State |
|---|---|
| H.264 | right |
| HEVC, VP9, 8 and 10 bit | right, 10 bit comes out as 8 bit, 4K as 1080p |
| AV1 8 bit | right, 4K comes out as 1080p |
| AV1 10 bit | the TV gives the wrong 8 of the 10 bits, so Android's software decoder has to do it. Needs the patch below |

`androidboot.o20n.direct_video=1` shows the pictures without a copy and in real 4K. Not tried on the TV yet.

Without it the way to the screen takes 60 pictures a second. `codec2/CatchUp.h` leaves some out when a video with 50 or 60 is behind its
sound, or played faster (1.5x are 90): the player says how many it wants with its "operating rate".

MPEG-2 (with MPEG-1) and MPEG-4 are decoded by Android's own software. `androidboot.o20n.mpeg=1` adds the TV's decoder for them, `androidboot.o20n.mpeg=raster` the same with pictures the processor can read directly. Not tried on the TV yet.
