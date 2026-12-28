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

## Video

`codec2/` uses the TV's own decoder. "Right" means every picture has the right checksum.

| Format | State |
|---|---|
| H.264 | right |
| HEVC, VP9, 8 and 10 bit | right, 10 bit comes out as 8 bit, 4K as 1080p |
| AV1 8 bit | right, 4K comes out as 1080p |
| AV1 10 bit | the TV gives the wrong 8 of the 10 bits, so Android's software decoder has to do it. Needs the patch below |

`androidboot.o20n.direct_video=1` shows the pictures without a copy and in real 4K. Not tried on the TV yet.

MPEG-2 (with MPEG-1) and MPEG-4 are decoded by Android's own software. `androidboot.o20n.mpeg=1` adds the TV's decoder for them, `androidboot.o20n.mpeg=raster` the same with pictures the processor can read directly. Not tried on the TV yet.
