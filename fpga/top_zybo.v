`timescale 1 ns / 1 ps

/*
 * top_zybo.v — FPGA wrapper for Zybo Z7-20 (xc7z020clg400-1)
 *
 * Clock: 125 MHz sysclk (K17) → MMCME2_BASE → 50 MHz for multi_core_top
 *   VCO = 125 × 8 = 1000 MHz   CLKOUT0 = 1000 / 20 = 50 MHz
 *
 * Reset: BTN0 (K18) is active-high; deasserted resetn is held until MMCM locks.
 *
 * UART: PMOD JE — JE1 (V12) = TX, JE2 (W16) = RX
 *
 * Trap LEDs: trap[0..3] → LD0..LD3 (M14, M15, G14, D18)
 */

module top_zybo #(
    parameter ISRAM_INIT_FILE = ""   // set from fpga/create_project.tcl
) (
    input  wire       sysclk,   // 125 MHz — K17
    input  wire       btn0,     // active-high reset — K18
    output wire       uart_tx,  // PMOD JE1 — V12
    input  wire       uart_rx,  // PMOD JE2 — W16
    output wire [3:0] led       // trap[3:0] — M14,M15,G14,D18
);

// ---------------------------------------------------------------------------
// MMCM: 125 MHz → 50 MHz
// ---------------------------------------------------------------------------
wire clk50_unbuf, clk50, clk_fb, locked;

MMCME2_BASE #(
    .BANDWIDTH          ("OPTIMIZED"),
    .CLKFBOUT_MULT_F    (8.0),      // VCO = 125 × 8 = 1000 MHz
    .CLKIN1_PERIOD      (8.0),      // 125 MHz → 8 ns period
    .CLKOUT0_DIVIDE_F   (20.0),     // 1000 / 20 = 50 MHz
    .CLKOUT0_DUTY_CYCLE (0.5),
    .CLKOUT0_PHASE      (0.0),
    .DIVCLK_DIVIDE      (1),
    .REF_JITTER1        (0.01),
    .STARTUP_WAIT       ("FALSE")
) mmcm_inst (
    .CLKIN1   (sysclk),
    .CLKFBIN  (clk_fb),
    .CLKFBOUT (clk_fb),
    .CLKOUT0  (clk50_unbuf),
    .LOCKED   (locked),
    .PWRDWN   (1'b0),
    .RST      (1'b0)
);

BUFG bufg_clk (.I(clk50_unbuf), .O(clk50));

// ---------------------------------------------------------------------------
// Reset synchroniser: resetn deasserts until MMCM locks and BTN0 is released
// ---------------------------------------------------------------------------
reg [3:0] rst_sr;
always @(posedge clk50 or negedge locked)
    if (!locked) rst_sr <= 4'b0000;
    else         rst_sr <= {rst_sr[2:0], ~btn0};

wire resetn = rst_sr[3];

// ---------------------------------------------------------------------------
// Design under test
// ---------------------------------------------------------------------------
multi_core_top #(
    .ISRAM_INIT_FILE (ISRAM_INIT_FILE)
) dut (
    .clk     (clk50),
    .resetn  (resetn),
    .uart_tx (uart_tx),
    .uart_rx (uart_rx),
    .trap    (led)
);

endmodule
