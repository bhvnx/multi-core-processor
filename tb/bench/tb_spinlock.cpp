/*
 * tb_spinlock.cpp
 *
 * Verilator C++ testbench for spinlock.v
 * Covers TC-SPL-01 through TC-SPL-18 from tb/spinlock_test_plan.md
 *
 * Build:
 *   verilator --cc --exe --build --trace -I../rtl \
 *       ../rtl/spinlock.v tb_spinlock.cpp -o obj_dir_spinlock/tb_spinlock
 *
 * Run:
 *   ./obj_dir_spinlock/tb_spinlock
 *   gtkwave spinlock.vcd   (optional)
 *
 * Timing model
 * ------------
 * tick() advances one full clock cycle.  Inputs are driven before the
 * posedge; outputs (mem_ready, mem_rdata) are sampled after eval().
 *
 * bus_read()  — mem_wstrb=0 → test-and-set; returns mem_rdata[0] after ack.
 * bus_write() — mem_wstrb=0xF, releases lock when mem_wdata[0]==0.
 * Both helpers deassert mem_valid on the following tick.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "Vspinlock.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

// ---------------------------------------------------------------------------
// Simulation globals
// ---------------------------------------------------------------------------
static Vspinlock     *dut      = nullptr;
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
    dut->clk = 0;
    dut->eval();
    if (vcd) vcd->dump(sim_time * 10);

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
    tick();
}

static void bus_idle() {
    dut->mem_valid = 0;
    dut->mem_wstrb = 0;
}

// Issue a read (test-and-set); returns mem_rdata[0] and optionally the cycle count.
static uint32_t bus_read(uint8_t offset, int *waited_out = nullptr) {
    dut->mem_valid = 1;
    dut->mem_addr  = offset;
    dut->mem_wstrb = 0x0;
    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);
    uint32_t val = dut->mem_rdata;
    if (waited_out) *waited_out = waited;
    bus_idle();
    tick();
    return val;
}

// Issue a write; returns cycle count to ack.
static int bus_write(uint8_t offset, uint32_t data) {
    dut->mem_valid = 1;
    dut->mem_addr  = offset;
    dut->mem_wdata = data;
    dut->mem_wstrb = 0xF;
    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);
    bus_idle();
    tick();
    return waited;
}

// Lock offset for lock N.
static inline uint8_t lock_off(int n) { return (uint8_t)(n * 4); }

// ---------------------------------------------------------------------------
// TC-SPL-01 — Reset state
// ---------------------------------------------------------------------------
static void tc01_reset_state() {
    tc_begin("TC-SPL-01  Reset state");

    reset();

    // mem_ready must be low after reset before any bus activity
    // (we can only observe this before the first bus_read; check immediately
    // after de-asserting resetn and before any tick with mem_valid)
    dut->mem_valid = 0;
    dut->eval();
    check(dut->mem_ready == 0, "mem_ready == 0 immediately after reset");
    check(dut->mem_rdata == 0, "mem_rdata == 0 immediately after reset");

    // All 8 locks must be free: first read of each returns 0
    bool all_free = true;
    for (int n = 0; n < 8; n++) {
        reset(); // fresh reset before each lock check
        uint32_t v = bus_read(lock_off(n));
        if (v != 0) all_free = false;
    }
    check(all_free, "All 8 locks read 0 (free) after reset");
}

// ---------------------------------------------------------------------------
// TC-SPL-02 — Acquire free lock returns 0; lock is now held
// ---------------------------------------------------------------------------
static void tc02_acquire_free_lock() {
    tc_begin("TC-SPL-02  Acquire free lock: read returns 0 and marks held");

    for (int n = 0; n < 8; n++) {
        reset();
        uint32_t first  = bus_read(lock_off(n)); // should return 0, set lock
        uint32_t second = bus_read(lock_off(n)); // should return 1, lock held

        check(first  == 0,
              "LOCK" + std::to_string(n) + ": first read (free) returns 0");
        check(second == 1,
              "LOCK" + std::to_string(n) + ": second read (held) returns 1");
        check((dut->mem_rdata & 0xFFFFFFFE) == 0,
              "LOCK" + std::to_string(n) + ": mem_rdata[31:1] == 0");
    }
}

// ---------------------------------------------------------------------------
// TC-SPL-03 — Acquire held lock returns 1; lock remains held
// ---------------------------------------------------------------------------
static void tc03_acquire_held_lock() {
    tc_begin("TC-SPL-03  Acquire held lock: read returns 1, state unchanged");

    reset();
    bus_read(lock_off(0)); // acquire; now held

    // Multiple reads of a held lock must all return 1
    for (int i = 0; i < 4; i++) {
        uint32_t v = bus_read(lock_off(0));
        check(v == 1,
              "LOCK0 held: read #" + std::to_string(i + 2) + " returns 1");
    }
}

// ---------------------------------------------------------------------------
// TC-SPL-04 — Write 0 releases the lock
// ---------------------------------------------------------------------------
static void tc04_write_0_releases() {
    tc_begin("TC-SPL-04  Write 0 releases the lock");

    reset();
    uint32_t acq = bus_read(lock_off(1)); // acquire LOCK1
    check(acq == 0, "LOCK1 acquired (read returned 0)");

    bus_write(lock_off(1), 0); // release

    uint32_t reacq = bus_read(lock_off(1)); // should be free again
    check(reacq == 0, "LOCK1 re-acquired after write-0 release (read returns 0)");
}

// ---------------------------------------------------------------------------
// TC-SPL-05 — Write 1 is a no-op
// ---------------------------------------------------------------------------
static void tc05_write_1_noop() {
    tc_begin("TC-SPL-05  Write 1 is a no-op");

    // Sub-case A: write 1 to a free lock — must stay free
    reset();
    bus_write(lock_off(2), 1); // write 1 to free LOCK2
    uint32_t v_a = bus_read(lock_off(2));
    check(v_a == 0, "Sub-A: writing 1 to free LOCK2 does not set it (read returns 0)");

    // Sub-case B: write 1 to a held lock — must stay held
    reset();
    bus_read(lock_off(2)); // acquire
    bus_write(lock_off(2), 1); // attempt spurious write-1
    uint32_t v_b = bus_read(lock_off(2));
    check(v_b == 1, "Sub-B: writing 1 to held LOCK2 does not release it (read returns 1)");
}

// ---------------------------------------------------------------------------
// TC-SPL-06 — All 8 locks are independently addressable
// ---------------------------------------------------------------------------
static void tc06_lock_independence() {
    tc_begin("TC-SPL-06  All 8 locks independently addressable — no cross-lock contamination");

    reset();

    // Acquire even locks 0, 2, 4, 6
    for (int n = 0; n < 8; n += 2) bus_read(lock_off(n));

    // Odd locks 1, 3, 5, 7 must still be free
    bool odd_free = true;
    for (int n = 1; n < 8; n += 2) {
        uint32_t v = bus_read(lock_off(n));
        if (v != 0) odd_free = false;
    }
    check(odd_free, "Odd locks (1,3,5,7) still free after acquiring even locks (0,2,4,6)");

    // Even locks are held — a fresh read returns 1
    bool even_held = true;
    for (int n = 0; n < 8; n += 2) {
        uint32_t v = bus_read(lock_off(n));
        if (v != 1) even_held = false;
    }
    check(even_held, "Even locks (0,2,4,6) report held after acquisition");
}

// ---------------------------------------------------------------------------
// TC-SPL-07 — Lock index encoding: mem_addr[4:2] selects the lock
// ---------------------------------------------------------------------------
static void tc07_lock_index_encoding() {
    tc_begin("TC-SPL-07  Lock index encoding: mem_addr[4:2] selects lock 0-7");

    for (int n = 0; n < 8; n++) {
        reset();
        // Acquire lock N at its canonical offset
        uint32_t acq = bus_read(lock_off(n));
        check(acq == 0, "LOCK" + std::to_string(n) + " at offset 0x" +
              std::to_string(n * 4) + " acquired (returned 0)");

        // All other locks must still be free
        bool others_free = true;
        for (int m = 0; m < 8; m++) {
            if (m == n) continue;
            uint32_t v = bus_read(lock_off(m));
            if (v != 0) others_free = false;
        }
        check(others_free, "LOCK" + std::to_string(n) +
              ": no other lock was affected by address 0x" + std::to_string(n * 4));
    }
}

// ---------------------------------------------------------------------------
// TC-SPL-08 — Address bits [1:0] ignored (word-aligned access)
// ---------------------------------------------------------------------------
static void tc08_addr_bits_1_0_ignored() {
    tc_begin("TC-SPL-08  Address bits [1:0] ignored — sub-word offsets still target LOCK0");

    // Each sub-word variant of LOCK0 (0x00–0x03) should acquire LOCK0
    for (uint8_t sub = 0; sub < 4; sub++) {
        reset();
        uint32_t v = bus_read(sub); // 0x00, 0x01, 0x02, 0x03
        check(v == 0, "Read at 0x0" + std::to_string(sub) +
              " acquires LOCK0 (addr[1:0]=" + std::to_string(sub) + " ignored)");
    }
}

// ---------------------------------------------------------------------------
// TC-SPL-09 — Contention: sequential reads for the same lock
// ---------------------------------------------------------------------------
static void tc09_contention_sequential() {
    tc_begin("TC-SPL-09  Contention: only first of two sequential reads wins");

    reset();
    uint32_t first  = bus_read(lock_off(3));
    uint32_t second = bus_read(lock_off(3));

    check(first  == 0, "First reader wins (returned 0)");
    check(second == 1, "Second reader loses (returned 1 — lock already held)");
}

// ---------------------------------------------------------------------------
// TC-SPL-10 — Full acquire-release-reacquire lifecycle
// ---------------------------------------------------------------------------
static void tc10_full_lifecycle() {
    tc_begin("TC-SPL-10  Full acquire → release → reacquire lifecycle");

    reset();

    uint32_t s1 = bus_read(lock_off(4));  // acquire
    check(s1 == 0, "Step 1: acquire — returns 0 (free)");

    uint32_t s2 = bus_read(lock_off(4));  // still held
    check(s2 == 1, "Step 2: re-read — returns 1 (held)");

    bus_write(lock_off(4), 0);            // release
    uint32_t s3 = bus_read(lock_off(4));  // re-acquire
    check(s3 == 0, "Step 3: re-acquire after release — returns 0");

    bus_write(lock_off(4), 0);            // release again
    uint32_t s4 = bus_read(lock_off(4));  // re-acquire again
    check(s4 == 0, "Step 4: re-acquire after second release — returns 0");
}

// ---------------------------------------------------------------------------
// TC-SPL-11 — 1-cycle bus read latency
// ---------------------------------------------------------------------------
static void tc11_read_latency() {
    tc_begin("TC-SPL-11  1-cycle bus read latency");

    reset();

    int waited = 0;
    bus_read(lock_off(0), &waited);
    check(waited == 1, "mem_ready asserted after exactly 1 cycle (got " +
                       std::to_string(waited) + ")");

    // mem_ready must deassert on the next tick
    bus_idle();
    tick();
    check(dut->mem_ready == 0, "mem_ready deasserted on cycle after read");
}

// ---------------------------------------------------------------------------
// TC-SPL-12 — 1-cycle bus write latency
// ---------------------------------------------------------------------------
static void tc12_write_latency() {
    tc_begin("TC-SPL-12  1-cycle bus write latency");

    reset();
    bus_read(lock_off(5)); // acquire first so there is something to release

    // Drive write manually to count cycles
    dut->mem_valid = 1;
    dut->mem_addr  = lock_off(5);
    dut->mem_wdata = 0;
    dut->mem_wstrb = 0xF;

    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);
    check(waited == 1, "mem_ready asserted after exactly 1 write cycle (got " +
                       std::to_string(waited) + ")");

    bus_idle(); tick();
    uint32_t v = bus_read(lock_off(5));
    check(v == 0, "LOCK5 is free after the write-0 (release took effect)");
}

// ---------------------------------------------------------------------------
// TC-SPL-13 — Double-ack guard: mem_valid held high
// ---------------------------------------------------------------------------
static void tc13_double_ack_guard() {
    tc_begin("TC-SPL-13  Double-ack guard: mem_valid held high across cycles");

    reset();

    dut->mem_valid = 1;
    dut->mem_addr  = lock_off(0);
    dut->mem_wstrb = 0x0; // read

    int ready_pulses = 0;
    for (int i = 0; i < 8; i++) {
        tick();
        if (dut->mem_ready) ready_pulses++;
    }

    bus_idle(); tick();

    // The RTL guards on (mem_valid && !mem_ready), so a request is accepted
    // only on cycles where mem_ready was low: with mem_valid held high,
    // mem_ready alternates 1,0,1,0... — 4 pulses in 8 cycles, never two
    // back-to-back.  PicoRV32 drops mem_valid the cycle it sees mem_ready,
    // so in real operation each transaction gets exactly 1 pulse (TC-SPL-11).
    check(ready_pulses == 4,
          "mem_ready alternates while mem_valid held: 4 pulses in 8 cycles (got " +
          std::to_string(ready_pulses) + ")");
}

// ---------------------------------------------------------------------------
// TC-SPL-14 — mem_rdata[31:1] always zero
// ---------------------------------------------------------------------------
static void tc14_rdata_upper_bits_zero() {
    tc_begin("TC-SPL-14  mem_rdata[31:1] always zero");

    bool upper_clean = true;

    for (int n = 0; n < 8; n++) {
        // Check on a free lock (returns 0)
        reset();
        uint32_t free_v = bus_read(lock_off(n));
        if (free_v & 0xFFFFFFFE) upper_clean = false;

        // Check on a held lock (returns 1)
        uint32_t held_v = bus_read(lock_off(n));
        if (held_v & 0xFFFFFFFE) upper_clean = false;
    }

    check(upper_clean, "mem_rdata[31:1] == 0 for all locks in both free and held states");
}

// ---------------------------------------------------------------------------
// TC-SPL-15 — mem_valid=0 causes no state change
// ---------------------------------------------------------------------------
static void tc15_no_effect_when_invalid() {
    tc_begin("TC-SPL-15  mem_valid=0: bus signals with valid=0 cause no state change");

    reset();
    bus_read(lock_off(6)); // acquire LOCK6

    // Drive read-looking signals with mem_valid=0 for 5 cycles
    dut->mem_valid = 0;
    dut->mem_addr  = lock_off(6);
    dut->mem_wstrb = 0x0;
    bool ready_during_idle = false;
    for (int i = 0; i < 5; i++) {
        tick();
        if (dut->mem_ready) ready_during_idle = true;
    }

    check(!ready_during_idle, "mem_ready never asserts while mem_valid=0");

    // LOCK6 must still be held — legitimate read must return 1
    uint32_t v = bus_read(lock_off(6));
    check(v == 1, "LOCK6 still held after 5 idle cycles (no spurious release/retest)");
}

// ---------------------------------------------------------------------------
// TC-SPL-16 — Reserved offsets (0x20-0xFF) do not alias onto LOCK0-LOCK7
//
// Every reserved word offset must:
//   - acknowledge in 1 cycle (no hang)
//   - read as 1 ("busy") with no side effect — it must not take a real lock
//   - ignore writes — writing 0 must not release a real lock
// Before the fix, only addr[4:2] was decoded, so 0x20 hit LOCK0, 0x24 hit
// LOCK1 and so on; this test fails on that RTL.
// ---------------------------------------------------------------------------
static void tc16_reserved_address() {
    tc_begin("TC-SPL-16  Reserved offsets 0x20-0xFF: no alias onto real locks");

    reset();
    bus_read(lock_off(0)); // hold LOCK0
    bus_read(lock_off(7)); // hold LOCK7; LOCK1-LOCK6 stay free

    // Reads: every reserved word returns 1, acks in 1 cycle
    bool reads_busy = true, reads_fast = true;
    for (int off = 0x20; off <= 0xFC; off += 4) {
        int waited = 0;
        uint32_t v = bus_read((uint8_t)off, &waited);
        if (v != 1)      reads_busy = false;
        if (waited != 1) reads_fast = false;
    }
    check(reads_busy, "Every reserved offset 0x20-0xFC reads 1 (busy)");
    check(reads_fast, "Every reserved read acknowledged in 1 cycle (no hang)");

    // Writes of 0 (the release value) to every reserved word
    bool writes_fast = true;
    for (int off = 0x20; off <= 0xFC; off += 4) {
        if (bus_write((uint8_t)off, 0x0) != 1) writes_fast = false;
    }
    check(writes_fast, "Every reserved write acknowledged in 1 cycle (no hang)");

    // Real locks: held ones still held, free ones still free
    check(bus_read(lock_off(0)) == 1, "LOCK0 still held after write-0 to all reserved offsets");
    check(bus_read(lock_off(7)) == 1, "LOCK7 still held after write-0 to all reserved offsets");
    bool middle_free = true;
    for (int n = 1; n <= 6; n++)
        if (bus_read(lock_off(n)) != 0) middle_free = false;
    check(middle_free, "LOCK1-LOCK6 still free after reading all reserved offsets");
}

// ---------------------------------------------------------------------------
// TC-SPL-17 — Reset releases all held locks
// ---------------------------------------------------------------------------
static void tc17_reset_releases_all() {
    tc_begin("TC-SPL-17  Reset releases all 8 held locks");

    reset();

    // Acquire all 8 locks
    for (int n = 0; n < 8; n++) bus_read(lock_off(n));

    // Verify all are held
    bool all_held = true;
    for (int n = 0; n < 8; n++) {
        if (bus_read(lock_off(n)) != 1) all_held = false;
    }
    check(all_held, "All 8 locks report held before reset");

    // Reset
    reset();

    // After reset all must be free
    bool all_free = true;
    for (int n = 0; n < 8; n++) {
        if (bus_read(lock_off(n)) != 0) all_free = false;
    }
    check(all_free, "All 8 locks are free after reset");
}

// ---------------------------------------------------------------------------
// TC-SPL-18 — Consecutive acquire/release stress across all 8 locks
// ---------------------------------------------------------------------------
static void tc18_stress_all_locks() {
    tc_begin("TC-SPL-18  Consecutive acquire/release stress across all 8 locks");

    reset();

    // First pass: acquire all 8
    bool pass1_ok = true;
    for (int n = 0; n < 8; n++) {
        uint32_t v = bus_read(lock_off(n));
        if (v != 0) pass1_ok = false;
    }
    check(pass1_ok, "Pass 1: all 8 locks acquired (each returned 0)");

    // Release all 8
    for (int n = 0; n < 8; n++) bus_write(lock_off(n), 0);

    // Second pass: re-acquire all 8
    bool pass2_ok = true;
    for (int n = 0; n < 8; n++) {
        uint32_t v = bus_read(lock_off(n));
        if (v != 0) pass2_ok = false;
    }
    check(pass2_ok, "Pass 2: all 8 locks re-acquired after bulk release (each returned 0)");

    // Release and third pass in reverse order
    for (int n = 7; n >= 0; n--) bus_write(lock_off(n), 0);

    bool pass3_ok = true;
    for (int n = 7; n >= 0; n--) {
        uint32_t v = bus_read(lock_off(n));
        if (v != 0) pass3_ok = false;
    }
    check(pass3_ok, "Pass 3 (reverse): all 8 locks re-acquired in reverse order");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vspinlock;
    vcd = new VerilatedVcdC;
    dut->trace(vcd, 99);
    vcd->open("spinlock.vcd");

    tc01_reset_state();
    tc02_acquire_free_lock();
    tc03_acquire_held_lock();
    tc04_write_0_releases();
    tc05_write_1_noop();
    tc06_lock_independence();
    tc07_lock_index_encoding();
    tc08_addr_bits_1_0_ignored();
    tc09_contention_sequential();
    tc10_full_lifecycle();
    tc11_read_latency();
    tc12_write_latency();
    tc13_double_ack_guard();
    tc14_rdata_upper_bits_zero();
    tc15_no_effect_when_invalid();
    tc16_reserved_address();
    tc17_reset_releases_all();
    tc18_stress_all_locks();

    vcd->close();
    delete vcd;
    delete dut;

    printf("\n=== Results: %d passed, %d failed ===\n", pass_cnt, fail_cnt);
    return (fail_cnt == 0) ? 0 : 1;
}
