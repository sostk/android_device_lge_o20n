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
    $(LOCAL_PATH)/rootdir/fstab.o20n:$(TARGET_COPY_OUT_RAMDISK)/fstab.o20n \
    $(LOCAL_PATH)/rootdir/fstab.o20n:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.o20n \
    $(LOCAL_PATH)/rootdir/init.o20n.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.o20n.rc \
    $(LOCAL_PATH)/rootdir/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# Graphics. There is no Mali driver for Android for this TV, so the processor draws everything:
# apps -> ANGLE (OpenGL ES on Vulkan) -> SwiftShader (Vulkan on the processor)
PRODUCT_SOONG_NAMESPACES += device/generic/goldfish-opengl external/mesa3d device/generic/goldfish
PRODUCT_REQUIRES_INSECURE_EXECMEM_FOR_SWIFTSHADER := true
PRODUCT_PACKAGES += \
    libEGL_angle \
    libGLESv1_CM_angle \
    libGLESv2_angle \
    vulkan.pastel \
    android.hardware.graphics.allocator-service.minigbm \
    mapper.minigbm \
    android.hardware.graphics.composer3-service.ranchu
PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.vulkan=pastel \
    ro.hardware.gralloc=minigbm \
    ro.opengles.version=196609 \
    ro.sf.lcd_density=320 \
    ro.vendor.hwcomposer.mode=client \
    ro.vendor.hwcomposer.display_finder_mode=drm \
    ro.surface_flinger.running_without_sync_framework=true \
    ro.surface_flinger.supports_background_blur=0 \
    debug.hwui.renderer=skiagl \
    debug.renderengine.backend=skiaglthreaded \
    debug.sf.nobootanimation=0

# Services that only pretend or work in software, until the real hardware is supported
PRODUCT_PACKAGES += \
    android.hardware.health-service.example \
    android.hardware.power-service.example \
    android.hardware.security.keymint-service.nonsecure \
    android.hardware.gatekeeper-service.nonsecure \
    android.hardware.usb-service.example \
    android.hardware.drm@latest-service.clearkey

# Sound: none yet
PRODUCT_PACKAGES += \
    android.hardware.audio.service \
    android.hardware.audio@7.0-impl \
    android.hardware.audio.effect@7.0-impl \
    audio.primary.default \
    audio.r_submix.default \
    audio.usb.default
PRODUCT_COPY_FILES += \
    frameworks/av/services/audiopolicy/config/audio_policy_configuration_generic.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    frameworks/av/media/libeffects/data/audio_effects.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_effects.xml \
    frameworks/native/data/etc/android.hardware.ethernet.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.ethernet.xml \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.host.xml

# adb over the network from the first start, there is no USB cable to the TV
PRODUCT_PRODUCT_PROPERTIES += persist.adb.tcp.port=5555

$(call inherit-product-if-exists, vendor/lge/o20n/o20n-vendor.mk)
