# System Timer — Block-Level Test Plan

> Tests are derived from `docs/sys_timer_spec.md`. All cycle references assume a 50 MHz system clock.
> Tests are independent of RTL implementation — drive inputs, observe outputs at the module boundary only.

---

## DUT Interface Summary

```
clk, resetn
mem_valid, mem_addr[7:0], mem_wdata[31:0], mem_wstrb[3:0]  → inputs
mem_ready, mem_rdata[31:0]                                   → outputs
irq_timer[3:0]                                               → outputs
```

## Register Offset Quick Reference

| Offset | Core | Register     | Access |
|--------|------|--------------|--------|
| `0x00` | *    | MTIME_LO     | R      |
| `0x04` | *    | MTIME_HI     | R      |
| `0x08` | 0    | MTIMECMP0_LO | R/W    |
| `0x0C` | 0    | MTIMECMP0_HI | R/W    |
| `0x18` | 1    | MTIMECMP1_LO | R/W    |
| `0x1C` | 1    | MTIMECMP1_HI | R/W    |
| `0x28` | 2    | MTIMECMP2_LO | R/W    |
| `0x2C` | 2    | MTIMECMP2_HI | R/W    |
| `0x38` | 3    | MTIMECMP3_LO | R/W    |
| `0x3C` | 3    | MTIMECMP3_HI | R/W    |

---

## Test Cases

---

### TC-TMR-01 — Reset state

**Spec ref:** §6 Reset Behavior

**Purpose:** Confirm all registers and outputs reach their defined reset values on the cycle after `resetn` de-asserts.

**Stimulus:**
1. Assert `resetn=0` for 4 cycles.
2. De-assert `resetn=1` on cycle 5.
3. Hold all bus inputs idle (`mem_valid=0`).

**Expected observations — cycle after de-assertion:**
- `mtime` reads `64'h0` via MTIME_LO/HI.
- `mtimecmp[0:3]` reads `64'hFFFF_FFFF_FFFF_FFFF` via MTIMECMP_LO/HI for each core.
- `irq_timer[3:0] == 4'b0000` (mtime=0 < all-ones mtimecmp).
- `mem_ready == 1'b0`.
- `mem_rdata == 32'h0`.

**Pass criterion:** All signals match reset values on the first active-clock cycle.

---

### TC-TMR-02 — MTIME free-running increment

**Spec ref:** §3.1 MTIME counter

**Purpose:** Verify MTIME increments by exactly 1 each clock cycle.

**Stimulus:**
1. Release reset. Hold bus idle.
2. Read MTIME_LO at cycle T, cycle T+1, cycle T+10.

**Expected observations:**
- MTIME_LO at T+1 = MTIME_LO at T + 1.
- MTIME_LO at T+10 = MTIME_LO at T + 10.
- No gaps, no double-increments, no stalls.

**Pass criterion:** Consecutive reads differ by exactly the number of elapsed cycles.

---

### TC-TMR-03 — irq_timer[N] asserts the cycle MTIME >= MTIMECMP[N]

**Spec ref:** §3.3 IRQ logic, §1 Key features ("Combinational, level-sensitive")

**Purpose:** This is the primary functional requirement. Confirm `irq_timer[N]` goes high on **the same clock cycle** that `mtime >= mtimecmp[N]` becomes true, for every core N ∈ {0,1,2,3}.

**Stimulus (repeat for each N):**
1. Release reset. Wait until MTIME_LO is known (read it).
2. Compute a deadline D = current_mtime + 20 (small, deterministic).
3. Write MTIMECMP_LO[N] = D[31:0], then MTIMECMP_HI[N] = D[63:32].
4. Run the clock and sample `irq_timer[N]` every cycle.

**Expected observations:**
- `irq_timer[N] == 0` for every cycle where `mtime < D`.
- `irq_timer[N] == 1` **at the same cycle** `mtime` first reaches `D` (not one cycle later).
- All other `irq_timer` bits remain `0` (no cross-core pollution).

**Pass criterion:** Rising edge of `irq_timer[N]` aligns cycle-exactly with `mtime == D`.

---

### TC-TMR-04 — irq_timer[N] stays asserted (level-sensitive, no auto-clear)

**Spec ref:** §3.3 "The signal stays asserted until firmware raises MTIMECMP above MTIME."

**Purpose:** Confirm the IRQ is level-sensitive and does not self-clear after one cycle.

**Stimulus:**
1. Set MTIMECMP[0] to a past value (deadline already elapsed) so `irq_timer[0]` is immediately high.
2. Run for 20 more clock cycles without any bus activity.

**Expected observations:**
- `irq_timer[0] == 1` on every cycle throughout the 20-cycle window.

**Pass criterion:** IRQ remains continuously asserted; no spontaneous de-assertion.

---

### TC-TMR-05 — Clearing irq_timer[N] by raising MTIMECMP above MTIME

**Spec ref:** §3.3 "stays asserted until firmware raises MTIMECMP above MTIME"

**Purpose:** Confirm the only way to clear an active IRQ is to write a future MTIMECMP value.

**Stimulus:**
1. Force `irq_timer[0]` high as in TC-TMR-04.
2. Write MTIMECMP[0] = `64'hFFFF_FFFF_FFFF_FFFF` (max value).

**Expected observations:**
- `irq_timer[0]` de-asserts **the same cycle** the new MTIMECMP takes effect and `mtime < new_mtimecmp` becomes true.

**Pass criterion:** `irq_timer[0]` falls within 1 cycle of the write completing (`mem_ready` pulse).

---

### TC-TMR-06 — MTIMECMP_HI write ordering: LO before HI (safe sequence)

**Spec ref:** §3.2 "Firmware must write MTIMECMP_LO before MTIMECMP_HI."

**Purpose:** Verify that writing LO first keeps the intermediate 64-bit compare value safely in the future, so no spurious IRQ fires during the two-write sequence.

**Stimulus:**
1. Current mtime ≈ 0x0000_0001_0000_0000 (simulate by running clock long enough, or by test harness override).
2. Target deadline D = 0x0000_0002_0000_0000.
3. Write MTIMECMP0_LO = 0x0000_0000 first.
4. Write MTIMECMP0_HI = 0x0000_0002 second.
5. Sample `irq_timer[0]` between the two writes and after both.

**Expected observations:**
- After writing LO (intermediate state: `0x0000_0001 : 0x0000_0000` = 0x0000_0001_0000_0000): because `mtime` has advanced, check that `irq_timer[0]` does NOT glitch high if the intermediate value is still in the future relative to the current `mtime`.
- After writing HI: `irq_timer[0] == 0` while `mtime < D`.
- `irq_timer[0]` goes high only once `mtime >= D`.

**Pass criterion:** No spurious IRQ pulse between the two writes when the LO-first ordering is used.

---

### TC-TMR-07 — MTIMECMP_HI write ordering: HI before LO (may glitch — spec-documented hazard)

**Spec ref:** §3.2 "Writing HI first creates an intermediate value (new_HI : old_LO) that may still trigger an IRQ."

**Purpose:** Document and verify the spec-described hazard for wrong write order. This test demonstrates the hazard; it is not a failure of the DUT.

**Stimulus:**
1. MTIMECMP[1] = `0xFFFF_FFFF_FFFF_FFFF` (safe/no IRQ).
2. Current mtime ≈ 0x0000_0001_8000_0000.
3. Write MTIMECMP1_HI = 0x0000_0001 first.
   Intermediate value: `0x0000_0001 : 0xFFFF_FFFF` = 0x0000_0001_FFFF_FFFF > mtime → no IRQ yet.
4. If instead HI is written to a value that makes intermediate `new_HI:old_LO` ≤ mtime, `irq_timer[1]` may assert between the two writes.

**Expected observations:**
- With the specific intermediate value chosen to be ≤ mtime: `irq_timer[1]` asserts after writing HI, before LO is written.
- After writing LO to the correct target: IRQ de-asserts (if final deadline is in the future).

**Pass criterion (DUT perspective):** DUT faithfully reflects `mtime >= mtimecmp` combinationally at every cycle; the intermediate glitch is expected and correct per spec.

---

### TC-TMR-08 — Independent per-core MTIMECMP; no cross-core interaction

**Spec ref:** §1 "4 × 64-bit MTIMECMP registers, one per core"

**Purpose:** Confirm that each `irq_timer[N]` responds only to its own MTIMECMP[N] and that writing one core's compare register does not affect another's.

**Stimulus:**
1. Set MTIMECMP[0] to deadline D0 (fires soon).
2. Set MTIMECMP[1] to `0xFFFF_FFFF_FFFF_FFFF` (never fires).
3. Set MTIMECMP[2] to deadline D2 > D0 (fires later).
4. Set MTIMECMP[3] to `0xFFFF_FFFF_FFFF_FFFF`.
5. Run clock and monitor all four `irq_timer` bits.

**Expected observations:**
- `irq_timer[0]` asserts at cycle D0.
- `irq_timer[1]` remains 0.
- `irq_timer[2]` asserts at cycle D2.
- `irq_timer[3]` remains 0.
- No `irq_timer` bit asserts before its own deadline.

**Pass criterion:** Each bit tracks only its own core's MTIMECMP.

---

### TC-TMR-09 — MTIME_LO/HI are read-only; writes are silently ignored

**Spec ref:** §4 "Offsets … Writes to MTIME_LO or MTIME_HI are silently ignored."

**Purpose:** Verify MTIME cannot be corrupted by a bus write.

**Stimulus:**
1. Read MTIME_LO; record value V.
2. Write 0xDEAD_BEEF to offset 0x00 (MTIME_LO) with `mem_wstrb=4'hF`.
3. Wait 1 cycle.
4. Read MTIME_LO again.

**Expected observations:**
- Bus responds normally (`mem_ready` asserts) — no bus hang.
- MTIME_LO after the write equals V + (elapsed cycles), not 0xDEAD_BEEF.
- MTIME_HI is unaffected.

**Pass criterion:** MTIME value is unchanged by the write (beyond the normal free-running increment).

---

### TC-TMR-10 — MTIME_LO alias: all four core offsets return the same counter

**Spec ref:** §3.4 "`addr[5:4]` is irrelevant for MTIME_LO and MTIME_HI"

**Purpose:** Verify that reading MTIME_LO/HI at any of the four core offsets returns the same shared counter value.

**Stimulus:**
1. Hold bus idle for N cycles (fix mtime at a known value).
2. Issue back-to-back reads to offsets 0x00, 0x10, 0x20, 0x30 (MTIME_LO across all core blocks).
3. Repeat for MTIME_HI at 0x04, 0x14, 0x24, 0x34.

**Expected observations:**
- All four MTIME_LO reads return values that differ by exactly the number of clock cycles between reads (the counter keeps running; they are sequential reads of the same counter).
- No read returns a different register's value.

**Pass criterion:** All offsets alias to the same shared `mtime` register.

---

### TC-TMR-11 — 1-cycle bus read response

**Spec ref:** §7.1 Read (1 cycle)

**Purpose:** Verify the bus read handshake completes in exactly one cycle.

**Stimulus:**
1. Assert `mem_valid=1, mem_wstrb=4'b0, mem_addr=0x08` on cycle C.
2. Monitor `mem_ready` and `mem_rdata`.

**Expected observations:**
- `mem_ready` asserts on cycle C+1.
- `mem_rdata` holds the value of MTIMECMP0_LO on cycle C+1.
- `mem_ready` de-asserts on cycle C+2.

**Pass criterion:** Exactly 1-cycle latency; no multi-cycle stall.

---

### TC-TMR-12 — 1-cycle bus write response

**Spec ref:** §7.2 Write (1 cycle)

**Purpose:** Verify the bus write handshake completes in exactly one cycle and the register is updated.

**Stimulus:**
1. Assert `mem_valid=1, mem_wstrb=4'hF, mem_addr=0x08, mem_wdata=0xABCD_1234` on cycle C.
2. Read MTIMECMP0_LO back after `mem_ready`.

**Expected observations:**
- `mem_ready` asserts on cycle C+1.
- `mem_ready` de-asserts on cycle C+2.
- Read-back of offset 0x08 returns `0xABCD_1234`.

**Pass criterion:** 1-cycle write ACK; register retains written value.

---

### TC-TMR-13 — Double-ack guard: mem_valid held high across multiple cycles

**Spec ref:** §7.3 Double-ack guard

**Purpose:** Verify `mem_ready` asserts for only one cycle even if the master holds `mem_valid` high.

**Stimulus:**
1. Assert `mem_valid=1` for 5 consecutive cycles without de-asserting between transactions.
2. Keep `mem_addr` and `mem_wstrb` constant.

**Expected observations:**
- `mem_ready` is never high on two consecutive cycles: the `!mem_ready` guard blocks the cycle straight after an ack.
- With `mem_valid` held for 8 cycles, `mem_ready` alternates 1,0,1,0… — 4 pulses (the TB checks this count).
- In real operation PicoRV32 drops `mem_valid` the cycle it sees `mem_ready`, so each transaction gets exactly one pulse (TC-TMR-11).

**Pass criterion:** No back-to-back `mem_ready`; 4 pulses in 8 held cycles.

---

### TC-TMR-14 — MTIME 32-bit boundary rollover (LO wraps, HI increments)

**Spec ref:** §3.1 "single 64-bit register that increments by 1 on every rising clock edge"

**Purpose:** Confirm the 64-bit counter carries correctly from LO to HI at the 32-bit boundary.

**Stimulus:**
1. Hold reset long enough for MTIME_LO to approach 0xFFFF_FFFF (or use a force/parameter to shorten the sim).
2. Sample MTIME_LO and MTIME_HI across the rollover.

**Expected observations:**
- Cycle before rollover: MTIME_LO = 0xFFFF_FFFF, MTIME_HI = V.
- Cycle of rollover: MTIME_LO = 0x0000_0000, MTIME_HI = V+1.
- Counter continues incrementing without stalling.

**Pass criterion:** Carry propagates correctly; no glitch on MTIME_HI.

---

### TC-TMR-15 — irq_timer fires on exact boundary MTIME == MTIMECMP (== case)

**Spec ref:** §3.3 `assign irq_timer[N] = (mtime >= mtimecmp[N])` — the `=` case

**Purpose:** Confirm the `>=` comparison fires when MTIME equals MTIMECMP exactly, not only when MTIME strictly exceeds it.

**Stimulus:**
1. Set MTIMECMP[2] = D where D equals exactly the current mtime + small_offset.
2. Verify `irq_timer[2]` asserts when `mtime == D` (not one cycle later).

**Expected observations:**
- `irq_timer[2]` asserts at the cycle `mtime == D`, before `mtime == D+1`.

**Pass criterion:** `>=` check fires on equality; not strictly-greater-than.

---

### TC-TMR-16 — Simultaneous IRQs on all four cores

**Spec ref:** §1 "4 × 64-bit MTIMECMP registers, one per core"

**Purpose:** Confirm all four `irq_timer` bits can assert in the same cycle with no structural hazard.

**Stimulus:**
1. Set MTIMECMP[0:3] all to the same deadline D.
2. Run clock until `mtime == D`.

**Expected observations:**
- All four bits of `irq_timer` assert simultaneously on the cycle `mtime >= D`.

**Pass criterion:** `irq_timer == 4'b1111` on the boundary cycle.

---

### TC-TMR-17 — Reserved offsets do not alias onto the core blocks

**Spec ref:** §4 "Offsets 0x40–0xFF reserved."

**Purpose:** Reserved offsets must not alias onto the four core blocks (the RTL decodes `addr[7:6]`), and must never hang the bus.

**Stimulus:**
1. Program each core's MTIMECMP with a distinct far-future value.
2. Read every reserved word offset `0x40`–`0xFC`.
3. Write `0` to every reserved word offset `0x40`–`0xFC` (on an aliasing RTL this zeroes every MTIMECMP).
4. Re-read all four MTIMECMP values; sample `irq_timer`.

**Expected observations:**
- Every reserved read returns `0` and is acknowledged in 1 cycle.
- Every reserved write is acknowledged in 1 cycle.
- All four MTIMECMP values are unchanged.
- `irq_timer` is still `4'b0000`.

**Pass criterion:** No aliasing and no hang. This test fails on RTL that ignores `addr[7:6]`.
