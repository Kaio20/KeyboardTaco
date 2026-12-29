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
LIBNX := $(DEVKITPRO)/libnx
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft
CFLAGS := -O2 -g -Wall -Wextra -std=gnu11 $(ARCH) -fPIE -ffunction-sections -D__SWITCH__ -I$(LIBNX)/include
LDFLAGS := -specs=$(LIBNX)/switch.specs $(ARCH) -L$(LIBNX)/lib

KeyboardTacoProbe.elf: main.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -Wl,-Map,$(@:.elf=.map) -lnx -o $@

KeyboardTacoProbe.nacp:
	$(NACPTOOL) --create "KeyboardTaco BLE Probe" "TacoMD" "0.3.2" $@

KeyboardTacoProbe.nro: KeyboardTacoProbe.elf KeyboardTacoProbe.nacp
	$(ELF2NRO) $< $@ --nacp=KeyboardTacoProbe.nacp

classic.o: classic.c ../include/keyboard_taco/k380_text.h ../include/keyboard_taco/k380_input.h ../include/keyboard_taco/k380_address.h
	$(CC) $(CFLAGS) -I../include -c $< -o $@

k380_text.o: ../src/k380_text.cpp ../include/keyboard_taco/k380_text.h ../include/keyboard_taco/k380_input.h ../include/keyboard_taco.hpp
	$(CXX) $(filter-out -std=gnu11,$(CFLAGS)) -std=gnu++17 -I../include -c $< -o $@

KeyboardTacoClassic.elf: classic.o k380_text.o
	$(CXX) $^ $(LDFLAGS) -Wl,-Map,$(@:.elf=.map) -lnx -o $@

KeyboardTacoClassic.nacp: Makefile
	$(NACPTOOL) --create "KeyboardTaco Classic" "TacoMD" "0.4.0" $@

KeyboardTacoClassic.nro: KeyboardTacoClassic.elf KeyboardTacoClassic.nacp
	$(ELF2NRO) $< $@ --nacp=KeyboardTacoClassic.nacp
endif

clean:
	rm -f KeyboardTacoProbe.elf KeyboardTacoProbe.nacp KeyboardTacoProbe.nro KeyboardTacoProbe.map
	rm -f KeyboardTacoClassic.elf KeyboardTacoClassic.nacp KeyboardTacoClassic.nro KeyboardTacoClassic.map classic.o k380_text.o
