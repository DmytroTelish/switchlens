# SPDX-License-Identifier: GPL-2.0-or-later
.DEFAULT_GOAL := all
APP_TITLE := Studio Link
APP_AUTHOR := Switchlens fork
APP_VERSION := 0.1.0
include $(DEVKITPRO)/libnx/switch_rules

ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
.PHONY: all clean
all: StudioLink.nro
StudioLink.elf: main.c link_test.c link_test.h port.h ../studio/observe.h
	$(CC) $(ARCH) -std=gnu11 -Os -Wall -Wextra -D__SWITCH__ \
		-I$(LIBNX)/include -specs=$(LIBNX)/switch.specs main.c link_test.c -L$(LIBNX)/lib -lnx -lm -o $@
StudioLink.nro: StudioLink.elf StudioLink.nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=StudioLink.nacp
clean:
	rm -f StudioLink.elf StudioLink.nro StudioLink.nacp
