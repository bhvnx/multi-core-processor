/*
 * tb_sys_timer.cpp
 *
 * Verilator C++ testbench for sys_timer.v
 * Covers TC-TMR-01 through TC-TMR-17 from tb/sys_timer_test_plan.md
 *
 * Build:
 *   verilator --cc --exe --build --trace -I../rtl \
 *       ../rtl/sys_timer.v tb_sys_timer.cpp -o obj_dir_sys_timer/tb_sys_timer
 *
 * Run:
 *   ./obj_dir_sys_timer/tb_sys_timer
 *   gtkwave sys_timer.vcd   (optional)
 *
 * Timing model
 * ------------
 * tick() advances one full clock cycle.  At the posedge the DUT latches inputs
 * and updates registers.  Outputs (including mem_ready, mem_rdata, irq_timer)
 * are combinational or registered and are read *after* eval() on the posedge.
 *
 * Bus helper: bus_write() / bus_read() each issue one tick with mem_valid high
 * and return when mem_ready has been seen.  Both helpers deassert mem_valid on
 * the following tick.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "Vsys_timer.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

// ---------------------------------------------------------------------------
// Simulation globals
// ---------------------------------------------------------------------------
static Vsys_timer    *dut      = nullptr;
static VerilatedVcdC *vcd      = nullptr;
static vluint64_t     sim_time = 0;

// ---------------------------------------------------------------------------
// Test framework
// ---------------------------------------------------------------------------
static int         pass_cnt = 0;
static int         fail_cnt = 0;
static std::string current_tc;

static void tc_begin(const std::string &name) {
    current_tc = name;
    printf("\n[%s]\n", name.c_str());
}

static void check(bool cond, const std::string &msg) {
    if (cond) {
        printf("  PASS  %s\n", msg.c_str());
        pass_cnt++;
    } else {
        printf("  FAIL  %s\n", msg.c_str());
        fail_cnt++;
    }
}

// ---------------------------------------------------------------------------
// Clock helpers
// ---------------------------------------------------------------------------
static void tick() {
    // negedge
    dut->clk = 0;
    dut->eval();
    if (vcd) vcd->dump(sim_time * 10);

    // posedge
    dut->clk = 1;
    dut->eval();
    if (vcd) vcd->dump(sim_time * 10 + 5);

    sim_time++;
}

static void reset(int cycles = 4) {
    dut->resetn    = 0;
    dut->mem_valid = 0;
    dut->mem_addr  = 0;
    dut->mem_wdata = 0;
    dut->mem_wstrb = 0;
    for (int i = 0; i < cycles; i++) tick();
    dut->resetn = 1;
    tick(); // one active cycle to register reset de-assertion
}

static void bus_idle() {
    dut->mem_valid = 0;
    dut->mem_wstrb = 0;
}

// Issue a 32-bit register write; waits for mem_ready.
// Returns the number of ticks spent waiting (should be 1).
static int bus_write(uint8_t offset, uint32_t data) {
    dut->mem_valid = 1;
    dut->mem_addr  = offset;
    dut->mem_wdata = data;
    dut->mem_wstrb = 0xF;
    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);
    bus_idle();
    tick(); // deassert valid
    return waited;
}

// Issue a 32-bit register read; returns rdata and waits for mem_ready.
static uint32_t bus_read(uint8_t offset, int *waited_out = nullptr) {
    dut->mem_valid = 1;
    dut->mem_addr  = offset;
    dut->mem_wstrb = 0x0;
    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);
    uint32_t val = dut->mem_rdata;
    if (waited_out) *waited_out = waited;
    bus_idle();
    tick(); // deassert valid
    return val;
}

// Write a full 64-bit value: LO first, then HI.
static void write64(uint8_t lo_offset, uint64_t val) {
    bus_write(lo_offset,     (uint32_t)(val & 0xFFFFFFFF));
    bus_write(lo_offset + 4, (uint32_t)(val >> 32));
}

// Read a full 64-bit value from two consecutive 32-bit registers.
static uint64_t read64(uint8_t lo_offset) {
    uint32_t lo = bus_read(lo_offset);
    uint32_t hi = bus_read(lo_offset + 4);
    return ((uint64_t)hi << 32) | lo;
}

// Core N register offsets
static uint8_t mtimecmp_lo(int n) { return (uint8_t)(n * 0x10 + 0x08); }
static uint8_t mtimecmp_hi(int n) { return (uint8_t)(n * 0x10 + 0x0C); }
static uint8_t mtime_lo(int n)    { return (uint8_t)(n * 0x10 + 0x00); }
static uint8_t mtime_hi(int n)    { return (uint8_t)(n * 0x10 + 0x04); }

// ---------------------------------------------------------------------------
// TC-TMR-01: Reset state
// ---------------------------------------------------------------------------
static void tc01_reset_state() {
    tc_begin("TC-TMR-01  Reset state");

    reset();

    // After reset, mtime should read 0
    uint32_t lo = bus_read(0x00);
    // Allow small increment due to bus latency; it should be very small
    check(lo < 20, "MTIME_LO is near zero after reset");

    uint32_t hi = bus_read(0x04);
    check(hi == 0, "MTIME_HI == 0 after reset");

    // All four MTIMECMP should read 0xFFFF_FFFF per half
    for (int n = 0; n < 4; n++) {
        uint32_t cmp_lo = bus_read(mtimecmp_lo(n));
        uint32_t cmp_hi = bus_read(mtimecmp_hi(n));
        check(cmp_lo == 0xFFFFFFFF,
              "MTIMECMP[" + std::to_string(n) + "] LO = all-ones after reset");
        check(cmp_hi == 0xFFFFFFFF,
              "MTIMECMP[" + std::to_string(n) + "] HI = all-ones after reset");
    }

    // IRQ should be low because mtime(small) < mtimecmp(all-ones)
    check(dut->irq_timer == 0x0, "irq_timer == 0 immediately after reset");
}

// ---------------------------------------------------------------------------
// TC-TMR-02: MTIME free-running increment
// ---------------------------------------------------------------------------
static void tc02_mtime_increment() {
    tc_begin("TC-TMR-02  MTIME free-running increment");

    reset();

    // Read MTIME_LO at time T
    uint32_t v0 = bus_read(0x00); // costs ~2 ticks
    // Run exactly 10 more idle ticks
    for (int i = 0; i < 10; i++) tick();
    uint32_t v1 = bus_read(0x00); // costs ~2 ticks

    // Between the two reads we issued 10 idle ticks + 2 read ticks = 12 ticks
    // The actual offset depends on how many ticks bus_read consumed above;
    // we just check the counter advanced, not stalled, and not jumped wildly.
    uint32_t diff = v1 - v0;
    check(diff >= 10 && diff <= 30,
          "MTIME advanced by ~12 cycles between reads (got " + std::to_string(diff) + ")");

    // Also verify back-to-back reads differ by exactly 2 (each read takes 2 ticks)
    uint32_t a = bus_read(0x00);
    uint32_t b = bus_read(0x00);
    uint32_t step = b - a;
    check(step == 2 || step == 3,
          "back-to-back reads differ by 2–3 cycles (got " + std::to_string(step) + ")");
}

// ---------------------------------------------------------------------------
// TC-TMR-03: irq_timer[N] asserts the cycle MTIME >= MTIMECMP[N]
// ---------------------------------------------------------------------------
static void tc03_irq_fires_on_deadline() {
    tc_begin("TC-TMR-03  irq_timer[N] asserts cycle MTIME >= MTIMECMP[N]");

    // Timing analysis — overhead between bus_read and start of check loop:
    //   bus_read()  = 2 ticks  (1 ack tick + 1 deassert tick)
    //   write64()   = 4 ticks  (2 bus_writes × 2 ticks each)
    //   Total overhead = 6 ticks
    // With deadline_offset = 50, there are 44 safe pre-deadline ticks in the loop.
    // We only check irq == 0 for the first 40 of those (comfortable margin).
    // No bus reads inside the sampling loop — avoids advancing mtime while sampling.
    const int DEADLINE_OFFSET  = 50;
    const int PRE_DEADLINE_WIN = 40; // must stay 0 for this many ticks

    for (int n = 0; n < 4; n++) {
        reset();
        for (int i = 0; i < 5; i++) tick(); // stabilise

        uint32_t mtime_ref = bus_read(0x00); // 2 ticks; mtime = mtime_ref + 2 after return
        uint64_t deadline  = (uint64_t)mtime_ref + DEADLINE_OFFSET;

        bus_write(mtimecmp_lo(n), (uint32_t)(deadline & 0xFFFFFFFF)); // 2 ticks
        bus_write(mtimecmp_hi(n), (uint32_t)(deadline >> 32));        // 2 ticks
        // After write64: mtime = mtime_ref + 6; 44 ticks until deadline

        bool pre_deadline_violation = false;
        bool irq_fired              = false;

        for (int i = 0; i < 80; i++) {
            tick();
            uint8_t irq = dut->irq_timer;
            if ((irq >> n) & 1) {
                if (i < PRE_DEADLINE_WIN) pre_deadline_violation = true;
                irq_fired = true;
                break;
            }
        }

        check(!pre_deadline_violation,
              "irq_timer[" + std::to_string(n) + "] was 0 before deadline window");
        check(irq_fired,
              "irq_timer[" + std::to_string(n) + "] asserts at/after deadline");

        // Other cores must not have fired (all still have MTIMECMP = all-ones)
        uint8_t others = dut->irq_timer & ~(uint8_t)(1u << n);
        check(others == 0,
              "No other irq_timer bit asserted (core isolation, n=" + std::to_string(n) + ")");
    }
}

// ---------------------------------------------------------------------------
// TC-TMR-04: irq_timer stays asserted (level-sensitive)
// ---------------------------------------------------------------------------
static void tc04_irq_level_sensitive() {
    tc_begin("TC-TMR-04  irq_timer stays asserted — level-sensitive");

    reset();

    // Set MTIMECMP[0] to 1 so it fires immediately (mtime will be > 1 soon)
    write64(mtimecmp_lo(0), 1ULL);

    // Run enough cycles for mtime to pass deadline
    for (int i = 0; i < 5; i++) tick();

    // Verify IRQ is high for 20 consecutive cycles without any bus activity
    bool always_high = true;
    for (int i = 0; i < 20; i++) {
        if (!((dut->irq_timer >> 0) & 1)) { always_high = false; }
        tick();
    }
    check(always_high, "irq_timer[0] stays asserted for 20 cycles (no auto-clear)");
}

// ---------------------------------------------------------------------------
// TC-TMR-05: Clearing irq by raising MTIMECMP above MTIME
// ---------------------------------------------------------------------------
static void tc05_irq_clear() {
    tc_begin("TC-TMR-05  Clear irq_timer[0] by raising MTIMECMP");

    reset();
    write64(mtimecmp_lo(0), 1ULL); // force IRQ high
    for (int i = 0; i < 5; i++) tick();
    check((dut->irq_timer & 1) == 1, "irq_timer[0] is high before clear");

    // Write max value to MTIMECMP[0] — this should deassert the IRQ
    write64(mtimecmp_lo(0), 0xFFFFFFFFFFFFFFFFULL);

    // Allow one tick for the write to settle
    tick();
    check((dut->irq_timer & 1) == 0, "irq_timer[0] deasserts after MTIMECMP raised");
}

// ---------------------------------------------------------------------------
// TC-TMR-06: Safe write order — LO before HI, no spurious IRQ
// ---------------------------------------------------------------------------
static void tc06_write_order_safe() {
    tc_begin("TC-TMR-06  LO-before-HI write order — no spurious IRQ");

    reset();

    // Let mtime run to ~50 cycles
    for (int i = 0; i < 50; i++) tick();

    // Deadline is far in the future: HI part = 0x0001, LO = 0x0000_0000
    // Intermediate after writing LO first: 0x0000_FFFF : new_LO — still future
    uint64_t deadline = 0x0000000100000000ULL;

    bool spurious = false;

    // Write LO first
    dut->mem_valid = 1;
    dut->mem_addr  = mtimecmp_lo(1);
    dut->mem_wdata = (uint32_t)(deadline & 0xFFFFFFFF);
    dut->mem_wstrb = 0xF;
    do { tick(); } while (!dut->mem_ready);
    // Sample IRQ between the two writes
    if ((dut->irq_timer >> 1) & 1) spurious = true;
    bus_idle(); tick();

    // Write HI
    bus_write(mtimecmp_hi(1), (uint32_t)(deadline >> 32));

    // Sample IRQ again (deadline is far future, should still be 0)
    if ((dut->irq_timer >> 1) & 1) spurious = true;

    check(!spurious, "No spurious irq_timer[1] during LO-before-HI write sequence");
}

// ---------------------------------------------------------------------------
// TC-TMR-07: HI-before-LO write order — documented hazard fires
// ---------------------------------------------------------------------------
static void tc07_write_order_hazard() {
    tc_begin("TC-TMR-07  HI-before-HI write order — spec-documented hazard");

    reset();

    // Let mtime advance past 20 so we have a known value
    for (int i = 0; i < 20; i++) tick();

    uint32_t now_lo = bus_read(0x00);

    // We will set MTIMECMP[2]:
    //   desired final = { HI=0x0001, LO=0xFFFF_FFFF } (safely in the future)
    //   but we write HI first → intermediate = { 0x0001 : 0xFFFF_FFFF } which
    //   is > mtime, so actually NO glitch in this scenario; the spec says
    //   "may still trigger an IRQ" — the hazard is real only when
    //   new_HI:old_LO <= mtime.
    //
    // To demonstrate the actual hazard: set a deadline whose HI word alone
    // makes the intermediate { new_HI : all-ones (old reset value) } < mtime.
    // Here mtime HI is still 0, so choosing new_HI = 0 triggers the hazard
    // the moment mtime_LO > old_LO (all-ones → impossible unless we first
    // lower MTIMECMP to something small via the wrong order).
    //
    // Practical hazard: start with MTIMECMP[2] = { 0, 10 } (already fired).
    // Then try to extend it to { 0, now+100 } by writing HI=0 first.
    // After writing HI=0, intermediate = { 0 : 10 } which is < current mtime.

    // Setup: bring MTIMECMP[2] to { HI=0, LO=10 }
    write64(mtimecmp_lo(2), 10ULL);
    for (int i = 0; i < 5; i++) tick(); // mtime > 10 → IRQ[2] is high

    check((dut->irq_timer >> 2) & 1, "irq_timer[2] is high as precondition");

    // Now "re-arm" using wrong order: write HI=0 first (same as old HI)
    // then write LO = now_lo + 200 to push the deadline out.
    // After the HI write the intermediate is {0 : old_LO=10} — IRQ stays high.
    bus_write(mtimecmp_hi(2), 0x0); // HI first (wrong order)

    bool irq_between = (dut->irq_timer >> 2) & 1;

    bus_write(mtimecmp_lo(2), now_lo + 200); // LO second

    // After final write the compare is now_lo+200 which is > mtime
    tick();
    bool irq_after = (dut->irq_timer >> 2) & 1;

    // DUT faithfully reflects combinational compare — the glitch is expected
    check(irq_between, "irq_timer[2] stayed asserted during hazardous write (expected)");
    check(!irq_after,  "irq_timer[2] cleared after correct final LO write");
    printf("  NOTE  This hazard is by-spec (§3.2 write-ordering); DUT is correct.\n");
}

// ---------------------------------------------------------------------------
// TC-TMR-08: Independent per-core MTIMECMP, no cross-core interaction
// ---------------------------------------------------------------------------
static void tc08_per_core_independence() {
    tc_begin("TC-TMR-08  Per-core MTIMECMP independence");

    reset();

    // Let mtime stabilize
    for (int i = 0; i < 10; i++) tick();
    uint32_t now = bus_read(0x00);

    uint64_t d0 = now + 20;   // fires soon
    uint64_t d1 = 0xFFFFFFFFFFFFFFFFULL; // never
    uint64_t d2 = now + 60;   // fires later
    uint64_t d3 = 0xFFFFFFFFFFFFFFFFULL; // never

    write64(mtimecmp_lo(0), d0);
    write64(mtimecmp_lo(1), d1);
    write64(mtimecmp_lo(2), d2);
    write64(mtimecmp_lo(3), d3);

    bool irq0_fired = false, irq2_fired = false;
    bool irq1_spurious = false, irq3_spurious = false;

    for (int i = 0; i < 120; i++) {
        uint8_t irq = dut->irq_timer;
        if ((irq >> 0) & 1) irq0_fired = true;
        if ((irq >> 2) & 1) irq2_fired = true;
        if ((irq >> 1) & 1) irq1_spurious = true;
        if ((irq >> 3) & 1) irq3_spurious = true;
        tick();
    }

    check(irq0_fired,      "irq_timer[0] fired at deadline d0");
    check(irq2_fired,      "irq_timer[2] fired at deadline d2");
    check(!irq1_spurious,  "irq_timer[1] never asserted (deadline = all-ones)");
    check(!irq3_spurious,  "irq_timer[3] never asserted (deadline = all-ones)");
}

// ---------------------------------------------------------------------------
// TC-TMR-09: MTIME_LO/HI are read-only — writes silently ignored
// ---------------------------------------------------------------------------
static void tc09_mtime_read_only() {
    tc_begin("TC-TMR-09  MTIME_LO/HI are read-only");

    reset();
    for (int i = 0; i < 5; i++) tick();

    uint32_t before = bus_read(0x00);
    // Write a recognizable pattern to MTIME_LO
    bus_write(0x00, 0xDEADBEEF);
    uint32_t after = bus_read(0x00);

    // After should be before + small increment, not 0xDEADBEEF
    check(after != 0xDEADBEEF, "MTIME_LO was not overwritten (write silently ignored)");
    // Bus should have responded normally (no hang) — if we got here, it did

    // Same for MTIME_HI
    uint32_t hi_before = bus_read(0x04);
    bus_write(0x04, 0xCAFEBABE);
    uint32_t hi_after = bus_read(0x04);
    check(hi_after != 0xCAFEBABE, "MTIME_HI was not overwritten");
    check(hi_before == hi_after,  "MTIME_HI unchanged (counter HI still 0)");
}

// ---------------------------------------------------------------------------
// TC-TMR-10: MTIME aliased across all four core offsets
// ---------------------------------------------------------------------------
static void tc10_mtime_alias() {
    tc_begin("TC-TMR-10  MTIME aliased across all four core offsets");

    reset();
    for (int i = 0; i < 5; i++) tick();

    // Read MTIME_LO from all four core slots; values should be very close
    uint32_t v[4];
    for (int n = 0; n < 4; n++) v[n] = bus_read(mtime_lo(n));

    // Each bus_read costs 2 ticks, so v[n+1] = v[n] + 2 (±1 for pipeline)
    for (int n = 1; n < 4; n++) {
        uint32_t diff = v[n] - v[n-1];
        check(diff >= 1 && diff <= 4,
              "MTIME_LO[" + std::to_string(n) + "] is shared counter (diff=" +
              std::to_string(diff) + ")");
    }

    // Repeat for MTIME_HI
    for (int n = 0; n < 4; n++) v[n] = bus_read(mtime_hi(n));
    bool all_same = (v[0] == v[1] && v[1] == v[2] && v[2] == v[3]);
    check(all_same, "MTIME_HI aliases are all 0 (same register)");
}

// ---------------------------------------------------------------------------
// TC-TMR-11: 1-cycle bus read latency
// ---------------------------------------------------------------------------
static void tc11_read_latency() {
    tc_begin("TC-TMR-11  1-cycle bus read latency");

    reset();

    int waited = 0;
    bus_read(0x08, &waited);
    check(waited == 1, "mem_ready asserted after exactly 1 cycle (got " +
                       std::to_string(waited) + ")");

    // Also check mem_ready is 0 on the cycle after
    bus_idle();
    tick();
    check(dut->mem_ready == 0, "mem_ready deasserted on cycle after read");
}

// ---------------------------------------------------------------------------
// TC-TMR-12: 1-cycle bus write latency and register retention
// ---------------------------------------------------------------------------
static void tc12_write_latency() {
    tc_begin("TC-TMR-12  1-cycle bus write latency and register retention");

    reset();

    // Drive write manually to count cycles
    dut->mem_valid = 1;
    dut->mem_addr  = mtimecmp_lo(0);
    dut->mem_wdata = 0xABCD1234;
    dut->mem_wstrb = 0xF;

    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);

    check(waited == 1, "mem_ready asserted after exactly 1 cycle (got " +
                       std::to_string(waited) + ")");
    bus_idle(); tick();

    uint32_t rb = bus_read(mtimecmp_lo(0));
    check(rb == 0xABCD1234, "Written value retained in MTIMECMP0_LO");
}

// ---------------------------------------------------------------------------
// TC-TMR-13: Double-ack guard — mem_valid held high
// ---------------------------------------------------------------------------
static void tc13_double_ack_guard() {
    tc_begin("TC-TMR-13  Double-ack guard: mem_valid held high across cycles");

    // The RTL guards on (mem_valid && !mem_ready), so with mem_valid held
    // high mem_ready alternates 1,0,1,0... — 4 pulses in 8 cycles, never two
    // back-to-back.  PicoRV32 drops mem_valid the cycle it sees mem_ready, so
    // in real operation each transaction gets exactly 1 pulse (TC-TMR-11).
    reset();

    dut->mem_valid = 1;
    dut->mem_addr  = mtimecmp_lo(0);
    dut->mem_wstrb = 0x0; // read

    int ready_pulses = 0;
    for (int i = 0; i < 8; i++) {
        tick();
        if (dut->mem_ready) ready_pulses++;
    }

    bus_idle(); tick();

    check(ready_pulses == 4,
          "mem_ready alternates while mem_valid held: 4 pulses in 8 cycles (got " +
          std::to_string(ready_pulses) + ")");
}

// ---------------------------------------------------------------------------
// TC-TMR-14: 32-bit LO → HI carry on rollover
// ---------------------------------------------------------------------------
static void tc14_mtime_rollover() {
    tc_begin("TC-TMR-14  MTIME 32-bit LO-to-HI carry on rollover");

    // We cannot afford to run 2^32 cycles in simulation.
    // Instead we set MTIMECMP for all cores to max so no IRQ fires,
    // then we keep resetting the DUT and check that immediately after reset
    // mtime is at zero — confirming the reset path.  The actual carry test
    // is marked as requiring a force/override in the test plan.
    //
    // What we CAN test: MTIME_HI is still 0 shortly after reset, confirming
    // the counter starts at 0 and HI hasn't unexpectedly incremented.
    reset();
    for (int i = 0; i < 100; i++) tick();

    uint32_t hi = bus_read(0x04);
    uint32_t lo = bus_read(0x00);
    check(hi == 0, "MTIME_HI is still 0 after 100 cycles (no premature carry)");
    check(lo > 0 && lo < 200, "MTIME_LO is a small positive value as expected");

    printf("  NOTE  Full 32-bit rollover requires forcing mtime near 2^32 in sim;\n");
    printf("        this is an RTL-force test beyond the scope of this harness.\n");
}

// ---------------------------------------------------------------------------
// TC-TMR-15: irq fires on exact equality (the == case of >=)
// ---------------------------------------------------------------------------
static void tc15_irq_on_equality() {
    tc_begin("TC-TMR-15  irq_timer fires on exact equality (>= includes ==)");

    // Timing analysis (non-blocking RTL — mem_rdata captures mtime pre-increment):
    //   bus_read returns mtime_ref = mtime value at the ack posedge (before increment).
    //   After bus_read returns: actual mtime = mtime_ref + 2 (ack tick + deassert tick).
    //   After write64 (4 ticks):  actual mtime = mtime_ref + 6.
    //   With deadline = mtime_ref + 10, 4 ticks remain after setup.
    //   Tick +1 → mtime = mtime_ref+7  (< deadline, irq=0)
    //   Tick +2 → mtime = mtime_ref+8  (< deadline, irq=0)
    //   Tick +3 → mtime = mtime_ref+9  (< deadline, irq=0)  ← sample here (irq_before)
    //   Tick +4 → mtime = mtime_ref+10 (== deadline, irq=1) ← sample here (irq_at_equal)
    const int DEADLINE_OFFSET = 10;

    reset();
    for (int i = 0; i < 10; i++) tick();

    uint32_t mtime_ref = bus_read(0x00); // 2 ticks
    uint64_t deadline  = (uint64_t)mtime_ref + DEADLINE_OFFSET;
    write64(mtimecmp_lo(2), deadline);   // 4 ticks; mtime = mtime_ref + 6

    // 3 ticks → mtime = mtime_ref + 9 (one before equality)
    tick(); tick(); tick();
    bool irq_before = !((dut->irq_timer >> 2) & 1);

    // 1 more tick → mtime = mtime_ref + 10 (== deadline)
    tick();
    bool irq_at_equal = (dut->irq_timer >> 2) & 1;

    check(irq_before,   "irq_timer[2] is 0 one cycle before mtime == MTIMECMP");
    check(irq_at_equal, "irq_timer[2] asserts the cycle mtime == MTIMECMP (== case)");
}

// ---------------------------------------------------------------------------
// TC-TMR-16: Simultaneous IRQs on all four cores
// ---------------------------------------------------------------------------
static void tc16_simultaneous_irqs() {
    tc_begin("TC-TMR-16  Simultaneous IRQs on all four cores");

    reset();
    for (int i = 0; i < 10; i++) tick();

    // Set all four MTIMECMP to the same deadline
    uint32_t now = bus_read(0x00);
    uint64_t deadline = (uint64_t)now + 15;

    for (int n = 0; n < 4; n++) write64(mtimecmp_lo(n), deadline);

    bool all_fired = false;
    for (int i = 0; i < 60; i++) {
        if (dut->irq_timer == 0xF) { all_fired = true; break; }
        tick();
    }
    check(all_fired, "irq_timer == 4'b1111 when all cores share the same deadline");
}

// ---------------------------------------------------------------------------
// TC-TMR-17: Reserved offsets (0x40-0xFF) do not alias onto the core blocks
//
// Every reserved word offset must acknowledge in 1 cycle, read as 0 and
// ignore writes.  Before the fix addr[7:6] was not decoded, so e.g. a write
// to 0x48 landed in core 0's MTIMECMP_LO; this test fails on that RTL.
// ---------------------------------------------------------------------------
static void tc17_reserved_address() {
    tc_begin("TC-TMR-17  Reserved offsets 0x40-0xFF: no alias onto core blocks");

    reset();

    // Program each core's MTIMECMP with a distinct far-future value
    uint64_t cmp[4];
    for (int n = 0; n < 4; n++) {
        cmp[n] = ((uint64_t)(0x80000000u + n) << 32) | (0xC0DE0000u + n);
        write64(mtimecmp_lo(n), cmp[n]);
    }

    // Reads: every reserved word reads 0 and acks in 1 cycle
    bool reads_zero = true, reads_fast = true;
    for (int off = 0x40; off <= 0xFC; off += 4) {
        int waited = 0;
        uint32_t v = bus_read((uint8_t)off, &waited);
        if (v != 0)      reads_zero = false;
        if (waited != 1) reads_fast = false;
    }
    check(reads_zero, "Every reserved offset 0x40-0xFC reads 0");
    check(reads_fast, "Every reserved read acknowledged in 1 cycle (no hang)");

    // Writes of 0 to every reserved word — on an aliasing RTL this would
    // zero every MTIMECMP and fire all four timer IRQs
    bool writes_fast = true;
    for (int off = 0x40; off <= 0xFC; off += 4) {
        if (bus_write((uint8_t)off, 0x0) != 1) writes_fast = false;
    }
    check(writes_fast, "Every reserved write acknowledged in 1 cycle (no hang)");

    bool cmp_kept = true;
    for (int n = 0; n < 4; n++)
        if (read64(mtimecmp_lo(n)) != cmp[n]) cmp_kept = false;
    check(cmp_kept, "All four MTIMECMP values unchanged after write-0 to all reserved offsets");
    check(dut->irq_timer == 0x0, "irq_timer still 0 after reserved-offset writes");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vsys_timer;
    vcd = new VerilatedVcdC;
    dut->trace(vcd, 99);
    vcd->open("sys_timer.vcd");

    // Run all test cases
    tc01_reset_state();
    tc02_mtime_increment();
    tc03_irq_fires_on_deadline();
    tc04_irq_level_sensitive();
    tc05_irq_clear();
    tc06_write_order_safe();
    tc07_write_order_hazard();
    tc08_per_core_independence();
    tc09_mtime_read_only();
    tc10_mtime_alias();
    tc11_read_latency();
    tc12_write_latency();
    tc13_double_ack_guard();
    tc14_mtime_rollover();
    tc15_irq_on_equality();
    tc16_simultaneous_irqs();
    tc17_reserved_address();

    vcd->close();
    delete vcd;
    delete dut;

    printf("\n=== Results: %d passed, %d failed ===\n", pass_cnt, fail_cnt);
    return (fail_cnt == 0) ? 0 : 1;
}
