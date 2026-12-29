DEVICE_PATH := device/lge/o20n

TARGET_BOARD_PLATFORM := o20n

# 4 x Cortex-A55
TARGET_ARCH := arm64
TARGET_ARCH_VARIANT := armv8-2a
TARGET_CPU_ABI := arm64-v8a
TARGET_CPU_VARIANT := cortex-a55
TARGET_2ND_ARCH := arm
TARGET_2ND_ARCH_VARIANT := armv8-2a
TARGET_2ND_CPU_ABI := armeabi-v7a
TARGET_2ND_CPU_ABI2 := armeabi
TARGET_2ND_CPU_VARIANT := cortex-a55

# The TV's own bootloader and flash are never used: the kernel is started with kexec from the running webOS (see README.md)
# and everything else is on a USB drive.
TARGET_NO_BOOTLOADER := true
TARGET_NO_RECOVERY := true
TARGET_NO_KERNEL := true
BOARD_USES_GENERIC_KERNEL_IMAGE := false
AB_OTA_UPDATER := false

BOARD_FLASH_BLOCK_SIZE := 4096
TARGET_USERIMAGES_USE_EXT4 := true
# usb/write-usb.sh copies the images as they are
TARGET_USERIMAGES_SPARSE_EXT_DISABLED := true
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 3221225472
BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_PARTITION_SIZE := 536870912
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_COPY_OUT_VENDOR := vendor
BOARD_USERDATAIMAGE_PARTITION_SIZE := 4294967296

TARGET_VENDOR_PROP += $(DEVICE_PATH)/vendor.prop
TARGET_PRODUCT_PROP += $(DEVICE_PATH)/product.prop

# Wi-Fi: wpa_supplicant talks to the driver by itself, there is no Wi-Fi HAL. MediaTek's driver takes the same private commands
# (country and Wi-Fi Direct) as Broadcom's, so that library does the job.
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
WPA_SUPPLICANT_VERSION := VER_0_8_X
BOARD_WPA_SUPPLICANT_PRIVATE_LIB := lib_driver_cmd_bcmdhd
WIFI_HIDL_UNIFIED_SUPPLICANT_SERVICE_RC_ENTRY := true

# The Wi-Fi and Bluetooth drivers (.ko) are copied into /vendor/lib/modules as they are, the build only allows that with this
BUILD_BROKEN_ELF_PREBUILT_PRODUCT_COPY_FILES := true

BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy
SYSTEM_EXT_PRIVATE_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy_system_ext
DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml

# The robot kicks webOS away. The build doesn't notice a changed file: delete out/soong/.intermediates/vendor/lineage/bootanimation after a change
ifneq ($(wildcard vendor/lge/o20n/bootanimation/bootanimation.zip),)
TARGET_BOOTANIMATION := vendor/lge/o20n/bootanimation/bootanimation.zip
endif

include vendor/lge/o20n/BoardConfigVendor.mk
