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
 *
 * JTAG loader: the Zynq PS (block design ps_sys) reaches rtl/axi_loader.v
 * over AXI at 0x4000_0000.  XSDB uses it to write the instruction/data SRAMs
 * and to hold/release the cores, so any program can be run without a new
 * bitstream.  See docs/jtag_loader.md.
 *
 * The cores stay in reset until the loader's RUN bit is set, unless the
 * bitstream was built with ISRAM_INIT_FILE, in which case RUN defaults to 1
 * and the board runs standalone as before.
 */

module top_zybo #(
    parameter ISRAM_INIT_FILE = ""   // set from fpga/create_project.tcl
) (
    input  wire       sysclk,   // 125 MHz — K17
    input  wire       btn0,     // active-high reset — K18
    output wire       uart_tx,  // PMOD JE1 — V12
    input  wire       uart_rx,  // PMOD JE2 — W16
    output wire [3:0] led,      // trap[3:0] — M14,M15,G14,D18

    // Zynq PS dedicated pins (JTAG loader path; no constraints needed)
    inout  wire [53:0] FIXED_IO_mio,
    inout  wire        FIXED_IO_ps_clk,
    inout  wire        FIXED_IO_ps_porb,
    inout  wire        FIXED_IO_ps_srstb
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
// PS7 + AXI4-Lite master (JTAG access path)
// ---------------------------------------------------------------------------
wire [31:0] axi_awaddr, axi_wdata, axi_araddr, axi_rdata;
wire [ 2:0] axi_awprot, axi_arprot;
wire [ 3:0] axi_wstrb;
wire [ 1:0] axi_bresp, axi_rresp;
wire        axi_awvalid, axi_awready, axi_wvalid, axi_wready;
wire        axi_bvalid, axi_bready, axi_arvalid, axi_arready;
wire        axi_rvalid, axi_rready;
wire [ 0:0] axi_aresetn;

ps_sys_wrapper ps_sys_i (
    .clk               (clk50),
    .locked            (locked),
    .aresetn           (axi_aresetn),
    .FIXED_IO_mio      (FIXED_IO_mio),
    .FIXED_IO_ps_clk   (FIXED_IO_ps_clk),
    .FIXED_IO_ps_porb  (FIXED_IO_ps_porb),
    .FIXED_IO_ps_srstb (FIXED_IO_ps_srstb),
    .M_AXI_awaddr      (axi_awaddr),
    .M_AXI_awprot      (axi_awprot),
    .M_AXI_awvalid     (axi_awvalid),
    .M_AXI_awready     (axi_awready),
    .M_AXI_wdata       (axi_wdata),
    .M_AXI_wstrb       (axi_wstrb),
    .M_AXI_wvalid      (axi_wvalid),
    .M_AXI_wready      (axi_wready),
    .M_AXI_bresp       (axi_bresp),
    .M_AXI_bvalid      (axi_bvalid),
    .M_AXI_bready      (axi_bready),
    .M_AXI_araddr      (axi_araddr),
    .M_AXI_arprot      (axi_arprot),
    .M_AXI_arvalid     (axi_arvalid),
    .M_AXI_arready     (axi_arready),
    .M_AXI_rdata       (axi_rdata),
    .M_AXI_rresp       (axi_rresp),
    .M_AXI_rvalid      (axi_rvalid),
    .M_AXI_rready      (axi_rready)
);

// ---------------------------------------------------------------------------
// Loader: SRAM access + core run control
// ---------------------------------------------------------------------------
wire        ld_en;
wire [ 3:0] ld_we;
wire [16:0] ld_addr;
wire [31:0] ld_wdata, ld_rdata;
wire        run;
wire [ 3:0] trap;

axi_loader #(
    // Standalone image in the bitstream -> start running; otherwise wait for JTAG
    .RUN_DEFAULT (ISRAM_INIT_FILE != "")
) loader (
    .clk           (clk50),
    .aresetn       (axi_aresetn[0]),
    .s_axi_awaddr  (axi_awaddr),
    .s_axi_awprot  (axi_awprot),
    .s_axi_awvalid (axi_awvalid),
    .s_axi_awready (axi_awready),
    .s_axi_wdata   (axi_wdata),
    .s_axi_wstrb   (axi_wstrb),
    .s_axi_wvalid  (axi_wvalid),
    .s_axi_wready  (axi_wready),
    .s_axi_bresp   (axi_bresp),
    .s_axi_bvalid  (axi_bvalid),
    .s_axi_bready  (axi_bready),
    .s_axi_araddr  (axi_araddr),
    .s_axi_arprot  (axi_arprot),
    .s_axi_arvalid (axi_arvalid),
    .s_axi_arready (axi_arready),
    .s_axi_rdata   (axi_rdata),
    .s_axi_rresp   (axi_rresp),
    .s_axi_rvalid  (axi_rvalid),
    .s_axi_rready  (axi_rready),
    .ld_en         (ld_en),
    .ld_we         (ld_we),
    .ld_addr       (ld_addr),
    .ld_wdata      (ld_wdata),
    .ld_rdata      (ld_rdata),
    .run           (run),
    .trap          (trap)
);

// Cores run only when the button/MMCM reset is released AND RUN is set.
// Registered so the combined reset has no glitches.
reg core_resetn;
always @(posedge clk50) core_resetn <= resetn & run;

assign led = trap;

// ---------------------------------------------------------------------------
// Design under test
// ---------------------------------------------------------------------------
multi_core_top #(
    .ISRAM_INIT_FILE (ISRAM_INIT_FILE)
) dut (
    .clk      (clk50),
    .resetn   (core_resetn),
    .uart_tx  (uart_tx),
    .uart_rx  (uart_rx),
    .trap     (trap),
    .ld_en    (ld_en),
    .ld_we    (ld_we),
    .ld_addr  (ld_addr),
    .ld_wdata (ld_wdata),
    .ld_rdata (ld_rdata)
);

endmodule
