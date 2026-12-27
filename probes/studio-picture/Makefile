# SPDX-License-Identifier: GPL-2.0-or-later
.DEFAULT_GOAL := all
APP_TITLE := Studio Picture
APP_AUTHOR := Switchlens fork
APP_VERSION := 0.1.1
include $(DEVKITPRO)/libnx/switch_rules

ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
.PHONY: all clean
all: StudioPicture.nro
StudioPicture.elf: main.c ../studio-link/link_test.c ../studio-link/link_test.h ../studio-link/port.h picture.h observe_picture.h ../studio/observe.h
	$(CC) $(ARCH) -std=gnu11 -Os -Wall -Wextra -D__SWITCH__ \
		-I$(LIBNX)/include -specs=$(LIBNX)/switch.specs main.c ../studio-link/link_test.c -L$(LIBNX)/lib -lnx -lm -o $@
StudioPicture.nro: StudioPicture.elf StudioPicture.nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=StudioPicture.nacp
clean:
	rm -f StudioPicture.elf StudioPicture.nro StudioPicture.nacp
