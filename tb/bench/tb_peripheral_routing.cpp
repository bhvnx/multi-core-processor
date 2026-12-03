/*
 * tb_peripheral_routing.cpp
 *
 * Integration testbench — Group 7 + Group 8
 *
 * Group 7: Peripheral Address Routing
 *   TC-7.0  UART_STATUS_ROUTED_TO_PERIPHERAL
 *   TC-7.1  TIMER_MTIME_ADVANCES_WHEN_READ
 *   TC-7.2  SPINLOCK_FREE_ON_RESET_VIA_DECODER
 *   TC-7.3  PLIC_ENABLE_REGISTER_ROUNDTRIP
 *   TC-7.4  GPIO_STUB_RETURNS_ZERO_NO_HANG
 *
 * Group 8: UART Integration
 *   TC-8.0  CORE_POLLS_STATUS_AND_TRANSMITS
 *   TC-8.1  CORE_RECEIVES_UART_BYTE
 *   TC-8.2  TWO_CORES_ACCESS_UART_SERIALIZED
 *
 * Extended timeout: 20 000 cycles for all tests in this file.
 *
 * Build parameters (must match Makefile -G overrides):
 *   ISRAM_AWIDTH = 10  →  1 KB per-core ISRAM  (DEPTH = 1024 words)
 *   DSRAM_AWIDTH = 14  →  64 KB shared DSRAM   (DEPTH = 16384 words)
 *
 * RV32I encodings used (all verified manually):
 *
 *   Peripheral base loads (lui rd, imm → rd = imm << 12):
 *     lui  x1, 0x10000  →  0x100000B7   UART  base = 0x1000_0000
 *     lui  x1, 0x10010  →  0x100100B7   Timer base = 0x1001_0000
 *     lui  x1, 0x10020  →  0x100200B7   Spinlock   = 0x1002_0000
 *     lui  x1, 0x10030  →  0x100300B7   PLIC  base = 0x1003_0000
 *     lui  x1, 0x10040  →  0x100400B7   GPIO  base = 0x1004_0000
 *
 *   Peripheral register reads/writes:
 *     lw   x2,  8(x1)  →  0x0080A103   load from base+8  (UART STATUS)
 *     lw   x2,  0(x1)  →  0x0000A103   load from base+0  into x2
 *     lw   x3,  0(x1)  →  0x0000A183   load from base+0  into x3
 *     lw   x3,  4(x1)  →  0x0040A183   load from base+4  into x3
 *     addi x2, x0, 3   →  0x00300113   x2 = 0x03
 *     sw   x2,  4(x1)  →  0x0020A223   store x2 to base+4 (ENABLE0)
 *
 *   PDATA setup (x3 = 0x4200):
 *     lui  x3, 4        →  0x000041B7   x3 = 0x4000
 *     addi x3, x3, 0x200→  0x20018193   x3 = PDATA = 0x4200
 *     sw   x2,  0(x3)  →  0x0021A023   PDATA = x2
 *     sw   x3b, 0(x3)  →  0x00322023   PDATA = x3b  (TC-7.3)
 *
 *   PDATA setup (x4 = 0x4200, used in TC-7.1):
 *     lui  x4, 4        →  0x00004237   x4 = 0x4000
 *     addi x4, x4, 0x200→  0x20020213   x4 = PDATA = 0x4200
 *     sw   x2,  0(x4)  →  0x00222023   PDATA   = x2
 *     sw   x3,  4(x4)  →  0x00322223   PDATA+4 = x3
 *
 *   DONE_C0 writes (sentinel in x4 or x5, addr in x5 or x6):
 *     addi x4, x0, 0x70 →  0x07000213
 *     addi x4, x0, 0x72 →  0x07200213
 *     lui  x5, 4         →  0x000042B7   x5 = 0x4000 = DONE_C0 addr
 *     sw   x4,  0(x5)  →  0x0042A023   DONE_C0 = x4
 *     addi x5, x0, 0x71 →  0x07100293
 *     addi x5, x0, 0x73 →  0x07300293
 *     addi x5, x0, 0x74 →  0x07400293
 *     lui  x6, 4         →  0x00004337   x6 = 0x4000 = DONE_C0 addr
 *     sw   x5,  0(x6)  →  0x00532023   DONE_C0 = x5
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include "Vmulti_core_top.h"
#include "Vmulti_core_top___024root.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

// ---------------------------------------------------------------------------
// Simulation globals
// ---------------------------------------------------------------------------
static Vmulti_core_top *dut      = nullptr;
static VerilatedVcdC   *vcd      = nullptr;
static vluint64_t       sim_time = 0;

static int         pass_cnt = 0;
static int         fail_cnt = 0;
static std::string tc_name;

static void tc_begin(const char *name) { tc_name = name; }
static void check(bool cond, const char *msg) {
    if (cond) { printf("  PASS  [%s] %s\n", tc_name.c_str(), msg); pass_cnt++; }
    else       { printf("  FAIL  [%s] %s\n", tc_name.c_str(), msg); fail_cnt++; }
}

// ---------------------------------------------------------------------------
// Clock
// ---------------------------------------------------------------------------
static void tick() {
    dut->clk = 0; dut->eval();
    if (vcd) vcd->dump(sim_time * 10);
    dut->clk = 1; dut->eval();
    if (vcd) vcd->dump(sim_time * 10 + 5);
    sim_time++;
}

// ---------------------------------------------------------------------------
// Design constants (must match Makefile -G overrides)
// ---------------------------------------------------------------------------
static constexpr int      ISRAM_DEPTH = 1024;   // ISRAM_AWIDTH=10
static constexpr int      DSRAM_DEPTH = 16384;  // DSRAM_AWIDTH=14
static constexpr int      TIMEOUT     = 20000;  // Groups 7-11

static constexpr uint32_t DONE_C0 = 0x00004000u;
static constexpr uint32_t DONE_C1 = 0x00004004u;
static constexpr uint32_t PDATA   = 0x00004200u; // peripheral scratch word
static constexpr int      BAUD_DIV = 434;         // 50 MHz / 115200 bps

// Word index inside DSRAM for a byte address
static inline int dw(uint32_t byte_addr) {
    return (byte_addr >> 2) & (DSRAM_DEPTH - 1);
}

// ---------------------------------------------------------------------------
// DSRAM backdoor read/write
// ---------------------------------------------------------------------------
static uint32_t dsram_rd(uint32_t byte_addr) {
    return dut->rootp->multi_core_top__DOT__dsram__DOT__mem[dw(byte_addr)];
}
static void dsram_wr(uint32_t byte_addr, uint32_t val) {
    dut->rootp->multi_core_top__DOT__dsram__DOT__mem[dw(byte_addr)] = val;
}

// ---------------------------------------------------------------------------
// ISRAM backdoor load: fills with spin loops then overlays program words.
// ---------------------------------------------------------------------------
static void load_isram(int core, const uint32_t *prog, int n) {
    auto fill = [&](auto &m) {
        for (int i = 0; i < ISRAM_DEPTH; i++) m[i] = 0x0000006Fu;
        for (int i = 0; i < n; i++)           m[i] = prog[i];
    };
    switch (core) {
        case 0: fill(dut->rootp->multi_core_top__DOT__isram0__DOT__mem); break;
        case 1: fill(dut->rootp->multi_core_top__DOT__isram1__DOT__mem); break;
        case 2: fill(dut->rootp->multi_core_top__DOT__isram2__DOT__mem); break;
        case 3: fill(dut->rootp->multi_core_top__DOT__isram3__DOT__mem); break;
    }
}

// ---------------------------------------------------------------------------
// Reset
// ---------------------------------------------------------------------------
static void do_reset(int cycles = 4) {
    dut->resetn  = 0;
    dut->uart_rx = 1;   // UART RX idles high
    for (int i = 0; i < cycles; i++) tick();
    dut->resetn  = 1;
}

// ---------------------------------------------------------------------------
// TC-7.0 — UART_STATUS_ROUTED_TO_PERIPHERAL
//
// Core 0 reads UART STATUS (base + 0x08) into x2, stores to PDATA, then
// writes DONE_C0 = 0x70. Cores 1-3 spin.
//
// Pass criteria:
//   DONE_C0 = 0x70         no hang — addr decoder responded
//   PDATA   = 0x0000_0001  STATUS[0] = TX_READY after reset (spec §5.1)
//   dsram_txn_cnt == 2     STATUS read did NOT hit DSRAM (only the two
//                          stores — PDATA and DONE_C0 — appear on the DSRAM)
//   trap[3:0] = 0
//
// Core 0 program (9 words):
//   lui  x1, 0x10000     x1 = UART base 0x10000000
//   lw   x2, 8(x1)       x2 = STATUS reg (offset 0x08)
//   lui  x3, 4            x3 = 0x4000
//   addi x3, x3, 0x200   x3 = PDATA = 0x4200
//   sw   x2, 0(x3)        PDATA = x2
//   addi x4, x0, 0x70    x4 = 0x70
//   lui  x5, 4            x5 = 0x4000
//   sw   x4, 0(x5)        DONE_C0 = 0x70
//   jal  x0, 0            spin
// ---------------------------------------------------------------------------
static void tc7_0() {
    tc_begin("TC-7.0");
    printf("\n--- TC-7.0: UART_STATUS_ROUTED_TO_PERIPHERAL ---\n");

    static const uint32_t prog0[] = {
        0x100000B7,  // lui  x1, 0x10000     x1 = UART base 0x10000000
        0x0080A103,  // lw   x2, 8(x1)       x2 = STATUS
        0x000041B7,  // lui  x3, 4            x3 = 0x4000
        0x20018193,  // addi x3, x3, 0x200   x3 = PDATA = 0x4200
        0x0021A023,  // sw   x2, 0(x3)        PDATA = x2
        0x07000213,  // addi x4, x0, 0x70    x4 = 0x70
        0x000042B7,  // lui  x5, 4            x5 = 0x4000
        0x0042A023,  // sw   x4, 0(x5)        DONE_C0 = 0x70
        0x0000006F,  // jal  x0, 0            spin
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 9);
    load_isram(1, spin,  1);
    load_isram(2, spin,  1);
    load_isram(3, spin,  1);

    dsram_wr(PDATA,   0);
    dsram_wr(DONE_C0, 0);
    dut->eval();

    do_reset();

    int  dsram_txn_cnt = 0;
    bool trap_seen     = false;
    bool done_ok       = false;

    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                                                 trap_seen = true;
        if (dut->rootp->multi_core_top__DOT__dsram__DOT__mem_ready)   dsram_txn_cnt++;
        if (dsram_rd(DONE_C0) == 0x70)                                { done_ok = true; break; }
    }

    char buf[128];
    snprintf(buf, sizeof(buf),
             "DSRAM transaction count = %d (expected 2: PDATA write + DONE write, STATUS read must not hit DSRAM)",
             dsram_txn_cnt);

    check(done_ok,                    "DONE_C0 = 0x70 (peripheral responded, no hang)");
    check(dsram_rd(PDATA) == 0x1u,    "PDATA = 0x1 (UART STATUS TX_READY after reset, access routed to UART not DSRAM)");
    check(dsram_txn_cnt == 2,         buf);
    check(!trap_seen,                 "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-7.1 — TIMER_MTIME_ADVANCES_WHEN_READ
//
// Core 0 reads MTIME_LO (Timer base + 0x00) twice with several instructions
// in between.  The second read must be strictly greater than the first,
// proving the counter is live and that reads are routed to the timer (a
// misrouted read to DSRAM would return the same stale word both times).
//
// Core 0 program (11 words):
//   lui  x1, 0x10010     x1 = Timer base 0x10010000
//   lw   x2, 0(x1)       x2 = MTIME_LO  ← first read (time T1)
//   lui  x4, 4            x4 = 0x4000
//   addi x4, x4, 0x200   x4 = PDATA = 0x4200
//   sw   x2, 0(x4)        PDATA = x2
//   lw   x3, 0(x1)        x3 = MTIME_LO  ← second read (time T2 > T1)
//   sw   x3, 4(x4)        PDATA+4 = x3
//   addi x5, x0, 0x71    x5 = 0x71
//   lui  x6, 4            x6 = 0x4000
//   sw   x5, 0(x6)        DONE_C0 = 0x71
//   jal  x0, 0            spin
// ---------------------------------------------------------------------------
static void tc7_1() {
    tc_begin("TC-7.1");
    printf("\n--- TC-7.1: TIMER_MTIME_ADVANCES_WHEN_READ ---\n");

    static const uint32_t prog0[] = {
        0x100100B7,  // lui  x1, 0x10010     x1 = Timer base 0x10010000
        0x0000A103,  // lw   x2, 0(x1)       x2 = MTIME_LO (first read)
        0x00004237,  // lui  x4, 4            x4 = 0x4000
        0x20020213,  // addi x4, x4, 0x200   x4 = PDATA = 0x4200
        0x00222023,  // sw   x2, 0(x4)        PDATA = x2
        0x0000A183,  // lw   x3, 0(x1)        x3 = MTIME_LO (second read)
        0x00322223,  // sw   x3, 4(x4)        PDATA+4 = x3
        0x07100293,  // addi x5, x0, 0x71    x5 = 0x71
        0x00004337,  // lui  x6, 4            x6 = 0x4000
        0x00532023,  // sw   x5, 0(x6)        DONE_C0 = 0x71
        0x0000006F,  // jal  x0, 0            spin
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 11);
    load_isram(1, spin,   1);
    load_isram(2, spin,   1);
    load_isram(3, spin,   1);

    dsram_wr(PDATA,       0);
    dsram_wr(PDATA + 4,   0);
    dsram_wr(DONE_C0,     0);
    dut->eval();

    do_reset();

    bool trap_seen = false;
    bool done_ok   = false;

    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x71) { done_ok = true; break; }
    }

    uint32_t t1 = dsram_rd(PDATA);
    uint32_t t2 = dsram_rd(PDATA + 4);
    char buf[128];
    snprintf(buf, sizeof(buf),
             "PDATA+4 (0x%08X) > PDATA (0x%08X): counter advanced between reads, confirms timer routing",
             t2, t1);

    check(done_ok,    "DONE_C0 = 0x71 (no hang)");
    check(t2 > t1,    buf);
    check(!trap_seen, "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-7.2 — SPINLOCK_FREE_ON_RESET_VIA_DECODER
//
// Core 0 issues a test-and-set load to LOCK0 (Spinlock base + 0x00).
// After reset the lock must be free: the read returns 0 (was free, now held).
// This confirms the addr decoder routes the access to the spinlock peripheral
// rather than to DSRAM, where any aliased word might return a non-zero value
// left over from earlier tests.
//
// Core 0 program (9 words):
//   lui  x1, 0x10020     x1 = Spinlock base 0x10020000
//   lw   x2, 0(x1)       x2 = test-and-set LOCK0
//   lui  x3, 4            x3 = 0x4000
//   addi x3, x3, 0x200   x3 = PDATA = 0x4200
//   sw   x2, 0(x3)        PDATA = x2
//   addi x4, x0, 0x72    x4 = 0x72
//   lui  x5, 4            x5 = 0x4000
//   sw   x4, 0(x5)        DONE_C0 = 0x72
//   jal  x0, 0            spin
// ---------------------------------------------------------------------------
static void tc7_2() {
    tc_begin("TC-7.2");
    printf("\n--- TC-7.2: SPINLOCK_FREE_ON_RESET_VIA_DECODER ---\n");

    static const uint32_t prog0[] = {
        0x100200B7,  // lui  x1, 0x10020     x1 = Spinlock base 0x10020000
        0x0000A103,  // lw   x2, 0(x1)       x2 = test-and-set LOCK0
        0x000041B7,  // lui  x3, 4            x3 = 0x4000
        0x20018193,  // addi x3, x3, 0x200   x3 = PDATA = 0x4200
        0x0021A023,  // sw   x2, 0(x3)        PDATA = x2
        0x07200213,  // addi x4, x0, 0x72    x4 = 0x72
        0x000042B7,  // lui  x5, 4            x5 = 0x4000
        0x0042A023,  // sw   x4, 0(x5)        DONE_C0 = 0x72
        0x0000006F,  // jal  x0, 0            spin
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 9);
    load_isram(1, spin,  1);
    load_isram(2, spin,  1);
    load_isram(3, spin,  1);

    dsram_wr(PDATA,   0xFFFFFFFFu);  // set to non-zero to catch aliased DSRAM reads
    dsram_wr(DONE_C0, 0);
    dut->eval();

    do_reset();

    bool trap_seen = false;
    bool done_ok   = false;

    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x72) { done_ok = true; break; }
    }

    check(done_ok,                     "DONE_C0 = 0x72 (spinlock peripheral responded, no hang)");
    check(dsram_rd(PDATA) == 0x0u,     "PDATA = 0x0 (LOCK0 free after reset; confirms access routed to spinlock not DSRAM)");
    check(!trap_seen,                  "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-7.3 — PLIC_ENABLE_REGISTER_ROUNDTRIP
//
// Core 0 writes 0x03 to PLIC ENABLE0 (base + 0x04) then reads it back.
// The read-back value must be 0x03, confirming:
//   a) writes are routed to PLIC (not DSRAM or another peripheral)
//   b) reads from the same address return the register's written content
//
// Core 0 program (11 words):
//   lui  x1, 0x10030     x1 = PLIC base 0x10030000
//   addi x2, x0, 3       x2 = 0x03
//   sw   x2, 4(x1)        PLIC ENABLE0 = 0x03
//   lw   x3, 4(x1)        x3 = ENABLE0 readback
//   lui  x4, 4             x4 = 0x4000
//   addi x4, x4, 0x200   x4 = PDATA = 0x4200
//   sw   x3, 0(x4)         PDATA = x3
//   addi x5, x0, 0x73    x5 = 0x73
//   lui  x6, 4             x6 = 0x4000
//   sw   x5, 0(x6)         DONE_C0 = 0x73
//   jal  x0, 0             spin
// ---------------------------------------------------------------------------
static void tc7_3() {
    tc_begin("TC-7.3");
    printf("\n--- TC-7.3: PLIC_ENABLE_REGISTER_ROUNDTRIP ---\n");

    static const uint32_t prog0[] = {
        0x100300B7,  // lui  x1, 0x10030     x1 = PLIC base 0x10030000
        0x00300113,  // addi x2, x0, 3       x2 = 0x03
        0x0020A223,  // sw   x2, 4(x1)        ENABLE0 = 0x03
        0x0040A183,  // lw   x3, 4(x1)        x3 = ENABLE0 readback
        0x00004237,  // lui  x4, 4             x4 = 0x4000
        0x20020213,  // addi x4, x4, 0x200   x4 = PDATA = 0x4200
        0x00322023,  // sw   x3, 0(x4)         PDATA = x3
        0x07300293,  // addi x5, x0, 0x73    x5 = 0x73
        0x00004337,  // lui  x6, 4             x6 = 0x4000
        0x00532023,  // sw   x5, 0(x6)         DONE_C0 = 0x73
        0x0000006F,  // jal  x0, 0             spin
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 11);
    load_isram(1, spin,   1);
    load_isram(2, spin,   1);
    load_isram(3, spin,   1);

    dsram_wr(PDATA,   0);
    dsram_wr(DONE_C0, 0);
    dut->eval();

    do_reset();

    bool trap_seen = false;
    bool done_ok   = false;

    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x73) { done_ok = true; break; }
    }

    check(done_ok,                     "DONE_C0 = 0x73 (PLIC responded, no hang)");
    check(dsram_rd(PDATA) == 0x3u,     "PDATA = 0x3 (ENABLE0 write-then-readback matches; access routed to PLIC not DSRAM)");
    check(!trap_seen,                  "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-7.4 — GPIO_STUB_RETURNS_ZERO_NO_HANG
//
// Core 0 reads GPIO[0] (GPIO base + 0x00).  GPIO is a Phase-2 reserved stub:
// the addr decoder must acknowledge the access immediately (no hang) and the
// stub must return rdata = 0.
//
// Core 0 program (9 words):
//   lui  x1, 0x10040     x1 = GPIO base 0x10040000
//   lw   x2, 0(x1)       x2 = GPIO[0] (stub returns 0)
//   lui  x3, 4            x3 = 0x4000
//   addi x3, x3, 0x200   x3 = PDATA = 0x4200
//   sw   x2, 0(x3)        PDATA = x2
//   addi x4, x0, 0x74    x4 = 0x74
//   lui  x5, 4            x5 = 0x4000
//   sw   x4, 0(x5)        DONE_C0 = 0x74
//   jal  x0, 0            spin
// ---------------------------------------------------------------------------
static void tc7_4() {
    tc_begin("TC-7.4");
    printf("\n--- TC-7.4: GPIO_STUB_RETURNS_ZERO_NO_HANG ---\n");

    static const uint32_t prog0[] = {
        0x100400B7,  // lui  x1, 0x10040     x1 = GPIO base 0x10040000
        0x0000A103,  // lw   x2, 0(x1)       x2 = GPIO[0] stub read
        0x000041B7,  // lui  x3, 4            x3 = 0x4000
        0x20018193,  // addi x3, x3, 0x200   x3 = PDATA = 0x4200
        0x0021A023,  // sw   x2, 0(x3)        PDATA = x2
        0x07400213,  // addi x4, x0, 0x74    x4 = 0x74
        0x000042B7,  // lui  x5, 4            x5 = 0x4000
        0x0042A023,  // sw   x4, 0(x5)        DONE_C0 = 0x74
        0x0000006F,  // jal  x0, 0            spin
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 9);
    load_isram(1, spin,  1);
    load_isram(2, spin,  1);
    load_isram(3, spin,  1);

    dsram_wr(PDATA,   0xFFFFFFFFu);  // set to non-zero to catch aliased DSRAM reads
    dsram_wr(DONE_C0, 0);
    dut->eval();

    do_reset();

    bool trap_seen = false;
    bool done_ok   = false;

    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x74) { done_ok = true; break; }
    }

    check(done_ok,                     "DONE_C0 = 0x74 (GPIO stub acknowledged access immediately, no hang)");
    check(dsram_rd(PDATA) == 0x0u,     "PDATA = 0x0 (stub returned rdata=0 as required by spec §3)");
    check(!trap_seen,                  "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-8.0 — CORE_POLLS_STATUS_AND_TRANSMITS
//
// Core 0 polls STATUS[0] (TX_READY) until set, writes 'A' (0x41) to TX_DATA,
// then writes DONE_C0 = 0x80. The testbench then scans uart_tx for the 8N1
// frame and samples each bit at the baud centre.
//
// Core 0 program (10 words):
//   lui  x1, 0x10000     x1 = UART base 0x1000_0000
// poll:
//   lw   x2,  8(x1)      x2 = STATUS
//   andi x2, x2, 1       x2 = STATUS[0] (TX_READY)
//   beq  x2, x0, poll    loop until TX_READY (branch offset = -8)
//   addi x3, x0, 0x41   x3 = 'A'
//   sw   x3,  0(x1)      TX_DATA = 'A'
//   addi x4, x0, 0x80   x4 = sentinel
//   lui  x5, 4            x5 = 0x4000 = DONE_C0
//   sw   x4,  0(x5)      DONE_C0 = 0x80
//   jal  x0, 0
//
// New encodings (others already in file header):
//   andi x2, x2, 1   →  0x00117113
//   beq  x2, x0, -8  →  0xFE010CE3  (word3→word1; B-type imm=-8)
//   addi x3, x0, 0x41→  0x04100193
//   sw   x3,  0(x1)  →  0x0030A023
//   addi x4, x0, 0x80→  0x08000213
// ---------------------------------------------------------------------------
static void tc8_0() {
    tc_begin("TC-8.0");
    printf("\n--- TC-8.0: CORE_POLLS_STATUS_AND_TRANSMITS ---\n");

    static const uint32_t prog0[] = {
        0x100000B7,  // lui  x1, 0x10000
        0x0080A103,  // lw   x2, 8(x1)       STATUS          ← poll target
        0x00117113,  // andi x2, x2, 1       TX_READY bit
        0xFE010CE3,  // beq  x2, x0, -8      loop if not ready
        0x04100193,  // addi x3, x0, 0x41   x3 = 'A'
        0x0030A023,  // sw   x3, 0(x1)       TX_DATA = 'A'
        0x08000213,  // addi x4, x0, 0x80   sentinel
        0x000042B7,  // lui  x5, 4            x5 = 0x4000 = DONE_C0
        0x0042A023,  // sw   x4, 0(x5)       DONE_C0 = 0x80
        0x0000006F,  // jal  x0, 0
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 10);
    load_isram(1, spin,   1);
    load_isram(2, spin,   1);
    load_isram(3, spin,   1);

    dsram_wr(DONE_C0, 0);
    dut->eval();
    do_reset();

    bool trap_seen = false;
    bool done_ok   = false;
    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x80) { done_ok = true; break; }
    }

    // After DONE_C0, TX_DATA write has already occurred.
    // 8N1 for 0x41 (LSb first): start=0 D0=1 D1=0 D2=0 D3=0 D4=0 D5=0 D6=1 D7=0 stop=1
    static const int expected[10] = { 0, 1, 0, 0, 0, 0, 0, 1, 0, 1 };
    int  sampled[10]  = {};
    bool start_found  = false;
    bool frame_ok     = false;

    if (done_ok) {
        // Scan up to 2 baud periods for the falling start bit
        for (int i = 0; i < BAUD_DIV * 2 && !start_found; i++) {
            tick();
            if (dut->trap)    trap_seen   = true;
            if (!dut->uart_tx) start_found = true;
        }
        if (start_found) {
            // Advance half a baud period to reach the centre of the start bit
            for (int i = 0; i < BAUD_DIV / 2; i++) tick();
            sampled[0] = dut->uart_tx;          // start bit
            for (int b = 1; b < 10; b++) {      // D0..D7, stop
                for (int i = 0; i < BAUD_DIV; i++) tick();
                sampled[b] = dut->uart_tx;
            }
            frame_ok = true;
            for (int b = 0; b < 10; b++) {
                if (sampled[b] != expected[b]) { frame_ok = false; break; }
            }
        }
    }

    char fbuf[192];
    snprintf(fbuf, sizeof(fbuf),
             "uart_tx 8N1 0x41: [start=%d D0=%d D1=%d D2=%d D3=%d D4=%d D5=%d D6=%d D7=%d stop=%d] "
             "expected [0,1,0,0,0,0,0,1,0,1]",
             sampled[0],sampled[1],sampled[2],sampled[3],sampled[4],
             sampled[5],sampled[6],sampled[7],sampled[8],sampled[9]);

    check(done_ok,     "DONE_C0 = 0x80 (Core 0 polled TX_READY and wrote TX_DATA, no hang)");
    check(start_found, "uart_tx start bit detected (line went low after TX_DATA write)");
    check(frame_ok,    fbuf);
    check(!trap_seen,  "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-8.1 — CORE_RECEIVES_UART_BYTE
//
// Core 0 polls STATUS[1] (RX_AVAIL) until a byte arrives, reads RX_DATA,
// stores to PDATA, then writes DONE_C0 = 0x81.  The testbench drives uart_rx
// with an 8N1 frame for 0xA5 ~20 cycles after reset.
//
// Core 0 program (12 words):
//   lui  x1, 0x10000
// poll:
//   lw   x2,  8(x1)      STATUS
//   andi x2, x2, 2       RX_AVAIL bit (bit 1)
//   beq  x2, x0, poll
//   lw   x3,  4(x1)      x3 = RX_DATA (offset 0x04)
//   lui  x4, 4            x4 = 0x4000
//   addi x4, x4, 0x200   x4 = PDATA = 0x4200
//   sw   x3,  0(x4)      PDATA = x3
//   addi x5, x0, 0x81
//   lui  x6, 4
//   sw   x5,  0(x6)      DONE_C0 = 0x81
//   jal  x0, 0
//
// New encodings:
//   beq  x2, x0, -8  →  0xFE010CE3  (B-type: imm[4:1]=1100; NOT 0xFE0108E3 which is -16)
//   andi x2, x2, 2   →  0x00217113
//   lw   x3,  4(x1)  →  0x0040A183
//   sw   x3,  0(x4)  →  0x00322023
//   addi x5, x0, 0x81→  0x08100293
//   lui  x6, 4        →  0x00004337
//   sw   x5,  0(x6)  →  0x00532023
// ---------------------------------------------------------------------------
static void tc8_1() {
    tc_begin("TC-8.1");
    printf("\n--- TC-8.1: CORE_RECEIVES_UART_BYTE ---\n");

    static const uint32_t prog0[] = {
        0x100000B7,  // lui  x1, 0x10000
        0x0080A103,  // lw   x2, 8(x1)       STATUS          ← poll target
        0x00217113,  // andi x2, x2, 2       RX_AVAIL bit
        0xFE010CE3,  // beq  x2, x0, -8      loop until received
        0x0040A183,  // lw   x3, 4(x1)       x3 = RX_DATA
        0x00004237,  // lui  x4, 4            x4 = 0x4000
        0x20020213,  // addi x4, x4, 0x200   x4 = PDATA = 0x4200
        0x00322023,  // sw   x3, 0(x4)        PDATA = x3
        0x08100293,  // addi x5, x0, 0x81
        0x00004337,  // lui  x6, 4
        0x00532023,  // sw   x5, 0(x6)       DONE_C0 = 0x81
        0x0000006F,  // jal  x0, 0
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 12);
    load_isram(1, spin,   1);
    load_isram(2, spin,   1);
    load_isram(3, spin,   1);

    dsram_wr(PDATA,   0);
    dsram_wr(DONE_C0, 0);
    dut->eval();
    do_reset();

    bool trap_seen = false;
    bool done_ok   = false;

    // Hold uart_rx high for at least BAUD_DIV cycles (one full bit-period) so the
    // 8x-oversampled receiver completes its idle confirmation (needs 4×(BAUD_DIV>>3)=216
    // cycles of continuous high) before we drive the start bit.  Also gives Core 0
    // enough time to reach the STATUS poll loop.
    for (int i = 0; i < BAUD_DIV; i++) tick();

    // Drive 8N1 frame for 0xA5 (LSb first: 1,0,1,0,0,1,0,1)
    // start=0, D0=1,D1=0,D2=1,D3=0,D4=0,D5=1,D6=0,D7=1, stop=1
    {
        const int frame[10] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 1 };
        for (int b = 0; b < 10; b++) {
            dut->uart_rx = frame[b];
            for (int i = 0; i < BAUD_DIV; i++) {
                tick();
                if (dut->trap) trap_seen = true;
            }
        }
        dut->uart_rx = 1;  // return to idle
    }

    // Continue until DONE_C0 or timeout
    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x81) { done_ok = true; break; }
    }

    check(done_ok,                        "DONE_C0 = 0x81 (Core 0 received byte and completed)");
    check(dsram_rd(PDATA) == 0x800000A5u, "PDATA = 0x800000A5 (RX_DATA valid bit set, data = 0xA5)");
    check(!trap_seen,                     "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// TC-8.2 — TWO_CORES_ACCESS_UART_SERIALIZED
//
// Core 0 and Core 1 each poll STATUS[0] once, write different bytes (0x11 and
// 0x22) to TX_DATA, then write their done sentinels.  The bus arbiter must
// serialize the two TX_DATA writes so both frames appear on uart_tx.
//
// Core 0 program (10 words): writes 0x11 → DONE_C0 = 0x82
// Core 1 program (11 words): writes 0x22 → DONE_C1 = 0x82
//   (Core 1 needs an extra addi to form DONE_C1 = 0x4004.)
//
// New encodings:
//   addi x3, x0, 0x11  →  0x01100193
//   addi x3, x0, 0x22  →  0x02200193
//   addi x4, x0, 0x82  →  0x08200213
//   addi x5, x5, 4     →  0x00428293   x5 = 0x4000 → 0x4004 = DONE_C1
// ---------------------------------------------------------------------------
static void tc8_2() {
    tc_begin("TC-8.2");
    printf("\n--- TC-8.2: TWO_CORES_ACCESS_UART_SERIALIZED ---\n");

    // Core 0: poll STATUS[0], write 0x11, write DONE_C0 = 0x82
    static const uint32_t prog0[] = {
        0x100000B7,  // lui  x1, 0x10000
        0x0080A103,  // lw   x2, 8(x1)       STATUS  ← poll
        0x00117113,  // andi x2, x2, 1
        0xFE010CE3,  // beq  x2, x0, -8
        0x01100193,  // addi x3, x0, 0x11
        0x0030A023,  // sw   x3, 0(x1)       TX_DATA = 0x11
        0x08200213,  // addi x4, x0, 0x82   sentinel
        0x000042B7,  // lui  x5, 4            x5 = 0x4000 = DONE_C0
        0x0042A023,  // sw   x4, 0(x5)       DONE_C0 = 0x82
        0x0000006F,  // jal  x0, 0
    };

    // Core 1: poll STATUS[0], write 0x22, write DONE_C1 = 0x82
    static const uint32_t prog1[] = {
        0x100000B7,  // lui  x1, 0x10000
        0x0080A103,  // lw   x2, 8(x1)       STATUS  ← poll
        0x00117113,  // andi x2, x2, 1
        0xFE010CE3,  // beq  x2, x0, -8
        0x02200193,  // addi x3, x0, 0x22
        0x0030A023,  // sw   x3, 0(x1)       TX_DATA = 0x22
        0x08200213,  // addi x4, x0, 0x82   sentinel
        0x000042B7,  // lui  x5, 4            x5 = 0x4000
        0x00428293,  // addi x5, x5, 4       x5 = 0x4004 = DONE_C1
        0x0042A023,  // sw   x4, 0(x5)       DONE_C1 = 0x82
        0x0000006F,  // jal  x0, 0
    };
    static const uint32_t spin[] = { 0x0000006F };

    load_isram(0, prog0, 10);
    load_isram(1, prog1, 11);
    load_isram(2, spin,   1);
    load_isram(3, spin,   1);

    dsram_wr(DONE_C0, 0);
    dsram_wr(DONE_C1, 0);
    dut->eval();
    do_reset();

    bool trap_seen   = false;
    bool done0_ok    = false;
    bool done1_ok    = false;
    int  frame_count = 0;
    int  frame_skip  = 0;
    bool prev_tx     = true;  // uart_tx idles high after reset

    // Run long enough for both sentinels + 2 full UART frames (each ~4340 cycles)
    int run_limit = TIMEOUT + BAUD_DIV * 25;
    for (int i = 0; i < run_limit; i++) {
        tick();
        if (dut->trap)                  trap_seen = true;
        if (dsram_rd(DONE_C0) == 0x82)  done0_ok  = true;
        if (dsram_rd(DONE_C1) == 0x82)  done1_ok  = true;

        // Count distinct frames: a falling edge while not already inside a frame
        bool cur_tx = (bool)(dut->uart_tx);
        if (frame_skip > 0) {
            frame_skip--;
        } else if (prev_tx && !cur_tx) {
            frame_count++;
            frame_skip = BAUD_DIV * 10 - 1;  // skip rest of this frame
        }
        prev_tx = cur_tx;

        if (done0_ok && done1_ok && frame_count >= 2) break;
    }

    check(done0_ok,         "DONE_C0 = 0x82 (Core 0 TX write completed)");
    check(done1_ok,         "DONE_C1 = 0x82 (Core 1 TX write completed; arbiter serialized without starvation)");
    check(frame_count >= 2, "uart_tx shows >= 2 distinct 8N1 frames (both cores' bytes transmitted in sequence)");
    check(!trap_seen,       "trap[3:0] = 0 throughout");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vmulti_core_top;
    vcd = new VerilatedVcdC;
    dut->trace(vcd, 99);
    vcd->open("peripheral_routing.vcd");

    tc7_0();
    tc7_1();
    tc7_2();
    tc7_3();
    tc7_4();

    tc8_0();
    tc8_1();
    tc8_2();

    printf("\n============================================\n");
    printf("  TOTAL  PASS: %d   FAIL: %d\n", pass_cnt, fail_cnt);
    printf("============================================\n");

    vcd->close();
    dut->final();
    delete vcd;
    delete dut;

    return fail_cnt ? 1 : 0;
}
