# Makefile — uart_echo firmware for PicoRV32 RV32IM multi-core
#
# Usage:
#   make           — build uart_echo.elf and uart_echo.bin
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
           -ffreestanding -nostdlib -nostartfiles -fno-jump-tables \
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
           $(COMMON)/irq.c \
           main.c

TARGET   = uart_echo

all: $(TARGET).bin $(TARGET).hex

$(TARGET).elf: $(SRCS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

disasm: $(TARGET).elf
	$(OBJDUMP) -d -M numeric,no-aliases $< | less

clean:
	rm -f $(TARGET).elf $(TARGET).bin $(TARGET).hex

.PHONY: all disasm clean
