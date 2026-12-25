`timescale 1 ns / 1 ps

/*
 * tb_axi_loader.v — JTAG-loader flow, end to end (Icarus Verilog)
 *
 * Replays what sw/tools/load.tcl does over AXI4-Lite: check the ID, hold the
 * cores, write the instruction image into all four ISRAMs and the data image
 * into the DSRAM, clear the launch flags, read everything back, release the
 * cores and check the program's UART output.  Then it repeats the cycle to
 * prove a second program load/run works without a reset of the FPGA.
 *
 * Images come from plusargs (word-per-line $readmemh files, see bin2mem.py):
 *   +imem=<file>  [+dmem=<file>]  [+dmem_base=<hex byte address, default 4010>]
 *
 * The top-level wiring (core_resetn = resetn & run, loader reset) mirrors
 * fpga/top_zybo.v.
 */

module tb_axi_loader;

    localparam ISRAM_AW   = 12;                 // 16 KB, as built
    localparam DSRAM_AW   = 14;                 // 64 KB, as built
    localparam ISRAM_WORDS = 1 << ISRAM_AW;

    // ---------------------------------------------------------------------
    // Clock / resets
    // ---------------------------------------------------------------------
    reg clk = 0;
    always #10 clk = ~clk;                      // 50 MHz

    reg  sys_resetn = 0;                        // button / MMCM reset
    reg  aresetn    = 0;                        // PS-side AXI reset

    // ---------------------------------------------------------------------
    // AXI4-Lite master signals
    // ---------------------------------------------------------------------
    reg  [31:0] awaddr, wdata, araddr;
    reg  [ 3:0] wstrb;
    reg         awvalid = 0, wvalid = 0, bready = 0, arvalid = 0, rready = 0;
    wire        awready, wready, bvalid, arready, rvalid;
    wire [31:0] rdata;
    wire [ 1:0] bresp, rresp;

    wire        ld_en;
    wire [ 3:0] ld_we;
    wire [16:0] ld_addr;
    wire [31:0] ld_wdata, ld_rdata;
    wire        run;
    wire [ 3:0] trap;
    wire        uart_tx;

    axi_loader #(.RUN_DEFAULT(1'b0)) loader (
        .clk(clk), .aresetn(aresetn),
        .s_axi_awaddr(awaddr), .s_axi_awprot(3'b0), .s_axi_awvalid(awvalid), .s_axi_awready(awready),
        .s_axi_wdata(wdata),   .s_axi_wstrb(wstrb), .s_axi_wvalid(wvalid),  .s_axi_wready(wready),
        .s_axi_bresp(bresp),   .s_axi_bvalid(bvalid), .s_axi_bready(bready),
        .s_axi_araddr(araddr), .s_axi_arprot(3'b0), .s_axi_arvalid(arvalid), .s_axi_arready(arready),
        .s_axi_rdata(rdata),   .s_axi_rresp(rresp), .s_axi_rvalid(rvalid), .s_axi_rready(rready),
        .ld_en(ld_en), .ld_we(ld_we), .ld_addr(ld_addr), .ld_wdata(ld_wdata), .ld_rdata(ld_rdata),
        .run(run), .trap(trap)
    );

    reg core_resetn = 0;
    always @(posedge clk) core_resetn <= sys_resetn & run;

    multi_core_top #(.ISRAM_AWIDTH(ISRAM_AW), .DSRAM_AWIDTH(DSRAM_AW)) dut (
        .clk(clk), .resetn(core_resetn), .trap(trap),
        .uart_tx(uart_tx), .uart_rx(1'b1),
        .ld_en(ld_en), .ld_we(ld_we), .ld_addr(ld_addr),
        .ld_wdata(ld_wdata), .ld_rdata(ld_rdata)
    );

    // ---------------------------------------------------------------------
    // AXI4-Lite master tasks (random-ish ready delays come from the DUT)
    // ---------------------------------------------------------------------
    task axi_write(input [31:0] addr, input [31:0] data, input [3:0] strb);
        begin
            @(posedge clk);
            awaddr <= addr; wdata <= data; wstrb <= strb;
            awvalid <= 1; wvalid <= 1; bready <= 1;
            @(posedge clk);
            while (!(awvalid === 1 && awready === 1 && wready === 1)) @(posedge clk);
            awvalid <= 0; wvalid <= 0;
            while (!bvalid) @(posedge clk);
            @(posedge clk);
            bready <= 0;
        end
    endtask

    task axi_read(input [31:0] addr, output [31:0] data);
        begin
            @(posedge clk);
            araddr <= addr; arvalid <= 1; rready <= 1;
            @(posedge clk);
            while (!arready) @(posedge clk);
            arvalid <= 0;
            while (!rvalid) @(posedge clk);
            data = rdata;
            @(posedge clk);
            rready <= 0;
        end
    endtask

    // ---------------------------------------------------------------------
    // Image storage
    // ---------------------------------------------------------------------
    reg [31:0] imem [0:ISRAM_WORDS-1];
    reg [31:0] dmem [0:(1<<DSRAM_AW)-1];
    integer    imem_words, dmem_words;
    reg [31:0] dmem_base;
    reg [1023:0] imem_file, dmem_file;
    integer i, c;

    // ---------------------------------------------------------------------
    // UART capture.  Real hardware runs 115200 baud (434 clocks/bit); the
    // testbench shortens the divisor to BIT clocks/bit after each core reset
    // (below) so the simulation finishes in reasonable time.
    // ---------------------------------------------------------------------
    localparam BIT = 16;
    reg [7:0]       uart_buf [0:255];
    integer         uart_len;
    integer         uart_cnt;
    reg  [7:0]      uart_sh;
    reg             uart_busy = 0;
    integer         uart_bit;

    always @(posedge clk) begin
        if (!uart_busy) begin
            if (uart_tx === 1'b0) begin
                uart_busy <= 1;
                uart_cnt  <= BIT + BIT/2 - 1;  // to the middle of bit 0
                uart_bit  <= 0;
            end
        end else if (uart_cnt != 0) begin
            uart_cnt <= uart_cnt - 1;
        end else begin
            uart_cnt <= BIT - 1;
            if (uart_bit < 8) begin
                uart_sh  <= {uart_tx, uart_sh[7:1]};
                uart_bit <= uart_bit + 1;
            end else begin                     // stop bit
                uart_busy <= 0;
                uart_buf[uart_len & 255] <= uart_sh;
                uart_len  <= uart_len + 1;
            end
        end
    end

    // ---------------------------------------------------------------------
    // Checks
    // ---------------------------------------------------------------------
    integer errors = 0;
    task check(input cond, input [8*64-1:0] msg);
        begin
            if (!cond) begin
                errors = errors + 1;
                $display("  FAIL: %0s", msg);
            end else
                $display("  pass: %0s", msg);
        end
    endtask

    reg [31:0] rd;

    // Does "Core <n>: hello from core <n>\r\n" start at uart_buf[pos]?
    function match(input integer pos, input integer n);
        reg [8*27-1:0] exp;
        integer j;
        begin
            exp = {"Core ", 8'h30 + n[7:0], ": hello from core ", 8'h30 + n[7:0], 8'h0D, 8'h0A};
            match = 1;
            for (j = 0; j < 27; j = j + 1)
                if (uart_buf[pos + j] !== exp[8*(26-j) +: 8]) match = 0;
        end
    endfunction

    task load_and_run(input integer run_no);
        integer w, n;
        reg found;
        begin
            $display("--- load/run #%0d ---", run_no);
            // Hold the cores (also what a re-load does while a program runs)
            axi_write(32'h20004, 0, 4'hF);
            axi_read (32'h20004, rd);
            check(rd == 0, "RUN reads back 0");

            // Instruction image into every core
            for (c = 0; c < 4; c = c + 1)
                for (w = 0; w < imem_words; w = w + 1)
                    axi_write(c * 32'h4000 + w * 4, imem[w], 4'hF);
            // Data image
            for (w = 0; w < dmem_words; w = w + 1)
                axi_write(32'h10000 + dmem_base + w * 4, dmem[w], 4'hF);
            // Launch flags (spec 3.4)
            for (w = 0; w < 4; w = w + 1)
                axi_write(32'h10000 + 32'h4000 + w * 4, 0, 4'hF);

            // Read everything back
            n = 0;
            for (c = 0; c < 4; c = c + 1)
                for (w = 0; w < imem_words; w = w + 1) begin
                    axi_read(c * 32'h4000 + w * 4, rd);
                    if (rd !== imem[w]) begin
                        n = n + 1;
                        if (n < 5) $display("    mismatch core %0d word %0d: %h != %h", c, w, rd, imem[w]);
                    end
                end
            for (w = 0; w < dmem_words; w = w + 1) begin
                axi_read(32'h10000 + dmem_base + w * 4, rd);
                if (rd !== dmem[w]) n = n + 1;
            end
            check(n == 0, "read-back of ISRAMs and DSRAM matches");

            // Release the cores
            uart_len = 0;
            axi_write(32'h20004, 1, 4'hF);
            axi_read (32'h20004, rd);
            check(rd == 1, "RUN reads back 1");

            // Wait for 4 x 27 UART bytes (or time out)
            n = 0;
            while (uart_len < 108 && n < 400000) begin
                @(posedge clk); n = n + 1;
            end
            repeat (2000) @(posedge clk);
            $display("  UART bytes: %0d", uart_len);
            check(uart_len == 108, "108 UART bytes received (4 cores x 27)");
            for (c = 0; c < 4; c = c + 1) begin
                found = 0;
                for (w = 0; w + 27 <= uart_len; w = w + 1)
                    if (match(w, c)) found = 1;
                check(found, "\"Core N: hello from core N\" received intact");
                if (found) $display("    core %0d message ok", c);
            end
            check(trap == 4'b0000, "no core trapped");
            axi_read(32'h20008, rd);
            check(rd == 0, "STATUS shows no trap");
        end
    endtask

    // ---------------------------------------------------------------------
    // Register-region addresses outside 0x20000-0x2001F must read 0 and
    // ignore writes.  Before the decode fix the 8-word block repeated every
    // 32 bytes, so e.g. a write to 0x20024 changed RUN.  Run with RUN = 0.
    // ---------------------------------------------------------------------
    task unmapped_regs;
        reg [31:0] unmapped [0:9];
        integer k, bad_rd, bad_run;
        begin
            $display("--- unmapped register addresses ---");
            unmapped[0] = 32'h20014;  unmapped[1] = 32'h2001C;   // gaps in the block
            unmapped[2] = 32'h20020;  unmapped[3] = 32'h20024;   // first repeat (ID, CTRL)
            unmapped[4] = 32'h20028;  unmapped[5] = 32'h21004;   // STATUS / CTRL alias
            unmapped[6] = 32'h30004;  unmapped[7] = 32'h3FFE0;   // ID alias
            unmapped[8] = 32'h3FFE4;  unmapped[9] = 32'h3FFFC;   // top of the region
            bad_rd = 0; bad_run = 0;
            for (k = 0; k < 10; k = k + 1) begin
                axi_read(unmapped[k], rd);
                if (rd !== 0) begin
                    bad_rd = bad_rd + 1;
                    $display("    read  %h = %h (expected 0)", unmapped[k], rd);
                end
                axi_write(unmapped[k], 32'hFFFF_FFFF, 4'hF);
                repeat (2) @(posedge clk);
                if (run !== 1'b0 || core_resetn !== 1'b0) begin
                    bad_run = bad_run + 1;
                    $display("    write %h changed RUN to %b", unmapped[k], run);
                    axi_write(32'h20004, 0, 4'hF);           // put RUN back
                end
            end
            check(bad_rd  == 0, "unmapped register addresses read 0");
            check(bad_run == 0, "writes to unmapped register addresses leave RUN alone");
            axi_read(32'h20000, rd);
            check(rd == 32'h4D435031, "ID still reads MCP1 after unmapped writes");
        end
    endtask

    // ---------------------------------------------------------------------
    // Test sequence
    // ---------------------------------------------------------------------
    initial begin
        for (i = 0; i < ISRAM_WORDS; i = i + 1) imem[i] = 32'bx;
        for (i = 0; i < (1 << DSRAM_AW); i = i + 1) dmem[i] = 32'bx;
        dmem_base = 32'h4010;
        if (!$value$plusargs("imem=%s", imem_file)) begin
            $display("usage: +imem=<file.mem> [+dmem=<file.mem>] [+dmem_base=<hex>]");
            $finish;
        end
        $readmemh(imem_file, imem);
        if ($value$plusargs("dmem=%s", dmem_file)) $readmemh(dmem_file, dmem);
        if ($value$plusargs("dmem_base=%h", dmem_base)) ;
        imem_words = 0; while (imem_words < ISRAM_WORDS && imem[imem_words] !== 32'bx) imem_words = imem_words + 1;
        dmem_words = 0; while (dmem_words < (1<<DSRAM_AW) && dmem[dmem_words] !== 32'bx) dmem_words = dmem_words + 1;
        $display("imem %0d words, dmem %0d words @ %h", imem_words, dmem_words, dmem_base);

        // Power-up / reset
        repeat (10) @(posedge clk);
        sys_resetn = 1;
        repeat (4) @(posedge clk);
        aresetn = 1;
        repeat (4) @(posedge clk);

        axi_read(32'h20000, rd);
        check(rd == 32'h4D435031, "ID register = MCP1");
        axi_read(32'h2000C, rd);
        check(rd == 16384, "ISRAM size register = 16384");
        axi_read(32'h20010, rd);
        check(rd == 65536, "DSRAM size register = 65536");
        check(core_resetn == 0 && trap == 0, "cores held in reset after power-up");

        unmapped_regs();

        load_and_run(1);
        load_and_run(2);   // second load while the first program is still running

        if (errors == 0) $display("RESULT: PASS");
        else             $display("RESULT: FAIL (%0d errors)", errors);
        $finish;
    end

    // Speed up the UART after every core reset (reset restores 434)
    always @(posedge core_resetn) begin
        @(posedge clk);
        dut.uart0.baud_div = BIT;
    end


    // Watchdog
    initial begin
        #400_000_000;
        $display("RESULT: FAIL (timeout)");
        $finish;
    end

endmodule
