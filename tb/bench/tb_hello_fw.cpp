/*
 * tb_hello_fw.cpp — Firmware simulation testbench
 *
 * TC-9.0  HELLO_FW_UART_OUTPUT
 *
 * Loads a raw binary firmware image into all 4 ISRAMs, releases reset,
 * decodes the UART output stream (8N1, 115200 baud, 50 MHz clock), and
 * verifies that every core printed its "hello" message without
 * interleaving any other core's bytes.
 *
 * Usage:
 *   ./hello_fw_sim <firmware.bin>
 *
 * Pass criteria:
 *   - No trap on any core
 *   - UART output contains "Core N: hello from core N\r\n" for N = 0–3
 *   - Total output length = 4 × 27 = 108 bytes (no extra or missing bytes)
 *
 * Build parameters (must match Makefile -G overrides):
 *   ISRAM_AWIDTH = 10  →  1 KB per-core ISRAM  (DEPTH = 1024 words)
 *   DSRAM_AWIDTH = 14  →  64 KB shared DSRAM   (DEPTH = 16384 words)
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

// ---------------------------------------------------------------------------
// Design / protocol constants
// ---------------------------------------------------------------------------
static constexpr int ISRAM_DEPTH   = 1024;   // ISRAM_AWIDTH=10, 4 KB
static constexpr int DSRAM_DEPTH   = 16384;  // DSRAM_AWIDTH=14, 64 KB
static constexpr int BAUD_DIV      = 434;    // 50 MHz / 115200
static constexpr int TIMEOUT       = 2000000;
static constexpr int MSG_BYTES     = 27;     // "Core N: hello from core N\r\n"
static constexpr int NUM_CORES     = 4;

// ---------------------------------------------------------------------------
// UART 8N1 soft-decoder (runs once per positive clock edge)
// ---------------------------------------------------------------------------
static std::string uart_captured;
static bool     uart_prev_tx  = true;   // idle-high
static bool     uart_in_frame = false;
static int      uart_bit_cnt;
static int      uart_tick_cnt;
static uint8_t  uart_shift;

static bool uart_debug = false;

static void uart_decode() {
    bool tx = (bool)dut->uart_tx;
    if (!uart_in_frame) {
        if (uart_prev_tx && !tx) {
            // Falling edge = start bit.  Set timer so it fires at centre of bit 0.
            uart_in_frame = true;
            uart_bit_cnt  = 0;
            uart_shift    = 0;
            uart_tick_cnt = BAUD_DIV + BAUD_DIV / 2;
            if (uart_debug)
                printf("  [uart] start bit at cycle %lu\n", (unsigned long)sim_time);
        }
    } else {
        if (--uart_tick_cnt == 0) {
            if (uart_bit_cnt < 8) {
                uart_shift |= (tx ? 1u : 0u) << uart_bit_cnt;
                uart_bit_cnt++;
                uart_tick_cnt = BAUD_DIV;
            } else {
                // Stop bit sample: save byte if the stop bit is valid (high).
                if (tx) {
                    uart_captured += (char)uart_shift;
                    if (uart_debug)
                        printf("  [uart] byte 0x%02X ('%c') at cycle %lu\n",
                               uart_shift,
                               (uart_shift >= 32 && uart_shift < 127) ? uart_shift : '.',
                               (unsigned long)sim_time);
                } else {
                    if (uart_debug)
                        printf("  [uart] framing error (stop bit = 0) at cycle %lu\n",
                               (unsigned long)sim_time);
                }
                uart_in_frame = false;
            }
        }
    }
    uart_prev_tx = tx;
}

// ---------------------------------------------------------------------------
// Clock
// ---------------------------------------------------------------------------
static void tick() {
    dut->clk = 0; dut->eval();
    if (vcd) vcd->dump(sim_time * 10);
    dut->clk = 1; dut->eval();
    if (vcd) vcd->dump(sim_time * 10 + 5);
    uart_decode();
    sim_time++;
}

// ---------------------------------------------------------------------------
// ISRAM backdoor load
// Fills unused words with spin loops (jal x0, 0 = 0x0000006F).
// ---------------------------------------------------------------------------
static void load_isram_bin(int core, const std::vector<uint32_t> &fw) {
    int n = (int)fw.size();
    if (n > ISRAM_DEPTH) {
        fprintf(stderr, "ERROR: firmware (%d words) exceeds ISRAM (%d words)\n",
                n, ISRAM_DEPTH);
        exit(1);
    }
    auto fill = [&](auto &m) {
        for (int i = 0; i < ISRAM_DEPTH; i++) m[i] = 0x0000006Fu;
        for (int i = 0; i < n; i++)           m[i] = fw[i];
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
    dut->uart_rx = 1;
    for (int i = 0; i < cycles; i++) tick();
    dut->resetn = 1;
}

// ---------------------------------------------------------------------------
// TC-9.0: HELLO_FW_UART_OUTPUT
// ---------------------------------------------------------------------------
static void tc9_0(const std::vector<uint32_t> &fw) {
    tc_begin("TC-9.0");
    printf("\n--- TC-9.0: HELLO_FW_UART_OUTPUT ---\n");
    printf("  Firmware: %zu words (%zu bytes)\n", fw.size(), fw.size() * 4);

    for (int c = 0; c < NUM_CORES; c++)
        load_isram_bin(c, fw);

    uart_captured.clear();
    uart_in_frame = false;
    uart_prev_tx  = true;
    uart_debug    = true;

    do_reset();

    bool trap_seen   = false;
    bool have_all    = false;
    int  finish_cycle = -1;

    for (int i = 0; i < TIMEOUT; i++) {
        tick();
        if (dut->trap) { trap_seen = true; break; }

        // Check for all 4 expected messages after each byte arrives
        if ((int)uart_captured.size() >= NUM_CORES * MSG_BYTES) {
            have_all = true;
            finish_cycle = i;
            break;
        }
    }

    // Print received output
    printf("  Received %zu bytes", uart_captured.size());
    if (finish_cycle >= 0) printf(" at cycle %d", finish_cycle);
    printf(":\n  ");
    for (char c : uart_captured) {
        if      (c == '\r') printf("\\r");
        else if (c == '\n') printf("\\n\n  ");
        else                printf("%c", c);
    }
    printf("\n");

    check(!trap_seen, "no trap on any core");
    check(have_all,   "all output received before timeout");

    // Verify each core's message appears in the output
    for (int n = 0; n < NUM_CORES; n++) {
        char expected[48];
        snprintf(expected, sizeof(expected),
                 "Core %d: hello from core %d\r\n", n, n);
        char msg[80];
        snprintf(msg, sizeof(msg),
                 "UART output contains \"Core %d: hello from core %d\\r\\n\"", n, n);
        check(uart_captured.find(expected) != std::string::npos, msg);
    }

    // Verify no byte interleaving: total length must be exactly 4 × 27
    char len_msg[80];
    snprintf(len_msg, sizeof(len_msg),
             "output length = %zu bytes (expected %d, no interleaving)",
             uart_captured.size(), NUM_CORES * MSG_BYTES);
    check((int)uart_captured.size() == NUM_CORES * MSG_BYTES, len_msg);
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <firmware.bin>\n", argv[0]);
        return 1;
    }

    // Load firmware binary
    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "ERROR: cannot open firmware '%s': ", argv[1]);
        perror("");
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    // Pad raw bytes to word boundary, interpret as little-endian uint32_t
    long words = (sz + 3) / 4;
    std::vector<uint8_t>  raw(words * 4, 0);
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
    vcd->open("hello_fw.vcd");

    tc9_0(fw);

    printf("\n============================================\n");
    printf("  TOTAL  PASS: %d   FAIL: %d\n", pass_cnt, fail_cnt);
    printf("============================================\n");

    vcd->close();
    dut->final();
    delete vcd;
    delete dut;

    return fail_cnt ? 1 : 0;
}
