# JTAG program loader

Run any program on the four PicoRV32 cores **without rebuilding the bitstream or
XSA**. The hardware is built once; firmware engineers rebuild their program and
reload it in seconds over the board's USB-JTAG cable.

```
 PC ──USB/JTAG──> Zynq PS ──AXI (0x4000_0000)──> axi_loader ──┬─> ISRAM 0..3 (port B)
        XSDB                                                   ├─> DSRAM      (port B)
                                                               └─> RUN bit → core reset
```

The PS is only an access path (DDR and all MIO peripherals are disabled, so
`ps7_init` cannot trip on board-specific DDR settings). The cores keep running
from the 50 MHz MMCM clock; the PS AXI interface uses the same clock.

> **Status:** the RTL and the load flow are verified in simulation
> (`make -C tb loader`, full AXI-Lite load → run → UART check, twice in a row)
> and the bitstream builds with positive timing slack. The XSDB script
> (`sw/tools/load.tcl`) has been exercised against a stub of the XSDB commands
> but **not yet on a physical board**.

## One-time hardware build

```
vivado -mode batch -source fpga/build.tcl
```

Produces `fpga/out/multi_core_top.{xsa,bit}` and `fpga/out/ps7_init.tcl`.
Hand `fpga/out/` to the firmware engineer. Rebuild only when the RTL changes.

Bitstreams built from the Vivado GUI land there too: `create_project.tcl`
registers `fpga/post_bitstream.tcl` as the impl_1 `write_bitstream` post-hook,
which copies the new bitstream and `ps7_init.tcl` into `fpga/out/` after every
build. (The XSA is only written by `build.tcl`; the loader does not need it.)

## Firmware engineer workflow

Requirements: a RISC-V GCC (`riscv-none-elf-` or `riscv64-linux-gnu-`), `make`,
Python 3, and Vitis/Vivado's `xsdb` on `PATH`. Board in JTAG boot mode, USB
connected, a 3.3 V USB-UART adapter on PMOD JE (JE1 = board TX, JE2 = board RX,
115200 8N1) to see output.

```
cd sw/apps/hello
make            # hello.bin (code), hello.dmem.bin (data), hello.mem
make load       # program FPGA, init PS, load images, release cores
```

New program: copy `sw/apps/hello`, set `TARGET` and `SRCS` in its Makefile.
Everything else (`startup.S`, `linker.ld`, `libc.c`, HAL) is shared via
`sw/common/app.mk`.

`sw/tools/load.tcl` can be used directly; options include `-skip_init` (board
already configured, just reload the program), `-hold`, `-watch <sec>` (print
core trap flags), `-imem0..3` (a different image per core) and `-url` (remote
`hw_server`). Run `xsdb sw/tools/load.tcl` with no arguments for the list.

## Program layout (what the linker/startup now assume)

| Region | Address | Content |
|---|---|---|
| ISRAM (per core, 16 KB) | `0x0000` | `.text`; reset vector at `0x00`, IRQ vector at `0x10` |
| DSRAM `0x0000–0x3FFF` | | per-core stacks, 4 KB each (`sp = (id+1) * 0x1000`) |
| DSRAM `0x4000–0x400F` | | core launch flags (HW/FW spec §3.4), cleared by the loader |
| DSRAM `0x4010–` | | `.rodata` + `.data` (written by the loader), then `.bss` |

- The cores cannot read instruction memory as data, so `.rodata` and `.data`
  live in DSRAM and the loader writes them directly; there is no copy loop.
- All four cores run the same image and self-select with the core-ID register.
  Core 0 zeroes `.bss`, then writes the launch flags of cores 1–3.
- Interrupts are masked at reset. `hal/irq.h` has `irq_set_mask()`; define
  `void irq_handler(uint32_t pending)` to receive them.
- An ISRAM-only image (`ISRAM_INIT_FILE`, standalone bitstream) cannot carry
  `.rodata`/`.data`; keep such programs free of constants and initialised data.

## Loader register map (AXI base `0x4000_0000`, 256 KB window)

| Offset | Name | Access | Function |
|---|---|---|---|
| `0x00000 + n*0x4000` | ISRAM *n* | R/W | core *n* instruction SRAM, 16 KB |
| `0x10000` | DSRAM | R/W | shared data SRAM, 64 KB |
| `0x20000` | ID | R | `0x4D435031` ("MCP1") |
| `0x20004` | CTRL | R/W | bit 0 RUN: 0 = cores held in reset, 1 = running |
| `0x20008` | STATUS | R | bits [3:0] = trap of cores 3..0 |
| `0x2000C` | ISRAM_SZ | R | bytes per instruction SRAM |
| `0x20010` | DSRAM_SZ | R | bytes of data SRAM |

SRAM windows honour byte strobes. They are only safe while RUN = 0.
Writing RUN = 0 also resets every peripheral (the cores' reset drives them),
so a reload starts from a clean system.

## Power-up behaviour

- Default build: RUN powers up as 0 — the cores sit in reset until loaded.
  (All four trap LEDs stay off; they only light if a core traps.)
- Build with an ISRAM image (`-tclargs prog.mem`, see `create_project.tcl`):
  RUN defaults to 1 and the board runs that image at power-up with no PS or
  JTAG involved. A JTAG load can still override it.

## Known limits

- RV32IM only; 16 KB code per core; about 48 KB for data, bss and heap.
- JTAG loading needs a PC attached; it does not exercise booting from
  QSPI/SD. That needs a separate test if the product requires it.
- No debugger (breakpoints, single-step); use the UART, the trap flags and
  `mrd` on the DSRAM window (`0x4001_0000`) to inspect results.
- The loader does not stop the PS from being used for other things later;
  switch to the Zybo Z7 board preset in `fpga/create_bd.tcl` for DDR.
