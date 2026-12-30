PRODUCT_SHIPPING_API_LEVEL := 30
PRODUCT_CHARACTERISTICS := tv
TARGET_SCREEN_WIDTH := 1920
TARGET_SCREEN_HEIGHT := 1080
PRODUCT_USE_DYNAMIC_PARTITIONS := false
# the kernel is older than any version Android lists
PRODUCT_ENFORCE_VINTF_MANIFEST := false
PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS := false

$(call inherit-product, $(SRC_TARGET_DIR)/product/emulated_storage.mk)
$(call inherit-product, frameworks/native/build/phone-xhdpi-2048-dalvik-heap.mk)

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init-files/fstab.o20n:$(TARGET_COPY_OUT_RAMDISK)/fstab.o20n \
    $(LOCAL_PATH)/init-files/fstab.o20n:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.o20n \
    $(LOCAL_PATH)/init-files/init.o20n.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.o20n.rc \
    $(LOCAL_PATH)/init-files/LG_remote_and_TV_buttons.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/LG_remote_and_TV_buttons.kl \
    $(LOCAL_PATH)/init-files/LG_Magic_Remote.idc:$(TARGET_COPY_OUT_VENDOR)/usr/idc/LG_Magic_Remote.idc \
    $(LOCAL_PATH)/init-files/LG_Magic_Remote.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/LG_Magic_Remote.kl \
    $(LOCAL_PATH)/init-files/o20n-log.sh:$(TARGET_COPY_OUT_VENDOR)/etc/o20n-log.sh \
    $(LOCAL_PATH)/init-files/o20n-setup.sh:$(TARGET_COPY_OUT_VENDOR)/etc/o20n-setup.sh \
    $(LOCAL_PATH)/init-files/o20n-tuner.sh:$(TARGET_COPY_OUT_VENDOR)/bin/o20n-tuner \
    $(LOCAL_PATH)/init-files/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# Android sorts programs of devices that started with version 11 into groups of a kernel feature LG's kernel doesn't have, and
# then nothing was sorted at all. These are Android 15's own rules for the same names
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init-files/task_profiles.json:$(TARGET_COPY_OUT_VENDOR)/etc/task_profiles.json

# Reads the files of the start in one go, off by default (preload/o20n-preload.rc)
PRODUCT_PACKAGES += o20n-preload

# Compiled at build time. Without a profile the build only checks an app, and then the TV's slow processor interprets it.
PRODUCT_DEXPREOPT_SPEED_APPS += \
    Catapult \
    ContactsProvider \
    LeanbackIME \
    LineageSettingsProvider \
    MediaProviderLegacy \
    NetworkStack \
    PackageInstaller_tv \
    GoogleServicesFramework \
    TvProvider

# Compiled by a list of the code that really ran (docs/memory.md): 25 instead of 153 MB. LiveTv, TvSettingsTwoPanel and TvSystemUI
# have theirs in profiles/, the Google apps next to them in vendor/gapps_tv/profiles. Without a list they are compiled whole.
$(foreach a,AtvRemoteService TVLauncher TVRecommendations,\
    $(if $(wildcard vendor/gapps_tv/profiles/$(a).prof),,$(eval PRODUCT_DEXPREOPT_SPEED_APPS += $(a))))
# LineageOS sets speed: Android would compile all of the system interface again when the TV is idle
PRODUCT_PRODUCT_PROPERTIES += dalvik.vm.systemuicompilerfilter=speed-profile
# The volume has the steps of webOS
PRODUCT_PRODUCT_PROPERTIES += ro.config.media_vol_steps=100 ro.config.media_vol_default=10

# Graphics: apps -> ANGLE (OpenGL ES) -> Vulkan. Vulkan is the Mali driver from the vendor tree. With
# androidboot.hardware.vulkan=pastel on the kernel command line it is SwiftShader (drawn by the processor), for the emulator.
PRODUCT_REQUIRES_INSECURE_EXECMEM_FOR_SWIFTSHADER := true
PRODUCT_PACKAGES += \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle \
    vulkan.pastel \
    vulkan.o20n_32_symlink \
    gralloc.o20n \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.mapper@2.0-impl \
    android.hardware.graphics.composer@2.1-service.o20n
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.compute.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_1.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.vulkan.version.xml

# The 4.4 kernel can't do the newer userfaultfd memory cleanup of Java programs. Without this line the whole system is
# compiled again on the TV at the first start.
PRODUCT_ENABLE_UFFD_GC := false

# The key storage service refuses to start its work without these dates
VENDOR_SECURITY_PATCH = $(PLATFORM_SECURITY_PATCH)
BOOT_SECURITY_PATCH = $(PLATFORM_SECURITY_PATCH)

# Services that only pretend or work in software, until the real hardware is supported
PRODUCT_PACKAGES += \
    android.hardware.health-service.example \
    android.hardware.power-service.example \
    android.hardware.security.keymint-service.nonsecure \
    com.android.hardware.gatekeeper.nonsecure \
    android.hardware.usb-service.example \
    android.hardware.drm@latest-service.clearkey

# HDMI: CEC and the soundbar connection (ARC, eARC) on HDMI 2
PRODUCT_PACKAGES += android.hardware.tv.hdmi-service.o20n

# settings of the Magic Remote, in Android's settings while one is connected
PRODUCT_PACKAGES += MagicRemoteSettings MagicRemoteOverlay

DEVICE_PACKAGE_OVERLAYS += $(LOCAL_PATH)/overlay

# programs that don't start after every boot anymore
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/sysconfig/o20n-quiet-start.xml:$(TARGET_COPY_OUT_SYSTEM_EXT)/etc/sysconfig/o20n-quiet-start.xml

# picture and sound modes and values, in the settings under Display and sound
PRODUCT_PACKAGES += PictureSoundSettings

# HDMI inputs, opened with the INPUT button
PRODUCT_PACKAGES += HdmiInputs HomeRowOverlay
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.hdmi.cec.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.hdmi.cec.xml

# "webOS" on the home screen: back to webOS (switch/, with the app for webOS that starts Android)
PRODUCT_PACKAGES += SwitchToWebos

# the antenna socket (tv/), and the app that shows it
PRODUCT_PACKAGES += AntennaTv LiveTv

# Sound: the TV's speakers (audio/audio_hw.c, silent until persist.vendor.o20n.speakers is 1), a soundbar, Bluetooth and USB
PRODUCT_PACKAGES += \
    android.hardware.audio.service \
    android.hardware.audio@7.0-impl \
    android.hardware.audio.effect@7.0-impl \
    android.hardware.bluetooth.audio-impl \
    audio.bluetooth.default \
    audio.primary.o20n \
    audio.r_submix.default \
    audio.usb.default \
    audio_dsp0.bin_symlink \
    audio_dsp1.bin_symlink \
    o20n-amp

# video decoder
PRODUCT_PACKAGES += \
    o20n-fwload \
    android.hardware.media.c2-service.o20n
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/codec2/media_codecs.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs.xml
PRODUCT_PACKAGES_DEBUG += \
    o20n-codec-test

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/bluetooth_audio_policy_configuration_7_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration_7_0.xml \
    $(LOCAL_PATH)/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    frameworks/av/media/libeffects/data/audio_effects.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_effects.xml \
    frameworks/native/data/etc/android.hardware.ethernet.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.ethernet.xml \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.host.xml

# Bluetooth: Android's standard service, talks to LG's driver through /dev/stpbt (see vendor.prop)
PRODUCT_PACKAGES += android.hardware.bluetooth-service.default
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml

# Wi-Fi: the driver is loaded in init.o20n.rc
PRODUCT_PACKAGES += \
    wpa_supplicant
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init-files/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.direct.xml

# Soong namespaces
PRODUCT_SOONG_NAMESPACES += $(LOCAL_PATH)

$(call inherit-product, vendor/lge/o20n/o20n-vendor.mk)

# Google apps, only when they were fetched (see docs/google-apps.md)
$(call inherit-product-if-exists, vendor/gapps_tv/arm64/arm64-vendor.mk)
ifneq ($(wildcard vendor/gapps_tv/profiles),)
PRODUCT_DEX_PREOPT_PROFILE_DIR := vendor/gapps_tv/profiles
endif
