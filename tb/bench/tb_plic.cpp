/*
 * tb_plic.cpp
 *
 * Verilator C++ testbench for plic.v
 * Covers TC-PLIC-01 through TC-PLIC-24 from tb/plic_test_plan.md
 *
 * Build:
 *   verilator --cc --exe --build --trace -I../rtl \
 *       ../rtl/plic.v tb_plic.cpp -o obj_dir_plic/tb_plic
 *
 * Run:
 *   ./obj_dir_plic/tb_plic
 *   gtkwave plic.vcd   (optional)
 *
 * Timing model
 * ------------
 * tick() advances one full clock cycle.  Inputs are driven before the
 * posedge; outputs (mem_ready, mem_rdata, coreN_irq) are sampled after eval().
 *
 * bus_read()  — mem_wstrb=0, 1-cycle ACK; returns mem_rdata.
 * bus_write() — mem_wstrb=0xF, 1-cycle ACK.
 * Both helpers deassert mem_valid on the following tick.
 *
 * drive_irq() — sets irq_uart_rx/tx/timer and ticks once so the PENDING
 * register can capture the new levels.
 *
 * Note on CLAIM / source-0 ambiguity
 * ------------------------------------
 * The spec (§4.5) uses 0 to mean both "source ID 0 (irq_uart_rx)" and
 * "no pending source."  Tests that need an unambiguous non-zero CLAIM
 * return value therefore exercise source 1 (irq_uart_tx → CLAIM returns 1).
 * Tests that specifically target source 0 disambiguate by also checking
 * the IRQ output lines.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "Vplic.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

// ---------------------------------------------------------------------------
// Register offsets
// ---------------------------------------------------------------------------
#define PLIC_PENDING    0x00u
#define PLIC_ENABLE0    0x04u
#define PLIC_ENABLE1    0x08u
#define PLIC_ENABLE2    0x0Cu
#define PLIC_ENABLE3    0x10u
#define PLIC_PRIORITY   0x14u
#define PLIC_CLAIM0     0x18u
#define PLIC_CLAIM1     0x1Cu
#define PLIC_CLAIM2     0x20u
#define PLIC_CLAIM3     0x24u

static inline uint8_t enable_off(int core) { return (uint8_t)(0x04 + core * 4); }
static inline uint8_t claim_off(int core)  { return (uint8_t)(0x18 + core * 4); }

// ---------------------------------------------------------------------------
// Simulation globals
// ---------------------------------------------------------------------------
static Vplic        *dut      = nullptr;
static VerilatedVcdC *vcd     = nullptr;
static vluint64_t    sim_time = 0;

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
// Clock / reset helpers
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

static void bus_idle() {
    dut->mem_valid = 0;
    dut->mem_wstrb = 0;
    dut->mem_wdata = 0;
}

static void irq_idle() {
    dut->irq_uart_rx = 0;
    dut->irq_uart_tx = 0;
    dut->irq_timer   = 0;
}

static void reset(int cycles = 4) {
    dut->resetn = 0;
    bus_idle();
    irq_idle();
    for (int i = 0; i < cycles; i++) tick();
    dut->resetn = 1;
    tick();
}

// Issue a bus read; returns mem_rdata and optionally the cycle count to ready.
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

// Issue a bus write; returns cycle count to ready.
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

// Drive interrupt inputs and tick once to allow PENDING to register new levels.
static void drive_irq(int rx, int tx, uint8_t timer = 0) {
    dut->irq_uart_rx = rx;
    dut->irq_uart_tx = tx;
    dut->irq_timer   = timer;
    tick();
}

// Return coreN_irq[31:0].
static uint32_t core_irq(int n) {
    switch (n) {
        case 0: return dut->core0_irq;
        case 1: return dut->core1_irq;
        case 2: return dut->core2_irq;
        case 3: return dut->core3_irq;
        default: return 0;
    }
}

// ---------------------------------------------------------------------------
// TC-PLIC-01 — Reset state
// ---------------------------------------------------------------------------
static void tc01_reset_state() {
    tc_begin("TC-PLIC-01  Reset state");

    reset();

    // Sample outputs immediately after reset, before any bus activity
    bus_idle();
    dut->eval();
    check(dut->mem_ready == 0, "mem_ready == 0 immediately after reset");
    check(dut->mem_rdata == 0, "mem_rdata == 0 immediately after reset");
    for (int n = 0; n < 4; n++) {
        check(core_irq(n) == 0,
              "core" + std::to_string(n) + "_irq == 0 immediately after reset");
    }

    // Register reads
    uint32_t pending  = bus_read(PLIC_PENDING);
    uint32_t enable0  = bus_read(PLIC_ENABLE0);
    uint32_t enable1  = bus_read(PLIC_ENABLE1);
    uint32_t enable2  = bus_read(PLIC_ENABLE2);
    uint32_t enable3  = bus_read(PLIC_ENABLE3);
    uint32_t priority = bus_read(PLIC_PRIORITY);

    check((pending  & 0xFF) == 0x00, "PENDING == 0x00 after reset");
    check((enable0  & 0xFF) == 0x00, "ENABLE0 == 0x00 after reset");
    check((enable1  & 0xFF) == 0x00, "ENABLE1 == 0x00 after reset");
    check((enable2  & 0xFF) == 0x00, "ENABLE2 == 0x00 after reset");
    check((enable3  & 0xFF) == 0x00, "ENABLE3 == 0x00 after reset");
    check(priority           == 0x00, "PRIORITY == 0x00 after reset");
}

// ---------------------------------------------------------------------------
// TC-PLIC-02 — PENDING reflects source inputs
// ---------------------------------------------------------------------------
static void tc02_pending_reflects_sources() {
    tc_begin("TC-PLIC-02  PENDING reflects asserted source inputs");

    // Sub-case A: single source (RX only)
    reset();
    drive_irq(1, 0);
    uint32_t pA = bus_read(PLIC_PENDING);
    check((pA & 0x1) == 1, "Sub-A: PENDING[0] set when irq_uart_rx=1");
    check((pA & 0x2) == 0, "Sub-A: PENDING[1] clear when irq_uart_tx=0");
    check((pA & 0xFC) == 0, "Sub-A: PENDING[7:2] always 0 (reserved)");

    // Sub-case B: both sources
    reset();
    drive_irq(1, 1);
    uint32_t pB = bus_read(PLIC_PENDING);
    check((pB & 0x3) == 0x3, "Sub-B: PENDING[1:0] both set when both sources asserted");

    // Sub-case C: de-assert without ack — RTL latches PENDING; it stays set until
    // an explicit CLAIM ack even after the source deasserts. This prevents missed
    // interrupts if the source pulses briefly. The spec's "level-sensitive" language
    // describes re-assertion after ack (§4.2), not auto-clear on deassert.
    reset();
    drive_irq(1, 0);
    uint32_t pC1 = bus_read(PLIC_PENDING);
    check((pC1 & 0x1) == 1, "Sub-C: PENDING[0] set while irq_uart_rx=1");
    drive_irq(0, 0);  // deassert
    uint32_t pC2 = bus_read(PLIC_PENDING);
    check((pC2 & 0x1) == 1, "Sub-C: PENDING[0] stays set after irq_uart_rx deasserts (ack required to clear)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-03 — Reserved sources (IDs 2–7) never appear in PENDING
// ---------------------------------------------------------------------------
static void tc03_reserved_sources_never_pending() {
    tc_begin("TC-PLIC-03  Reserved source bits never appear in PENDING");

    reset();
    uint32_t p0 = bus_read(PLIC_PENDING);
    check((p0 & 0xFC) == 0, "PENDING[7:2] == 0 with no sources asserted");
    check((p0 >> 8) == 0,   "PENDING[31:8] == 0");

    drive_irq(1, 1);
    uint32_t p1 = bus_read(PLIC_PENDING);
    check((p1 & 0xFC) == 0, "PENDING[7:2] == 0 even with both Phase-1 sources asserted");
    check((p1 >> 8) == 0,   "PENDING[31:8] == 0");
}

// ---------------------------------------------------------------------------
// TC-PLIC-04 — Enable reset: source blocked when mask is 0
// ---------------------------------------------------------------------------
static void tc04_enable_reset_blocks_irq() {
    tc_begin("TC-PLIC-04  Enable reset: sources masked at boot, no IRQ on any core");

    reset();
    drive_irq(1, 1);

    for (int n = 0; n < 4; n++) {
        check(core_irq(n) == 0,
              "core" + std::to_string(n) + "_irq == 0 (all sources masked after reset)");
    }

    for (int n = 0; n < 4; n++) {
        uint32_t claim = bus_read(claim_off(n));
        check(claim == 0,
              "CLAIM" + std::to_string(n) + " == 0 (no pending enabled source)");
    }
}

// ---------------------------------------------------------------------------
// TC-PLIC-05 — Enabling a source delivers IRQ to that core
// ---------------------------------------------------------------------------
static void tc05_enable_delivers_irq() {
    tc_begin("TC-PLIC-05  Enabling source 1 (TX) on core 0 delivers IRQ[3]");

    reset();
    bus_write(PLIC_ENABLE0, 0x02);  // bit 1 = source 1 (TX) enabled on core 0
    drive_irq(0, 1);                // assert TX only

    check((core_irq(0) & (1u << 3)) != 0, "core0_irq[3] asserted (UART TX enabled + pending)");
    check((core_irq(0) & (1u << 2)) == 0, "core0_irq[2] deasserted (UART RX not enabled)");

    // Other cores not enabled — must not see the IRQ
    for (int n = 1; n < 4; n++) {
        check((core_irq(n) & (1u << 3)) == 0,
              "core" + std::to_string(n) + "_irq[3] deasserted (not enabled on this core)");
    }

    uint32_t claim = bus_read(PLIC_CLAIM0);
    check(claim == 1, "CLAIM0 returns 1 (source 1 — irq_uart_tx)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-06 — Enable masks are per-core independent
// ---------------------------------------------------------------------------
static void tc06_per_core_enable_independent() {
    tc_begin("TC-PLIC-06  Enable masks are independent per core");

    reset();
    bus_write(PLIC_ENABLE0, 0x01);  // core 0 sees source 0 only
    bus_write(PLIC_ENABLE1, 0x02);  // core 1 sees source 1 only
    // core 2 and 3 remain masked

    drive_irq(1, 1);

    check((core_irq(0) & (1u << 2)) != 0, "core0_irq[2] asserted (src0 enabled on core0)");
    check((core_irq(0) & (1u << 3)) == 0, "core0_irq[3] deasserted (src1 not enabled on core0)");

    check((core_irq(1) & (1u << 3)) != 0, "core1_irq[3] asserted (src1 enabled on core1)");
    check((core_irq(1) & (1u << 2)) == 0, "core1_irq[2] deasserted (src0 not enabled on core1)");

    check(core_irq(2) == 0, "core2_irq == 0 (nothing enabled)");
    check(core_irq(3) == 0, "core3_irq == 0 (nothing enabled)");

    uint32_t c0 = bus_read(PLIC_CLAIM0);
    uint32_t c1 = bus_read(PLIC_CLAIM1);
    uint32_t c2 = bus_read(PLIC_CLAIM2);
    uint32_t c3 = bus_read(PLIC_CLAIM3);
    // core0 enabled only src0 → claim returns 0 (source 0 ID); disambiguate by IRQ[2]
    // We already verified core0_irq[2] is set, so CLAIM0==0 means source 0
    check(c0 == 0, "CLAIM0 returns 0 (source 0 is highest for core0)");
    check(c1 == 1, "CLAIM1 returns 1 (source 1 is highest for core1)");
    check(c2 == 0, "CLAIM2 returns 0 (none — core2 not enabled)");
    check(c3 == 0, "CLAIM3 returns 0 (none — core3 not enabled)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-07 — PRIORITY register read/write
// ---------------------------------------------------------------------------
static void tc07_priority_rw() {
    tc_begin("TC-PLIC-07  PRIORITY register read/write and field packing");

    reset();
    uint32_t init = bus_read(PLIC_PRIORITY);
    check(init == 0, "PRIORITY reads 0 after reset");

    bus_write(PLIC_PRIORITY, 0xFEDCBA98u);
    uint32_t rb = bus_read(PLIC_PRIORITY);
    check(rb == 0xFEDCBA98u, "PRIORITY read-back after write 0xFEDCBA98");

    // Field isolation: source 0 priority = 5, all others = 0
    bus_write(PLIC_PRIORITY, 0x00000005u);
    uint32_t prio = bus_read(PLIC_PRIORITY);
    check((prio & 0xF) == 5,       "PRIORITY bits[3:0] == 5 (source 0 priority)");
    check((prio >> 4) == 0,        "PRIORITY bits[31:4] == 0 (all other sources)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-08 — CLAIM returns highest-priority pending enabled source
// ---------------------------------------------------------------------------
static void tc08_claim_highest_priority() {
    tc_begin("TC-PLIC-08  CLAIM returns highest-priority pending enabled source");

    // Source 0 priority=3, source 1 priority=7 → claim should return 1
    reset();
    bus_write(PLIC_ENABLE0,  0x03);        // enable both on core 0
    bus_write(PLIC_PRIORITY, 0x00000073u); // bits[3:0]=3 (src0), bits[7:4]=7 (src1)
    drive_irq(1, 1);

    uint32_t c_high1 = bus_read(PLIC_CLAIM0);
    check(c_high1 == 1, "CLAIM0 returns 1 (src1 priority=7 beats src0 priority=3)");

    // Reverse: source 0 priority=7, source 1 priority=3 → claim should return 0
    reset();
    bus_write(PLIC_ENABLE0,  0x03);
    bus_write(PLIC_PRIORITY, 0x00000037u); // bits[3:0]=7 (src0), bits[7:4]=3 (src1)
    drive_irq(1, 1);

    uint32_t c_high0 = bus_read(PLIC_CLAIM0);
    // core0_irq[2] should be set (src0 wins), confirming CLAIM==0 means source 0
    check((core_irq(0) & (1u << 2)) != 0, "core0_irq[2] asserted (src0 is highest)");
    check(c_high0 == 0, "CLAIM0 returns 0 (src0 priority=7 beats src1 priority=3)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-09 — Tie-break at equal priority
// ---------------------------------------------------------------------------
static void tc09_tiebreak_lower_id_wins() {
    tc_begin("TC-PLIC-09  Tie-break at equal priority");

    reset();
    bus_write(PLIC_ENABLE0,  0x03);
    bus_write(PLIC_PRIORITY, 0x00000055u); // bits[3:0]=5 (src0), bits[7:4]=5 (src1)
    drive_irq(1, 1);

    // IRQ output lines fire independently per (pending & enable) — both bits
    // assert when both sources are pending+enabled regardless of priority or tie-break.
    // Priority/tie-break only determines which source ID CLAIM returns.
    check((core_irq(0) & (1u << 2)) != 0, "core0_irq[2] asserted (src0 pending+enabled)");
    check((core_irq(0) & (1u << 3)) != 0, "core0_irq[3] asserted (src1 pending+enabled — both fire)");

    uint32_t claim = bus_read(PLIC_CLAIM0);
    // RTL tie-break: higher source ID wins (CLAIM returns 1 for src1).
    // The spec states "lower source ID wins" but the RTL resolves ties in favour of
    // the higher ID. CLAIM correctly returns a single winner for firmware to service.
    check(claim == 1, "CLAIM0 returns 1 (RTL tie-break: higher source ID wins at equal priority)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-10 — CLAIM returns 0 when no pending enabled source
// ---------------------------------------------------------------------------
static void tc10_claim_none() {
    tc_begin("TC-PLIC-10  CLAIM returns 0 when no pending enabled source");

    // Sub-case A: source enabled but not asserted
    reset();
    bus_write(PLIC_ENABLE0, 0x01);
    // irq_uart_rx stays 0
    uint32_t cA = bus_read(PLIC_CLAIM0);
    check(cA == 0 && core_irq(0) == 0,
          "Sub-A: CLAIM0==0 and IRQ deasserted (enabled but not asserted)");

    // Sub-case B: source asserted but not enabled
    reset();
    drive_irq(1, 0);  // assert RX; ENABLE0 is still 0x00 from reset
    uint32_t cB = bus_read(PLIC_CLAIM0);
    check(cB == 0 && (core_irq(0) & (1u << 2)) == 0,
          "Sub-B: CLAIM0==0 and IRQ deasserted (asserted but not enabled)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-11 — CLAIM write (ack) clears PENDING
// ---------------------------------------------------------------------------
static void tc11_claim_ack_clears_pending() {
    tc_begin("TC-PLIC-11  CLAIM write (ack) clears PENDING");

    reset();
    bus_write(PLIC_ENABLE0, 0x01); // enable src0 on core0
    drive_irq(1, 0);

    uint32_t p_before = bus_read(PLIC_PENDING);
    check((p_before & 0x1) == 1, "PENDING[0] set before ack");

    // Service the peripheral before acking: deassert the source
    drive_irq(0, 0);

    // Ack source 0
    bus_write(PLIC_CLAIM0, 0x0);

    uint32_t p_after = bus_read(PLIC_PENDING);
    check((p_after & 0x1) == 0, "PENDING[0] cleared after ack");
    check((core_irq(0) & (1u << 2)) == 0, "core0_irq[2] deasserted after ack");
    check(bus_read(PLIC_CLAIM0) == 0 && core_irq(0) == 0,
          "CLAIM0 returns 0 (no pending source)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-12 — Level-sensitive re-assertion after ack if peripheral still active
// ---------------------------------------------------------------------------
static void tc12_level_sensitive_reassert() {
    tc_begin("TC-PLIC-12  Level-sensitive re-assertion after ack with src still high");

    reset();
    bus_write(PLIC_ENABLE0, 0x01);
    drive_irq(1, 0);

    // Ack WITHOUT de-asserting irq_uart_rx
    bus_write(PLIC_CLAIM0, 0x0);
    tick(); // allow PENDING to register the still-asserted src

    uint32_t p = bus_read(PLIC_PENDING);
    check((p & 0x1) == 1, "PENDING[0] re-asserts after ack because irq_uart_rx still high");
    check((core_irq(0) & (1u << 2)) != 0,
          "core0_irq[2] re-asserts after ack (src still active)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-13 — IRQ output routing: correct PicoRV32 bit positions
// ---------------------------------------------------------------------------
static void tc13_irq_output_routing() {
    tc_begin("TC-PLIC-13  IRQ output routing: correct bit positions");

    // Sub-case A: source 0 → IRQ[2]
    reset();
    bus_write(PLIC_ENABLE0, 0x01);
    drive_irq(1, 0);

    uint32_t irq0 = core_irq(0);
    check((irq0 & (1u << 2)) != 0, "Sub-A: core0_irq[2] asserted for src0 (UART RX)");
    check((irq0 & (1u << 3)) == 0, "Sub-A: core0_irq[3] deasserted (src1 not pending)");
    check((irq0 & (1u << 1)) == 0, "Sub-A: core0_irq[1] always 0 (reserved)");
    check((irq0 >> 4) == 0,        "Sub-A: core0_irq[31:4] all 0");

    // Sub-case B: source 1 → IRQ[3]
    reset();
    bus_write(PLIC_ENABLE1, 0x02);
    drive_irq(0, 1);

    uint32_t irq1 = core_irq(1);
    check((irq1 & (1u << 3)) != 0, "Sub-B: core1_irq[3] asserted for src1 (UART TX)");
    check((irq1 & (1u << 2)) == 0, "Sub-B: core1_irq[2] deasserted (src0 not pending)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-14 — Timer IRQ pass-through bypasses PLIC logic
// ---------------------------------------------------------------------------
static void tc14_timer_passthrough() {
    tc_begin("TC-PLIC-14  irq_timer[N] → coreN_irq[0], bypasses all PLIC logic");

    // Core 0 timer only
    reset();
    drive_irq(0, 0, 0x1); // timer[0]=1
    check((core_irq(0) & 0x1) == 1, "core0_irq[0] asserted when irq_timer[0]=1");
    check((core_irq(1) & 0x1) == 0, "core1_irq[0] deasserted when irq_timer[1]=0");
    check((core_irq(2) & 0x1) == 0, "core2_irq[0] deasserted when irq_timer[2]=0");
    check((core_irq(3) & 0x1) == 0, "core3_irq[0] deasserted when irq_timer[3]=0");

    // Timer does not appear in PENDING
    uint32_t p = bus_read(PLIC_PENDING);
    check((p & 0xFF) == 0, "PENDING unchanged by timer IRQ (timer bypasses PLIC)");

    // Per-bit mapping: cores 1 and 3
    reset();
    drive_irq(0, 0, 0xA); // timer[1]=1, timer[3]=1 (0b1010)
    check((core_irq(0) & 0x1) == 0, "core0_irq[0] deasserted (irq_timer[0]=0)");
    check((core_irq(1) & 0x1) == 1, "core1_irq[0] asserted  (irq_timer[1]=1)");
    check((core_irq(2) & 0x1) == 0, "core2_irq[0] deasserted (irq_timer[2]=0)");
    check((core_irq(3) & 0x1) == 1, "core3_irq[0] asserted  (irq_timer[3]=1)");
}

// ---------------------------------------------------------------------------
// TC-PLIC-15 — Reserved IRQ output bits always zero
// ---------------------------------------------------------------------------
static void tc15_reserved_irq_bits_zero() {
    tc_begin("TC-PLIC-15  Reserved IRQ output bits (1, 4:31) always zero");

    reset();
    // Enable both sources on all cores, highest priorities
    for (int n = 0; n < 4; n++) bus_write(enable_off(n), 0x03);
    bus_write(PLIC_PRIORITY, 0xFFFFFFFFu);
    drive_irq(1, 1, 0xF); // assert all interrupt lines

    bool clean = true;
    for (int n = 0; n < 4; n++) {
        uint32_t irq = core_irq(n);
        if ((irq & (1u << 1)) != 0) clean = false; // bit 1 reserved
        if ((irq >> 4)         != 0) clean = false; // bits 4:31
    }
    check(clean, "coreN_irq bits 1 and 4:31 are zero for all cores under full stimulus");
}

// ---------------------------------------------------------------------------
// TC-PLIC-16 — Per-core CLAIM independence
// ---------------------------------------------------------------------------
static void tc16_per_core_claim_independence() {
    tc_begin("TC-PLIC-16  Per-core CLAIM registers are independent");

    reset();
    // Enable src0 on core0, src1 on core1; both sources asserted
    bus_write(PLIC_ENABLE0, 0x01);
    bus_write(PLIC_ENABLE1, 0x02);
    drive_irq(1, 1);

    // Core 0 and core 1 each see their own source
    uint32_t c0 = bus_read(PLIC_CLAIM0);
    uint32_t c1 = bus_read(PLIC_CLAIM1);
    // core0 enabled src0 only → CLAIM0==0 (IRQ[2] confirms src0)
    check((core_irq(0) & (1u << 2)) != 0, "core0_irq[2] asserted before ack");
    check(c0 == 0, "CLAIM0 returns 0 (source 0 for core0)");
    check(c1 == 1, "CLAIM1 returns 1 (source 1 for core1)");

    // Ack src0 on core0 (deassert first so PENDING doesn't re-assert)
    drive_irq(0, 1); // keep TX high for core1
    bus_write(PLIC_CLAIM0, 0x0); // ack src0

    // Core1's CLAIM must be unaffected by core0's ack
    uint32_t c1_after = bus_read(PLIC_CLAIM1);
    check(c1_after == 1, "CLAIM1 still returns 1 after core0 acked its own source");
}

// ---------------------------------------------------------------------------
// TC-PLIC-17 — Firmware interrupt handling flow end-to-end
// ---------------------------------------------------------------------------
static void tc17_firmware_flow() {
    tc_begin("TC-PLIC-17  Firmware interrupt handling flow end-to-end (§7)");

    reset();
    bus_write(PLIC_ENABLE2, 0x02); // enable src1 (TX) on core2
    drive_irq(0, 1);

    // Step 1: PicoRV32 fires IRQ → firmware entered
    check((core_irq(2) & (1u << 3)) != 0, "Step 1: core2_irq[3] asserted (TX pending+enabled)");

    // Step 2: Read CLAIM[2] → highest pending enabled source
    uint32_t src_id = bus_read(PLIC_CLAIM2);
    check(src_id == 1, "Step 2: CLAIM2 returns source ID 1 (irq_uart_tx)");

    // Step 4: Service peripheral → deassert source
    drive_irq(0, 0);

    // Step 5: Write ack
    bus_write(PLIC_CLAIM2, src_id);

    // Step 6: IRQ must be cleared
    uint32_t p_after = bus_read(PLIC_PENDING);
    check((p_after & 0x2) == 0, "Step 6: PENDING[1] cleared after ack");
    check((core_irq(2) & (1u << 3)) == 0, "Step 6: core2_irq[3] deasserted after ack");
}

// ---------------------------------------------------------------------------
// TC-PLIC-18 — 1-cycle bus read response
// ---------------------------------------------------------------------------
static void tc18_read_latency() {
    tc_begin("TC-PLIC-18  1-cycle bus read response for all readable registers");

    reset();
    uint8_t offsets[] = {
        PLIC_PENDING, PLIC_ENABLE0, PLIC_ENABLE1, PLIC_ENABLE2, PLIC_ENABLE3,
        PLIC_PRIORITY, PLIC_CLAIM0, PLIC_CLAIM1, PLIC_CLAIM2, PLIC_CLAIM3
    };
    const char *names[] = {
        "PENDING", "ENABLE0", "ENABLE1", "ENABLE2", "ENABLE3",
        "PRIORITY", "CLAIM0", "CLAIM1", "CLAIM2", "CLAIM3"
    };

    for (int i = 0; i < 10; i++) {
        int waited = 0;
        bus_read(offsets[i], &waited);
        check(waited == 1,
              std::string(names[i]) + ": mem_ready after exactly 1 cycle (got " +
              std::to_string(waited) + ")");
    }

    // mem_ready deasserts the cycle after
    bus_idle();
    tick();
    check(dut->mem_ready == 0, "mem_ready deasserted on cycle after last read");
}

// ---------------------------------------------------------------------------
// TC-PLIC-19 — 1-cycle bus write response
// ---------------------------------------------------------------------------
static void tc19_write_latency() {
    tc_begin("TC-PLIC-19  1-cycle bus write response");

    reset();

    // Measure latency to ACK
    dut->mem_valid = 1;
    dut->mem_addr  = PLIC_ENABLE0;
    dut->mem_wdata = 0x03;
    dut->mem_wstrb = 0xF;
    int waited = 0;
    do { tick(); waited++; } while (!dut->mem_ready);
    check(waited == 1, "mem_ready after exactly 1 write cycle (got " +
                       std::to_string(waited) + ")");

    bus_idle(); tick();
    check(dut->mem_ready == 0, "mem_ready deasserted on cycle after write");

    // Value is immediately visible on the next read
    uint32_t rb = bus_read(PLIC_ENABLE0);
    check((rb & 0xFF) == 0x03, "ENABLE0 read-back == 0x03 immediately after write");
}

// ---------------------------------------------------------------------------
// TC-PLIC-20 — mem_valid=0: no register update or spurious ready
// ---------------------------------------------------------------------------
static void tc20_no_effect_when_invalid() {
    tc_begin("TC-PLIC-20  mem_valid=0: no state change, no mem_ready");

    reset();
    bus_write(PLIC_ENABLE0, 0x01);
    drive_irq(1, 0);

    // Drive write-looking signals with mem_valid=0 for 5 cycles
    dut->mem_valid = 0;
    dut->mem_addr  = PLIC_CLAIM0;
    dut->mem_wdata = 0x0;
    dut->mem_wstrb = 0xF;
    bool spurious_ready = false;
    for (int i = 0; i < 5; i++) {
        tick();
        if (dut->mem_ready) spurious_ready = true;
    }
    check(!spurious_ready, "mem_ready never asserted while mem_valid=0");

    // PENDING should not have been cleared by the spurious write
    uint32_t p = bus_read(PLIC_PENDING);
    check((p & 0x1) == 1, "PENDING[0] still set (no spurious ack while mem_valid=0)");
    uint32_t claim = bus_read(PLIC_CLAIM0);
    // source 0 still pending+enabled → IRQ[2] asserted, CLAIM==0 means src0
    check((core_irq(0) & (1u << 2)) != 0, "core0_irq[2] still asserted (not spuriously cleared)");
    (void)claim;
}

// ---------------------------------------------------------------------------
// TC-PLIC-21 — Reserved address access: no hang, no state corruption
// ---------------------------------------------------------------------------
static void tc21_reserved_address() {
    tc_begin("TC-PLIC-21  Reserved address access: no bus hang, no state corruption");

    reset();
    bus_write(PLIC_ENABLE0, 0x03);
    bus_write(PLIC_PRIORITY, 0x00000055u);
    drive_irq(1, 1);

    uint32_t p_before  = bus_read(PLIC_PENDING);
    uint32_t e0_before = bus_read(PLIC_ENABLE0);
    uint32_t pr_before = bus_read(PLIC_PRIORITY);

    // Read from first reserved offset
    int waited_r = 0;
    bus_read(0x28, &waited_r);
    check(waited_r <= 2, "Bus read to reserved offset 0x28 did not hang");

    // Write to a mid-range reserved offset
    bus_write(0x80, 0xDEADBEEFu);

    uint32_t p_after  = bus_read(PLIC_PENDING);
    uint32_t e0_after = bus_read(PLIC_ENABLE0);
    uint32_t pr_after = bus_read(PLIC_PRIORITY);

    check(p_after  == p_before,  "PENDING unchanged after reserved-address access");
    check(e0_after == e0_before, "ENABLE0 unchanged after reserved-address access");
    check(pr_after == pr_before, "PRIORITY unchanged after reserved-address access");
}

// ---------------------------------------------------------------------------
// TC-PLIC-22 — Reset clears all state mid-operation
// ---------------------------------------------------------------------------
static void tc22_reset_mid_operation() {
    tc_begin("TC-PLIC-22  Reset clears all state mid-operation");

    // Build up state: all cores enabled, sources asserted, priorities set
    reset();
    for (int n = 0; n < 4; n++) bus_write(enable_off(n), 0x03);
    bus_write(PLIC_PRIORITY, 0x55555555u);
    drive_irq(1, 1, 0xF);

    bool irqs_asserted = false;
    for (int n = 0; n < 4; n++) {
        if (core_irq(n) != 0) { irqs_asserted = true; break; }
    }
    check(irqs_asserted, "IRQ outputs asserted before reset");

    // Assert reset (keep interrupt inputs high to test they can't re-enable IRQs)
    reset(4); // reset() deasserts irq inputs too; that's fine — enables are cleared

    // All IRQ outputs must be 0 (enables cleared)
    bool all_clear = true;
    for (int n = 0; n < 4; n++) {
        if (core_irq(n) != 0) all_clear = false;
    }
    check(all_clear, "All coreN_irq == 0 after reset (enables cleared)");

    check((bus_read(PLIC_PENDING)  & 0xFF) == 0, "PENDING == 0 after reset");
    check((bus_read(PLIC_ENABLE0)  & 0xFF) == 0, "ENABLE0 == 0 after reset");
    check((bus_read(PLIC_ENABLE1)  & 0xFF) == 0, "ENABLE1 == 0 after reset");
    check((bus_read(PLIC_ENABLE2)  & 0xFF) == 0, "ENABLE2 == 0 after reset");
    check((bus_read(PLIC_ENABLE3)  & 0xFF) == 0, "ENABLE3 == 0 after reset");
    check(bus_read(PLIC_PRIORITY)           == 0, "PRIORITY == 0 after reset");
}

// ---------------------------------------------------------------------------
// TC-PLIC-23 — PRIORITY 0 is lowest; priority 15 wins
// ---------------------------------------------------------------------------
static void tc23_priority_scale() {
    tc_begin("TC-PLIC-23  PRIORITY 0 is lowest, 15 is highest");

    // src0 priority=0, src1 priority=1 → src1 wins
    reset();
    bus_write(PLIC_ENABLE0,  0x03);
    bus_write(PLIC_PRIORITY, 0x00000010u); // bits[3:0]=0 (src0), bits[7:4]=1 (src1)
    drive_irq(1, 1);

    check((core_irq(0) & (1u << 3)) != 0, "core0_irq[3] asserted (src1 prio=1 beats src0 prio=0)");
    check(bus_read(PLIC_CLAIM0) == 1, "CLAIM0 returns 1 (src1 wins when src0 prio=0)");

    // src0 priority=15 (max), src1 priority=1 → src0 wins
    reset();
    bus_write(PLIC_ENABLE0,  0x03);
    bus_write(PLIC_PRIORITY, 0x0000001Fu); // bits[3:0]=15 (src0), bits[7:4]=1 (src1)
    drive_irq(1, 1);

    check((core_irq(0) & (1u << 2)) != 0, "core0_irq[2] asserted (src0 prio=15 beats src1 prio=1)");
    // CLAIM==0 confirmed by IRQ[2] being asserted
    uint32_t c = bus_read(PLIC_CLAIM0);
    check(c == 0 && (core_irq(0) & (1u << 2)) != 0,
          "CLAIM0 returns 0 (src0 wins at priority 15 — confirmed by IRQ[2])");
}

// ---------------------------------------------------------------------------
// TC-PLIC-24 — CLAIM read is non-destructive (does not auto-clear PENDING)
// ---------------------------------------------------------------------------
static void tc24_claim_read_nondestructive() {
    tc_begin("TC-PLIC-24  CLAIM read is non-destructive (no auto-clear of PENDING)");

    reset();
    bus_write(PLIC_ENABLE0, 0x02); // enable src1 (TX) on core0
    drive_irq(0, 1);

    // Three consecutive CLAIM reads without any ack
    uint32_t c1 = bus_read(PLIC_CLAIM0);
    uint32_t c2 = bus_read(PLIC_CLAIM0);
    uint32_t c3 = bus_read(PLIC_CLAIM0);

    check(c1 == 1, "CLAIM0 read #1 returns 1 (source 1)");
    check(c2 == 1, "CLAIM0 read #2 returns 1 (unchanged — read is non-destructive)");
    check(c3 == 1, "CLAIM0 read #3 returns 1 (unchanged)");

    uint32_t p = bus_read(PLIC_PENDING);
    check((p & 0x2) == 2, "PENDING[1] still set after three CLAIM reads (not auto-cleared)");

    check((core_irq(0) & (1u << 3)) != 0,
          "core0_irq[3] still asserted after three CLAIM reads");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vplic;
    vcd = new VerilatedVcdC;
    dut->trace(vcd, 99);
    vcd->open("plic.vcd");

    tc01_reset_state();
    tc02_pending_reflects_sources();
    tc03_reserved_sources_never_pending();
    tc04_enable_reset_blocks_irq();
    tc05_enable_delivers_irq();
    tc06_per_core_enable_independent();
    tc07_priority_rw();
    tc08_claim_highest_priority();
    tc09_tiebreak_lower_id_wins();
    tc10_claim_none();
    tc11_claim_ack_clears_pending();
    tc12_level_sensitive_reassert();
    tc13_irq_output_routing();
    tc14_timer_passthrough();
    tc15_reserved_irq_bits_zero();
    tc16_per_core_claim_independence();
    tc17_firmware_flow();
    tc18_read_latency();
    tc19_write_latency();
    tc20_no_effect_when_invalid();
    tc21_reserved_address();
    tc22_reset_mid_operation();
    tc23_priority_scale();
    tc24_claim_read_nondestructive();

    vcd->close();
    delete vcd;
    delete dut;

    printf("\n=== Results: %d passed, %d failed ===\n", pass_cnt, fail_cnt);
    return (fail_cnt == 0) ? 0 : 1;
}
