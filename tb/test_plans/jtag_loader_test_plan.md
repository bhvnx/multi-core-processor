Test Plan — JTAG program loader (`axi_loader` + `sw/tools/load.tcl`)

## Scope

The loader is how every program now reaches the cores: PC → USB-JTAG → Zynq PS
→ AXI-Lite (0x4000_0000) → `axi_loader` → ISRAM 0..3 / DSRAM / RUN bit.
This plan validates that path in two stages:

- **Stage S — simulation** (Marpa, no board needed): RTL + the load sequence
  replayed over AXI-Lite. Extends the existing `tb/bench/tb_axi_loader.v`.
- **Stage B — board** (Marpa only, the only person with the Zybo Z7-20):
  `load.tcl` + XSDB + real bitstream. Nothing in Stage B has ever run.

Reference: `docs/jtag_loader.md` (register map, flow, layout).

## What already exists (do not re-test, only extend)

`make -C tb loader` (Icarus, `+imem=hello.mem`) already covers: ID/size
registers, cores held in reset after power-up, RUN write/readback, write of all
4 ISRAMs + DSRAM data + launch flags, full read-back compare, release, 4×27
UART bytes of the hello banner, no trap, STATUS = 0, and a **second
load/run while the first program is still running**.

Gaps this plan closes: byte strobes, unmapped addresses, STATUS trap bit,
per-core different images, RUN=0 resetting peripherals, state left behind by a
previous program, AXI handshake variants, a program that uses `.rodata/.data/
.bss`, and everything about the real XSDB/JTAG/PS path.

## Pass/fail rules

- Any trap, read-back mismatch, missing/garbled UART byte, or timeout = FAIL.
- Every Stage B failure must be recorded with: command line, full XSDB output,
  the trap LEDs, and what the UART showed.

---

## Stage S — Simulation

Environment: Icarus (`make loader`) for loader-level tests; Verilator 5
(`make VERILATOR=$HOME/verilator5/bin/verilator ...`) if a test needs
`rootp->` backdoor visibility. Images from `sw/apps/*/` via `bin2mem.py`.

### Group 10 — Register map and access

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-10.0 | ID_AND_SIZES | Read 0x20000, 0x2000C, 0x20010 | 0x4D435031, 16384, 65536 (already covered) |
| TC-10.1 | RUN_RESET_VALUE | Reset with `RUN_DEFAULT=0`, then with `RUN_DEFAULT=1` | CTRL reads 0 / 1; cores in reset / running accordingly |
| TC-10.2 | CTRL_WRITE_MASKING | Write CTRL with `wstrb=4'b1110`, then `0xFFFF_FFFE`, then `3` | strobe without byte 0 ignored; only bit 0 is RUN |
| TC-10.3 | READONLY_REGS | Write ID, STATUS, ISRAM_SZ, DSRAM_SZ | values unchanged, response OKAY |
| TC-10.4 | UNMAPPED_ADDRESSES | Read/write 0x20014/18/1C, 0x40000, 0x5FFFC, 0x7FFFC | reads 0, writes ignored, no hang, no SRAM change. **Observation:** register space 0x20000-0x3FFFF aliases every 32 bytes (0x20020 and 0x30000 read the ID); harmless while the PS window is 256 KB |
| TC-10.5 | STATUS_LIVE_TRAP | Load an image whose first word is an illegal instruction (0x00000000) | STATUS bit n = 1 for each core, matching `trap[3:0]`; clears after RUN=0→1 with a good image |

### Group 11 — SRAM windows

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-11.0 | ISRAM_FULL_RW | For each core: write address-as-data to all 4096 words, read back | exact match; no aliasing between cores |
| TC-11.1 | ISRAM_ISOLATION | Fill core 0 with 0xA5A5…, others with distinct patterns, read all | each core holds only its own pattern |
| TC-11.2 | DSRAM_FULL_RW | Address-as-data across the whole 64 KB, read back | exact match, including 0x4000–0x400F (launch flags) and the top word 0xFFFC |
| TC-11.3 | BYTE_STROBES | For ISRAM and DSRAM: write 0xFFFFFFFF, then 0x00 with each single-byte strobe and each half-word strobe, read back | only strobed bytes change |
| TC-11.4 | BOUNDARIES | Words at 0x3FFC/0x4000 (ISRAM n/n+1 edge), 0xFFFC/0x10000 (ISRAM/DSRAM edge), 0x1FFFC | no write bleeds across a window edge |
| TC-11.5 | READ_AFTER_WRITE_BACK_TO_BACK | Write then immediately read the same word 1000×, random addresses | always the new value (checks the 1-cycle SRAM latency path) |

### Group 12 — Load / run / reload flow

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-12.0 | HELLO_LOAD_RUN | `hello` flow (existing) | 108 UART bytes, no trap |
| TC-12.1 | RELOAD_WHILE_RUNNING | Existing load #2 while #1 runs | new program output only; no leftover bytes from #1 mid-frame |
| TC-12.2 | PERIPHERALS_RESET_BY_RUN0 | Run `uart_echo` (RX IRQ enabled, PLIC enabled, FIFO holding bytes), then RUN=0→1 with `hello` | UART FIFOs empty, PLIC enables/pending cleared, timer `mtime` back to 0, IRQ mask back to all-masked; hello output clean |
| TC-12.3 | LAUNCH_FLAGS_CLEARED | Run hello (core 0 sets flags 0x4000–0x400C), reload without clearing in DSRAM image | loader clears them; cores 1–3 wait for core 0 again (check via a program that prints before/after) |
| TC-12.4 | DATA_SECTIONS_LOADED | New fw `jl_data`: prints a `.rodata` string, increments a `.data` counter, checks `.bss` is zero | output exactly as expected; proves `-dmem` image at 0x4010 is used and `.bss` is zeroed by core 0 |
| TC-12.5 | PER_CORE_IMAGES | Equivalent of `-imem0..3`: four different programs, each prints its own tag | each core's tag appears once; no cross-talk |
| TC-12.6 | SHORT_THEN_LONG_IMAGE | Load a long image, then a shorter one without clearing | leftover tail words of the old image are never executed (program ends in a spin loop); document this as expected behaviour — the loader does not zero unused ISRAM |
| TC-12.7 | REPEAT_RELOAD | 20 consecutive load/run cycles, alternating `hello` and `uart_echo` | all pass; no drift, no hang |
| TC-12.8 | RESET_DURING_LOAD | Pulse `sys_resetn` low in the middle of an ISRAM write burst | loader returns to idle, RUN returns to RUN_DEFAULT, a fresh load then works |

### Group 13 — AXI-Lite protocol robustness

The loader requires AWVALID and WVALID **together** to start a write. XSDB `mwr` through the PS GP port should do that, but the simulation must prove behaviour when the master does otherwise.

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-13.0 | BREADY_DELAY | Hold BREADY low 0–50 cycles before accepting | no lost response, next transaction OK |
| TC-13.1 | RREADY_DELAY | Same for RREADY | RDATA stable until accepted |
| TC-13.2 | AW_BEFORE_W | Assert AWVALID alone for 10 cycles, then WVALID | write completes once both present (no deadlock, no partial write) — if it deadlocks, report to Bhavana as RTL issue |
| TC-13.3 | W_BEFORE_AW | Same, W first | same |
| TC-13.4 | READ_AND_WRITE_SAME_CYCLE | Assert ARVALID and AW/W together | write wins (per header), read served afterwards, both correct |
| TC-13.5 | BACK_TO_BACK_MIX | 10 000 random reads/writes to SRAM windows vs. a scoreboard | zero mismatches |

### Group 14 — Cores vs. loader clash (documented as unsafe, check the blast radius)

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-14.0 | LOAD_WHILE_RUN1_DSRAM | With cores running, write DSRAM from the loader | no hang, no core trap from the *port clash itself*; value may be racy — record behaviour |
| TC-14.1 | LOAD_WHILE_RUN1_ISRAM | With cores running, write an ISRAM word | record result; confirms why `load.tcl` always clears RUN first |

### Stage S exit criteria

All of Groups 10–13 PASS in `make loader`-style runs (new targets
`loader_regs`, `loader_mem`, `loader_flow`, `loader_axi`); Group 14 observations
written to the results table below. Log the run in `tb/test_plans/` results.

---

## Stage B — On the board (Marpa only)

### B-0 Prerequisites checklist

- [ ] Bhavana's `fpga/out/multi_core_top.bit` and `ps7_init.tcl` (same build — compare the commit hash she gives).
- [ ] Vitis/Vivado `xsdb` and `hw_server` on `PATH` (Windows). `xsdb -version` works.
- [ ] Zybo boot-mode jumper (JP5) on **JTAG**, USB-PROG cable on J12, board powered (switch on, red LED).
- [ ] 3.3 V USB-UART adapter: adapter RX ← **JE1 (V12)**, adapter TX → **JE2 (W16)**, GND common. **Never 5 V.** Confirm pins against the Zybo Z7 reference manual (XDC was written from memory).
- [ ] Terminal at **115200 8N1**, no flow control, on the adapter's COM port.
- [ ] Firmware built: `make PYTHON=python3` (WSL) or the Windows equivalent in `sw/apps/hello`; `hello.bin`, `hello.dmem.bin`, `hello.mem` exist.

### B-1 Bring-up (stop at the first failure and report)

| TC | Name | Command / action | Expected | If it fails |
|----|------|------------------|----------|-------------|
| TC-B1.0 | JTAG_CHAIN | `xsdb`, `connect`, `targets` | `xc7z020`, `arm*#0/1`, DAP visible | cable/jumper/driver (Digilent drivers) |
| TC-B1.1 | FPGA_CONFIG | `xsdb sw/tools/load.tcl -imem hello.bin -hold` (no `-dmem` yet) | "Programming FPGA", "Initialising PS", "Loader found: ISRAM 16384 B per core, DSRAM 65536 B" | ID mismatch → wrong bitstream; no response → `ps7_init` failed (record the exact message — this is the untested part) |
| TC-B1.2 | CORES_HELD | After B1.1: no UART output, all 4 trap LEDs off, `mrd 0x40020004` = 0 | cores in reset | RUN default wrong |
| TC-B1.3 | STATUS_READ | `mrd 0x40020008` | 0 | |

### B-2 Memory access over the real path (cores held, `-hold`)

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-B2.0 | WORD_RW | `mwr 0x40000000 0xDEADBEEF; mrd 0x40000000` | same value |
| TC-B2.1 | PATTERN_ALL_WINDOWS | `dow` a 16 KB pattern file to each ISRAM and 64 KB to DSRAM, `mrd -bin` back and compare (this is what `write_image` does; run once with a random pattern, once with address-as-data) | identical |
| TC-B2.2 | BYTE_ACCESS | `mwr -size b` single bytes into ISRAM 2 and DSRAM, read word | only that byte changed (confirms WSTRB path through the PS) |
| TC-B2.3 | BURST_SIZE | Write images of 4, 100, 956 (hello), 16384 bytes | all verify; `dow` of 16 KB ok |
| TC-B2.4 | OVERSIZE_REJECTED | `-imem` file of 16388 bytes | script prints "ISRAM holds 16384" and exits 1 without touching RUN |

### B-3 Run programs

| TC | Name | Command | Expected |
|----|------|---------|----------|
| TC-B3.0 | HELLO | `make load` in `sw/apps/hello` with `-watch 5` | UART shows four lines `Core n: hello from core n` (order may vary); trap(core3..0)=0000; no LED lit |
| TC-B3.1 | UART_SANITY | Repeat B3.0 ten times, watch for garbled characters | identical output every time (verifies baud 115200 at the 50 MHz MMCM clock) |
| TC-B3.2 | ECHO_IRQ | `uart_echo` (cd sw/apps/uart_echo; `make load`); type characters in the terminal | `>` prompt, every typed byte echoed; paste a 100-char string — nothing lost; core 0 only |
| TC-B3.3 | DATA_PROGRAM | `jl_data` firmware (TC-12.4) loaded with `-dmem` | same output as in simulation |
| TC-B3.4 | PER_CORE_IMAGES | `-imem0 a.bin -imem1 b.bin -imem2 c.bin -imem3 d.bin` | each core's output as expected |
| TC-B3.5 | TRAP_INDICATION | Load an image with an illegal instruction | corresponding LED(s) light, `-watch` prints `trap=...`, script warns |

### B-4 Reload and robustness

| TC | Name | Procedure | Expected |
|----|------|-----------|----------|
| TC-B4.0 | RELOAD_SKIP_INIT | Run hello, then `-skip_init` with `uart_echo`, then back | each program runs cleanly; no stale output |
| TC-B4.1 | RELOAD_20X | Script loop of 20 loads alternating two programs | all succeed, no hung XSDB |
| TC-B4.2 | RELOAD_FROM_TRAPPED | Trap a core (B3.5), then load hello | LED clears, hello runs |
| TC-B4.3 | NOLOAD_RESTART | `-noload` after hello | hello runs again (flags cleared, RAM contents kept) |
| TC-B4.4 | HOLD_THEN_RUN | `-hold`, wait 10 s, then release via `mwr 0x40020004 1` | program starts at that moment |
| TC-B4.5 | POWER_CYCLE | Power off/on, no bitstream | no cores running, no LEDs; XSDB can not read the loader until FPGA is reprogrammed (expected — default build has no standalone image) |
| TC-B4.6 | WRONG_DMEM_BASE | `-dmem_base 0x4000` | script refuses ("must be >= 0x4010") |
| TC-B4.7 | NO_JTAG_CABLE | Run `make load` with USB unplugged | clear error, exit non-zero, not a hang (answer to an open question for Bhavana) |

### B-5 Performance observation (cycle counter)

Per Bhavana: the timer counts cycles. Not a pass/fail test, a measurement.

| TC | Name | Procedure | Record |
|----|------|-----------|--------|
| TC-B5.0 | LOAD_TIME | Time `make load` end-to-end and the `dow` time of 16 KB ×4 | seconds |
| TC-B5.1 | CYCLES_PER_PRINT | Read `mtime` before/after printing one line (UART at 115200 = 434 clk/bit) | cycles; expect ≈ 4340 cycles/char at 50 MHz |
| TC-B5.2 | CORE_SCALING | Same compute kernel on 1 vs. 4 cores (shared DSRAM contention) | cycles per core |

### Stage B exit criteria

B1–B4 all pass; hello and uart_echo run unattended 20 reloads in a row; the
results table below is filled in and the logs are archived with the commit hash
of the bitstream and firmware.

---

## Results (fill in)

| Date | Stage | TC | Result | Bitstream / fw commit | Notes |
|------|-------|----|--------|-----------------------|-------|
| 2026-12-23 | S | TC-10.0 - 14.1 (29 TCs) | PASS | rtl cd5dd87 | `make loader_ext`, Icarus. Group 14: loader access during RUN=1 showed 0/32 differing read-backs (DSRAM and ISRAM) |
| 2026-12-23 | S | note | INFO | | Committed `sw/apps/hello/hello.mem` (148 words) is stale vs. the current startup/linker (fresh build 239 words, sets launch flags). Tests use a fresh build in `tb/build_fw/`. Tell Bhavana to regenerate it |

## Open questions for Bhavana

1. Does the AXI interconnect in the PS always issue AW and W together? (TC-13.2 will show if the loader deadlocks otherwise.)
2. What happens to the PS AXI master (and the PL) on `ps7_init` after a *second* `load.tcl` run without `-skip_init`? (TC-B4.1 will exercise this.)
3. Is there any use of the PL→PS reset (FCLK_RESET0_N) to hold `aresetn`? Which reset does `top_zybo.v` use on a PS reset?
4. `make load` with no JTAG cable (TC-B4.7): expected failure mode?
5. Will the standalone (`ISRAM_INIT_FILE`) build ever be required for the final deliverable? If so a separate test is needed.
