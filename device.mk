PRODUCT_SHIPPING_API_LEVEL := 30
PRODUCT_CHARACTERISTICS := tv
TARGET_SCREEN_WIDTH := 1920
TARGET_SCREEN_HEIGHT := 1080
PRODUCT_USE_DYNAMIC_PARTITIONS := false
PRODUCT_ENFORCE_VINTF_MANIFEST := false   # the kernel is older than any version Android lists

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/rootdir/fstab.o20n:$(TARGET_COPY_OUT_RAMDISK)/fstab.o20n \
    $(LOCAL_PATH)/rootdir/fstab.o20n:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.o20n \
    $(LOCAL_PATH)/rootdir/init.o20n.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.o20n.rc \
    $(LOCAL_PATH)/rootdir/ueventd.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rc

# No Mali driver for Android exists for this TV, so everything is drawn by the processor for now
PRODUCT_PACKAGES += libEGL_angle libGLESv1_CM_angle libGLESv2_angle vulkan.pastel
PRODUCT_VENDOR_PROPERTIES += \
    ro.hardware.egl=angle \
    ro.hardware.vulkan=pastel \
    ro.opengles.version=196609 \
    ro.sf.lcd_density=320

PRODUCT_PACKAGES += \
    android.hardware.health-service.example \
    android.hardware.power-service.example \
    android.hardware.keymaster@4.1-service \
    android.hardware.gatekeeper-service.nonsecure

$(call inherit-product-if-exists, vendor/lge/o20n/o20n-vendor.mk)
