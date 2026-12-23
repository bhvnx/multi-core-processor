# app.mk — common build rules for programs that run on the multi-core PicoRV32.
#
# An application Makefile sets TARGET and SRCS (paths relative to itself), then
# includes this file:
#
#   TARGET = hello
#   SRCS   = main.c
#   include ../../common/app.mk
#
# Results:
#   <t>.elf        linked program
#   <t>.bin        instruction image   (.text)            -> ISRAM at 0x0
#   <t>.dmem.bin   data image (.rodata+.data)            -> DSRAM at DMEM_BASE
#   <t>.mem        <t>.bin as $readmemh words (for ISRAM_INIT_FILE builds)
#
# make load      run the program on the board through the JTAG loader
#                (see docs/jtag_loader.md; needs fpga/out from fpga/build.tcl)

COMMON  ?= $(dir $(lastword $(MAKEFILE_LIST)))
SWDIR   := $(abspath $(COMMON)/..)
HAL     := $(SWDIR)/hal

# Toolchain: prefer the xPack/bare-metal one, fall back to the Ubuntu cross gcc.
CROSS   ?= $(shell command -v riscv-none-elf-gcc >/dev/null 2>&1 && echo riscv-none-elf- || echo riscv64-linux-gnu-)
CC       = $(CROSS)gcc
OBJCOPY  = $(CROSS)objcopy
OBJDUMP  = $(CROSS)objdump
PYTHON  ?= python

ARCH     = -march=rv32im -mabi=ilp32
CFLAGS  ?= -Os -g
CFLAGS  += $(ARCH) -ffreestanding -nostdlib -nostartfiles \
           -fno-pic -fno-pie -Wall -Wextra \
           -I$(COMMON) -I$(HAL)

LIBGCC  := $(wildcard $(shell $(CC) $(ARCH) -print-libgcc-file-name 2>/dev/null))

LDFLAGS  = -T $(COMMON)/linker.ld $(ARCH) \
           -nostdlib -nostartfiles -static \
           -Wl,--gc-sections -Wl,--no-dynamic-linker -Wl,-z,norelro -no-pie

ALLSRCS  = $(COMMON)/startup.S $(COMMON)/libc.c $(SRCS)

# Must equal DSRAM ORIGIN in linker.ld
DMEM_BASE ?= 0x4010

all: $(TARGET).bin $(TARGET).dmem.bin $(TARGET).mem $(TARGET).hex

$(TARGET).elf: $(ALLSRCS) $(COMMON)/linker.ld $(wildcard $(HAL)/*.h)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(ALLSRCS) $(LIBGCC)

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary -j .text $< $@

$(TARGET).dmem.bin: $(TARGET).elf
	$(OBJCOPY) -O binary -j .data $< $@

$(TARGET).mem: $(TARGET).bin
	$(PYTHON) $(COMMON)/bin2mem.py $< $@

$(TARGET).hex: $(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

load: $(TARGET).bin $(TARGET).dmem.bin
	xsdb $(SWDIR)/tools/load.tcl -imem $(TARGET).bin -dmem $(TARGET).dmem.bin \
	    -dmem_base $(DMEM_BASE) $(LOADFLAGS)

disasm: $(TARGET).elf
	$(OBJDUMP) -d -M numeric,no-aliases $<

size: $(TARGET).elf
	$(CROSS)size $<

clean:
	rm -f $(TARGET).elf $(TARGET).bin $(TARGET).dmem.bin $(TARGET).mem $(TARGET).hex

.PHONY: all load disasm size clean
