# LG OLED C1 (2021, SoC LG1212 "o20n"), Android TV

# Not set in time to check, so set before everything else
PRODUCT_IS_ATV := true
# the old media service would never be found, sound and video in software go through Codec2
TARGET_SUPPORTS_OMX_SERVICE := false

# Android has 2.6 GB here and reads from a slow USB drive. First, because the first list of preloaded classes counts
$(call inherit-product, device/google/atv/products/atv_lowram_defaults.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/core_64_bit.mk)
$(call inherit-product, device/google/atv/products/atv_base.mk)
$(call inherit-product, vendor/lineage/config/common_full_tv.mk)
$(call inherit-product, $(LOCAL_PATH)/device.mk)

# Device identifier. This must come after all inclusions
PRODUCT_NAME := lineage_o20n
PRODUCT_DEVICE := o20n
PRODUCT_BRAND := LG
PRODUCT_MANUFACTURER := LGE
PRODUCT_MODEL := OLED C1
