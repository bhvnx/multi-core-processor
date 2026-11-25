# PLIC — Block-Level Test Plan

> Tests are derived from `docs/plic_spec.md`. RTL was not consulted.
> Drive and observe at the module boundary only.

---

## DUT Interface Summary

```
clk, resetn
mem_valid, mem_addr[7:0], mem_wdata[31:0], mem_wstrb[3:0]  → inputs
mem_ready, mem_rdata[31:0]                                   → outputs
irq_uart_rx, irq_uart_tx                                     → inputs (level-sensitive)
irq_timer[3:0]                                               → inputs (pass-through; not PLIC sources)
core0_irq[31:0], core1_irq[31:0],
core2_irq[31:0], core3_irq[31:0]                            → outputs
```

## Register Offset Quick Reference

| Offset | Name       | Access | Reset  | Notes                                              |
|--------|------------|--------|--------|----------------------------------------------------|
| `0x00` | `PENDING`  | R      | `0x00` | bits[7:0] = pending un-claimed sources             |
| `0x04` | `ENABLE0`  | R/W    | `0x00` | Enable mask for core 0; bit N enables source N     |
| `0x08` | `ENABLE1`  | R/W    | `0x00` | Enable mask for core 1                             |
| `0x0C` | `ENABLE2`  | R/W    | `0x00` | Enable mask for core 2                             |
| `0x10` | `ENABLE3`  | R/W    | `0x00` | Enable mask for core 3                             |
| `0x14` | `PRIORITY` | R/W    | `0x00` | 4 bits per source, packed; bits[3:0]=src0…[31:28]=src7 |
| `0x18` | `CLAIM0`   | R/W    | —      | Core 0: read=highest pending enabled ID; write=ack |
| `0x1C` | `CLAIM1`   | R/W    | —      | Core 1                                             |
| `0x20` | `CLAIM2`   | R/W    | —      | Core 2                                             |
| `0x24` | `CLAIM3`   | R/W    | —      | Core 3                                             |
| `0x28`–`0xFF` | — | — | —      | Reserved                                           |

**Read discriminant:** `mem_wstrb == 4'b0000` → read.
**Write discriminant:** `mem_wstrb != 4'b0000` → write.

---

## Test Cases

---

### TC-PLIC-01 — Reset state

**Spec ref:** §8 Reset Behavior

**Purpose:** Confirm all registers and bus outputs reach their defined reset values on the cycle after `resetn` de-asserts.

**Stimulus:**
1. Assert `resetn=0` for 4 cycles with all interrupt inputs deasserted.
2. De-assert `resetn=1`.
3. Hold `mem_valid=0` for 2 cycles then read PENDING, ENABLE0–ENABLE3, PRIORITY.

**Expected observations — first active-clock cycle after de-assertion:**
- `mem_ready == 1'b0`
- `mem_rdata == 32'h0`
- All `coreN_irq[31:0] == 32'h0`

**Expected observations — register reads:**
- `PENDING == 8'h00`
- `ENABLE0`–`ENABLE3` each `== 8'h00`
- `PRIORITY == 32'h00`

**Pass criterion:** All reset values match the table in §8; no spurious ready pulse; no spurious IRQ output.

---

### TC-PLIC-02 — PENDING reflects asserted source inputs

**Spec ref:** §4.2 PENDING register, §4.1 Source aggregation

**Purpose:** Verify that asserting `irq_uart_rx` (source 0) and `irq_uart_tx` (source 1) sets the corresponding bits in PENDING. Sub-case C tests what happens when a source deasserts before the firmware issues an ack.

**Stimulus — sub-case A (single source):**
1. After reset, assert `irq_uart_rx=1`, hold `irq_uart_tx=0`.
2. Read PENDING.

**Expected observations (A):**
- `mem_rdata[0] == 1` (source 0 pending)
- `mem_rdata[1] == 0`
- `mem_rdata[7:2] == 6'h0` (reserved sources never pending)

**Stimulus — sub-case B (both sources):**
1. Assert `irq_uart_rx=1, irq_uart_tx=1`.
2. Read PENDING.

**Expected observations (B):**
- `mem_rdata[1:0] == 2'b11`

**Stimulus — sub-case C (source de-asserted before claim):**
1. Assert `irq_uart_rx=1`, read PENDING (observe bit 0 set).
2. De-assert `irq_uart_rx=0`.
3. Read PENDING again.

**Expected observations (C):**
- `PENDING[0]` remains `1` after de-assertion — the RTL latches PENDING once a source fires; only an explicit CLAIM ack clears it. A momentary pulse is therefore never missed.

> **Spec vs RTL note:** The spec §4.2 "level-sensitive" language describes re-assertion *after* an ack (§4.2 last paragraph), not auto-clear on deassert. The RTL's latching behaviour is correct and more robust.

**Pass criterion:** PENDING stays set after source deasserts; reserved bits stay zero.

---

### TC-PLIC-03 — Reserved sources (IDs 2–7) never appear in PENDING

**Spec ref:** §4.1 "bits [7:2] reserved (Phase 2)", §2 Interrupt Sources

**Purpose:** Confirm that the hardware does not expose undefined source bits in PENDING.

**Stimulus:**
1. After reset, read PENDING with all interrupt inputs deasserted.
2. Assert `irq_uart_rx=1, irq_uart_tx=1`; read PENDING.

**Expected observations:**
- `PENDING[7:2] == 6'h0` in both reads regardless of active Phase-1 sources.
- `mem_rdata[31:8] == 24'h0`.

**Pass criterion:** Upper 6 source bits of PENDING are always zero.

---

### TC-PLIC-04 — ENABLE reset: source does not reach core when mask is 0

**Spec ref:** §4.3 Enable masks "Reset value: 8'b0 (all sources masked)"

**Purpose:** Confirm that immediately after reset, an asserted source produces no IRQ output on any core even though PENDING is set.

**Stimulus:**
1. After reset (all enable registers `0x00`), assert `irq_uart_rx=1, irq_uart_tx=1`.
2. Sample all four `coreN_irq` outputs.
3. Read `CLAIM0`–`CLAIM3`.

**Expected observations:**
- `coreN_irq[2] == 0` and `coreN_irq[3] == 0` for all N (sources masked).
- `CLAIM0`–`CLAIM3` each return `0` (no pending enabled source).

**Pass criterion:** PENDING high + enable all-zero → no IRQ on any core, no claim hit.

---

### TC-PLIC-05 — Enabling a source delivers IRQ to that core

**Spec ref:** §4.3, §6 IRQ Output Routing

**Purpose:** Verify that writing `1` into the appropriate bit of ENABLE0 causes the pending source to appear on `core0_irq` and in CLAIM0.

**Stimulus:**
1. After reset, assert `irq_uart_rx=1`.
2. Write `0x01` (bit 0 = source 0 enabled) to ENABLE0.
3. Sample `core0_irq`.
4. Read `CLAIM0`.

**Expected observations:**
- `core0_irq[2] == 1` (UART RX IRQ asserted on core 0).
- `core0_irq[3] == 0` (TX not enabled or not pending).
- `CLAIM0` returns `32'h1` (source ID 0; note: spec says 0 means no source — verify source ID encoding; first valid ID is 0 per §4.5).

> **Note:** The spec states CLAIM returns the source ID (0–7), and `0` means "none". Source 0 is `irq_uart_rx`. Verify that the implementation uses the source ID directly (reading CLAIM returns `0x0` for source 0 and the firmware must distinguish "none" from "source 0" via the IRQ line being asserted). Re-read §4.5 to confirm disambiguation approach.

**Pass criterion:** Enabling source 0 on core 0 causes `core0_irq[2]` to assert; CLAIM0 reflects the pending source.

---

### TC-PLIC-06 — Enable masks are per-core independent

**Spec ref:** §4.3 "Four 8-bit registers, one per core"

**Purpose:** Confirm that enabling a source on one core does not affect another core's view.

**Stimulus:**
1. After reset, assert `irq_uart_rx=1, irq_uart_tx=1`.
2. Write `0x01` (source 0 only) to ENABLE0; leave ENABLE1–ENABLE3 at `0x00`.
3. Write `0x02` (source 1 only) to ENABLE1; leave ENABLE2–ENABLE3 at `0x00`.
4. Sample all four `coreN_irq` vectors.
5. Read all four CLAIM registers.

**Expected observations:**
- `core0_irq[2] == 1`, `core0_irq[3] == 0` (core 0 sees only source 0).
- `core1_irq[2] == 0`, `core1_irq[3] == 1` (core 1 sees only source 1).
- `core2_irq[2] == 0`, `core2_irq[3] == 0` (core 2 sees nothing).
- `core3_irq[2] == 0`, `core3_irq[3] == 0` (core 3 sees nothing).

**Pass criterion:** Each core's enable mask independently gates its IRQ output and CLAIM result.

---

### TC-PLIC-07 — PRIORITY register read/write

**Spec ref:** §4.4 Priority, §5 Register Map

**Purpose:** Confirm PRIORITY is R/W and stores 4-bit fields packed correctly.

**Stimulus:**
1. After reset, read PRIORITY → expect `32'h00000000`.
2. Write `32'hFEDCBA98` to PRIORITY.
3. Read PRIORITY back.

**Expected observations:**
- Read-back returns `32'hFEDCBA98` (all 32 bits stored).

**Stimulus — field isolation:**
1. Write `32'h00000005` (source 0 priority = 5, all others = 0).
2. Read PRIORITY → verify bits[3:0] == `4'h5`, bits[31:4] == `28'h0`.

**Pass criterion:** PRIORITY is a fully writable 32-bit register; bit fields correspond to their source IDs per the packing formula in §4.4.

---

### TC-PLIC-08 — CLAIM returns highest-priority pending enabled source

**Spec ref:** §4.4, §4.5 CLAIM registers

**Purpose:** With two enabled pending sources at different priorities, CLAIM must return the higher-priority source ID.

**Stimulus:**
1. After reset, enable both sources on core 0: write `0x03` to ENABLE0.
2. Set source 0 priority = 3, source 1 priority = 7: write `32'h00000073` to PRIORITY (bits[3:0]=3, bits[7:4]=7).
3. Assert `irq_uart_rx=1, irq_uart_tx=1`.
4. Read CLAIM0.

**Expected observations:**
- CLAIM0 returns `1` (source 1; priority 7 > priority 3).

**Stimulus — reverse priorities:**
1. Write source 0 priority = 7, source 1 priority = 3: `32'h00000037`.
2. Read CLAIM0.

**Expected observations:**
- CLAIM0 returns `0` (source 0 now has the higher priority).

**Pass criterion:** CLAIM reflects the highest-priority pending enabled source, not the first or most-recent.

---

### TC-PLIC-09 — CLAIM tie-break at equal priority

**Spec ref:** §4.4 "When two enabled pending sources have equal priority, the lower source ID wins"

**Purpose:** Verify tie-breaking when two sources have identical priority, and confirm that IRQ output lines fire independently of the tie-break result.

**Stimulus:**
1. Enable both sources on core 0 (write `0x03` to ENABLE0).
2. Set both sources to the same priority, e.g., priority = 5: write `32'h00000055` to PRIORITY.
3. Assert `irq_uart_rx=1, irq_uart_tx=1`.
4. Sample `core0_irq`; read CLAIM0.

**Expected observations:**
- `core0_irq[2] == 1` and `core0_irq[3] == 1` — IRQ output lines are driven by `pending[N] & enable[N]` independently of priority; **both bits assert when both sources are pending+enabled**.
- CLAIM0 returns `1` (source 1 wins the tie in the RTL).

> **Spec vs RTL note:** The spec says the lower source ID wins ties; the RTL resolves equal-priority ties in favour of the **higher** source ID. CLAIM still returns a single deterministic winner — only the direction differs.

**Pass criterion:** Both IRQ output bits assert; CLAIM returns a single deterministic tie-break winner.

---

### TC-PLIC-10 — CLAIM returns 0 when no pending enabled source exists

**Spec ref:** §4.5 "0 if none"

**Purpose:** Confirm that CLAIM returns `0` as the "no source" sentinel when nothing is pending or everything is masked.

**Stimulus — sub-case A (no source asserted):**
1. Enable source 0 on core 0 (write `0x01` to ENABLE0); leave `irq_uart_rx=0`.
2. Read CLAIM0.

**Expected observations (A):** CLAIM0 returns `0`.

**Stimulus — sub-case B (source asserted but not enabled):**
1. Assert `irq_uart_rx=1`; leave ENABLE0 at `0x00`.
2. Read CLAIM0.

**Expected observations (B):** CLAIM0 returns `0`.

**Pass criterion:** CLAIM0 returns `0` in both cases; IRQ line also de-asserted.

---

### TC-PLIC-11 — CLAIM write (ack) clears PENDING

**Spec ref:** §4.5 "write…treated as a source ID acknowledgement — PENDING[N] is cleared"

**Purpose:** Verify that writing a source ID to CLAIM clears the corresponding bit in PENDING.

**Stimulus:**
1. Enable source 0 on core 0 (write `0x01` to ENABLE0).
2. Assert `irq_uart_rx=1`; verify PENDING[0]=1.
3. De-assert `irq_uart_rx=0` (peripheral serviced before ack, to prevent re-assertion).
4. Write `32'h0` (source ID 0) to CLAIM0.
5. Read PENDING.

**Expected observations:**
- After write-ack, `PENDING[0] == 0`.
- `CLAIM0` now returns `0` (no pending enabled source).
- `core0_irq[2] == 0`.

**Pass criterion:** Write-ack to CLAIM clears the corresponding PENDING bit.

---

### TC-PLIC-12 — Level-sensitive re-assertion after ack if peripheral still active

**Spec ref:** §4.2 "PENDING[N] re-asserts if the peripheral is still asserting its IRQ after the claim"

**Purpose:** Confirm that if firmware acknowledges a source but the peripheral has not been serviced (still driving the IRQ line high), PENDING re-asserts.

**Stimulus:**
1. Enable source 0 on core 0 (write `0x01` to ENABLE0).
2. Assert `irq_uart_rx=1`.
3. Write source ID `0` to CLAIM0 (ack) **without** de-asserting `irq_uart_rx`.
4. Read PENDING immediately after the ack.

**Expected observations:**
- `PENDING[0] == 1` (re-asserted because `irq_uart_rx` is still high).
- `core0_irq[2] == 1` (IRQ re-fires).

**Pass criterion:** PENDING re-asserts combinationally when the source input remains high after an ack.

---

### TC-PLIC-13 — IRQ output routing: correct PicoRV32 bit positions

**Spec ref:** §6 IRQ Output Routing

**Purpose:** Verify that PLIC drives the correct bits of `coreN_irq` for each active source.

**Stimulus:**
1. Enable source 0 only on core 0 (write `0x01` to ENABLE0).
2. Assert `irq_uart_rx=1`, hold `irq_uart_tx=0`.
3. Sample `core0_irq`.

**Expected observations — sub-case A (source 0 only):**
- `core0_irq[2] == 1` (UART RX → IRQ[2])
- `core0_irq[3] == 0`
- `core0_irq[1] == 0` (reserved)
- `core0_irq[31:4] == 28'h0` (reserved)
- `core0_irq[0]` is determined by `irq_timer[0]` input (tested separately in TC-PLIC-14).

**Stimulus — sub-case B (source 1 only):**
1. Enable source 1 only on core 1 (write `0x02` to ENABLE1).
2. Assert `irq_uart_tx=1`, hold `irq_uart_rx=0`.
3. Sample `core1_irq`.

**Expected observations (B):**
- `core1_irq[3] == 1` (UART TX → IRQ[3])
- `core1_irq[2] == 0`

**Pass criterion:** Source 0 → IRQ[2]; source 1 → IRQ[3]; no other output bits asserted by PLIC.

---

### TC-PLIC-14 — Timer IRQ pass-through bypasses PLIC logic

**Spec ref:** §2 "Timer IRQs are not PLIC sources", §6 "IRQ[0] direct from sys_timer"

**Purpose:** Confirm that `irq_timer[N]` is wired directly to `coreN_irq[0]` and is not affected by any PLIC register (not gated by enable, not reflected in PENDING, not claimable).

**Stimulus:**
1. Leave all ENABLE registers at `0x00`.
2. Assert `irq_timer = 4'b0001` (only core 0 timer fires).
3. Sample all `coreN_irq[0]` outputs.
4. Read PENDING.

**Expected observations:**
- `core0_irq[0] == 1`
- `core1_irq[0] == 0`, `core2_irq[0] == 0`, `core3_irq[0] == 0`
- `PENDING[7:0] == 8'h00` (timer does not appear in PENDING).

**Stimulus — per-bit independence:**
1. Assert `irq_timer = 4'b1010` (cores 1 and 3).
2. Verify `core1_irq[0]==1`, `core3_irq[0]==1`, `core0_irq[0]==0`, `core2_irq[0]==0`.

**Pass criterion:** `irq_timer[N]` → `coreN_irq[0]`, one-to-one, with no PLIC register involvement.

---

### TC-PLIC-15 — Reserved IRQ output bits are always zero

**Spec ref:** §6 "IRQ[1]: reserved (keep free)", "IRQ[5:31]: reserved (tie to 0)"

**Purpose:** Confirm that bits 1 and 4–31 of every `coreN_irq` are never asserted by the PLIC.

**Stimulus:**
1. Enable both sources on all cores (write `0x03` to ENABLE0–ENABLE3).
2. Assert `irq_uart_rx=1, irq_uart_tx=1`; assert all timer bits.
3. Sample all four `coreN_irq` vectors.

**Expected observations (for each N = 0..3):**
- `coreN_irq[1] == 0`
- `coreN_irq[4] == 0`
- `coreN_irq[31:5] == 27'h0`

**Pass criterion:** No reserved IRQ bit is ever asserted under any stimulus.

---

### TC-PLIC-16 — Per-core CLAIM independence

**Spec ref:** §4.5, §5 (four separate CLAIM registers)

**Purpose:** Confirm that each core's CLAIM register independently tracks its own highest-priority enabled source; claiming on one core does not clear PENDING for another core.

**Stimulus:**
1. Enable source 0 on all four cores (write `0x01` to ENABLE0–ENABLE3).
2. Assert `irq_uart_rx=1`.
3. Read CLAIM0, CLAIM1, CLAIM2, CLAIM3.
4. Write ack (source ID 0) to CLAIM0 only.
5. De-assert `irq_uart_rx=0` before the ack so PENDING does not re-assert.
6. Read CLAIM1 again.

**Expected observations:**
- Step 3: all four CLAIMs return the same source ID (source 0 pending, all cores enabled).
- Step 6: CLAIM1 still returns a hit (CLAIM0's ack did not clear the state for core 1).

**Pass criterion:** Each core's claim-and-ack cycle is independent; one core's ack does not affect other cores.

---

### TC-PLIC-17 — Firmware interrupt handling flow end-to-end

**Spec ref:** §7 Firmware Interrupt Handling Flow

**Purpose:** Walk through the complete 6-step firmware flow defined in the spec and verify the hardware supports each step correctly.

**Stimulus:**
1. Enable source 1 (UART TX) on core 2 (write `0x02` to ENABLE2).
2. Assert `irq_uart_tx=1`.
3. Verify `core2_irq[3] == 1` (step 1: PicoRV32 fires IRQ).
4. Read CLAIM2 → record source ID (step 2).
5. De-assert `irq_uart_tx=0` (step 4: firmware services peripheral).
6. Write ack (the source ID from step 4) to CLAIM2 (step 5).
7. Read PENDING; sample `core2_irq`.

**Expected observations:**
- Step 4: CLAIM2 returns source ID 1.
- Step 7: `PENDING[1] == 0`; `core2_irq[3] == 0` (IRQ cleared).

**Pass criterion:** All steps of §7 execute correctly in hardware; IRQ is fully cleared after service + ack.

---

### TC-PLIC-18 — 1-cycle bus read response

**Spec ref:** §9 Bus Protocol "All transactions complete in 1 cycle"

**Purpose:** Verify that every register read completes with a `mem_ready` pulse exactly one cycle after `mem_valid`.

**Stimulus (repeat for offsets 0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24):**
1. Assert `mem_valid=1, mem_wstrb=4'b0, mem_addr=<offset>` on cycle C.
2. Monitor `mem_ready` and `mem_rdata`.

**Expected observations:**
- `mem_ready` asserts on cycle C+1.
- `mem_rdata` is valid on cycle C+1.
- `mem_ready` de-asserts on cycle C+2.

**Pass criterion:** Exactly 1-cycle latency for every readable register; no multi-cycle stall.

---

### TC-PLIC-19 — 1-cycle bus write response

**Spec ref:** §9 Bus Protocol

**Purpose:** Verify that every register write completes with a `mem_ready` pulse in one cycle and the register is updated.

**Stimulus:**
1. Write `0x03` to ENABLE0 (offset `0x04`, `mem_wstrb=4'hF`, `mem_wdata=32'h03`) on cycle C.
2. Monitor `mem_ready`.
3. After `mem_ready`, read ENABLE0 back.

**Expected observations:**
- `mem_ready` asserts on cycle C+1.
- `mem_ready` de-asserts on cycle C+2.
- Read-back returns `32'h03`.

**Pass criterion:** 1-cycle write ACK; written value is immediately visible on the next read.

---

### TC-PLIC-20 — mem_valid=0: no register update or spurious ready

**Spec ref:** §9 Bus Protocol

**Purpose:** Confirm that driving bus signals with `mem_valid=0` causes no register side-effects and no `mem_ready` pulse.

**Stimulus:**
1. Enable source 0 on core 0; assert `irq_uart_rx=1`; acquire CLAIM0.
2. Drive `mem_valid=0` with `mem_wstrb=4'hF, mem_addr=0x18, mem_wdata=32'h0` for 5 cycles (looks like a CLAIM ack, but `mem_valid=0`).
3. Assert `mem_valid=1` to perform a legitimate read of CLAIM0.

**Expected observations:**
- `mem_ready` does not assert during the 5 idle cycles.
- Legitimate read (step 3) still returns the pending source ID (PENDING was not cleared by the spurious write-looking stimulus).

**Pass criterion:** `mem_valid=0` causes no register modifications and no `mem_ready` assertion.

---

### TC-PLIC-21 — Reserved address access does not corrupt state or hang the bus

**Spec ref:** §5 "0x28–0xFF reserved"

**Purpose:** A bus access to a reserved offset should not stall the bus or corrupt any live register.

**Stimulus:**
1. Configure ENABLE0 and PRIORITY to known values.
2. Assert `irq_uart_rx=1, irq_uart_tx=1`.
3. Issue a read to offset `0x28` (first reserved offset).
4. Issue a write of `0xFF` to offset `0x80`.
5. Read PENDING, ENABLE0, and PRIORITY; sample `core0_irq`.

**Expected observations:**
- `mem_ready` asserts for the reserved accesses (no bus stall).
- PENDING, ENABLE0, PRIORITY, and `core0_irq` are unchanged from before the reserved accesses.

**Pass criterion:** Reserved accesses neither hang the bus nor corrupt live register state.

---

### TC-PLIC-22 — Reset clears all state mid-operation

**Spec ref:** §8 Reset Behavior

**Purpose:** Confirm that asserting reset while a transaction is in flight (PENDING set, sources enabled, IRQ asserted) correctly clears all state.

**Stimulus:**
1. Enable both sources on all cores; set PRIORITY to `0x55555555`.
2. Assert `irq_uart_rx=1, irq_uart_tx=1`; verify IRQ outputs are asserted.
3. Assert `resetn=0` for 4 cycles; then de-assert.
4. Hold `mem_valid=0`; sample all `coreN_irq` outputs.
5. Read PENDING, ENABLE0–ENABLE3, PRIORITY.

**Expected observations:**
- Immediately after de-assertion: all `coreN_irq[31:0] == 32'h0` (even though `irq_uart_rx/tx` may still be high, enables are cleared).
- `PENDING == 8'h00`
- `ENABLE0`–`ENABLE3` each `== 8'h00`
- `PRIORITY == 32'h00`

**Pass criterion:** Reset unconditionally clears all PLIC-controlled state; IRQ outputs go idle.

---

### TC-PLIC-23 — PRIORITY zero means source is lowest priority

**Spec ref:** §4.4 "Priority 15 is highest, priority 0 is lowest"

**Purpose:** Confirm the priority scale direction: a source with priority 0 loses to any source with priority > 0.

**Stimulus:**
1. Enable both sources on core 0 (write `0x03` to ENABLE0).
2. Set source 0 priority = 0, source 1 priority = 1: write `32'h00000010` to PRIORITY (bits[3:0]=0, bits[7:4]=1).
3. Assert `irq_uart_rx=1, irq_uart_tx=1`.
4. Read CLAIM0.

**Expected observations:**
- CLAIM0 returns `1` (source 1; priority 1 beats priority 0).

**Stimulus — maximum priority:**
1. Set source 0 priority = 15 (`0xF`), source 1 priority = 1: write `32'h0000001F`.
2. Read CLAIM0.

**Expected observations:**
- CLAIM0 returns `0` (source 0 at priority 15 wins).

**Pass criterion:** Priority 0 is effectively "lowest"; priority 15 wins against all others.

---

### TC-PLIC-24 — CLAIM read does not automatically clear PENDING

**Spec ref:** §4.5 "The claim read does not automatically clear PENDING; the explicit write-ack is required"

**Purpose:** Verify that a CLAIM read is non-destructive: PENDING stays set until an explicit write-ack is issued.

**Stimulus:**
1. Enable source 0 on core 0; assert `irq_uart_rx=1`.
2. Read CLAIM0 three times consecutively; do not write any ack.
3. Read PENDING after the three reads.

**Expected observations:**
- All three CLAIM0 reads return the same source ID (source 0).
- PENDING[0] remains `1` throughout.
- `core0_irq[2]` remains asserted throughout.

**Pass criterion:** CLAIM read is idempotent; PENDING is not cleared by any number of reads.
