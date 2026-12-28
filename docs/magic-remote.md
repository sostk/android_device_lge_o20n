# Magic Remote

The remote is a Bluetooth input device, the driver is `drivers/hid/hid-lgmagic.c` in the kernel (MR19 to MR25), the buttons are
in `init-files/LG_Magic_Remote.kl`. It has to be paired with Android once. Shaking it from side to side shows the pointer, the
wheel then scrolls and clicks; an arrow button or 10 seconds without movement hide it again. The power button is infrared only.
"Magic Remote" in Android's settings (`magicremote/`, only there while one is connected) has the pointer, its speed, how hard to
shake, when it hides and what the app buttons open, and shows the model, batteries and firmware. The same settings in the kernel, while it runs or as
`hid_lgmagic_remote.sensitivity=...` in its options: `sensitivity`, `shake_speed`,
`shake_swings`, `pointer_timeout` and `pointer` in `/sys/module/hid_lgmagic_remote/parameters/`.
