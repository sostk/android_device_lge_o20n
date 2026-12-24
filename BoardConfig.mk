DEVICE_PATH := device/lge/o20n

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
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 3221225472
BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_PARTITION_SIZE := 536870912
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_COPY_OUT_VENDOR := vendor
BOARD_USERDATAIMAGE_PARTITION_SIZE := 4294967296

# first try: log SELinux denials instead of blocking
BOARD_VENDOR_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy
DEVICE_MANIFEST_FILE := $(DEVICE_PATH)/manifest.xml

-include vendor/lge/o20n/BoardConfigVendor.mk
