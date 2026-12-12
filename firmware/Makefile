PROJECT_NAME     := nrf51802
TARGETS          := nrf51802
OUTPUT_DIRECTORY := _build

# Third-party SDK: vendor/nrf5-sdk (nRF5 SDK 12.3.0). Override with SDK_ROOT=...
SDK_ROOT      ?= ../vendor/nrf5-sdk
TEMPLATE_PATH := $(SDK_ROOT)/components/toolchain/gcc

# One tree, several firmware images. Pick with `make APP=<name>` or
# `./scripts/build.sh <name>`; every image lands in _build/nrf51802.*.
APP     ?= epd_fill_cycle
APP_SRC := apps/$(APP).c

APPS := $(notdir $(basename $(wildcard apps/*.c)))

ifneq ($(wildcard $(APP_SRC)),)
else
$(error APP="$(APP)" not found (no $(APP_SRC)); available: $(APPS))
endif

.DEFAULT_GOAL := default

# Bare-metal images use nrf51_xxaa.ld (full 256 KB flash / 16 KB RAM).
# Images that need the S130 SoftDevice are built with SD=1 and use the layout
# in config/nrf51802_s130.ld (flash from 0x1B000, app RAM from 0x20001FE8).
SD ?= 0

ifeq ($(SD),1)
  LINKER_SCRIPT := config/nrf51802_s130.ld
  CFLAGS += -DSOFTDEVICE_PRESENT -DBLE_STACK_SUPPORT_REQD
  CFLAGS += -DS130 -DNRF_SD_BLE_API_VERSION=2
  INC_FOLDERS += \
    $(SDK_ROOT)/components/softdevice/s130/headers \
    $(SDK_ROOT)/components/softdevice/s130/headers/nrf51 \
    $(SDK_ROOT)/components/softdevice/common/softdevice_handler \
    $(SDK_ROOT)/components/ble/common \
    $(SDK_ROOT)/components/libraries/timer \
    $(SDK_ROOT)/components/libraries/util \
    $(SDK_ROOT)/components/drivers_nrf/clock \
    $(SDK_ROOT)/components/drivers_nrf/common \
    $(SDK_ROOT)/components/drivers_nrf/delay \
    $(SDK_ROOT)/components/libraries/log \
    $(SDK_ROOT)/components/libraries/log/src
  SRC_FILES += \
    $(SDK_ROOT)/components/softdevice/common/softdevice_handler/softdevice_handler.c \
    $(SDK_ROOT)/components/ble/common/ble_advdata.c \
    $(SDK_ROOT)/components/ble/common/ble_srv_common.c \
    $(SDK_ROOT)/components/libraries/timer/app_timer.c \
    $(SDK_ROOT)/components/libraries/util/app_error.c \
    $(SDK_ROOT)/components/libraries/util/app_error_weak.c \
    $(SDK_ROOT)/components/libraries/util/app_util_platform.c \
    $(SDK_ROOT)/components/libraries/util/nrf_assert.c \
    $(SDK_ROOT)/components/drivers_nrf/clock/nrf_drv_clock.c \
    $(SDK_ROOT)/components/drivers_nrf/common/nrf_drv_common.c
else
  LINKER_SCRIPT := $(TEMPLATE_PATH)/nrf51_xxaa.ld
  INC_FOLDERS += $(SDK_ROOT)/components/drivers_nrf/nrf_soc_nosd
endif

SRC_FILES += \
  $(APP_SRC) \
  $(TEMPLATE_PATH)/gcc_startup_nrf51.S \
  $(SDK_ROOT)/components/toolchain/system_nrf51.c

INC_FOLDERS += \
  config \
  drivers \
  $(SDK_ROOT)/components/device \
  $(SDK_ROOT)/components/toolchain \
  $(SDK_ROOT)/components/toolchain/cmsis/include \
  $(SDK_ROOT)/components/drivers_nrf/hal \
  $(SDK_ROOT)/components/libraries/util

CFLAGS += -DNRF51
CFLAGS += -DNRF51802
CFLAGS += -mcpu=cortex-m0
CFLAGS += -mthumb -mabi=aapcs
CFLAGS += -Wall -Werror -O2 -g3
CFLAGS += -mfloat-abi=soft
CFLAGS += -ffunction-sections -fdata-sections -fno-strict-aliasing
CFLAGS += -fno-builtin --short-enums

ifeq ($(SD),1)
# The Nordic BLE stack sources predate modern GCC warnings; keep them
# compiling without relaxing the flags used for our own apps.
CFLAGS += -Wno-unused-parameter -Wno-missing-field-initializers
endif

ASMFLAGS += -x assembler-with-cpp
ASMFLAGS += -DNRF51

LDFLAGS += -mthumb -mabi=aapcs -L $(TEMPLATE_PATH) -T$(LINKER_SCRIPT)
LDFLAGS += -mcpu=cortex-m0
LDFLAGS += -Wl,--gc-sections
LDFLAGS += --specs=nano.specs -lc -lnosys

.PHONY: default all help apps

default: $(TARGETS)

all: $(TARGETS)

apps:
	@for a in $(APPS); do echo "  $$a"; done

help:
	@echo "make [APP=<name>]   build $(TARGETS)  (default APP=$(APP))"
	@echo "make clean          remove $(OUTPUT_DIRECTORY)"
	@echo "make apps           list firmware images in apps/"
	@echo
	@echo "available apps:"
	@for a in $(APPS); do echo "  $$a"; done

include $(TEMPLATE_PATH)/Makefile.common

$(foreach target, $(TARGETS), $(call define_target, $(target)))
