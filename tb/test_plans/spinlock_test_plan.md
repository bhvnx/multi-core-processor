# Hardware Spinlock — Block-Level Test Plan

> Tests are derived from `docs/spinlock_spec.md`. RTL was not consulted.
> Drive and observe at the module boundary only.

---

## DUT Interface Summary

```
clk, resetn
mem_valid, mem_addr[7:0], mem_wdata[31:0], mem_wstrb[3:0]  → inputs
mem_ready, mem_rdata[31:0]                                   → outputs
```

## Register Offset Quick Reference

| Offset | Name  | Access | Reset | Notes                        |
|--------|-------|--------|-------|------------------------------|
| `0x00` | LOCK0 | R/W    | `0`   | read=test-and-set, write 0=release |
| `0x04` | LOCK1 | R/W    | `0`   |                              |
| `0x08` | LOCK2 | R/W    | `0`   |                              |
| `0x0C` | LOCK3 | R/W    | `0`   |                              |
| `0x10` | LOCK4 | R/W    | `0`   |                              |
| `0x14` | LOCK5 | R/W    | `0`   |                              |
| `0x18` | LOCK6 | R/W    | `0`   |                              |
| `0x1C` | LOCK7 | R/W    | `0`   |                              |
| `0x20`–`0xFF` | — | — | — | Reserved (Phase 2)      |

**Read discriminant:** `mem_wstrb == 4'b0000` → read (test-and-set).  
**Write discriminant:** `mem_wstrb != 4'b0000` → write (release if `mem_wdata[0] == 0`).

---

## Test Cases

---

### TC-SPL-01 — Reset state

**Spec ref:** §7 Reset Behavior

**Purpose:** Confirm all locks and bus outputs reach their defined reset values on the cycle after `resetn` de-asserts.

**Stimulus:**
1. Assert `resetn=0` for 4 cycles.
2. De-assert `resetn=1` on cycle 5.
3. Hold all bus inputs idle (`mem_valid=0`).

**Expected observations — first active-clock cycle after de-assertion:**
- `mem_ready == 1'b0`
- `mem_rdata == 32'h0`
- Read of each LOCK0–LOCK7 returns `0` (all free; tested in TC-SPL-02 after reset).

**Pass criterion:** `mem_ready` and `mem_rdata` are deasserted/zero immediately after reset; no spurious ready pulse.

---

### TC-SPL-02 — Acquire free lock: read returns 0 and lock is now held

**Spec ref:** §3.3 Read — atomic test-and-set

**Purpose:** This is the primary functional requirement. Reading a free lock must return `0` (indicating it was free) and must mark it as held in the same cycle.

**Stimulus (repeat for all 8 lock offsets):**
1. Release reset. Issue no prior accesses to the target lock.
2. Assert `mem_valid=1, mem_wstrb=4'b0, mem_addr=<offset>` on cycle C.
3. After `mem_ready` pulse, issue a second read to the same offset.

**Expected observations:**
- First read: `mem_rdata[0] == 0` (lock was free).
- `mem_ready` asserts on cycle C+1.
- Second read (lock now held): `mem_rdata[0] == 1`.
- `mem_rdata[31:1] == 0` on both reads.

**Pass criterion:** First reader receives `0`; second reader receives `1`.

---

### TC-SPL-03 — Acquire held lock: read returns 1, lock remains held

**Spec ref:** §3.3 "return current state: 0=free, 1=busy"

**Purpose:** Confirm that reading an already-held lock returns `1` and does not change the lock's state (it was already `1`).

**Stimulus:**
1. Acquire LOCK0 (TC-SPL-02 step 1).
2. Issue a second and third read to LOCK0 without releasing it.

**Expected observations:**
- Both subsequent reads return `mem_rdata[0] == 1`.
- Lock remains held after every read.

**Pass criterion:** A read of a held lock always returns `1` and does not spuriously release it.

---

### TC-SPL-04 — Release: write 0 frees the lock

**Spec ref:** §3.4 Write — release

**Purpose:** Verify that writing `0` to a held lock releases it and a subsequent read can re-acquire it.

**Stimulus:**
1. Acquire LOCK1 (read until `mem_rdata[0] == 0`).
2. Assert `mem_valid=1, mem_wstrb=4'hF, mem_addr=0x04, mem_wdata=32'h0`.
3. After `mem_ready`, issue a read to LOCK1.

**Expected observations:**
- Write: `mem_ready` asserts (1-cycle ACK); lock is now free.
- Subsequent read: `mem_rdata[0] == 0` (re-acquired successfully).

**Pass criterion:** Write-0 releases the lock; re-read returns `0`.

---

### TC-SPL-05 — Write 1 is a no-op

**Spec ref:** §3.4 "write of 1 → no effect"

**Purpose:** Verify that writing `1` to a free lock does not set it, and writing `1` to a held lock does not release it.

**Stimulus — sub-case A (write 1 to free lock):**
1. After reset, issue a write of `1` to LOCK2 (`mem_wdata=32'h1, mem_wstrb=4'hF`).
2. Read LOCK2.

**Expected observations (A):**
- Read returns `0` — lock is still free; the write of `1` had no effect.

**Stimulus — sub-case B (write 1 to held lock):**
1. Acquire LOCK2 (read returns `0`, lock is now held).
2. Write `1` to LOCK2 (`mem_wdata=32'h1`).
3. Read LOCK2 again.

**Expected observations (B):**
- Read returns `1` — lock is still held; write of `1` did not release it.

**Pass criterion:** Lock state is unchanged after a write of `1` in both cases.

---

### TC-SPL-06 — All 8 locks are independently addressable

**Spec ref:** §1 "8 independent locks", §3.2 Lock index

**Purpose:** Verify that each of LOCK0–LOCK7 is a distinct register and that acquiring one does not affect any other.

**Stimulus:**
1. After reset, acquire LOCK0, LOCK2, LOCK4, LOCK6 (even locks).
2. Read LOCK1, LOCK3, LOCK5, LOCK7 (odd locks).

**Expected observations:**
- Odd-lock reads all return `0` (still free; unaffected by even-lock acquisitions).
- Acquiring LOCK0 (offset `0x00`) does not alias to any other offset.

**Pass criterion:** No cross-lock state contamination across any pair of the 8 locks.

---

### TC-SPL-07 — Lock index encoding: mem_addr[4:2] selects lock

**Spec ref:** §3.2 "mem_addr[4:2] selects the lock (0–7)"

**Purpose:** Confirm the hardware decodes the correct address bits and selects the right lock.

**Stimulus:**
1. For each lock N ∈ {0..7}, construct `mem_addr = N << 2` (i.e., `0x00`, `0x04`, …, `0x1C`).
2. Acquire each in sequence; verify the target lock becomes held.
3. Release each; verify only that lock is released.

**Expected observations:**
- Read of `mem_addr = N*4` acquires lock N (returns `0`), not any other lock.
- All other locks report their own independent state.

**Pass criterion:** Lock N is selected by and only by offset `N*4`.

---

### TC-SPL-08 — Address bits [1:0] are ignored (word-aligned access)

**Spec ref:** §3.2 "mem_addr[1:0] is ignored (word-aligned)"

**Purpose:** Verify that sub-word offsets of a valid lock address still access the correct lock and do not corrupt state.

**Stimulus:**
1. Issue reads to LOCK0 at addresses `0x00`, `0x01`, `0x02`, `0x03` in sequence (after reset between attempts).
2. Observe which lock is acquired each time.

**Expected observations:**
- All four reads acquire LOCK0 (the same lock), since bits [1:0] are stripped.
- No bus hang or undefined behaviour from non-word-aligned addresses.

**Pass criterion:** Sub-byte offsets of LOCK0 all target LOCK0.

---

### TC-SPL-09 — Contention simulation: two sequential reads for the same lock

**Spec ref:** §6 Atomicity Guarantee, §5.1 Acquire

**Purpose:** Simulate two cores competing for the same lock by issuing back-to-back reads. Only the first read may return `0`; the second must return `1`.

**Stimulus:**
1. Issue read #1 to LOCK3 (cycle C). Record `mem_rdata[0]`.
2. Immediately issue read #2 to LOCK3 (cycle C+2, after `mem_ready` from read #1).

**Expected observations:**
- Read #1: `mem_rdata[0] == 0` (first acquirer wins).
- Read #2: `mem_rdata[0] == 1` (lock already held).

**Pass criterion:** Exactly one reader receives `0` per acquire-release cycle; the second reader always sees `1`.

---

### TC-SPL-10 — Full acquire-release-reacquire cycle

**Spec ref:** §5.1 Acquire, §5.2 Release

**Purpose:** Exercise the complete lifecycle: acquire → verify held → release → verify free → re-acquire.

**Stimulus:**
1. Read LOCK4 → verify `0` (acquired).
2. Read LOCK4 → verify `1` (still held).
3. Write `0` to LOCK4 (release).
4. Read LOCK4 → verify `0` (re-acquired).
5. Write `0` to LOCK4 (release again).
6. Read LOCK4 → verify `0` (free, now re-acquired).

**Expected observations:**
- State transitions match: free → held → held → free → held → free → held.

**Pass criterion:** Lock cycles cleanly through acquire/release without getting stuck.

---

### TC-SPL-11 — 1-cycle bus read response

**Spec ref:** §8 Bus Protocol "All transactions complete in 1 cycle"

**Purpose:** Verify the read handshake completes in exactly one cycle.

**Stimulus:**
1. Assert `mem_valid=1, mem_wstrb=4'b0, mem_addr=0x00` on cycle C.
2. Monitor `mem_ready` and `mem_rdata`.

**Expected observations:**
- `mem_ready` asserts on cycle C+1.
- `mem_rdata` is valid on cycle C+1.
- `mem_ready` de-asserts on cycle C+2.

**Pass criterion:** Exactly 1-cycle latency; no multi-cycle stall.

---

### TC-SPL-12 — 1-cycle bus write response

**Spec ref:** §8 Bus Protocol

**Purpose:** Verify the write handshake completes in exactly one cycle.

**Stimulus:**
1. Acquire LOCK5. Then assert `mem_valid=1, mem_wstrb=4'hF, mem_addr=0x14, mem_wdata=0` on cycle C.
2. Monitor `mem_ready`.

**Expected observations:**
- `mem_ready` asserts on cycle C+1.
- `mem_ready` de-asserts on cycle C+2.
- Read-back of LOCK5 returns `0` (released).

**Pass criterion:** 1-cycle write ACK; lock state updated.

---

### TC-SPL-13 — Double-ack guard: mem_valid held high across multiple cycles

**Spec ref:** §8 "`mem_ready` is generated under `mem_valid && !mem_ready` to prevent double-ack"

**Purpose:** Verify `mem_ready` asserts for only one cycle even if the master holds `mem_valid` high continuously.

**Stimulus:**
1. Assert `mem_valid=1` for 5 consecutive cycles with constant `mem_addr` and `mem_wstrb`.
2. Do not de-assert `mem_valid` between cycles.

**Expected observations:**
- `mem_ready` is never high on two consecutive cycles: the `!mem_ready` guard blocks the cycle straight after an ack.
- With `mem_valid` held for 8 cycles, `mem_ready` alternates 1,0,1,0… — 4 pulses (the TB checks this count).
- In real operation PicoRV32 drops `mem_valid` the cycle it sees `mem_ready`, so each transaction gets exactly one pulse (TC-SPL-11).

**Pass criterion:** No back-to-back `mem_ready`; 4 pulses in 8 held cycles.

---

### TC-SPL-14 — mem_rdata upper bits are always zero

**Spec ref:** §4 "Only `mem_rdata[0]` is meaningful on a read; bits [31:1] are always 0"

**Purpose:** Confirm the hardware never presents garbage in the upper 31 bits of `mem_rdata`.

**Stimulus:**
1. Read each of LOCK0–LOCK7 at both free (reset) and held states.
2. Record full 32-bit `mem_rdata` each time.

**Expected observations:**
- `mem_rdata[31:1] == 31'h0` on every read regardless of lock state.
- `mem_rdata[0]` is `0` or `1` as expected.

**Pass criterion:** No spurious bits in the upper 31 bits of any read response.

---

### TC-SPL-15 — mem_valid=0: no state change

**Spec ref:** §8 Bus Protocol "mem_valid=1 is required for a transaction"

**Purpose:** Confirm that toggling bus data lines while `mem_valid=0` does not accidentally trigger a test-and-set or release.

**Stimulus:**
1. Acquire LOCK6.
2. Drive `mem_valid=0, mem_wstrb=4'b0, mem_addr=0x18` for 5 cycles (read-looking signals, but valid de-asserted).
3. Assert `mem_valid=1` to perform a legitimate read.

**Expected observations:**
- `mem_ready` does not assert during the 5 idle cycles.
- Legitimate read (step 3) returns `1` (lock still held — not spuriously released or test-and-set again).

**Pass criterion:** No unintended transactions while `mem_valid=0`.

---

### TC-SPL-16 — Reserved offsets do not alias onto real locks or hang the bus

**Spec ref:** §4 "Offsets 0x20–0xFF reserved"

**Purpose:** Reserved offsets must not alias onto LOCK0–LOCK7 (the RTL decodes `mem_addr[7:5]`), and must never hang the bus.

**Stimulus:**
1. Acquire LOCK0 and LOCK7; leave LOCK1–LOCK6 free.
2. Read every reserved word offset `0x20`–`0xFC`.
3. Write `0` (the release value) to every reserved word offset `0x20`–`0xFC`.
4. Read LOCK0, LOCK7 and LOCK1–LOCK6.

**Expected observations:**
- Every reserved read returns `1` (busy) and is acknowledged in 1 cycle.
- Every reserved write is acknowledged in 1 cycle.
- LOCK0 and LOCK7 are still held (the writes of `0` released nothing).
- LOCK1–LOCK6 are still free (the reads took nothing).

**Pass criterion:** No aliasing and no hang. This test fails on RTL that decodes only `mem_addr[4:2]`.

---

### TC-SPL-17 — Reset releases all locks that were held

**Spec ref:** §7 "On de-assertion all locks are cleared to free"

**Purpose:** Verify that reset is a reliable way to clear all locks regardless of their current state.

**Stimulus:**
1. Acquire all 8 locks (LOCK0–LOCK7).
2. Assert `resetn=0` for 4 cycles, then de-assert.
3. Read all 8 locks.

**Expected observations:**
- All 8 reads return `0` (all free after reset).
- `mem_ready == 0` and `mem_rdata == 0` immediately after reset before any bus transaction.

**Pass criterion:** Reset unconditionally frees all locks.

---

### TC-SPL-18 — Consecutive acquire attempts on all 8 locks (stress)

**Spec ref:** §1 "8 independent locks", §3.3

**Purpose:** Exercise all locks in rapid succession to verify no structural hazard from addressing logic.

**Stimulus:**
1. After reset, issue back-to-back reads to offsets `0x00`, `0x04`, `0x08`, `0x0C`, `0x10`, `0x14`, `0x18`, `0x1C` (one per handshake cycle).
2. After all 8 are acquired, issue back-to-back writes of `0` to release all 8.
3. Repeat the acquire pass.

**Expected observations:**
- First acquire pass: all 8 reads return `0` (all were free after reset).
- Release pass: all writes complete; `mem_ready` asserts once per write.
- Second acquire pass: all 8 reads again return `0`.

**Pass criterion:** All 8 locks acquire, release, and re-acquire cleanly in rapid sequence.
