.PHONY: all classic clean
all: KeyboardTacoProbe.nro
classic: KeyboardTacoClassic.nro

ifneq ($(MAKECMDGOALS),clean)
ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO is not set; run from the devkitPro shell)
endif
ifeq ($(strip $(DEVKITA64)),)
DEVKITA64 := $(DEVKITPRO)/devkitA64
endif
CC := $(DEVKITA64)/bin/aarch64-none-elf-gcc
CXX := $(DEVKITA64)/bin/aarch64-none-elf-g++
ELF2NRO := $(DEVKITPRO)/tools/bin/elf2nro
NACPTOOL := $(DEVKITPRO)/tools/bin/nacptool
OBJCOPY := $(DEVKITA64)/bin/aarch64-none-elf-objcopy
LIBNX := $(DEVKITPRO)/libnx
CLASSIC_ICON := ../assets/keyboardtaco-icon.jpg
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft
CFLAGS := -O2 -g -Wall -Wextra -std=gnu11 $(ARCH) -fPIE -ffunction-sections -D__SWITCH__ -I$(LIBNX)/include
LDFLAGS := -specs=$(LIBNX)/switch.specs $(ARCH) -L$(LIBNX)/lib

KeyboardTacoProbe.elf: main.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -Wl,-Map,$(@:.elf=.map) -lnx -o $@

KeyboardTacoProbe.nacp:
	$(NACPTOOL) --create "KeyboardTaco BLE Probe" "TacoMD" "0.3.2" $@

KeyboardTacoProbe.nro: KeyboardTacoProbe.elf KeyboardTacoProbe.nacp
	$(ELF2NRO) $< $@ --nacp=KeyboardTacoProbe.nacp

classic.o: classic.c setup.h setup_ini.h ../include/keyboard_taco/k380_text.h ../include/keyboard_taco/k380_input.h ../include/keyboard_taco/k380_address.h
	$(CC) $(CFLAGS) -I../include -c $< -o $@

k380_text.o: ../src/k380_text.cpp ../include/keyboard_taco/k380_text.h ../include/keyboard_taco/k380_input.h ../include/keyboard_taco.hpp
	$(CXX) $(filter-out -std=gnu11,$(CFLAGS)) -std=gnu++17 -I../include -c $< -o $@

setup.o: setup.c setup.h setup_ini.h missioncontrol-0.16.2.inc ../include/keyboard_taco/k380_address.h
	$(CC) $(CFLAGS) -I../include -c $< -o $@

setup_ini.o: setup_ini.c setup_ini.h
	$(CC) $(CFLAGS) -c $< -o $@

ifeq ($(strip $(HCI_KIP)),)
SETUP_ASSETS := setup_asset.o
setup_asset.o: setup_asset.c setup.h setup_ini.h
	$(CC) $(CFLAGS) -c $< -o $@
else
SETUP_ASSETS := setup_asset_embedded.o setup_kip.o
setup_asset_embedded.o: setup_asset.c setup.h setup_ini.h
	$(CC) $(CFLAGS) -DKT_EMBEDDED_KIP -c $< -o $@

setup_kip.o: $(HCI_KIP)
	cd "$(dir $(abspath $(HCI_KIP)))" && $(OBJCOPY) -I binary -O elf64-littleaarch64 -B aarch64 --rename-section .data=.rodata,alloc,load,readonly,data,contents k380-hci.kip "$(abspath $@)"
endif

.PHONY: classic-build
KeyboardTacoClassic.elf: classic.o k380_text.o setup.o setup_ini.o $(SETUP_ASSETS) classic-build
	$(CXX) $(filter %.o,$^) $(LDFLAGS) -Wl,-Map,$(@:.elf=.map) -lnx -o $@

KeyboardTacoClassic.nacp: Makefile
	$(NACPTOOL) --create "KeyboardTaco Classic" "TacoMD" "0.4.2" $@

KeyboardTacoClassic.nro: KeyboardTacoClassic.elf KeyboardTacoClassic.nacp $(CLASSIC_ICON)
	$(ELF2NRO) $< $@ --nacp=KeyboardTacoClassic.nacp --icon=$(CLASSIC_ICON)
endif

clean:
	rm -f KeyboardTacoProbe.elf KeyboardTacoProbe.nacp KeyboardTacoProbe.nro KeyboardTacoProbe.map
	rm -f KeyboardTacoClassic.elf KeyboardTacoClassic.nacp KeyboardTacoClassic.nro KeyboardTacoClassic.map classic.o k380_text.o
	rm -f setup.o setup_ini.o setup_asset.o setup_asset_embedded.o setup_kip.o
