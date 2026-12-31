# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
# UVKx-FW firmware for the Quansheng UV-K5 / K6 / 5R Plus (DP32G030)
CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SRCS    = $(wildcard src/*.c) $(wildcard src/hw/*.c)
HDRS    = $(wildcard src/*.h) $(wildcard src/hw/*.h)
CFLAGS  = -mcpu=cortex-m0 -mthumb -Os -flto -std=gnu2x -g -DARMCM0 -Wall -Wextra -Werror \
          -ffunction-sections -fdata-sections -fshort-enums -fno-strict-aliasing \
          -Isrc -Isrc/hw -Isrc/bsp -isystem src/cmsis
LDFLAGS = -nostartfiles --specs=nano.specs -T src/hw/uvkx-fw.ld -Wl,--gc-sections -Wl,--build-id=none \
          -Wl,-z,noexecstack -Wl,--print-memory-usage -Wl,-Map,build/uvkx-fw.map
$(shell python -c "import os; os.makedirs('build', exist_ok=True)")

all: build/uvkx-fw.packed.bin
build/uvkx-fw.elf: $(SRCS) $(HDRS) src/hw/start.S src/hw/uvkx-fw.ld Makefile
	$(CC) $(CFLAGS) $(LDFLAGS) src/hw/start.S $(SRCS) -o $@
build/uvkx-fw.bin: build/uvkx-fw.elf
	$(OBJCOPY) -O binary $< $@
build/uvkx-fw.packed.bin: build/uvkx-fw.bin
	python tools/pack.py $< $@
.PHONY: all
