# Standby

"Standby" in the TV settings (`tuning/`) says what the power button does. "Panel dark" is what webOS does for "Screen off" (hwcomposer/Standby.cpp), Android runs on. That is the default, not tried on the TV yet. Moving the Magic Remote doesn't switch the screen on again, its buttons and the wheel do (`cursor.wakeOnMove`). "Deep standby" is only there with `androidboot.o20n.sleep=1 o20n_standby.allow_sleep=1`, see below. The power button also starts a countdown of about 10 s in the TV's control chip, then the power is gone; the kernel tells it to stay on (`ucom_keep_on`). Held down for 8 s the kernel stops answering that chip, which then restarts the TV. "Switch off after" needs `lg1k.ucom_off=1`.

"Sleep Timer" (`tuning/`, webOS's steps from 10 to 240 minutes) does the same as the power button when its time is over, and says so a minute before. "Screen off, sound goes on" puts a black window over everything, so apps and HDMI inputs play on. Any button brings the picture back, only the volume buttons don't. Neither has been tried on the TV yet.

## Deep standby

Only the memory keeps its power. Written and tested on the PC with a pretend panel and control chip, never tried on the TV, so it is locked.

The kernel (`ucom_o20_standby.c`, `ucom_o20_panel.c`) does what webOS does, in its order and with its waits:

1. picture black, 24 V of the pixels off, the panel's driver stage off, its signal off, its supply off
2. the control chip is told that the TV sleeps and which keys wake it, then the processor sleeps
3. after waking up: supply, signal, 24 V, driver stage. The picture stays black until the panel says that it is ready, at most 7 s

If the control chip refuses the first step, nothing happened and the TV stays on. If the sleep fails or the panel doesn't get ready, everything of the panel is switched off again and Android with it; the TV then starts with webOS.

The chip forgets all values in its sleep. The kernel counts (`wakes`), hwcomposer then sends white balance, gamma, OLED Light and burn-in protection again and sets `vendor.o20n.wakes`. That makes the sound driver connect its output from the beginning, and the HDMI keys are loaded again.

To test the panel without a sleep: `echo 1 > /sys/module/o20n_standby/parameters/panel` switches it off and on again after 5 s.
