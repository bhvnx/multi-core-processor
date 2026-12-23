# Makefile — Testbenches for multi-core-processor blocks
#
# Usage:
#   make                   — build and run bus_arbiter (default)
#   make sram              — build and run sram
#   make uart              — build and run uart (Verilator --timing)
#   make uart_icarus       — build and run uart with Icarus Verilog instead
#   make sys_timer          — build and run sys_timer
#   make spinlock           — build and run spinlock
#   make plic               — build and run plic
#   make intg               — build and run integration testbench (Groups 1-6)
#   make periph             — build and run peripheral routing testbench (Group 7)
#   make loader            — JTAG-loader flow with a real program (Icarus Verilog)
#                            make loader [LOADER_IMEM=<x.mem>] [LOADER_DMEM=<x.dmem.mem>]
#                            (build the program first: make -C ../sw/apps/hello)
#   make all                — build and run all blocks
#   make build              — build bus_arbiter only
#   make build_sram         — build sram only
#   make build_uart         — build uart only
#   make build_sys_timer    — build sys_timer only
#   make build_spinlock     — build spinlock only
#   make build_plic         — build plic only
#   make build_intg         — build integration testbench only
#   make build_periph       — build peripheral routing testbench only
#   make run                — run bus_arbiter only
#   make run_sram           — run sram only
#   make run_uart           — run uart only
#   make run_sys_timer      — run sys_timer only
#   make run_spinlock       — run spinlock only
#   make run_plic           — run plic only
#   make run_intg           — run integration testbench only
#   make run_periph         — run peripheral routing testbench only
#   make wave               — open bus_arbiter waveform in GTKWave
#   make wave_sram          — open sram waveform in GTKWave
#   make wave_uart          — open uart waveform in GTKWave
#   make wave_sys_timer     — open sys_timer waveform in GTKWave
#   make wave_spinlock      — open spinlock waveform in GTKWave
#   make wave_plic          — open plic waveform in GTKWave
#   make wave_intg          — open integration waveform in GTKWave
#   make wave_periph        — open peripheral routing waveform in GTKWave
#   make clean              — remove build outputs

.DEFAULT_GOAL := all

VERILATOR  ?= verilator
IVERILOG   ?= iverilog
VVP        ?= vvp
GTKWAVE    ?= gtkwave

RTL_DIR    = ../rtl
TB_DIR     = .

# -----------------------------------------------------------------------
# bus_arbiter
# -----------------------------------------------------------------------
ARB_TOP    = bus_arbiter
ARB_SRC    = $(RTL_DIR)/$(ARB_TOP).v
ARB_TB     = $(TB_DIR)/bench/tb_$(ARB_TOP).cpp
ARB_OBJ    = obj_dir_arb
ARB_EXE    = $(ARB_OBJ)/V$(ARB_TOP)
ARB_VCD    = $(ARB_TOP).vcd

# -----------------------------------------------------------------------
# sram (override SRAM_AWIDTH to 8 → 256 words for fast simulation)
# -----------------------------------------------------------------------
SRAM_TOP   = sram
SRAM_SRC   = $(RTL_DIR)/$(SRAM_TOP).v
SRAM_TB    = $(TB_DIR)/bench/tb_$(SRAM_TOP).cpp
SRAM_OBJ   = obj_dir_sram
SRAM_EXE   = $(SRAM_OBJ)/V$(SRAM_TOP)
SRAM_VCD   = $(SRAM_TOP).vcd

# -----------------------------------------------------------------------
# multi_core_top integration testbench
# --public-flat-rw exposes all internal signals (ISRAM/DSRAM arrays,
# dsram_valid wire) for backdoor load and result inspection.
# -----------------------------------------------------------------------
INTG_TOP   = multi_core_top
INTG_SRCS  = $(RTL_DIR)/picorv32.v \
             $(RTL_DIR)/bus_arbiter.v \
             $(RTL_DIR)/addr_decoder.v \
             $(RTL_DIR)/sram.v \
             $(RTL_DIR)/uart.v \
             $(RTL_DIR)/sys_timer.v \
             $(RTL_DIR)/spinlock.v \
             $(RTL_DIR)/plic.v \
             $(RTL_DIR)/$(INTG_TOP).v
INTG_TB    = $(TB_DIR)/bench/tb_$(INTG_TOP).cpp
INTG_OBJ   = obj_dir_intg
INTG_EXE   = $(INTG_OBJ)/V$(INTG_TOP)
INTG_VCD   = $(INTG_TOP).vcd

# -----------------------------------------------------------------------
# peripheral routing integration testbench (Group 7)
# Same RTL as intg but separate obj dir and TB.
# -----------------------------------------------------------------------
PERIPH_TB   = $(TB_DIR)/bench/tb_peripheral_routing.cpp
PERIPH_OBJ  = obj_dir_periph
PERIPH_EXE  = $(PERIPH_OBJ)/V$(INTG_TOP)
PERIPH_VCD  = peripheral_routing.vcd

# -----------------------------------------------------------------------
# sys_timer
# -----------------------------------------------------------------------
TIMER_TOP  = sys_timer
TIMER_SRC  = $(RTL_DIR)/$(TIMER_TOP).v
TIMER_TB   = $(TB_DIR)/bench/tb_$(TIMER_TOP).cpp
TIMER_OBJ  = obj_dir_sys_timer
TIMER_EXE  = $(TIMER_OBJ)/V$(TIMER_TOP)
TIMER_VCD  = $(TIMER_TOP).vcd

build_sys_timer: $(TIMER_EXE)

$(TIMER_EXE): $(TIMER_SRC) $(TIMER_TB)
	$(VERILATOR) $(VFLAGS) $(TIMER_TOP) \
	    -Mdir $(TIMER_OBJ) \
	    -I$(RTL_DIR) \
	    -Wno-UNUSED \
	    $(TIMER_SRC) $(TIMER_TB)
	$(MAKE) -C $(TIMER_OBJ) -f V$(TIMER_TOP).mk V$(TIMER_TOP)

run_sys_timer: $(TIMER_EXE)
	$(TIMER_EXE)

sys_timer: build_sys_timer run_sys_timer

wave_sys_timer:
	$(GTKWAVE) $(TIMER_VCD) &

# -----------------------------------------------------------------------
# spinlock
# -----------------------------------------------------------------------
SPL_TOP    = spinlock
SPL_SRC    = $(RTL_DIR)/$(SPL_TOP).v
SPL_TB     = $(TB_DIR)/bench/tb_$(SPL_TOP).cpp
SPL_OBJ    = obj_dir_spinlock
SPL_EXE    = $(SPL_OBJ)/V$(SPL_TOP)
SPL_VCD    = $(SPL_TOP).vcd

build_spinlock: $(SPL_EXE)

$(SPL_EXE): $(SPL_SRC) $(SPL_TB)
	$(VERILATOR) $(VFLAGS) $(SPL_TOP) \
	    -Mdir $(SPL_OBJ) \
	    -I$(RTL_DIR) \
	    -Wno-UNUSED \
	    $(SPL_SRC) $(SPL_TB)
	$(MAKE) -C $(SPL_OBJ) -f V$(SPL_TOP).mk V$(SPL_TOP)

run_spinlock: $(SPL_EXE)
	$(SPL_EXE)

spinlock: build_spinlock run_spinlock

wave_spinlock:
	$(GTKWAVE) $(SPL_VCD) &

# -----------------------------------------------------------------------
# plic
# -----------------------------------------------------------------------
PLIC_TOP   = plic
PLIC_SRC   = $(RTL_DIR)/$(PLIC_TOP).v
PLIC_TB    = $(TB_DIR)/bench/tb_$(PLIC_TOP).cpp
PLIC_OBJ   = obj_dir_plic
PLIC_EXE   = $(PLIC_OBJ)/V$(PLIC_TOP)
PLIC_VCD   = $(PLIC_TOP).vcd

build_plic: $(PLIC_EXE)

$(PLIC_EXE): $(PLIC_SRC) $(PLIC_TB)
	$(VERILATOR) $(VFLAGS) $(PLIC_TOP) \
	    -Mdir $(PLIC_OBJ) \
	    -I$(RTL_DIR) \
	    -Wno-UNUSED \
	    $(PLIC_SRC) $(PLIC_TB)
	$(MAKE) -C $(PLIC_OBJ) -f V$(PLIC_TOP).mk V$(PLIC_TOP)

run_plic: $(PLIC_EXE)
	$(PLIC_EXE)

plic: build_plic run_plic

wave_plic:
	$(GTKWAVE) $(PLIC_VCD) &

# -----------------------------------------------------------------------
# uart (Verilator 5 --binary --timing — event-driven Verilog testbench)
# The UART TB is pure Verilog and uses @(posedge clk), wait(), # delays and
# fork/join, so it needs Verilator's --timing scheduler (Verilator >= 5.0).
#
# Icarus fallback: make uart_icarus
# -----------------------------------------------------------------------
UART_TOP   = uart
UART_TB_TOP = uart_tb
UART_SRC   = $(RTL_DIR)/$(UART_TOP).v
UART_TB    = $(TB_DIR)/bench/uart_tb.v
UART_OBJ   = obj_dir_uart
UART_EXE   = $(UART_OBJ)/V$(UART_TB_TOP)
UART_VCD   = uart.vcd

build_uart: $(UART_EXE)

$(UART_EXE): $(UART_SRC) $(UART_TB)
	$(VERILATOR) --binary --timing \
	    -Wall \
	    --trace \
	    --top-module $(UART_TB_TOP) \
	    -Mdir $(UART_OBJ) \
	    -I$(RTL_DIR) \
	    -Wno-UNUSED \
	    -Wno-CASEINCOMPLETE \
	    $(UART_TB) $(UART_SRC)

run_uart: $(UART_EXE)
	$(UART_EXE)

uart: build_uart run_uart

wave_uart:
	$(GTKWAVE) $(UART_VCD) &

# Icarus Verilog fallback (same testbench)
UART_VVP   = uart_tb.vvp

$(UART_VVP): $(UART_SRC) $(UART_TB)
	$(IVERILOG) -g2001 -I $(RTL_DIR) -o $(UART_VVP) $(UART_TB) $(UART_SRC)

uart_icarus: $(UART_VVP)
	$(VVP) $(UART_VVP)

# -----------------------------------------------------------------------
VFLAGS     = --cc --exe \
             -Wall \
             --trace \
             --top-module

build_periph: $(PERIPH_EXE)

$(PERIPH_EXE): $(INTG_SRCS) $(PERIPH_TB)
	$(VERILATOR) $(VFLAGS) $(INTG_TOP) \
	    -Mdir $(PERIPH_OBJ) \
	    -I../rtl \
	    --public-flat-rw \
	    -GISRAM_AWIDTH=10 \
	    -GDSRAM_AWIDTH=14 \
	    -Wno-UNUSED \
	    -Wno-DECLFILENAME \
	    -Wno-PINCONNECTEMPTY \
	    -Wno-PINMISSING \
	    -Wno-BLKSEQ \
	    -Wno-CASEINCOMPLETE \
	    -Wno-CASEX \
	    -Wno-GENUNNAMED \
	    $(INTG_SRCS) $(PERIPH_TB)
	$(MAKE) -C $(PERIPH_OBJ) -f V$(INTG_TOP).mk V$(INTG_TOP)

run_periph: $(PERIPH_EXE)
	$(PERIPH_EXE)

periph: build_periph run_periph

wave_periph:
	$(GTKWAVE) $(PERIPH_VCD) &

# -----------------------------------------------------------------------
# hello firmware simulation (TC-9.0)
# Shares the same Verilated RTL as the periph testbench.
# -----------------------------------------------------------------------
HELLO_TB    = $(TB_DIR)/bench/tb_hello_fw.cpp
HELLO_OBJ   = obj_dir_hello
HELLO_EXE   = $(HELLO_OBJ)/V$(INTG_TOP)
HELLO_VCD   = hello_fw.vcd
HELLO_BIN   = ../sw/apps/hello/hello.bin

# -----------------------------------------------------------------------
# axi_loader + multi_core_top: the same load/run sequence sw/tools/load.tcl
# performs over JTAG, driven as AXI4-Lite, checked against the UART output.
# Needs images from `make` in the application directory (bin2mem output).
# -----------------------------------------------------------------------
LOADER_IMEM ?= ../sw/apps/hello/hello.mem
LOADER_DMEM ?=
LOADER_SRCS  = $(TB_DIR)/bench/tb_axi_loader.v \
               $(RTL_DIR)/axi_loader.v $(RTL_DIR)/multi_core_top.v \
               $(RTL_DIR)/picorv32.v $(RTL_DIR)/bus_arbiter.v \
               $(RTL_DIR)/addr_decoder.v $(RTL_DIR)/sram.v $(RTL_DIR)/uart.v \
               $(RTL_DIR)/sys_timer.v $(RTL_DIR)/spinlock.v $(RTL_DIR)/plic.v
LOADER_EXE   = tb_axi_loader.vvp

build_loader: $(LOADER_EXE)

$(LOADER_EXE): $(LOADER_SRCS)
	$(IVERILOG) -g2012 -I $(RTL_DIR) -o $(LOADER_EXE) $(LOADER_SRCS)

run_loader: $(LOADER_EXE)
	$(VVP) $(LOADER_EXE) +imem=$(LOADER_IMEM) $(if $(LOADER_DMEM),+dmem=$(LOADER_DMEM))

loader: build_loader run_loader

# Stage S of tb/test_plans/jtag_loader_test_plan.md (Groups 10-14).
# Firmware images: hello.mem is committed; uart_echo and jl_data are built here
# (PYTHON3 only converts .bin to .mem; run from WSL or any shell with python3).
PYTHON3     ?= python3
FW_DIR       = ../sw/apps
LOADEXT_SRCS = $(TB_DIR)/bench/tb_axi_loader_ext.v $(filter-out $(TB_DIR)/bench/tb_axi_loader.v,$(LOADER_SRCS))
LOADEXT_EXE  = tb_axi_loader_ext.vvp

# Firmware is built in a scratch copy of sw/ (build_fw/), so the tracked images
# (hello.mem ...) and the apps' own build outputs are left alone.
FW_BUILD     = build_fw
FW_APPS      = $(FW_BUILD)/sw/apps
loader_fw:
	rm -rf $(FW_BUILD) && mkdir -p $(FW_BUILD)
	cp -r ../sw $(FW_BUILD)/sw
	for a in hello uart_echo jl_data; do \
	    $(MAKE) -C $(FW_APPS)/$$a clean PYTHON=$(PYTHON3) && \
	    $(MAKE) -C $(FW_APPS)/$$a PYTHON=$(PYTHON3) || exit 1; done
	$(PYTHON3) ../sw/common/bin2mem.py $(FW_APPS)/jl_data/jl_data.dmem.bin $(FW_APPS)/jl_data/jl_data.dmem.mem

build_loader_ext: $(LOADEXT_EXE)

$(LOADEXT_EXE): $(LOADEXT_SRCS)
	$(IVERILOG) -g2012 -I $(RTL_DIR) -o $(LOADEXT_EXE) $(LOADEXT_SRCS)

run_loader_ext: $(LOADEXT_EXE)
	$(VVP) $(LOADEXT_EXE) +hello=$(FW_APPS)/hello/hello.mem +echo=$(FW_APPS)/uart_echo/uart_echo.mem \
	    +data=$(FW_APPS)/jl_data/jl_data.mem +datad=$(FW_APPS)/jl_data/jl_data.dmem.mem

loader_ext: loader_fw build_loader_ext run_loader_ext

build_hello: $(HELLO_EXE)

$(HELLO_EXE): $(INTG_SRCS) $(HELLO_TB)
	$(VERILATOR) $(VFLAGS) $(INTG_TOP) \
	    -Mdir $(HELLO_OBJ) \
	    -I../rtl \
	    --public-flat-rw \
	    -GISRAM_AWIDTH=10 \
	    -GDSRAM_AWIDTH=14 \
	    -Wno-UNUSED \
	    -Wno-DECLFILENAME \
	    -Wno-PINCONNECTEMPTY \
	    -Wno-PINMISSING \
	    -Wno-BLKSEQ \
	    -Wno-CASEINCOMPLETE \
	    -Wno-CASEX \
	    -Wno-GENUNNAMED \
	    $(INTG_SRCS) $(HELLO_TB)
	$(MAKE) -C $(HELLO_OBJ) -f V$(INTG_TOP).mk V$(INTG_TOP)

run_hello: $(HELLO_EXE)
	$(HELLO_EXE) $(HELLO_BIN)

hello: build_hello run_hello

wave_hello:
	$(GTKWAVE) $(HELLO_VCD) &

# -----------------------------------------------------------------------
# uart_echo firmware simulation (TC-9.4, interrupt-driven UART RX)
# -----------------------------------------------------------------------
ECHO_TB     = $(TB_DIR)/bench/tb_echo_fw.cpp
ECHO_OBJ    = obj_dir_echo
ECHO_EXE    = $(ECHO_OBJ)/V$(INTG_TOP)
ECHO_VCD    = echo_fw.vcd
ECHO_BIN    = ../sw/apps/uart_echo/uart_echo.bin

build_echo: $(ECHO_EXE)

$(ECHO_EXE): $(INTG_SRCS) $(ECHO_TB)
	$(VERILATOR) $(VFLAGS) $(INTG_TOP) \
	    -Mdir $(ECHO_OBJ) \
	    -I../rtl \
	    --public-flat-rw \
	    -GISRAM_AWIDTH=10 \
	    -GDSRAM_AWIDTH=14 \
	    -Wno-UNUSED \
	    -Wno-DECLFILENAME \
	    -Wno-PINCONNECTEMPTY \
	    -Wno-PINMISSING \
	    -Wno-BLKSEQ \
	    -Wno-CASEINCOMPLETE \
	    -Wno-CASEX \
	    -Wno-GENUNNAMED \
	    $(INTG_SRCS) $(ECHO_TB)
	$(MAKE) -C $(ECHO_OBJ) -f V$(INTG_TOP).mk V$(INTG_TOP)

run_echo: $(ECHO_EXE)
	$(ECHO_EXE) $(ECHO_BIN)

echo_fw: build_echo run_echo

wave_echo:
	$(GTKWAVE) $(ECHO_VCD) &

.PHONY: all build build_sram build_intg build_periph build_uart build_sys_timer build_spinlock build_plic \
        build_hello build_loader loader_fw build_loader_ext run_loader_ext loader_ext build_echo run_echo echo_fw wave_echo \
        run run_sram run_intg run_periph run_uart run_sys_timer run_spinlock run_plic run_hello run_loader \
        sram intg periph uart uart_icarus sys_timer spinlock plic hello loader \
        wave wave_sram wave_intg wave_periph wave_uart wave_sys_timer wave_spinlock wave_plic wave_hello clean

# Default target: bus_arbiter
all: build run build_sram run_sram

build: $(ARB_EXE)

$(ARB_EXE): $(ARB_SRC) $(ARB_TB)
	$(VERILATOR) $(VFLAGS) $(ARB_TOP) -Mdir $(ARB_OBJ) $(ARB_SRC) $(ARB_TB)
	$(MAKE) -C $(ARB_OBJ) -f V$(ARB_TOP).mk V$(ARB_TOP)

run: $(ARB_EXE)
	$(ARB_EXE)

build_sram: $(SRAM_EXE)

$(SRAM_EXE): $(SRAM_SRC) $(SRAM_TB)
	$(VERILATOR) $(VFLAGS) $(SRAM_TOP) \
	    -Mdir $(SRAM_OBJ) \
	    -GSRAM_AWIDTH=8 \
	    -Wno-UNUSED \
	    $(SRAM_SRC) $(SRAM_TB)
	$(MAKE) -C $(SRAM_OBJ) -f V$(SRAM_TOP).mk V$(SRAM_TOP)

run_sram: $(SRAM_EXE)
	$(SRAM_EXE)

sram: build_sram run_sram

wave:
	$(GTKWAVE) $(ARB_VCD) &

build_intg: $(INTG_EXE)

$(INTG_EXE): $(INTG_SRCS) $(INTG_TB)
	$(VERILATOR) $(VFLAGS) $(INTG_TOP) \
	    -Mdir $(INTG_OBJ) \
	    -I../rtl \
	    --public-flat-rw \
	    -GISRAM_AWIDTH=10 \
	    -GDSRAM_AWIDTH=14 \
	    -Wno-UNUSED \
	    -Wno-DECLFILENAME \
	    -Wno-PINCONNECTEMPTY \
	    -Wno-PINMISSING \
	    -Wno-BLKSEQ \
	    -Wno-CASEINCOMPLETE \
	    -Wno-CASEX \
	    -Wno-GENUNNAMED \
	    $(INTG_SRCS) $(INTG_TB)
	$(MAKE) -C $(INTG_OBJ) -f V$(INTG_TOP).mk V$(INTG_TOP)

run_intg: $(INTG_EXE)
	$(INTG_EXE)

intg: build_intg run_intg

wave_sram:
	$(GTKWAVE) $(SRAM_VCD) &

wave_intg:
	$(GTKWAVE) $(INTG_VCD) &

clean:
	rm -rf $(ARB_OBJ) $(ARB_VCD) \
	       $(SRAM_OBJ) $(SRAM_VCD) \
	       $(INTG_OBJ) $(INTG_VCD) \
	       $(PERIPH_OBJ) $(PERIPH_VCD) \
	       $(UART_OBJ) $(UART_VVP) $(UART_VCD) \
	       $(TIMER_OBJ) $(TIMER_VCD) \
	       $(SPL_OBJ) $(SPL_VCD) \
	       $(PLIC_OBJ) $(PLIC_VCD) \
	       $(HELLO_OBJ) $(HELLO_VCD) \
	       $(ECHO_OBJ) $(ECHO_VCD) \
	       $(LOADER_EXE) $(LOADEXT_EXE)
