/*
 * sram.v — Synchronous dual-port SRAM; port A has the PicoRV32 valid/ready interface
 *
 * Parameterised for both use cases in this design:
 *   - Per-core private instruction SRAM  (SRAM_AWIDTH = 12 → 4K words = 16 KB)
 *   - Shared data SRAM                   (SRAM_AWIDTH = 14 → 16K words = 64 KB)
 *
 * Interface:
 *   mem_valid / mem_ready  — standard PicoRV32 handshake
 *   mem_wstrb == 4'b0000   → read
 *   mem_wstrb != 4'b0000   → write (byte-enables select which bytes)
 *
 * Latency: 1 cycle — mem_ready is asserted the cycle after mem_valid.
 * The address is word-addressed internally; the two LSBs of mem_addr
 * select the byte lane within a word and are handled by mem_wstrb on
 * writes and by the caller on reads (PicoRV32 handles this itself).
 *
 * Port B is the load/debug port used by axi_loader (JTAG loading while the
 * cores are held in reset).  It is a plain synchronous port with byte write
 * enables and a 1-cycle read latency.  It must not be used while the cores
 * are running: simultaneous writes to one word from both ports are undefined.
 * Leave b_en low when unused.
 */

`timescale 1 ns / 1 ps

module sram #(
    parameter SRAM_AWIDTH = 12,  // word address bits; depth = 2^SRAM_AWIDTH words
    parameter INIT_FILE   = ""   // optional $readmemh image, one 32-bit word per line
) (
    input  wire        clk,

    input  wire        mem_valid,
    output reg         mem_ready,
    input  wire [31:0] mem_addr,
    input  wire [31:0] mem_wdata,
    input  wire [ 3:0] mem_wstrb,
    output reg  [31:0] mem_rdata,

    // Port B — load/debug port
    input  wire        b_en,
    input  wire [ 3:0] b_we,        // byte write enables; 0 = read
    input  wire [31:0] b_addr,      // byte address (low two bits ignored)
    input  wire [31:0] b_wdata,
    output reg  [31:0] b_rdata      // valid the cycle after b_en
);
    localparam DEPTH = 1 << SRAM_AWIDTH;

    // Storage array — force Vivado to use block RAM (RAMB36E1)
    (* ram_style = "block" *) reg [31:0] mem [0:DEPTH-1];

    // Power-up contents. In synthesis this becomes the BRAM INIT value, so it
    // is applied when the FPGA is configured, not on resetn.
    initial begin
        if (INIT_FILE != "")
            $readmemh(INIT_FILE, mem);
    end

    // Word index: drop the two byte-select LSBs, take SRAM_AWIDTH bits
    wire [SRAM_AWIDTH-1:0] word_addr = mem_addr[SRAM_AWIDTH+1:2];

    always @(posedge clk) begin
        mem_ready <= 1'b0;
        mem_rdata <= 32'b0;

        if (mem_valid && !mem_ready) begin
            mem_ready <= 1'b1;

            if (mem_wstrb == 4'b0000) begin
                // Read
                mem_rdata <= mem[word_addr];
            end else begin
                // Write — apply byte enables
                if (mem_wstrb[0]) mem[word_addr][ 7: 0] <= mem_wdata[ 7: 0];
                if (mem_wstrb[1]) mem[word_addr][15: 8] <= mem_wdata[15: 8];
                if (mem_wstrb[2]) mem[word_addr][23:16] <= mem_wdata[23:16];
                if (mem_wstrb[3]) mem[word_addr][31:24] <= mem_wdata[31:24];
            end
        end
    end

    // Port B
    wire [SRAM_AWIDTH-1:0] b_word = b_addr[SRAM_AWIDTH+1:2];

    always @(posedge clk) begin
        if (b_en) begin
            if (b_we[0]) mem[b_word][ 7: 0] <= b_wdata[ 7: 0];
            if (b_we[1]) mem[b_word][15: 8] <= b_wdata[15: 8];
            if (b_we[2]) mem[b_word][23:16] <= b_wdata[23:16];
            if (b_we[3]) mem[b_word][31:24] <= b_wdata[31:24];
            b_rdata <= mem[b_word];
        end
    end

endmodule
