# Makefile — hello firmware for PicoRV32 RV32IM multi-core
#
# Usage:
#   make           — build hello.elf and hello.bin
#   make clean     — remove build outputs
#
# Requires riscv64-linux-gnu-gcc (Ubuntu package gcc-riscv64-linux-gnu).
# The -march=rv32im -mabi=ilp32 flags target the 32-bit ISA.

CROSS   ?= riscv64-linux-gnu-
CC       = $(CROSS)gcc
OBJCOPY  = $(CROSS)objcopy
OBJDUMP  = $(CROSS)objdump

COMMON   = ../../common
HAL      = ../../hal

CFLAGS   = -march=rv32im -mabi=ilp32 \
           -Os -g \
           -ffreestanding -nostdlib -nostartfiles \
           -fno-pic -fno-pie \
           -Wall -Wextra \
           -I$(COMMON) -I$(HAL)

LDFLAGS  = -T $(COMMON)/linker.ld \
           -march=rv32im -mabi=ilp32 \
           -nostdlib -nostartfiles -static \
           -Wl,--gc-sections \
           -Wl,--no-dynamic-linker \
           -Wl,-z,norelro \
           -no-pie

SRCS     = $(COMMON)/startup.S \
           main.c

TARGET   = hello

all: $(TARGET).bin $(TARGET).hex $(TARGET).mem

$(TARGET).elf: $(SRCS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

# $readmemh image (one 32-bit word per line) for the FPGA ISRAM INIT_FILE
$(TARGET).mem: $(TARGET).bin
	python $(COMMON)/bin2mem.py $< $@

disasm: $(TARGET).elf
	$(OBJDUMP) -d -M numeric,no-aliases $< | less

clean:
	rm -f $(TARGET).elf $(TARGET).bin $(TARGET).hex $(TARGET).mem

.PHONY: all disasm clean
