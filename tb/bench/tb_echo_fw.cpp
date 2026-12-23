/*
 * tb_echo_fw.cpp — Interrupt-driven UART RX firmware testbench
 *
 * TC-9.4  UART_RX_IRQ_ECHO
 *
 * Loads uart_echo.bin into all 4 ISRAMs and releases reset. Core 0 arms the
 * UART RX interrupt and prints '>'. The testbench then drives 8N1 frames
 * (115200 baud, 50 MHz clock) into uart_rx; the firmware's IRQ[2] handler
 * buffers each byte and the main loop echoes it back on uart_tx.
 *
 * Since the main loop only transmits what the handler buffered, a correct
 * echo proves the whole path: UART RX -> PLIC -> IRQ[2] -> _irq_entry ->
 * irq_handler -> UART RX hook -> retirq.
 *
 * Usage:
 *   ./echo_fw_sim <firmware.bin>
 *
 * Build parameters (must match Makefile -G overrides):
 *   ISRAM_AWIDTH = 10  ->  4 KB per-core ISRAM
 *   DSRAM_AWIDTH = 14  ->  64 KB shared DSRAM
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Vmulti_core_top.h"
#include "Vmulti_core_top___024root.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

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

static constexpr int ISRAM_DEPTH = 1024;
static constexpr int BAUD_DIV    = 434;      // 50 MHz / 115200
static constexpr int BIT_TIME    = BAUD_DIV;

// ---------------------------------------------------------------------------
// UART 8N1 soft-decoder for uart_tx (runs once per positive clock edge)
// ---------------------------------------------------------------------------
static std::string uart_captured;
static bool     uart_prev_tx  = true;
static bool     uart_in_frame = false;
static int      uart_bit_cnt;
static int      uart_tick_cnt;
static uint8_t  uart_shift;

static void uart_decode() {
    bool tx = (bool)dut->uart_tx;
    if (!uart_in_frame) {
        if (uart_prev_tx && !tx) {
            uart_in_frame = true;
            uart_bit_cnt  = 0;
            uart_shift    = 0;
            uart_tick_cnt = BAUD_DIV + BAUD_DIV / 2;
        }
    } else if (--uart_tick_cnt == 0) {
        if (uart_bit_cnt < 8) {
            uart_shift |= (tx ? 1u : 0u) << uart_bit_cnt;
            uart_bit_cnt++;
            uart_tick_cnt = BAUD_DIV;
        } else {
            if (tx) uart_captured += (char)uart_shift;
            uart_in_frame = false;
        }
    }
    uart_prev_tx = tx;
}

static void tick() {
    dut->clk = 0; dut->eval();
    if (vcd) vcd->dump(sim_time * 10);
    dut->clk = 1; dut->eval();
    if (vcd) vcd->dump(sim_time * 10 + 5);
    uart_decode();
    sim_time++;
}

// ---------------------------------------------------------------------------
// uart_rx driver: one 8N1 frame (start, 8 data bits LSB first, stop)
// ---------------------------------------------------------------------------
static bool trap_seen = false;

static void rx_hold(int level) {
    dut->uart_rx = level;
    for (int i = 0; i < BIT_TIME; i++) {
        tick();
        if (dut->trap) trap_seen = true;
    }
}

static void uart_send_byte(uint8_t b) {
    rx_hold(0);
    for (int i = 0; i < 8; i++) rx_hold((b >> i) & 1);
    rx_hold(1);
}

// Run until 'n' bytes have been captured or 'limit' cycles pass.
static bool run_until_bytes(size_t n, int limit) {
    for (int i = 0; i < limit; i++) {
        tick();
        if (dut->trap) trap_seen = true;
        if (uart_captured.size() >= n) return true;
    }
    return false;
}

static void run_cycles(int n) {
    for (int i = 0; i < n; i++) {
        tick();
        if (dut->trap) trap_seen = true;
    }
}

static void load_isram_bin(const std::vector<uint32_t> &fw) {
    int n = (int)fw.size();
    if (n > ISRAM_DEPTH) {
        fprintf(stderr, "ERROR: firmware (%d words) exceeds ISRAM (%d words)\n",
                n, ISRAM_DEPTH);
        exit(1);
    }
    auto fill = [&](auto &m) {
        for (int i = 0; i < ISRAM_DEPTH; i++) m[i] = 0x0000006Fu;   // jal x0,0
        for (int i = 0; i < n; i++)           m[i] = fw[i];
    };
    fill(dut->rootp->multi_core_top__DOT__isram0__DOT__mem);
    fill(dut->rootp->multi_core_top__DOT__isram1__DOT__mem);
    fill(dut->rootp->multi_core_top__DOT__isram2__DOT__mem);
    fill(dut->rootp->multi_core_top__DOT__isram3__DOT__mem);
}

static void do_reset(int cycles = 4) {
    dut->resetn  = 0;
    dut->uart_rx = 1;
    for (int i = 0; i < cycles; i++) tick();
    dut->resetn = 1;
}

// ---------------------------------------------------------------------------
// TC-9.4: UART_RX_IRQ_ECHO
// ---------------------------------------------------------------------------
static void tc9_1(const std::vector<uint32_t> &fw) {
    tc_begin("TC-9.4");
    printf("\n--- TC-9.4: UART_RX_IRQ_ECHO ---\n");
    printf("  Firmware: %zu words (%zu bytes)\n", fw.size(), fw.size() * 4);

    load_isram_bin(fw);
    uart_captured.clear();
    uart_in_frame = false;
    uart_prev_tx  = true;

    do_reset();

    // Firmware prints '>' once the RX interrupt is armed.
    bool armed = run_until_bytes(1, 200000);
    check(armed && uart_captured.size() >= 1 && uart_captured[0] == '>',
          "firmware armed interrupt and printed '>' prompt");

    // Nothing should be sent without input (no spurious interrupt output).
    run_cycles(20000);
    check(uart_captured.size() == 1, "no output before any byte is received");

    // --- single byte ---
    uart_send_byte('A');
    bool got = run_until_bytes(2, 60000);
    check(got && uart_captured.size() >= 2 && uart_captured[1] == 'A',
          "single byte 'A' received via IRQ and echoed");

    // --- back-to-back burst: exercises FIFO drain + ring buffer ---
    const char *burst = "RISC-V!?";
    size_t before = uart_captured.size();
    for (const char *p = burst; *p; p++) uart_send_byte((uint8_t)*p);
    bool got_burst = run_until_bytes(before + strlen(burst), 200000);
    check(got_burst, "burst echoed within timeout");
    check(uart_captured.substr(before, strlen(burst)) == burst,
          "burst of 8 bytes echoed in order, none lost or duplicated");

    // Settle: let any late/spurious entry play out, then check nothing extra.
    run_cycles(30000);
    size_t expected_total = 1 + 1 + strlen(burst);
    char msg[96];
    snprintf(msg, sizeof(msg), "no extra output (%zu bytes total, expected %zu)",
             uart_captured.size(), expected_total);
    check(uart_captured.size() == expected_total, msg);

    check(!trap_seen, "no trap on any core");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <firmware.bin>\n", argv[0]);
        return 1;
    }

    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "ERROR: cannot open firmware '%s': ", argv[1]);
        perror("");
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    long words = (sz + 3) / 4;
    std::vector<uint8_t> raw(words * 4, 0);
    fread(raw.data(), 1, (size_t)sz, f);
    fclose(f);

    std::vector<uint32_t> fw((size_t)words);
    for (long i = 0; i < words; i++) {
        fw[i] = (uint32_t)raw[i*4+0]        |
                ((uint32_t)raw[i*4+1] <<  8) |
                ((uint32_t)raw[i*4+2] << 16) |
                ((uint32_t)raw[i*4+3] << 24);
    }
    printf("Loaded firmware: %ld bytes (%ld words)\n", sz, words);

    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vmulti_core_top;
    vcd = new VerilatedVcdC;
    dut->trace(vcd, 99);
    vcd->open("echo_fw.vcd");

    tc9_1(fw);

    printf("\n============================================\n");
    printf("  TOTAL  PASS: %d   FAIL: %d\n", pass_cnt, fail_cnt);
    printf("============================================\n");

    vcd->close();
    dut->final();
    delete vcd;
    delete dut;

    return fail_cnt ? 1 : 0;
}
