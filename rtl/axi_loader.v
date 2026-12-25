/*
 * axi_loader.v — AXI4-Lite slave that lets the Zynq PS (and therefore the
 * JTAG cable, through XSDB) read and write every SRAM and hold or release the
 * four PicoRV32 cores.  It is what makes "load any program without a new
 * bitstream" possible.
 *
 * Register/window map (byte offsets from the AXI base, 256 KB window):
 *
 *   0x00000 – 0x0FFFF  Instruction SRAMs, 16 KB each:
 *                        core N at 0x00000 + N * 0x4000
 *   0x10000 – 0x1FFFF  Shared data SRAM (64 KB)
 *   0x20000  ID        R    0x4D435031 ("MCP1")
 *   0x20004  CTRL      R/W  bit 0 RUN: 1 = cores out of reset, 0 = held in reset
 *   0x20008  STATUS    R    bits [3:0] = trap of cores 3..0 (live)
 *   0x2000C  ISRAM_SZ  R    bytes per instruction SRAM
 *   0x20010  DSRAM_SZ  R    bytes of shared data SRAM
 *
 * Writes to the SRAM windows honour WSTRB.  The SRAMs are only safe to access
 * while RUN = 0.  RUN powers up as RUN_DEFAULT: 0 when the instruction SRAMs
 * are loaded over JTAG, 1 when the bitstream carries its own image
 * (ISRAM_INIT_FILE) so the board still runs standalone.
 *
 * Single outstanding transaction; writes have priority over reads.
 * Unmapped addresses read as 0 and writes to them are ignored (always OKAY).
 */

`timescale 1 ns / 1 ps

module axi_loader #(
    parameter RUN_DEFAULT = 1'b0,
    parameter ISRAM_BYTES = 16384,
    parameter DSRAM_BYTES = 65536
) (
    input  wire        clk,
    input  wire        aresetn,

    // AXI4-Lite slave
    input  wire [31:0] s_axi_awaddr,
    input  wire [ 2:0] s_axi_awprot,
    input  wire        s_axi_awvalid,
    output reg         s_axi_awready,
    input  wire [31:0] s_axi_wdata,
    input  wire [ 3:0] s_axi_wstrb,
    input  wire        s_axi_wvalid,
    output reg         s_axi_wready,
    output wire [ 1:0] s_axi_bresp,
    output reg         s_axi_bvalid,
    input  wire        s_axi_bready,
    input  wire [31:0] s_axi_araddr,
    input  wire [ 2:0] s_axi_arprot,
    input  wire        s_axi_arvalid,
    output reg         s_axi_arready,
    output reg  [31:0] s_axi_rdata,
    output wire [ 1:0] s_axi_rresp,
    output reg         s_axi_rvalid,
    input  wire        s_axi_rready,

    // Memory load port (to multi_core_top)
    output reg         ld_en,
    output reg  [ 3:0] ld_we,
    output reg  [16:0] ld_addr,
    output reg  [31:0] ld_wdata,
    input  wire [31:0] ld_rdata,

    // Core control / status
    output reg         run,
    input  wire [ 3:0] trap
);

    localparam [31:0] ID_VALUE = 32'h4D43_5031;

    assign s_axi_bresp = 2'b00;   // OKAY
    assign s_axi_rresp = 2'b00;   // OKAY

    localparam S_IDLE   = 3'd0,
               S_WRITE  = 3'd1,   // memory write issued, respond next cycle
               S_RD_ISS = 3'd2,   // memory read issued
               S_RD_WAIT= 3'd3,   // SRAM read latency
               S_RSP    = 3'd4;   // waiting for bready / rready

    reg [2:0]  state;
    reg [31:0] addr_q;

    wire [2:0] reg_idx  = addr_q[4:2];

    // Register block: only 0x20000-0x2001F.  Bits [16:5] must be zero, or the
    // 8-word block would repeat every 32 bytes across 0x20000-0x3FFFF.
    wire wr_reg = (s_axi_awaddr[19:17] == 3'b001) && (s_axi_awaddr[16:5] == 12'b0);
    wire rd_reg = (addr_q[19:17]       == 3'b001) && (addr_q[16:5]       == 12'b0);

    reg [31:0] reg_rdata;
    always @* begin
        case (reg_idx)
            3'd0:    reg_rdata = ID_VALUE;
            3'd1:    reg_rdata = {31'b0, run};
            3'd2:    reg_rdata = {28'b0, trap};
            3'd3:    reg_rdata = ISRAM_BYTES;
            3'd4:    reg_rdata = DSRAM_BYTES;
            default: reg_rdata = 32'b0;
        endcase
    end

    always @(posedge clk) begin
        if (!aresetn) begin
            state         <= S_IDLE;
            s_axi_awready <= 1'b0;
            s_axi_wready  <= 1'b0;
            s_axi_bvalid  <= 1'b0;
            s_axi_arready <= 1'b0;
            s_axi_rvalid  <= 1'b0;
            s_axi_rdata   <= 32'b0;
            ld_en         <= 1'b0;
            ld_we         <= 4'b0;
            ld_addr       <= 17'b0;
            ld_wdata      <= 32'b0;
            run           <= RUN_DEFAULT;
            addr_q        <= 32'b0;
        end else begin
            // one-cycle pulses
            s_axi_awready <= 1'b0;
            s_axi_wready  <= 1'b0;
            s_axi_arready <= 1'b0;
            ld_en         <= 1'b0;

            case (state)
            S_IDLE: begin
                if (s_axi_awvalid && s_axi_wvalid) begin
                    // Accept address and data together
                    s_axi_awready <= 1'b1;
                    s_axi_wready  <= 1'b1;
                    addr_q        <= s_axi_awaddr;

                    if (s_axi_awaddr[19:17] == 3'b000) begin
                        // SRAM windows (addr[16] picks ISRAM/DSRAM)
                        ld_en    <= 1'b1;
                        ld_we    <= s_axi_wstrb;
                        ld_addr  <= s_axi_awaddr[16:0];
                        ld_wdata <= s_axi_wdata;
                    end else if (wr_reg &&
                                 s_axi_awaddr[4:2] == 3'd1 && s_axi_wstrb[0]) begin
                        run <= s_axi_wdata[0];
                    end
                    state <= S_WRITE;
                end else if (s_axi_arvalid) begin
                    s_axi_arready <= 1'b1;
                    addr_q        <= s_axi_araddr;

                    if (s_axi_araddr[19:17] == 3'b000) begin
                        ld_en   <= 1'b1;
                        ld_we   <= 4'b0000;
                        ld_addr <= s_axi_araddr[16:0];
                    end
                    state <= S_RD_ISS;
                end
            end

            S_WRITE: begin
                // The SRAM write (if any) happens at the end of this cycle.
                s_axi_bvalid <= 1'b1;
                state        <= S_RSP;
            end

            S_RD_ISS: begin
                // ld_en was high this cycle; SRAM data is valid next cycle.
                state <= S_RD_WAIT;
            end

            S_RD_WAIT: begin
                if (addr_q[19:17] == 3'b000)
                    s_axi_rdata <= ld_rdata;
                else if (rd_reg)
                    s_axi_rdata <= reg_rdata;
                else
                    s_axi_rdata <= 32'b0;
                s_axi_rvalid <= 1'b1;
                state        <= S_RSP;
            end

            S_RSP: begin
                if (s_axi_bvalid && s_axi_bready) begin
                    s_axi_bvalid <= 1'b0;
                    state        <= S_IDLE;
                end
                if (s_axi_rvalid && s_axi_rready) begin
                    s_axi_rvalid <= 1'b0;
                    state        <= S_IDLE;
                end
            end

            default: state <= S_IDLE;
            endcase
        end
    end

    // Unused signals
    wire unused = &{1'b0, s_axi_awprot, s_axi_arprot};

endmodule
