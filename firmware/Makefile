# make              both chips
# make stm32f103    only the STM32F103C8
# make ch32v203     only the CH32V203C8
# make test         checks that run on this computer
# make emulate      runs the finished programs in an emulator (needs: pip install unicorn numpy)

SRC := main.c hal.c nrf24.c link.c codec.c dsp.c settings.c mem.c
CFLAGS := -Os -g -std=c11 -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion \
          -ffreestanding -fno-builtin -ffunction-sections -fdata-sections $(EXTRA)
LDFLAGS := -nostdlib -Wl,--gc-sections -Wl,--fatal-warnings

ARM   := arm-none-eabi-
RISCV := riscv64-unknown-elf-
ARCH_ARM   := -mcpu=cortex-m3 -mthumb -DCHIP_STM32F103
ARCH_RISCV := -march=rv32imac_zicsr -mabi=ilp32 -msmall-data-limit=8 -DCHIP_CH32V203

all: stm32f103 ch32v203
stm32f103: build/stm32f103/walkie-talkie.elf
ch32v203: build/ch32v203/walkie-talkie.elf

HEADERS := $(wildcard src/*.h) Makefile

build/stm32f103/%.o: src/% $(HEADERS)
	@mkdir -p $(@D)
	$(ARM)gcc $(ARCH_ARM) $(CFLAGS) -c $< -o $@
build/ch32v203/%.o: src/% $(HEADERS)
	@mkdir -p $(@D)
	$(RISCV)gcc $(ARCH_RISCV) $(CFLAGS) -c $< -o $@

build/stm32f103/walkie-talkie.elf: $(addprefix build/stm32f103/,$(addsuffix .o,$(SRC) startup_stm32f103.c)) ld/stm32f103c8.ld
	$(ARM)gcc $(ARCH_ARM) $(LDFLAGS) -T ld/stm32f103c8.ld $(filter %.o,$^) -lgcc -o $@
	$(ARM)objcopy -O binary $@ $(@:.elf=.bin)
	$(ARM)objcopy -O ihex $@ $(@:.elf=.hex)
	$(ARM)size $@
build/ch32v203/walkie-talkie.elf: $(addprefix build/ch32v203/,$(addsuffix .o,$(SRC) startup_ch32v203.S)) ld/ch32v203c8.ld
	$(RISCV)gcc $(ARCH_RISCV) $(LDFLAGS) -T ld/ch32v203c8.ld $(filter %.o,$^) -lgcc -o $@
	$(RISCV)objcopy -O binary $@ $(@:.elf=.bin)
	$(RISCV)objcopy -O ihex $@ $(@:.elf=.hex)
	$(RISCV)size $@

test: build/host/tests
	build/host/tests
build/host/tests: tests/tests.c src/link.c src/codec.c src/dsp.c src/settings.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) -O1 -g -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -Isrc tests/tests.c src/link.c src/codec.c src/dsp.c src/settings.c -lm -o $@

emulate: all
	python3 tests/emulate.py

clean:
	rm -rf build
.PHONY: all stm32f103 ch32v203 test emulate clean
