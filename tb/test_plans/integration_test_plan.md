Integration Test Plan — `multi_core_top`

## Scope

Tests in this section drive the full `multi_core_top` module: 4 PicoRV32 cores,
4 private instruction SRAMs (ISRAMs), 1 bus arbiter, and 1 shared data SRAM
(DSRAM). The primary tool is pre-loading ISRAMs with RV32I machine code and
observing DSRAM state after execution.

## Test Environment

- **ISRAM pre-load**: before releasing reset the testbench writes 32-bit words
  directly into the ISRAM array of each core via Verilator backdoor access.
- **Completion detection**: each program ends with a `jal x0, 0` (spin loop)
  after writing a per-core **done sentinel** to a fixed DSRAM address. The
  testbench polls those addresses and times out if a sentinel never appears.
- **Timeout**: 2000 clock cycles per test; a timeout is a FAIL.
- **Trap monitoring**: `trap[3:0]` is sampled every cycle. Any unexpected trap
  is a FAIL.
- **Parameters used**: `ISRAM_AWIDTH = 10` (1 KB per core, fast sim),
  `DSRAM_AWIDTH = 14` (64 KB shared, still covers full address map).

## Sentinel / address conventions

| Symbol | Address | Used for |
|--------|---------|----------|
| `DONE_C0` | `0x0000_4000` | Core 0 done sentinel |
| `DONE_C1` | `0x0000_4004` | Core 1 done sentinel |
| `DONE_C2` | `0x0000_4008` | Core 2 done sentinel |
| `DONE_C3` | `0x0000_400C` | Core 3 done sentinel |
| `DATA_C0` | `0x0000_0100` | Core 0 private data write target |
| `DATA_C1` | `0x0000_1100` | Core 1 private data write target |
| `DATA_C2` | `0x0000_2100` | Core 2 private data write target |
| `DATA_C3` | `0x0000_3100` | Core 3 private data write target |
| `SHARED`  | `0x0000_4100` | Single shared address used by all cores |

## RV32I instruction encodings used in programs

| Assembly | Encoding | Notes |
|----------|----------|-------|
| `addi x1, x0, imm` | varies | load small immediate into x1 |
| `lui x2, upper` | varies | load 20-bit upper immediate into x2 |
| `addi x2, x2, lower` | varies | add lower 12 bits to x2 |
| `sw x1, 0(x2)` | `0x00112023` (imm=0) | store x1 to address in x2 |
| `lw x3, 0(x2)` | `0x00012183` (imm=0) | load from address in x2 into x3 |
| `sw x3, 4(x2)` | `0x00312223` (imm=4) | store x3 to x2+4 |
| `jal x0, 0` | `0x0000006F` | spin loop (halt) |

---

## Test Cases

---

### Group 1 — Routing: mem_instr gate correctness

Verify that instruction fetches always go to the private ISRAM and never
appear on the arbiter/DSRAM path, and vice versa for data accesses.

#### TC-1.0 — FETCH_NEVER_HITS_DSRAM

**Setup:** Load Core 0 ISRAM with a 4-instruction program that writes one
sentinel to DSRAM (`DONE_C0 = 0xAA`) then spins. Cores 1–3 ISRAMs hold only
spin loops (no data ops).

**Stimulus:** Release reset, run 500 cycles.

**Pass criteria:**
- `DONE_C0` in DSRAM reads `0xAA` (Core 0 write completed)
- Total number of `dsram_valid` pulses observed equals the number of data
  store/load instructions in the program (≤ 2). No extra transactions from
  instruction fetches.
- `trap[3:0]` remains `0` throughout.

---

#### TC-1.1 — DATA_NEVER_HITS_ISRAM

**Setup:** Load Core 0 ISRAM with a program that performs a store to `DATA_C0`
and a load back from `DATA_C0`, then writes sentinel `0xBB` to `DONE_C0`.

**Stimulus:** Release reset, run until sentinel appears or timeout.

**Pass criteria:**
- `DONE_C0` = `0xBB`
- `DATA_C0` contains the value stored by the program
- No store transaction ever targets the ISRAM address range (`mem_instr=1`
  transactions are read-only from the core's perspective; a write with
  `mem_instr=1` must never occur)

---

### Group 2 — Instruction fetches independent of DSRAM arbitration

Verify that a core stalled waiting for a DSRAM grant does not block other
cores from fetching their own instructions.

#### TC-2.0 — ISRAM_FETCH_UNBLOCKED_BY_ARB

**Setup:**
- Core 0 ISRAM: tight loop that repeatedly stores to `DATA_C0` (keeps the
  arbiter busy for many cycles), then writes `DONE_C0 = 0x01` and spins.
- Core 1 ISRAM: a long linear sequence of `addi` instructions (no data
  accesses) that accumulates a result in a register, then stores the result
  to `DONE_C1` and spins.

**Stimulus:** Release reset. Run until both `DONE_C0` and `DONE_C1` appear.

**Pass criteria:**
- Both sentinels appear within timeout.
- `DONE_C1` equals the expected accumulated result (testbench can predict
  this from the number of `addi` steps).
- Demonstrates that Core 1's instruction stream completed independently of
  Core 0's DSRAM traffic.

---

### Group 3 — Concurrent DSRAM access by all 4 cores

#### TC-3.0 — ALL_CORES_WRITE_SEPARATE_ADDRS

**Setup:** Each core runs a program that writes a unique value to its private
data region then writes its done sentinel:

| Core | Writes value | To address | Sentinel |
|------|-------------|-----------|---------|
| 0 | `0x00000011` | `DATA_C0` | `DONE_C0 = 0xC0` |
| 1 | `0x00000022` | `DATA_C1` | `DONE_C1 = 0xC1` |
| 2 | `0x00000033` | `DATA_C2` | `DONE_C2 = 0xC2` |
| 3 | `0x00000044` | `DATA_C3` | `DONE_C3 = 0xC3` |

**Stimulus:** Release reset. Poll until all 4 sentinels appear or timeout.

**Pass criteria:**
- All 4 sentinel addresses contain their expected values.
- `DATA_C0` = `0x11`, `DATA_C1` = `0x22`, `DATA_C2` = `0x33`, `DATA_C3` = `0x44`.
- No core's write overwrites another core's target address.
- `trap[3:0]` = `0` throughout.

---

#### TC-3.1 — ALL_CORES_WRITE_SAME_ADDR

**Setup:** All 4 cores write a unique value to `SHARED` then write their done
sentinel. Round-robin order (starting from Core 0): Core 0 writes first, then
Core 1, Core 2, Core 3.

| Core | Writes to `SHARED` |
|------|-------------------|
| 0 | `0x000000AA` |
| 1 | `0x000000BB` |
| 2 | `0x000000CC` |
| 3 | `0x000000DD` |

**Stimulus:** Release reset. Poll until all 4 sentinels appear or timeout.

**Pass criteria:**
- All 4 sentinels appear.
- `SHARED` contains the value written by the **last** core to be granted
  (determined by the round-robin order at the time of the conflicting writes).
- Only one value survives; no intermediate value is visible after the last
  write.

---

#### TC-3.2 — TWO_WRITERS_TWO_READERS

**Setup:**
- Core 0: write `0xAAAAAAAA` to `SHARED`, then write `DONE_C0`.
- Core 1: write `0xBBBBBBBB` to `SHARED + 4`, then write `DONE_C1`.
- Core 2 (reader): waits in a polling loop reading `SHARED` until it sees a
  non-zero value, stores the value to `DATA_C2`, then writes `DONE_C2`.
- Core 3 (reader): same but polls `SHARED + 4`, stores to `DATA_C3`, writes
  `DONE_C3`.

**Stimulus:** Release reset. Poll until all 4 sentinels appear or timeout.

**Pass criteria:**
- `DATA_C2` = `0xAAAAAAAA`
- `DATA_C3` = `0xBBBBBBBB`
- Both readers received the correct data written by their paired writer.

---

### Group 4 — Out-of-range DSRAM address (address aliasing)

The DSRAM uses `mem_addr[DSRAM_AWIDTH+1:2]` as the word address. Bits above
`DSRAM_AWIDTH+1` are silently discarded. There is no bus error or trap for
out-of-range data addresses.

#### TC-4.0 — ADDR_WRAP_ONE_PAST_END

With `DSRAM_AWIDTH = 14`, the last in-range byte address is `0x0000_FFFC`
(word 16383). The address `0x0001_0000` has word bits `[15:0] = 0x0000`, so
it aliases to word 0 (`0x0000_0000`).

**Setup:** Core 0 program:
1. Write `0x12345678` to `0x0000_0000` (in-range, word 0).
2. Write `0xDEADBEEF` to `0x0001_0000` (out-of-range, aliases to word 0).
3. Read back from `0x0000_0000`, store result to `DATA_C0`.
4. Write `DONE_C0`.

**Stimulus:** Release reset. Poll until `DONE_C0` appears or timeout.

**Pass criteria:**
- `DONE_C0` appears within timeout (no hang).
- `DATA_C0` = `0xDEADBEEF` (the out-of-range write landed at word 0,
  overwriting the first write).
- `trap[0]` = `0` (word-aligned access, no misalign trap).

---

#### TC-4.1 — ADDR_WRAP_MAX_WORD_ALIGNED

Address `0xFFFF_FFFC` is word-aligned. Its word bits `[DSRAM_AWIDTH+1:2]`
alias to some word within the DSRAM.

**Setup:** Core 0 program:
1. Compute the alias address: `expected_alias = 0xFFFF_FFFC & ((1 << (DSRAM_AWIDTH+2)) - 4)`.
2. Write `0xCAFECAFE` to `0xFFFF_FFFC`.
3. Read back from the alias address, store to `DATA_C0`.
4. Write `DONE_C0`.

**Stimulus:** Release reset. Poll until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` appears within timeout (system does not hang on a max address).
- `DATA_C0` = `0xCAFECAFE` (write arrived at the aliased word).
- `trap[0]` = `0`.

---

### Group 5 — Reset and trap

#### TC-5.0 — ALL_CORES_BOOT_FROM_ADDR_ZERO

All cores have `PROGADDR_RESET = 0x0000_0000`. After reset is de-asserted,
each core must begin execution at `0x0000_0000`.

**Setup:** Load each ISRAM with a 4-word program:
1. `addi x1, x0, 0xEX` — encodes a unique sentinel value *only at word 0*.
2. `lui  x2, 4`         — load DONE address.
3. `sw   x1, off(x2)`   — write sentinel to DONE_CX.
4. `jal  x0, 0`         — spin.

All words beyond word 3 are filled with `jal x0, 0` (spin) by the backdoor
loader. Assert reset for 4 cycles, then de-assert.

**Stimulus:** Release reset. Run until all 4 done sentinels appear or timeout.

**Pass criteria:**
- `DONE_C0` = `0xE0`, `DONE_C1` = `0xE1`, `DONE_C2` = `0xE2`, `DONE_C3` = `0xE3`.

**Why this proves boot from address 0:**
`x1 = 0` after reset. The `addi` that writes the non-zero sentinel is the
instruction at word 0 only; no branch can re-visit it. A core that skips
word 0 stores 0 instead of `0xEX` → wrong sentinel → FAIL. A core that starts
at word 1 or later either stores the wrong value or spins forever in the
fill area. The only way to observe all four correct sentinels is if all four
cores executed starting at PC = `0x0000_0000`.

- `trap[3:0]` = `0` throughout.

---

#### TC-5.1 — ILLINSN_TRAPS_ONE_CORE_ONLY

**Setup:**
- Core 0 ISRAM word 0: `0x00000000` (opcode bits `[6:0] = 0b0000000`, undefined
  in RV32I, triggers `CATCH_ILLINSN`). Note: `0x0000000F` is the FENCE opcode
  and is treated as a NOP by PicoRV32 — it does **not** trap.
- Cores 1–3 ISRAMs: write sentinels then spin (valid programs).

**Stimulus:** Release reset. Run 500 cycles.

**Pass criteria:**
- `trap[0]` asserts (Core 0 hit illegal instruction).
- `trap[3:1]` = `0` (other cores unaffected).
- `DONE_C1`, `DONE_C2`, `DONE_C3` all appear within timeout (other cores
  continue executing normally after Core 0 traps).

---

### Group 6 — Write and read back via executing program

End-to-end test closest to real firmware: each core runs a multi-step program
involving instruction fetch, data write, data read, conditional branch, and
store of a computed result.

#### TC-6.0 — SINGLE_CORE_WRITE_READBACK

**Setup:** Core 0 program (others spin):
1. `addi x1, x0, 0x55` — x1 = 0x55
2. `lui x2, 4` — x2 = 0x4000 (`SHARED`)
3. `sw x1, 0(x2)` — DSRAM[0x4000] = 0x55
4. `lw x3, 0(x2)` — x3 = DSRAM[0x4000]
5. `sw x3, 4(x2)` — DSRAM[0x4004] = x3 (write-back of what was read)
6. Write `DONE_C0 = 0xFF`.
7. Spin.

**Pass criteria:**
- `DONE_C0` = `0xFF`
- `DSRAM[0x4000]` = `0x55`
- `DSRAM[0x4004]` = `0x55` (proving the load returned the correct value)

---

#### TC-6.1 — ALL_CORES_WRITE_READ_OWN_REGION

**Setup:** Each core runs a program:
1. Write a unique value to its private region (`DATA_Cx`).
2. Load from `DATA_Cx` into a register.
3. Store the loaded value at `DATA_Cx + 4` (proof of read-back).
4. Write done sentinel.

| Core | Writes | To | Reads back to |
|------|--------|----|---------------|
| 0 | `0x0A0A0A0A` | `DATA_C0` | `DATA_C0 + 4` |
| 1 | `0x0B0B0B0B` | `DATA_C1` | `DATA_C1 + 4` |
| 2 | `0x0C0C0C0C` | `DATA_C2` | `DATA_C2 + 4` |
| 3 | `0x0D0D0D0D` | `DATA_C3` | `DATA_C3 + 4` |

**Pass criteria:**
- All 4 done sentinels appear.
- For each core: `DATA_Cx + 4` == `DATA_Cx` (read-back value matches write).
- No cross-contamination between cores' private regions.

---

### Group 7 — Peripheral Address Routing

Verifies the address decoder correctly routes accesses to peripheral base addresses rather than
DSRAM, and that each peripheral responds without hanging the bus.

> **Extended timeout:** Groups 7–11 use a 20 000-cycle timeout. UART TX frames at 115 200 bps
> take ~4 340 cycles each; spinlock contention and timer deadlines require additional slack.

#### Sentinel / address conventions for Groups 7–11

| Symbol | Address | Used for |
|--------|---------|---------|
| `PDATA` | `0x0000_4200` | scratch word for peripheral read results |
| `PDATA+4` | `0x0000_4204` | second scratch word |

#### Peripheral base addresses (from `memory_map.vh`)

| Peripheral | Base address | `lui` immediate |
|------------|-------------|-----------------|
| UART       | `0x1000_0000` | `0x10000` |
| Timer      | `0x1001_0000` | `0x10010` |
| Spinlock   | `0x1002_0000` | `0x10020` |
| PLIC       | `0x1003_0000` | `0x10030` |
| GPIO stub  | `0x1004_0000` | `0x10040` |

---

#### TC-7.0 — UART_STATUS_ROUTED_TO_PERIPHERAL

**Setup:** Core 0 program (cores 1–3 spin):
1. `lui x1, 0x10000` — x1 = UART base `0x1000_0000`
2. `lw x2, 8(x1)` — read STATUS register (offset `0x08`)
3. Store x2 to `PDATA`
4. Write `DONE_C0 = 0x70`
5. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` appears or timeout.

**Pass criteria:**
- `DONE_C0` = `0x70` (no hang — addr decoder responded without stalling the bus).
- `PDATA` = `0x0000_0001` (STATUS[0] = TX_READY after reset; STATUS register default per spec §5.1).
- No transaction from Core 0 produces a `dsram_valid` pulse at address `0x1000_0008`
  (verify via Verilator signal probe that the UART valid wire fired, not the DSRAM valid wire).
- `trap[3:0]` = `0` throughout.

---

#### TC-7.1 — TIMER_MTIME_ADVANCES_WHEN_READ

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10010` — x1 = Timer base `0x1001_0000`
2. `lw x2, 0(x1)` — read MTIME_LO (offset `0x00`)
3. Store x2 to `PDATA`
4. `lw x3, 0(x1)` — read MTIME_LO again (some cycles later)
5. Store x3 to `PDATA+4`
6. Write `DONE_C0 = 0x71`
7. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` = `0x71`.
- `PDATA+4` > `PDATA` (counter advanced between the two reads; confirms the timer
  increments and that reads are routed to the timer, not DSRAM where `0x1001_0000` aliases
  would return stale data).
- `trap[3:0]` = `0` throughout.

---

#### TC-7.2 — SPINLOCK_FREE_ON_RESET_VIA_DECODER

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10020` — x1 = Spinlock base `0x1002_0000`
2. `lw x2, 0(x1)` — test-and-set LOCK0 (offset `0x00`)
3. Store x2 to `PDATA`
4. Write `DONE_C0 = 0x72`
5. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` = `0x72`.
- `PDATA` = `0x0000_0000` (LOCK0 was free after reset; read returned 0 and lock is now held).
- `trap[3:0]` = `0` throughout.

---

#### TC-7.3 — PLIC_ENABLE_REGISTER_ROUNDTRIP

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10030` — x1 = PLIC base `0x1003_0000`
2. `addi x2, x0, 3` — x2 = `0x03` (enable mask bits 0 and 1)
3. `sw x2, 4(x1)` — write ENABLE0 (offset `0x04`)
4. `lw x3, 4(x1)` — read ENABLE0 back
5. Store x3 to `PDATA`
6. Write `DONE_C0 = 0x73`
7. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` = `0x73`.
- `PDATA` = `0x0000_0003` (write-then-read-back; confirms access goes to PLIC, not DSRAM
  or any other peripheral).
- `trap[3:0]` = `0` throughout.

---

#### TC-7.4 — GPIO_STUB_RETURNS_ZERO_NO_HANG

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10040` — x1 = GPIO base `0x1004_0000`
2. `lw x2, 0(x1)` — read GPIO[0] (Phase 2 reserved; stub must respond)
3. Store x2 to `PDATA`
4. Write `DONE_C0 = 0x74`
5. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` = `0x74` (no hang; addr decoder acknowledged the access immediately).
- `PDATA` = `0x0000_0000` (stub returns `rdata=0` per spec §3 special handling).
- `trap[3:0]` = `0` throughout.

---

### Group 8 — UART Integration

End-to-end tests that drive real UART frames through the full bus stack from executing core
programs, verifying TX transmission and RX reception at the `uart_tx`/`uart_rx` top-level ports.

#### TC-8.0 — CORE_POLLS_STATUS_AND_TRANSMITS

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10000` — UART base
2. Poll STATUS[0] (TX_READY): `lw x2, 8(x1)`; loop on bit 0 clear (`andi x2, x2, 1`; `beq x2, x0, poll`).
3. `addi x3, x0, 0x41` — x3 = `'A'` (ASCII 0x41)
4. `sw x3, 0(x1)` — write `'A'` to TX_DATA (offset `0x00`)
5. Write `DONE_C0 = 0x80`
6. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` or timeout (20 000 cycles).

**Pass criteria:**
- `DONE_C0` = `0x80`.
- `uart_tx` output goes low (start bit) within a small number of cycles after the write to
  TX_DATA, and then transitions through the LSb-first 8N1 frame for `0x41` =
  `0100_0001b`: start=0, D0=1, D1=0, D2=0, D3=0, D4=0, D5=0, D6=1, D7=0, stop=1.
- `trap[3:0]` = `0` throughout.

---

#### TC-8.1 — CORE_RECEIVES_UART_BYTE

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10000` — UART base
2. Poll STATUS[1] (RX_AVAIL): `lw x2, 8(x1)`; extract bit 1; loop until set.
3. `lw x3, 4(x1)` — read RX_DATA (offset `0x04`)
4. Store x3 to `PDATA`
5. Write `DONE_C0 = 0x81`
6. Spin.

**Stimulus:**
- Release reset.
- After ~20 cycles (let Core 0 start its poll loop), testbench drives `uart_rx` with an
  8N1 frame for `0xA5` at BAUD_DIV=434 (one bit per 434 cycles, full frame ~4 340 cycles).
- Run until `DONE_C0` or timeout (20 000 cycles).

**Pass criteria:**
- `DONE_C0` = `0x81`.
- `PDATA` = `0x800000A5` (bit[31]=1 indicating valid byte, data = `0xA5` per UART RX_DATA format).
- `trap[3:0]` = `0` throughout.

---

#### TC-8.2 — TWO_CORES_ACCESS_UART_SERIALIZED

**Setup:**
- Core 0 program: polls STATUS[0] once, writes `0x11` to TX_DATA, writes `DONE_C0 = 0x82`.
- Core 1 program: polls STATUS[0] once, writes `0x22` to TX_DATA, writes `DONE_C1 = 0x82`.
- Cores 2–3 spin.

**Stimulus:** Release reset. Run until both `DONE_C0` and `DONE_C1` appear or timeout.

**Pass criteria:**
- Both sentinels appear without timeout (the bus arbiter serialized the two cores' UART
  writes; neither core stalled indefinitely).
- `uart_tx` shows two distinct 8N1 frames in sequence: one for `0x11` and one for `0x22`
  (order depends on which core was granted first; both must appear).
- `trap[3:0]` = `0` throughout.

---

### Group 9 — System Timer Integration

#### TC-9.0 — CORE_READS_ADVANCING_MTIME

This test is identical to TC-7.1 — TIMER_MTIME_ADVANCES_WHEN_READ. Run TC-7.1 to satisfy
this criterion. Listed here for completeness in the timer group.

---

#### TC-9.1 — TIMER_IRQ_ASSERTS_AFTER_DEADLINE

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10010` — Timer base
2. `lw x2, 0(x1)` — read MTIME_LO
3. `addi x2, x2, 100` — deadline = current_mtime + 100
4. `sw x2, 8(x1)` — write MTIMECMP0_LO (offset `0x08`); MTIMECMP0_HI stays at reset value `0xFFFF_FFFF`
5. Write `DONE_C0 = 0x90`
6. Spin.

**Stimulus:** Release reset. Run until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` = `0x90`.
- After `DONE_C0` appears, testbench observes `irq_timer[0]` (Verilator DPI:
  `top->multi_core_top__DOT__irq_timer` bit 0) asserting within 110 cycles of the
  MTIMECMP0_LO write (deadline was 100 cycles out; allow 10 cycles margin for ISRAM
  instruction fetch latency).
- `irq_timer[1:3]` = `0` throughout (other cores' timers unaffected; their MTIMECMP are
  still at reset value `0xFFFF_FFFF_FFFF_FFFF`).
- `trap[3:0]` = `0` throughout.

---

#### TC-9.2 — ALL_FOUR_TIMERS_FIRE_AT_SAME_DEADLINE

**Setup:**
- Cores 0–3 each run a program that:
  1. Reads MTIME_LO from the shared timer.
  2. Writes `current_mtime + 200` to its own MTIMECMP_LO (at offsets `0x08`, `0x18`, `0x28`, `0x38` respectively).
  3. Writes its done sentinel (`DONE_CX = 0x92`).
  4. Spins.

**Stimulus:** Release reset. Run until all 4 sentinels or timeout.

**Pass criteria:**
- All 4 sentinels appear.
- Testbench observes `irq_timer[3:0]` transitioning from `4'b0000` to `4'b1111` within a
  window of ~400 cycles after the last MTIMECMP write (all deadlines within ~200 cycles of
  each other, spread only by arbitration delays).
- `trap[3:0]` = `0` throughout.

---

### Group 10 — Spinlock Integration: Multi-Core Mutual Exclusion

The key distinction from block-level spinlock tests: these tests exercise the atomic
test-and-set through the full arbiter + addr_decoder path with real core contention.
The spinlock is the only guarantee preventing a lost update on the shared counter.

#### TC-10.0 — TWO_CORES_SPINLOCK_MUTUAL_EXCLUSION

**Setup:**
- `SHARED` = `0x0000_4100` (inter-core shared region, initialized to `0` by testbench backdoor).
- Core 0 and Core 1 each run the same acquire-increment-release program:
  1. `lui x1, 0x10020` — Spinlock base
  2. `spin: lw x2, 0(x1)` — test-and-set LOCK0
  3. `bne x2, x0, spin` — if busy, retry (spin)
  4. `lui x4, 4; addi x4, x4, 0x100` — x4 = `SHARED` (`0x0000_4100`)
  5. `lw x5, 0(x4)` — read current counter
  6. `addi x5, x5, 1` — increment
  7. `sw x5, 0(x4)` — write back
  8. `sw x0, 0(x1)` — release LOCK0 (write 0)
  9. Write done sentinel.
  10. Spin.
- Cores 2–3 spin.

**Stimulus:** Release reset. Run until both `DONE_C0` and `DONE_C1` or timeout.

**Pass criteria:**
- Both sentinels appear.
- `SHARED` = `0x0000_0002` (counter incremented exactly twice — once per core with no lost update).
- `trap[3:0]` = `0` throughout.

**Why this is an integration test:** Lost-update prevention requires the spinlock's
atomic test-and-set to be honoured through the arbiter. If the arbiter interleaves the two
cores' critical sections, the counter would be `1` (one write overwrites the other).
The block-level spinlock test cannot catch this because it drives the DUT with a single bus
master; only the full top-level reveals contention between two independent bus masters.

---

#### TC-10.1 — ALL_FOUR_CORES_SPINLOCK_SERIALIZATION

**Setup:** Identical to TC-10.0 but all 4 cores run the acquire-increment-release program.
`SHARED` initialized to `0` by testbench backdoor.

**Stimulus:** Release reset. Run until all 4 sentinels or timeout.

**Pass criteria:**
- All 4 sentinels appear.
- `SHARED` = `0x0000_0004` (counter incremented exactly 4 times, one per core).
- `trap[3:0]` = `0` throughout.

---

#### TC-10.2 — SPINLOCK_PREVENTS_LOST_UPDATE_STRESS

**Setup:** Cores 0 and 1 each iterate the acquire-increment-release loop **8 times** before
writing their done sentinel. `SHARED` initialized to `0` by testbench backdoor.

**Stimulus:** Release reset. Run until both sentinels or timeout (use 100 000-cycle timeout
for this TC only, to allow up to 16 total lock acquisitions with contention delays).

**Pass criteria:**
- Both sentinels appear.
- `SHARED` = `0x0000_0010` (16 total increments; no lost updates under sustained contention).
- `trap[3:0]` = `0` throughout.

---

### Group 11 — PLIC Integration

These tests verify end-to-end IRQ delivery: peripheral → PLIC register path → `coreN_irq`
output → PicoRV32 `irq` input, all running through the full address-decoded bus.

> **Testbench probes used in this group:**
> - `irq_uart_rx` / `irq_uart_tx` are driven from `uart.v` internally and are visible via
>   Verilator DPI (`top->multi_core_top__DOT__irq_uart_rx`).
> - `core0_irq` through `core3_irq` are visible via
>   `top->multi_core_top__DOT__core0_irq` etc.
> - `irq_timer[3:0]` is visible via `top->multi_core_top__DOT__irq_timer`.
> - `uart_rx` is a top-level input driven directly by the testbench.

---

#### TC-11.0 — UART_RX_IRQ_ROUTED_THROUGH_PLIC_TO_CORE0

**Setup:** Core 0 program (others spin):
1. `lui x1, 0x10030` — PLIC base
2. `addi x2, x0, 2` — mask = enable source 1 (UART RX)
3. `sw x2, 4(x1)` — write ENABLE0 (`0x1003_0004`)
4. Write `DONE_C0 = 0xB0` (sentinel: PLIC configured)
5. Spin.

**Stimulus:**
- Release reset. Run until `DONE_C0` appears (PLIC configured).
- Testbench then drives `uart_rx` with an 8N1 frame (any byte; frame takes ~4 340 cycles).
- Continue running until `irq_uart_rx` asserts (observable via DPI) or timeout.

**Pass criteria:**
- `DONE_C0` = `0xB0`.
- After the UART frame completes, `irq_uart_rx` asserts.
- `core0_irq[2]` asserts simultaneously (source 1 → IRQ[2] per spec §6, UART RX IRQ line).
- `core1_irq[2]`, `core2_irq[2]`, `core3_irq[2]` remain `0` (ENABLE1–ENABLE3 are `0x00`).
- `trap[3:0]` = `0` throughout.

---

#### TC-11.1 — TIMER_IRQ_BYPASSES_PLIC_DIRECTLY_TO_CORE

**Setup:** Core 1 program (others spin):
1. `lui x1, 0x10010` — Timer base
2. `lw x2, 0(x1)` — read MTIME_LO
3. `addi x2, x2, 50` — deadline = now + 50
4. `sw x2, 0x18(x1)` — write MTIMECMP1_LO (core 1 offset `0x18`)
5. Write `DONE_C1 = 0xB1`
6. Spin.

**No PLIC configuration is performed** — ENABLEx registers remain at reset value `0x00`.

**Stimulus:** Release reset. Run until `DONE_C1` appears, then run 100 more cycles.

**Pass criteria:**
- `DONE_C1` = `0xB1`.
- `irq_timer[1]` asserts within ~60 cycles of the MTIMECMP1_LO write (DPI probe).
- `core1_irq[0]` asserts simultaneously (IRQ[0] is the direct timer path per spec §6).
- `core1_irq[2]`, `core1_irq[3]` remain `0` (PLIC not involved; no UART source pending).
- PLIC PENDING register reads `0x00` (timer does not appear in PLIC PENDING per spec §5.4).
- `trap[3:0]` = `0` throughout.

---

#### TC-11.2 — PER_CORE_PLIC_ENABLE_MASK_ISOLATES_IRQ

**Setup:** Core 2 program (others spin):
1. `lui x1, 0x10030` — PLIC base
2. `addi x2, x0, 2` — enable source 1 for core 2 only
3. `sw x2, 0x0C(x1)` — write ENABLE2 (offset `0x0C`)
4. Write `DONE_C2 = 0xB2`
5. Spin.

**Stimulus:**
- Release reset. Run until `DONE_C2` (PLIC configured).
- Testbench drives `uart_rx` with one frame to trigger `irq_uart_rx`.
- Run 100 more cycles.

**Pass criteria:**
- `DONE_C2` = `0xB2`.
- `core2_irq[2]` asserts after the frame completes (source 1 → IRQ[2]; enabled on core 2).
- `core0_irq[2]`, `core1_irq[2]`, `core3_irq[2]` remain `0` (source 1 not enabled on other cores).
- `trap[3:0]` = `0` throughout.

---

#### TC-11.3 — PLIC_CLAIM_ACK_CLEARS_IRQ_OBSERVED_FROM_CORE

**Setup:** Core 0 program (others spin):
1. Enable UART RX source on core 0: `lui x1, 0x10030`; `addi x2, x0, 2`; `sw x2, 4(x1)`.
2. Poll `core0_irq[2]` indirectly by polling PLIC CLAIM0 until it returns non-zero:
   `poll: lw x3, 0x18(x1)` — read CLAIM0 (offset `0x18`); `beq x3, x0, poll`.
3. Store x3 to `PDATA` (the claimed source ID).
4. `sw x3, 0x18(x1)` — write ack to CLAIM0 (source ID back to CLAIM0).
5. `lw x4, 0(x1)` — read PENDING.
6. Store x4 to `PDATA+4`.
7. Write `DONE_C0 = 0xB3`.
8. Spin.

**Stimulus:**
- Release reset. Run until Core 0 starts polling CLAIM0 (~50 cycles).
- Testbench drives `uart_rx` with one frame while Core 0 is in the poll loop.
- Testbench also de-asserts `uart_rx` to idle before the CLAIM ack (prevents re-assertion).
- Run until `DONE_C0` or timeout.

**Pass criteria:**
- `DONE_C0` = `0xB3`.
- `PDATA` = `0x0000_0001` (source ID 1 for UART RX).
- `PDATA+4` = `0x0000_0000` (PENDING[1] cleared after ack with source de-asserted).
- `core0_irq[2]` observed via DPI is `0` after the CLAIM ack (IRQ cleared end-to-end).
- `trap[3:0]` = `0` throughout.

---

## Pass/Fail summary criteria

| Category | Criterion |
|----------|-----------|
| Routing | Instruction fetches never appear as DSRAM transactions |
| Isolation | Core X's ISRAM is inaccessible to Core Y |
| Arbitration | All cores get DSRAM access; no starvation within 2000 cycles |
| Data integrity | Every written value reads back correctly |
| Out-of-range | System does not hang; aliasing is predictable |
| Reset | All cores start at address 0x0000_0000 after reset |
| Trap isolation | A trap on one core does not affect other cores |
| Peripheral routing | Each peripheral address range is decoded and acknowledged; no DSRAM aliasing |
| UART TX | Core-initiated TX writes produce correct 8N1 frames on `uart_tx` |
| UART RX | Testbench-driven frames on `uart_rx` are readable by polling core |
| Timer | MTIME advances; MTIMECMP deadline fires `irq_timer[N]` at the correct cycle |
| Spinlock | Atomic test-and-set through the arbiter prevents lost updates under multi-core contention |
| PLIC routing | IRQ delivery: peripheral → PLIC enable mask → `coreN_irq` bit; ack clears PENDING |
| Timer IRQ bypass | `irq_timer[N]` → `coreN_irq[0]` direct path; timer does not appear in PLIC PENDING |
| GPIO stub | Phase-2 reserved address acknowledged immediately with `rdata=0`; no hang |
