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

# nrf51_xxaa.ld = 256 KB flash / 16 KB RAM, matches nRF51802
$(OUTPUT_DIRECTORY)/nrf51802.out:
  LINKER_SCRIPT := $(TEMPLATE_PATH)/nrf51_xxaa.ld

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
  $(SDK_ROOT)/components/drivers_nrf/nrf_soc_nosd \
  $(SDK_ROOT)/components/libraries/util

CFLAGS += -DNRF51
CFLAGS += -DNRF51802
CFLAGS += -mcpu=cortex-m0
CFLAGS += -mthumb -mabi=aapcs
CFLAGS += -Wall -Werror -O2 -g3
CFLAGS += -mfloat-abi=soft
CFLAGS += -ffunction-sections -fdata-sections -fno-strict-aliasing
CFLAGS += -fno-builtin --short-enums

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
