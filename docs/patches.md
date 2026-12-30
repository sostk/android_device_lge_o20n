# Patches

Changes to Android itself are in `patches/`, the name starts with the folder they belong to:

    cd external/angle && git apply ../../device/lge/o20n/patches/external_angle-es3-without-transform-feedback.patch
    cd frameworks/av && git apply ../../device/lge/o20n/patches/frameworks_av-no-10bit-av1.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-no-dropbox-loop.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-bootanimation-in-time.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-first-click-counts.patch
    cd frameworks/base && git apply ../../device/lge/o20n/patches/frameworks_base-tv-input-no-freeze.patch
    cd frameworks/native && git apply ../../device/lge/o20n/patches/frameworks_native-pointer-follows-hand.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-magic-remote.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-picture-sound.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-model-name.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-pair-magic-remote.patch
    cd packages/apps/TV && git apply ../../../device/lge/o20n/patches/packages_apps_TV-code-list.patch
    cd packages/apps/TV && git apply ../../../device/lge/o20n/patches/packages_apps_TV-start-only-when-needed.patch
    cd packages/apps/TvSettings && git apply ../../../device/lge/o20n/patches/packages_apps_TvSettings-code-list.patch
    cd packages/apps/TvSystemUI && git apply ../../../device/lge/o20n/patches/packages_apps_TvSystemUI-code-list.patch
    cd system/memory/lmkd && git apply ../../../device/lge/o20n/patches/system_memory_lmkd-old-kernel.patch

`no-dropbox-loop` and `bootanimation-in-time` make the start shorter: no endless error loop before the error log service runs, and the boot animation leaves pictures out when it is late. The home screen waits for its end.

`model-name` shows the TV's full name and size on the "About" page. `usb/start-android.sh` takes the name from webOS's boot settings.

`frameworks_native-pointer-follows-hand` adds two settings for `LG_Magic_Remote.idc`: no acceleration, and no waking up when the remote only moves.

`pair-magic-remote` shows the Magic Remote on the "Add accessory" page: it doesn't say what kind of device it is, only its name does.

The three `code-list` patches point the build to `profiles/`, see [memory](memory.md).

`frameworks_base-tv-input-no-freeze`: when a cable changed while its input was on the screen, Android waited for its own lock and the watchdog restarted it.
