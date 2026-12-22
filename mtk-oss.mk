# SPDX-License-Identifier: Apache-2.0
#
# Product side of mtk-oss. In the device's device.mk:
#
#     MTKOSS_PLATFORM   := mt6737t                  # same as TARGET_BOARD_PLATFORM
#     MTKOSS_COMPONENTS := lights nvram ccci        # see components/*/component.mk
#     MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss     # optional, see below
#     include hardware/mtk-oss/mtk-oss.mk
#
# In BoardConfig.mk, MTKOSS_BUILD_COMPONENTS := <same list> limits the modules that are defined
# at all; set it when the device tree still has stock prebuilt modules with the same names.
#
# Components read per-phone values from /vendor/etc/mtkoss/*.conf at run time. They are copied
# from $(MTKOSS_CONFIG)/<component>/*.conf; a missing file means the platform defaults. Without
# MTKOSS_CONFIG, MTKOSS_DEVICE picks one of the phones in devices/.
#
# MTKOSS_REPLACED_FILES then lists the stock files (relative to system/, or to vendor/ where the
# phone keeps them there) the components replace,
# so the vendor makefile can leave those blobs out:
#     PRODUCT_COPY_FILES += $(filter-out $(addprefix %:$(TARGET_COPY_OUT_SYSTEM)/,\
#         $(MTKOSS_REPLACED_FILES)),$(MY_BLOB_COPY_FILES))

MTKOSS_ROOT := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))

ifeq ($(MTKOSS_PLATFORM),)
$(error mtk-oss: set MTKOSS_PLATFORM to the board platform, e.g. mt6737t)
endif
MTKOSS_CONFIG ?= $(if $(MTKOSS_DEVICE),$(MTKOSS_ROOT)/devices/$(MTKOSS_DEVICE))

include $(wildcard $(MTKOSS_ROOT)/components/*/component.mk)

$(foreach c,$(MTKOSS_COMPONENTS), \
    $(if $(MTKOSS_$(c)_PACKAGES),,$(error mtk-oss: unknown component '$(c)')) \
    $(foreach r,$(MTKOSS_$(c)_REQUIRES), \
        $(if $(filter $(r),$(MTKOSS_COMPONENTS)),,$(error mtk-oss: $(c) needs $(r) as well))))

PRODUCT_PACKAGES += $(foreach c,$(MTKOSS_COMPONENTS),$(MTKOSS_$(c)_PACKAGES))
MTKOSS_REPLACED_FILES := $(foreach c,$(MTKOSS_COMPONENTS),$(MTKOSS_$(c)_REPLACES))

ifneq ($(MTKOSS_CONFIG),)
PRODUCT_COPY_FILES += $(foreach c,$(MTKOSS_COMPONENTS), \
    $(foreach f,$(wildcard $(MTKOSS_CONFIG)/$(c)/*.conf), \
        $(f):$(TARGET_COPY_OUT_VENDOR)/etc/mtkoss/$(notdir $(f))))
endif
