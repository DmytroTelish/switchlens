# SPDX-License-Identifier: GPL-2.0-or-later
.DEFAULT_GOAL := all
APP_TITLE := Studio Lab
APP_AUTHOR := Switchlens fork
APP_VERSION := 0.1.0
include $(DEVKITPRO)/libnx/switch_rules

ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
.PHONY: all clean
all: StudioLab.nro
StudioLab.elf: main.c audio.c lab.c ../studio-link/link_test.c ../studio-link/link_test.h lab.h audio.h sound.h ../../studio/shared.h ../../studio/engine.h ../studio/observe.h
	$(CC) $(ARCH) -std=gnu11 -Os -Wall -Wextra -Werror -D__SWITCH__ \
		-I$(LIBNX)/include -specs=$(LIBNX)/switch.specs main.c audio.c lab.c ../studio-link/link_test.c -L$(LIBNX)/lib -lnx -lm -o $@
StudioLab.nro: StudioLab.elf StudioLab.nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=StudioLab.nacp
clean:
	rm -f StudioLab.elf StudioLab.nro StudioLab.nacp
