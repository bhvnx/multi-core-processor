`timescale 1 ns / 1 ps

/*
 * tb_axi_loader_ext.v — JTAG-loader test plan, Stage S (Icarus Verilog)
 *
 * Implements tb/test_plans/jtag_loader_test_plan.md, Groups 10-14, on top of
 * axi_loader + multi_core_top (same wiring as fpga/top_zybo.v).  Complements
 * tb_axi_loader.v, which only replays one hello load/run twice.
 *
 *   Group 10  register map and access        TC-10.0 .. 10.5
 *   Group 11  SRAM windows                   TC-11.0 .. 11.5
 *   Group 13  AXI-Lite handshake robustness  TC-13.0 .. 13.5
 *   Group 12  load / run / reload flow       TC-12.0 .. 12.8
 *   Group 14  loading while the cores run    TC-14.0 .. 14.1  (observations)
 *
 * Images ($readmemh word files, see sw/common/bin2mem.py), via plusargs:
 *   +hello=<hello.mem>  +echo=<uart_echo.mem>  +data=<jl_data.mem>
 *   +datad=<jl_data.dmem.mem>  (data image, written at DSRAM 0x4010)
 *
 * "INFO:" lines are observations, not failures; they are collected in the
 * plan's results table.
 */

module tb_axi_loader_ext;

    localparam ISRAM_AW = 12;                   // 16 KB per core, as built
    localparam DSRAM_AW = 14;                   // 64 KB, as built
    localparam ISW      = 1 << ISRAM_AW;
    localparam DSW      = 1 << DSRAM_AW;
    localparam BIT      = 16;                   // UART clocks/bit after reset (sim speed-up)
    localparam TMO      = 3000;                 // AXI handshake timeout (clocks)

    // ---------------------------------------------------------------------
    // Clock / resets
    // ---------------------------------------------------------------------
    reg clk = 0;
    always #10 clk = ~clk;                      // 50 MHz
    reg sys_resetn = 0;
    reg aresetn    = 0;

    // ---------------------------------------------------------------------
    // AXI4-Lite master (loader under test)
    // ---------------------------------------------------------------------
    reg  [31:0] awaddr = 0, wdata = 0, araddr = 0;
    reg  [ 3:0] wstrb = 0;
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
    reg         uart_rx = 1;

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
        .uart_tx(uart_tx), .uart_rx(uart_rx),
        .ld_en(ld_en), .ld_we(ld_we), .ld_addr(ld_addr),
        .ld_wdata(ld_wdata), .ld_rdata(ld_rdata)
    );

    // ---------------------------------------------------------------------
    // Second loader with RUN_DEFAULT = 1 (TC-10.1); only its CTRL is read
    // ---------------------------------------------------------------------
    reg  [31:0] araddr2 = 0;
    reg         arvalid2 = 0, rready2 = 0;
    wire        arready2, rvalid2;
    wire [31:0] rdata2;
    wire        run2;
    axi_loader #(.RUN_DEFAULT(1'b1)) loader_run1 (
        .clk(clk), .aresetn(aresetn),
        .s_axi_awaddr(32'b0), .s_axi_awprot(3'b0), .s_axi_awvalid(1'b0), .s_axi_awready(),
        .s_axi_wdata(32'b0),  .s_axi_wstrb(4'b0),  .s_axi_wvalid(1'b0),  .s_axi_wready(),
        .s_axi_bresp(),       .s_axi_bvalid(),     .s_axi_bready(1'b0),
        .s_axi_araddr(araddr2), .s_axi_arprot(3'b0), .s_axi_arvalid(arvalid2), .s_axi_arready(arready2),
        .s_axi_rdata(rdata2), .s_axi_rresp(), .s_axi_rvalid(rvalid2), .s_axi_rready(rready2),
        .ld_en(), .ld_we(), .ld_addr(), .ld_wdata(), .ld_rdata(32'b0),
        .run(run2), .trap(4'b0)
    );

    // ---------------------------------------------------------------------
    // Bookkeeping
    // ---------------------------------------------------------------------
    integer dbg;
    integer errors = 0, npass = 0, nfail = 0, tolerate = 0, axi_to = 0;
    integer tc_err0;
    reg [8*48-1:0] tc_name;
    reg [31:0] rd;
    integer    seed = 32'h1badcafe;

    task tc_begin(input [8*48-1:0] n);
        begin tc_name = n; tc_err0 = errors; $display("--- %0s", n); end
    endtask
    task tc_end;
        begin
            if (errors == tc_err0) begin npass = npass + 1; $display("  [PASS] %0s", tc_name); end
            else                   begin nfail = nfail + 1; $display("  [FAIL] %0s", tc_name); end
        end
    endtask
    task chk(input cond, input [8*60-1:0] msg);
        begin
            if (!cond) begin errors = errors + 1; $display("    FAIL: %0s", msg); end
        end
    endtask

    // ---------------------------------------------------------------------
    // AXI4-Lite master tasks, one handshake decision per clock edge.
    // Delays are in clocks: the AW / W channels are offered after aw_dly /
    // w_dly edges, BREADY / RREADY after b_dly / r_dly edges.
    // ---------------------------------------------------------------------
    task axi_wr(input [31:0] addr, input [31:0] data, input [3:0] strb,
                input integer aw_dly, input integer w_dly, input integer b_dly);
        integer t, bw;
        reg aw_d, w_d, b_d;
        begin
            aw_d = 0; w_d = 0; b_d = 0; t = 0; bw = 0;
            while (!b_d && t < TMO) begin
                @(posedge clk);
                t = t + 1;
                if (awvalid && awready) begin aw_d = 1; awvalid <= 0; end
                if (wvalid  && wready)  begin w_d  = 1; wvalid  <= 0; end
                if (bvalid  && bready)  begin b_d  = 1; bready  <= 0; end
                if (!aw_d && !awvalid && t >= aw_dly) begin awaddr <= addr; awvalid <= 1; end
                if (!w_d  && !wvalid  && t >= w_dly)  begin wdata <= data; wstrb <= strb; wvalid <= 1; end
                if (aw_d && w_d && !b_d) begin
                    bw = bw + 1;
                    if (bw > b_dly) bready <= 1;
                end
            end
            if (!b_d) begin
                axi_to = axi_to + 1;
                if (!tolerate) begin errors = errors + 1; $display("    FAIL: AXI write timeout @%h", addr); end
                awvalid <= 0; wvalid <= 0; bready <= 0;
            end
        end
    endtask

    task axi_rd(input [31:0] addr, output [31:0] data, input integer r_dly);
        integer t, rw;
        reg ar_d, r_d;
        begin
            ar_d = 0; r_d = 0; t = 0; rw = 0; data = 32'hx;
            while (!r_d && t < TMO) begin
                @(posedge clk);
                t = t + 1;
                if (arvalid && arready) begin ar_d = 1; arvalid <= 0; end
                if (rvalid  && rready)  begin r_d  = 1; data = rdata; rready <= 0; end
                if (!ar_d && !arvalid) begin araddr <= addr; arvalid <= 1; end
                if (ar_d && !r_d) begin
                    rw = rw + 1;
                    if (rw > r_dly) rready <= 1;
                end
            end
            if (!r_d) begin
                axi_to = axi_to + 1;
                if (!tolerate) begin errors = errors + 1; $display("    FAIL: AXI read timeout @%h", addr); end
                arvalid <= 0; rready <= 0;
            end
        end
    endtask

    task axi_rd2(input [31:0] addr, output [31:0] data);
        integer t;
        reg ar_d, r_d;
        begin
            ar_d = 0; r_d = 0; t = 0; data = 32'hx;
            while (!r_d && t < TMO) begin
                @(posedge clk);
                t = t + 1;
                if (arvalid2 && arready2) begin ar_d = 1; arvalid2 <= 0; end
                if (rvalid2  && rready2)  begin r_d  = 1; data = rdata2; rready2 <= 0; end
                if (!ar_d && !arvalid2) begin araddr2 <= addr; arvalid2 <= 1; end
                if (ar_d && !r_d) rready2 <= 1;
            end
            if (!r_d) begin errors = errors + 1; $display("    FAIL: AXI read timeout (loader 2)"); end
        end
    endtask

    // Protocol monitor: a pending B / R response must be held, with stable data
    reg        mon_b = 0, mon_r = 0;
    reg [31:0] mon_rdata;
    reg        mon_rst = 0;
    always @(posedge clk) begin
        if (aresetn && mon_rst) begin
            if (mon_b && !bvalid)                       begin errors = errors + 1; $display("    FAIL: bvalid dropped before bready"); end
            if (mon_r && (!rvalid || rdata !== mon_rdata)) begin errors = errors + 1; $display("    FAIL: rvalid/rdata changed before rready"); end
            if (bvalid && bresp !== 2'b00)              begin errors = errors + 1; $display("    FAIL: bresp != OKAY"); end
            if (rvalid && rresp !== 2'b00)              begin errors = errors + 1; $display("    FAIL: rresp != OKAY"); end
        end
        mon_rst   <= aresetn;
        mon_b     <= bvalid && !bready;
        mon_r     <= rvalid && !rready;
        mon_rdata <= rdata;
    end

    // Count loader->SRAM transactions (TC-13.2/13.3: nothing before AW and W)
    integer ld_cnt = 0;
    always @(posedge clk) if (ld_en && |ld_we) ld_cnt <= ld_cnt + 1;

    // ---------------------------------------------------------------------
    // Memory scoreboard: 0..16383 = ISRAM core*4096+word, 16384.. = DSRAM word
    // ---------------------------------------------------------------------
    reg [31:0] mm [0:(4*ISW + DSW)-1];
    integer    rdmis = 0;

    function integer midx(input [31:0] addr);
        begin
            if (addr[16]) midx = 4*ISW + addr[15:2];
            else          midx = addr[15:14] * ISW + addr[13:2];
        end
    endfunction

    task model_wr(input [31:0] addr, input [31:0] data, input [3:0] strb);
        integer i, b;
        reg [31:0] cur;
        begin
            i = midx(addr);
            cur = mm[i];
            for (b = 0; b < 4; b = b + 1) if (strb[b]) cur[8*b +: 8] = data[8*b +: 8];
            mm[i] = cur;
        end
    endtask

    task mem_wr(input [31:0] addr, input [31:0] data, input [3:0] strb);
        begin model_wr(addr, data, strb); axi_wr(addr, data, strb, 0, 0, 0); end
    endtask

    // Read and compare with the scoreboard
    task mem_rd_chk(input [31:0] addr, input integer r_dly);
        reg [31:0] v;
        begin
            axi_rd(addr, v, r_dly);
            if (v !== mm[midx(addr)]) begin
                rdmis = rdmis + 1;
                if (rdmis < 6) $display("    mismatch @%h: got %h expected %h", addr, v, mm[midx(addr)]);
            end
        end
    endtask

    // ---------------------------------------------------------------------
    // UART capture (same scheme as tb_axi_loader.v) and RX driver
    // ---------------------------------------------------------------------
    reg [7:0] uart_buf [0:511];
    integer   uart_len = 0, uart_cnt = 0, uart_bit = 0;
    reg [7:0] uart_sh;
    reg       uart_busy = 0;

    always @(posedge clk) begin
        if (!uart_busy) begin
            if (uart_tx === 1'b0) begin
                uart_busy <= 1;
                uart_cnt  <= BIT + BIT/2 - 1;
                uart_bit  <= 0;
            end
        end else if (uart_cnt != 0) begin
            uart_cnt <= uart_cnt - 1;
        end else begin
            uart_cnt <= BIT - 1;
            if (uart_bit < 8) begin
                uart_sh  <= {uart_tx, uart_sh[7:1]};
                uart_bit <= uart_bit + 1;
            end else begin
                uart_busy <= 0;
                uart_buf[uart_len & 511] <= uart_sh;
                uart_len  <= uart_len + 1;
            end
        end
    end

    // Reset restores baud_div = 434; shorten it after every core reset
    always @(posedge core_resetn) begin
        @(posedge clk);
        dut.uart0.baud_div = BIT;
    end

    task flush_uart;                            // drop frames cut off by a reset
        begin repeat (400) @(posedge clk); uart_busy = 0; uart_len = 0; end
    endtask

    task uart_send(input [7:0] b);
        integer i;
        begin
            uart_rx = 0; repeat (BIT) @(posedge clk);
            for (i = 0; i < 8; i = i + 1) begin uart_rx = b[i]; repeat (BIT) @(posedge clk); end
            uart_rx = 1; repeat (BIT) @(posedge clk);
        end
    endtask

    // Does "Core <n>: hello from core <n>\r\n" start at uart_buf[pos]?
    function match(input integer pos, input integer n);
        reg [8*27-1:0] ex;
        integer j;
        begin
            ex = {"Core ", 8'h30 + n[7:0], ": hello from core ", 8'h30 + n[7:0], 8'h0D, 8'h0A};
            match = 1;
            for (j = 0; j < 27; j = j + 1)
                if (uart_buf[pos + j] !== ex[8*(26-j) +: 8]) match = 0;
        end
    endfunction

    function has_hello(input integer n);
        integer w;
        begin
            has_hello = 0;
            for (w = 0; w + 27 <= uart_len; w = w + 1)
                if (match(w, n)) has_hello = 1;
        end
    endfunction

    // Does the UART log hold exactly s (n chars) from index 0?
    function str_eq(input [8*64-1:0] s, input integer n);
        integer j;
        begin
            str_eq = (uart_len == n);
            for (j = 0; j < n; j = j + 1)
                if (uart_buf[j] !== s[8*(n-1-j) +: 8]) str_eq = 0;
        end
    endfunction

    // ---------------------------------------------------------------------
    // Program images
    //   which: 0 hello  1 uart_echo  2 jl_data  3 spin  4 hammer  5 illegal
    // ---------------------------------------------------------------------
    reg [31:0] img_hello [0:ISW-1];
    reg [31:0] img_echo  [0:ISW-1];
    reg [31:0] img_data  [0:ISW-1];
    reg [31:0] img_ddata [0:DSW-1];
    reg [31:0] img_small [0:15];
    integer    n_hello, n_echo, n_data, n_ddata;
    reg [1023:0] fname;

    localparam [31:0] SPIN = 32'h0000006F;      // jal x0, 0
    // hammer: addi x1,x0,0 ; L: lw x2,0x100(x1) ; addi x2,x2,1 ; sw x2,0x100(x1) ; jal x0,L
    localparam [31:0] HAM0 = 32'h00000093, HAM1 = 32'h1000A103, HAM2 = 32'h00110113,
                      HAM3 = 32'h1020A023, HAM4 = 32'hFF5FF06F;

    function integer img_len(input integer which);
        case (which)
            0: img_len = n_hello;
            1: img_len = n_echo;
            2: img_len = n_data;
            3: img_len = 1;
            4: img_len = 5;
            default: img_len = 1;
        endcase
    endfunction

    function [31:0] img_word(input integer which, input integer i);
        case (which)
            0: img_word = img_hello[i];
            1: img_word = img_echo[i];
            2: img_word = img_data[i];
            3: img_word = SPIN;
            4: img_word = (i == 0) ? HAM0 : (i == 1) ? HAM1 : (i == 2) ? HAM2 : (i == 3) ? HAM3 : HAM4;
            default: img_word = 32'h00000000;   // illegal instruction
        endcase
    endfunction

    function integer count_words(input integer which);   // used while reading files
        count_words = 0;
    endfunction

    // ---------------------------------------------------------------------
    // Loader flow primitives (what sw/tools/load.tcl does)
    // ---------------------------------------------------------------------
    task do_hold;
        begin
            axi_wr(32'h20004, 0, 4'hF, 0, 0, 0);
            axi_rd(32'h20004, rd, 0);
            chk(rd === 32'd0, "hold: CTRL reads 0");
        end
    endtask

    task do_release;
        begin
            uart_len = 0;
            axi_wr(32'h20004, 1, 4'hF, 0, 0, 0);
            axi_rd(32'h20004, rd, 0);
            chk(rd === 32'd1, "release: CTRL reads 1");
        end
    endtask

    // Write an image into one core's ISRAM and compare the read-back with it
    task load_core(input integer c, input integer which);
        integer w, n;
        reg [31:0] v;
        begin
            for (w = 0; w < img_len(which); w = w + 1)
                mem_wr(c * 32'h4000 + w * 4, img_word(which, w), 4'hF);
            n = 0;
            for (w = 0; w < img_len(which); w = w + 1) begin
                axi_rd(c * 32'h4000 + w * 4, v, 0);
                if (v !== img_word(which, w)) n = n + 1;
            end
            chk(n == 0, "ISRAM read-back equals image");
        end
    endtask

    task load_dmem_img;                         // jl_data data image at DSRAM 0x4010
        integer w, n;
        reg [31:0] v;
        begin
            for (w = 0; w < n_ddata; w = w + 1)
                mem_wr(32'h10000 + 32'h4010 + w * 4, img_ddata[w], 4'hF);
            n = 0;
            for (w = 0; w < n_ddata; w = w + 1) begin
                axi_rd(32'h10000 + 32'h4010 + w * 4, v, 0);
                if (v !== img_ddata[w]) n = n + 1;
            end
            chk(n == 0, "DSRAM data image read-back");
        end
    endtask

    task clear_flags;                           // core launch flags, spec 3.4
        integer w;
        reg [31:0] v;
        begin
            for (w = 0; w < 4; w = w + 1) mem_wr(32'h10000 + 32'h4000 + w * 4, 0, 4'hF);
            for (w = 0; w < 4; w = w + 1) begin
                axi_rd(32'h10000 + 32'h4000 + w * 4, v, 0);
                chk(v === 32'd0, "launch flag cleared");
            end
        end
    endtask

    // hold, load the same image into all cores (+ data image for jl_data), clear flags
    task flow(input integer which);
        integer c;
        begin
            do_hold;
            flush_uart;
            for (c = 0; c < 4; c = c + 1) load_core(c, which);
            if (which == 2) load_dmem_img;
            clear_flags;
        end
    endtask

    task wait_uart(input integer expect_n, input integer lim);
        integer n;
        begin
            n = 0;
            while (uart_len < expect_n && n < lim) begin @(posedge clk); n = n + 1; end
            repeat (3000) @(posedge clk);
        end
    endtask

    // Hello flow, checked
    task run_hello_check(input integer lbl);
        integer c;
        begin
            flow(0);
            do_release;
            wait_uart(108, 250000);
            chk(uart_len == 108, "108 UART bytes (4 x 27)");
            for (c = 0; c < 4; c = c + 1) chk(has_hello(c), "Core N hello message intact");
            chk(trap == 4'b0000, "no trap");
        end
    endtask

    // jl_data run, checked.  Expected: rodata banner, data 6, bss ok
    task run_data_check;
        begin
            flow(2);
            do_release;
            wait_uart(35, 150000);
            if (!str_eq("jl_data rodata ok\015\012data 6\015\012bss ok\015\012", 35)) begin
                $write("    got %0d bytes: ", uart_len);
                for (dbg = 0; dbg < uart_len && dbg < 64; dbg = dbg + 1) $write("%02x ", uart_buf[dbg]);
                $write("\n");
            end
            chk(str_eq("jl_data rodata ok\015\012data 6\015\012bss ok\015\012", 35), "jl_data output exact");
            chk(trap == 4'b0000, "no trap");
        end
    endtask

    task load_spin_all;                         // keep cores harmless when RUN=1
        integer c;
        begin for (c = 0; c < 4; c = c + 1) mem_wr(c * 32'h4000, SPIN, 4'hF); end
    endtask

    // ---------------------------------------------------------------------
    // Test sequence
    // ---------------------------------------------------------------------
    integer i, j, c, w, n, k;
    reg [31:0] a, v, v2, exp_v;
    integer    s;
    integer    d, r, cnt0;
    integer    mism_info;

    initial begin
        for (i = 0; i < 4*ISW + DSW; i = i + 1) mm[i] = 32'bx;
        for (i = 0; i < ISW; i = i + 1) begin img_hello[i] = 32'bx; img_echo[i] = 32'bx; img_data[i] = 32'bx; end
        for (i = 0; i < DSW; i = i + 1) img_ddata[i] = 32'bx;
        if (!$value$plusargs("hello=%s", fname)) begin
            $display("usage: +hello=<f> +echo=<f> +data=<f> +datad=<f>"); $finish;
        end
        $readmemh(fname, img_hello);
        if (!$value$plusargs("echo=%s",  fname)) begin $display("missing +echo");  $finish; end
        $readmemh(fname, img_echo);
        if (!$value$plusargs("data=%s",  fname)) begin $display("missing +data");  $finish; end
        $readmemh(fname, img_data);
        if (!$value$plusargs("datad=%s", fname)) begin $display("missing +datad"); $finish; end
        $readmemh(fname, img_ddata);
        n_hello = 0; while (n_hello < ISW && img_hello[n_hello] !== 32'bx) n_hello = n_hello + 1;
        n_echo  = 0; while (n_echo  < ISW && img_echo [n_echo ] !== 32'bx) n_echo  = n_echo  + 1;
        n_data  = 0; while (n_data  < ISW && img_data [n_data ] !== 32'bx) n_data  = n_data  + 1;
        n_ddata = 0; while (n_ddata < DSW && img_ddata[n_ddata] !== 32'bx) n_ddata = n_ddata + 1;
        $display("images: hello %0d, echo %0d, jl_data %0d words, jl_data dmem %0d words", n_hello, n_echo, n_data, n_ddata);

        // Power-up
        repeat (10) @(posedge clk);
        sys_resetn = 1;
        repeat (4) @(posedge clk);
        aresetn = 1;
        repeat (4) @(posedge clk);

        // =================================================================
        // Group 10 — register map and access
        // =================================================================
        $display("\n===== Group 10: register map =====");

        tc_begin("TC-10.0 ID_AND_SIZES");
        axi_rd(32'h20000, rd, 0); chk(rd === 32'h4D435031, "ID = MCP1");
        axi_rd(32'h2000C, rd, 0); chk(rd === 32'd16384,    "ISRAM_SZ = 16384");
        axi_rd(32'h20010, rd, 0); chk(rd === 32'd65536,    "DSRAM_SZ = 65536");
        tc_end;

        tc_begin("TC-10.1 RUN_RESET_VALUE");
        axi_rd (32'h20004, rd, 0); chk(rd === 32'd0, "RUN_DEFAULT=0: CTRL = 0");
        axi_rd2(32'h20004, rd);    chk(rd === 32'd1, "RUN_DEFAULT=1: CTRL = 1");
        chk(core_resetn === 1'b0 && trap === 4'b0, "cores in reset after power-up");
        tc_end;

        load_spin_all;                          // cores harmless from here on

        tc_begin("TC-10.2 CTRL_WRITE_MASKING");
        axi_wr(32'h20004, 32'h1, 4'b1110, 0, 0, 0);        // byte 0 not strobed
        axi_rd(32'h20004, rd, 0); chk(rd === 0, "strobe without byte 0 ignored");
        axi_wr(32'h20004, 32'hFFFFFFFE, 4'hF, 0, 0, 0);    // bit 0 = 0
        axi_rd(32'h20004, rd, 0); chk(rd === 0, "0xFFFFFFFE leaves RUN = 0");
        axi_wr(32'h20004, 32'h3, 4'hF, 0, 0, 0);           // bit 0 = 1
        axi_rd(32'h20004, rd, 0); chk(rd === 1, "write 3 -> RUN = 1, upper bits read 0");
        repeat (50) @(posedge clk);
        chk(core_resetn === 1'b1 && trap === 4'b0, "cores run the spin loop");
        axi_wr(32'h20004, 32'h100, 4'b0010, 0, 0, 0);      // only byte 1
        axi_rd(32'h20004, rd, 0); chk(rd === 1, "write to byte 1 does not touch RUN");
        axi_wr(32'h20004, 0, 4'hF, 0, 0, 0);
        axi_rd(32'h20004, rd, 0); chk(rd === 0, "RUN back to 0");
        tc_end;

        tc_begin("TC-10.3 READONLY_REGS");
        axi_wr(32'h20000, 32'hFFFFFFFF, 4'hF, 0, 0, 0);
        axi_wr(32'h20008, 32'hFFFFFFFF, 4'hF, 0, 0, 0);
        axi_wr(32'h2000C, 32'hFFFFFFFF, 4'hF, 0, 0, 0);
        axi_wr(32'h20010, 32'hFFFFFFFF, 4'hF, 0, 0, 0);
        axi_rd(32'h20000, rd, 0); chk(rd === 32'h4D435031, "ID unchanged");
        axi_rd(32'h20008, rd, 0); chk(rd === 32'd0,        "STATUS unchanged");
        axi_rd(32'h2000C, rd, 0); chk(rd === 32'd16384,    "ISRAM_SZ unchanged");
        axi_rd(32'h20010, rd, 0); chk(rd === 32'd65536,    "DSRAM_SZ unchanged");
        axi_rd(32'h20004, rd, 0); chk(rd === 32'd0,        "CTRL unaffected");
        tc_end;

        tc_begin("TC-10.4 UNMAPPED_ADDRESSES");
        for (i = 0; i < 4; i = i + 1) mem_wr(i * 32'h4000 + 32'h100, 32'hC0DE0000 + i, 4'hF);
        mem_wr(32'h10000 + 32'h100, 32'hD5A50000, 4'hF);
        a = 0;
        for (i = 0; i < 6; i = i + 1) begin
            case (i)
                0: a = 32'h20014; 1: a = 32'h20018; 2: a = 32'h2001C;
                3: a = 32'h40000; 4: a = 32'h5FFFC; default: a = 32'h7FFFC;
            endcase
            axi_rd(a, rd, 0);
            chk(rd === 32'd0, "unmapped read returns 0");
            axi_wr(a, 32'hFFFFFFFF, 4'hF, 0, 0, 0);
        end
        axi_rd(32'h20004, rd, 0); chk(rd === 0, "CTRL unchanged by unmapped writes");
        rdmis = 0;
        for (i = 0; i < 4; i = i + 1) mem_rd_chk(i * 32'h4000 + 32'h100, 0);
        mem_rd_chk(32'h10000 + 32'h100, 0);
        chk(rdmis == 0, "SRAM unchanged by unmapped writes");
        // observation: register space aliases every 32 bytes up to 0x3FFFF
        axi_rd(32'h20020, rd, 0); $display("    INFO: read 0x20020 = %h (ID alias if %h)", rd, 32'h4D435031);
        axi_rd(32'h30000, rd, 0); $display("    INFO: read 0x30000 = %h (ID alias if %h)", rd, 32'h4D435031);
        tc_end;

        tc_begin("TC-10.5 STATUS_LIVE_TRAP");
        for (c = 0; c < 4; c = c + 1) load_core(c, 5);       // word 0 = illegal instruction
        do_release;
        repeat (100) @(posedge clk);
        axi_rd(32'h20008, rd, 0);
        chk(rd === 32'hF && trap === 4'hF, "all four cores trap, STATUS = 0xF");
        do_hold;
        repeat (4) @(posedge clk);
        chk(trap === 4'h0, "trap clears when RUN = 0");
        load_core(0, 3); load_core(1, 5); load_core(2, 3); load_core(3, 5);
        do_release;
        repeat (100) @(posedge clk);
        axi_rd(32'h20008, rd, 0);
        chk(rd === 32'hA, "per-core STATUS: cores 1 and 3 trapped = 4'b1010");
        do_hold;
        load_spin_all; for (c = 0; c < 4; c = c + 1) load_core(c, 3);
        do_release;
        repeat (100) @(posedge clk);
        axi_rd(32'h20008, rd, 0); chk(rd === 0, "STATUS = 0 with good images");
        do_hold;
        tc_end;

        // =================================================================
        // Group 11 — SRAM windows
        // =================================================================
        $display("\n===== Group 11: SRAM windows =====");

        tc_begin("TC-11.0 ISRAM_FULL_RW");
        rdmis = 0;
        for (c = 0; c < 4; c = c + 1) begin
            for (w = 0; w < ISW; w = w + 1) mem_wr(c * 32'h4000 + w * 4, c * 32'h4000 + w * 4, 4'hF);
            for (w = 0; w < ISW; w = w + 1) mem_rd_chk(c * 32'h4000 + w * 4, 0);
        end
        chk(rdmis == 0, "address-as-data matches in all four ISRAMs");
        tc_end;

        tc_begin("TC-11.1 ISRAM_ISOLATION");
        rdmis = 0;
        for (w = 0; w < ISW; w = w + 1)
            for (c = 0; c < 4; c = c + 1)
                mem_wr(c * 32'h4000 + w * 4, {c[7:0], 8'hA5, w[15:0]} ^ (32'h01010101 * c), 4'hF);
        for (c = 0; c < 4; c = c + 1)
            for (w = 0; w < ISW; w = w + 1) mem_rd_chk(c * 32'h4000 + w * 4, 0);
        chk(rdmis == 0, "each core's ISRAM holds only its own pattern");
        tc_end;

        tc_begin("TC-11.2 DSRAM_FULL_RW");
        rdmis = 0;
        for (w = 0; w < DSW; w = w + 1) mem_wr(32'h10000 + w * 4, 32'hD5000000 ^ (w * 32'h00010001) ^ w, 4'hF);
        for (w = 0; w < DSW; w = w + 1) mem_rd_chk(32'h10000 + w * 4, 0);
        chk(rdmis == 0, "all 16384 DSRAM words, incl. 0x4000 flags and top word");
        tc_end;

        tc_begin("TC-11.3 BYTE_STROBES");
        rdmis = 0;
        for (k = 0; k < 2; k = k + 1) begin     // 0: ISRAM core 1, 1: DSRAM
            a = (k == 0) ? 32'h4000 + 32'h200 : 32'h10000 + 32'h200;
            for (s = 1; s < 16; s = s + 1) begin
                mem_wr(a, 32'hFFFFFFFF, 4'hF);
                mem_wr(a, 32'h11223344, s[3:0]);
                mem_rd_chk(a, 0);
            end
        end
        chk(rdmis == 0, "only strobed bytes change (all 15 strobe patterns)");
        tc_end;

        tc_begin("TC-11.4 BOUNDARIES");
        rdmis = 0;
        mem_wr(32'h3FFC,  32'hB0000001, 4'hF);  mem_wr(32'h4000,  32'hB0000002, 4'hF);
        mem_wr(32'h7FFC,  32'hB0000003, 4'hF);  mem_wr(32'h8000,  32'hB0000004, 4'hF);
        mem_wr(32'hBFFC,  32'hB0000005, 4'hF);  mem_wr(32'hC000,  32'hB0000006, 4'hF);
        mem_wr(32'hFFFC,  32'hB0000007, 4'hF);  mem_wr(32'h10000, 32'hB0000008, 4'hF);
        mem_wr(32'h1FFFC, 32'hB0000009, 4'hF);  mem_wr(32'h0,     32'hB000000A, 4'hF);
        for (c = 0; c < 4; c = c + 1) begin     // writes plus both neighbours
            mem_rd_chk(c * 32'h4000 + 32'h4000 - 4, 0);
            mem_rd_chk(c * 32'h4000 + 32'h4000, 0);
            mem_rd_chk(c * 32'h4000 + 4, 0);
        end
        mem_rd_chk(32'hFFFC, 0); mem_rd_chk(32'h10000, 0); mem_rd_chk(32'h10004, 0);
        mem_rd_chk(32'h1FFFC, 0); mem_rd_chk(32'h1FFF8, 0); mem_rd_chk(32'h0, 0);
        chk(rdmis == 0, "window-edge words and neighbours match the model");
        tc_end;

        tc_begin("TC-11.5 READ_AFTER_WRITE_BACK_TO_BACK");
        rdmis = 0;
        for (i = 0; i < 1000; i = i + 1) begin
            r = $random(seed);
            a = (r[0]) ? (32'h10000 + ({r[16:2], 2'b0} & 32'hFFFC)) : ({r[15:2], 2'b0} & 32'hFFFC);
            mem_wr(a, $random(seed), 4'hF);
            mem_rd_chk(a, 0);
        end
        chk(rdmis == 0, "write then immediate read returns the new value");
        tc_end;

        // =================================================================
        // Group 13 — AXI-Lite handshake robustness
        // =================================================================
        $display("\n===== Group 13: AXI-Lite robustness =====");

        tc_begin("TC-13.0 BREADY_DELAY");
        rdmis = 0;
        for (i = 0; i < 4; i = i + 1) begin
            d = (i == 0) ? 0 : (i == 1) ? 1 : (i == 2) ? 7 : 50;
            model_wr(32'h10000 + 32'h800 + i * 4, 32'hBEEF0000 + d, 4'hF);
            axi_wr(32'h10000 + 32'h800 + i * 4, 32'hBEEF0000 + d, 4'hF, 0, 0, d);
        end
        for (i = 0; i < 4; i = i + 1) mem_rd_chk(32'h10000 + 32'h800 + i * 4, 0);
        chk(rdmis == 0, "writes complete and stick for b_dly 0,1,7,50");
        tc_end;

        tc_begin("TC-13.1 RREADY_DELAY");
        rdmis = 0;
        for (i = 0; i < 4; i = i + 1) begin
            d = (i == 0) ? 0 : (i == 1) ? 1 : (i == 2) ? 7 : 50;
            mem_rd_chk(32'h10000 + 32'h800 + i * 4, d);     // monitor checks rdata stability
        end
        chk(rdmis == 0, "reads return correct data for r_dly 0,1,7,50");
        tc_end;

        tc_begin("TC-13.2 AW_BEFORE_W");
        rdmis = 0;
        model_wr(32'h10000 + 32'h900, 32'hA0A0A0A0, 4'hF);
        axi_wr(32'h10000 + 32'h900, 32'h12345678, 4'hF, 0, 0, 0);   // known old value 0x12345678
        model_wr(32'h10000 + 32'h900, 32'h12345678, 4'hF);
        cnt0 = ld_cnt;
        fork
            axi_wr(32'h10000 + 32'h900, 32'hAAAA5555, 4'hF, 0, 12, 0);  // AW at once, W after 12 clks
            begin repeat (10) @(posedge clk); chk(ld_cnt == cnt0, "no SRAM write while W is missing"); end
        join
        model_wr(32'h10000 + 32'h900, 32'hAAAA5555, 4'hF);
        mem_rd_chk(32'h10000 + 32'h900, 0);
        chk(rdmis == 0, "write completes once both channels present");
        tc_end;

        tc_begin("TC-13.3 W_BEFORE_AW");
        rdmis = 0;
        cnt0 = ld_cnt;
        fork
            axi_wr(32'h10000 + 32'h904, 32'h5555AAAA, 4'hF, 12, 0, 0);  // W at once, AW after 12 clks
            begin repeat (10) @(posedge clk); chk(ld_cnt == cnt0, "no SRAM write while AW is missing"); end
        join
        model_wr(32'h10000 + 32'h904, 32'h5555AAAA, 4'hF);
        mem_rd_chk(32'h10000 + 32'h904, 0);
        chk(rdmis == 0, "write completes once both channels present");
        tc_end;

        tc_begin("TC-13.4 READ_AND_WRITE_SAME_CYCLE");
        rdmis = 0;
        model_wr(32'h10000 + 32'hA00, 32'h0, 4'hF);
        axi_wr(32'h10000 + 32'hA00, 32'h0, 4'hF, 0, 0, 0);
        fork
            axi_wr(32'h10000 + 32'hA00, 32'h600DF00D, 4'hF, 0, 0, 0);
            axi_rd(32'h10000 + 32'hA00, v, 0);
        join
        chk(v === 32'h600DF00D, "read issued with the write sees the new value (write has priority)");
        model_wr(32'h10000 + 32'hA00, 32'h600DF00D, 4'hF);
        mem_rd_chk(32'h10000 + 32'hA00, 0);
        chk(rdmis == 0, "final value correct");
        tc_end;

        tc_begin("TC-13.5 BACK_TO_BACK_MIX");
        rdmis = 0;
        for (i = 0; i < 10000; i = i + 1) begin
            r = $random(seed);
            a = (r[0]) ? (32'h10000 + ({r[17:2], 2'b0} & 32'hFFFC)) : ({r[17:2], 2'b0} & 32'hFFFF);
            if (r[20]) begin
                mem_wrd_rand(a);
            end else begin
                mem_rd_chk(a, r[22:21]);
            end
        end
        chk(rdmis == 0, "10 000 random reads/writes match the scoreboard");
        tc_end;

        // =================================================================
        // Group 12 — load / run / reload flow
        // =================================================================
        $display("\n===== Group 12: load / run / reload =====");

        tc_begin("TC-12.0 HELLO_LOAD_RUN");
        run_hello_check(0);
        tc_end;

        tc_begin("TC-12.1 RELOAD_WHILE_RUNNING");
        flow(1);                                // uart_echo
        do_release;
        wait_uart(1, 100000);
        chk(uart_len >= 1 && uart_buf[0] === 8'h3E, "echo program is running ('>')");
        run_hello_check(1);                     // RUN=0 while echo runs, then hello
        tc_end;

        tc_begin("TC-12.2 PERIPHERALS_RESET_BY_RUN0");
        flow(1);
        do_release;
        wait_uart(1, 100000);
        uart_send("A");
        n = 0; while (uart_len < 2 && n < 20000) begin @(posedge clk); n = n + 1; end
        chk(uart_len == 2 && uart_buf[1] === 8'h41, "echo returned 'A'");
        chk(dut.plic0.enable[0] !== 8'h00, "pre-reset: PLIC enable[0] is non-zero (probe has teeth)");
        chk(dut.uart0.irq_en !== 2'b00,    "pre-reset: UART IRQ_EN is non-zero");
        chk(dut.timer0.mtime !== 64'd0,    "pre-reset: mtime is running");
        do_hold;
        repeat (20) @(posedge clk);
        chk(dut.plic0.enable[0] === 8'h00, "RUN=0 cleared PLIC enables");
        chk(dut.uart0.irq_en === 2'b00,    "RUN=0 cleared UART IRQ_EN");
        chk(dut.timer0.mtime === 64'd0,    "RUN=0 cleared mtime");
        chk(dut.uart0.baud_div === 16'd434, "RUN=0 restored the default baud divisor");
        chk(uart_tx === 1'b1,              "UART TX idle");
        run_hello_check(2);
        tc_end;

        tc_begin("TC-12.3 LAUNCH_FLAGS_CLEARED");
        do_hold;                                // after TC-12.2's hello run
        v = 0;
        for (i = 0; i < 4; i = i + 1) begin axi_rd(32'h10000 + 32'h4000 + i * 4, v2, 0); v = v | v2; end
        chk(v !== 32'd0, "core 0 set launch flags during the previous run (check has teeth)");
        clear_flags;
        run_hello_check(3);
        tc_end;

        tc_begin("TC-12.4 DATA_SECTIONS_LOADED");
        run_data_check;
        tc_end;

        tc_begin("TC-12.5 PER_CORE_IMAGES");
        do_hold; flush_uart;
        load_core(0, 0); load_core(1, 3); load_core(2, 3); load_core(3, 0);
        clear_flags;
        do_release;
        wait_uart(54, 200000);
        chk(uart_len == 54, "54 bytes: only cores 0 and 3 print");
        chk(has_hello(0) && has_hello(3), "Core 0 and Core 3 messages present");
        chk(!has_hello(1) && !has_hello(2), "no message from the spin-loop cores");
        chk(trap == 4'b0000, "no trap");
        tc_end;

        tc_begin("TC-12.6 SHORT_THEN_LONG_IMAGE");
        do_hold; flush_uart;
        for (c = 0; c < 4; c = c + 1) load_core(c, 0);       // long image
        for (c = 0; c < 4; c = c + 1) load_core(c, 3);       // 1-word spin over it, tail NOT cleared
        clear_flags;
        axi_rd(32'h4, v, 0);
        chk(v === img_hello[1], "tail of the previous image stays in ISRAM (loader does not zero it)");
        do_release;
        repeat (20000) @(posedge clk);
        chk(uart_len == 0, "no output: the stale tail is never executed");
        chk(trap == 4'b0000, "no trap");
        tc_end;

        tc_begin("TC-12.7 REPEAT_RELOAD");
        for (i = 0; i < 20; i = i + 1) begin
            if (i % 2 == 0) run_hello_check(i); else run_data_check;
        end
        tc_end;

        tc_begin("TC-12.8 RESET_DURING_LOAD");
        do_hold; load_spin_all; do_release;                  // RUN = 1, cores spinning
        tolerate = 1;
        fork
            begin
                for (w = 3000; w < 3300; w = w + 1) axi_wr(32'h0 + w * 4, 32'hAB000000 + w, 4'hF, 0, 0, 0);
            end
            begin
                repeat (700) @(posedge clk);
                aresetn = 0; repeat (3) @(posedge clk); aresetn = 1;
            end
        join
        tolerate = 0;
        awvalid = 0; wvalid = 0; bready = 0; arvalid = 0; rready = 0;
        repeat (10) @(posedge clk);
        axi_rd(32'h20004, rd, 0);
        chk(rd === 32'd0, "RUN returned to RUN_DEFAULT (0) after loader reset");
        repeat (4) @(posedge clk);
        chk(core_resetn === 1'b0, "cores are in reset again");
        axi_rd(32'h20000, rd, 0); chk(rd === 32'h4D435031, "loader answers after reset");
        run_hello_check(4);
        tc_end;

        // =================================================================
        // Group 14 — loading while the cores run (observations)
        // =================================================================
        $display("\n===== Group 14: load while RUN=1 (observations) =====");

        tc_begin("TC-14.0 LOAD_WHILE_RUN1_DSRAM");
        do_hold;
        for (c = 0; c < 4; c = c + 1) load_core(c, 4);        // DSRAM hammer program
        do_release;
        repeat (200) @(posedge clk);
        axi_rd(32'h10000 + 32'h100, v, 0);
        repeat (100) @(posedge clk);
        axi_rd(32'h10000 + 32'h100, v2, 0);
        chk(v !== v2, "cores are hammering DSRAM 0x100 (check has teeth)");
        mism_info = 0;
        for (i = 0; i < 32; i = i + 1) begin
            axi_wr(32'h10000 + 32'h800 + i * 4, 32'hFEED0000 + i, 4'hF, 0, 0, 0);
            axi_rd(32'h10000 + 32'h800 + i * 4, v, 0);
            if (v !== 32'hFEED0000 + i) mism_info = mism_info + 1;
        end
        $display("    INFO: DSRAM access from the loader during RUN=1: %0d/32 read-backs differ", mism_info);
        chk(trap == 4'b0, "no trap caused by the loader accesses");
        tc_end;

        tc_begin("TC-14.1 LOAD_WHILE_RUN1_ISRAM");
        mism_info = 0;
        for (i = 0; i < 32; i = i + 1) begin
            axi_wr(32'h8000 + 32'h200 + i * 4, 32'hFACE0000 + i, 4'hF, 0, 0, 0);   // core 2, past the loop
            axi_rd(32'h8000 + 32'h200 + i * 4, v, 0);
            if (v !== 32'hFACE0000 + i) mism_info = mism_info + 1;
        end
        $display("    INFO: ISRAM access from the loader during RUN=1: %0d/32 read-backs differ", mism_info);
        chk(trap == 4'b0, "no trap, cores keep running");
        do_hold;
        tc_end;

        // =================================================================
        $display("\n==== %0d TCs passed, %0d failed ====", npass, nfail);
        if (errors == 0 && nfail == 0) $display("RESULT: PASS");
        else                           $display("RESULT: FAIL (%0d errors)", errors);
        $finish;
    end

    // Random write helper for TC-13.5 (random delays)
    task mem_wrd_rand(input [31:0] addr);
        integer q;
        reg [31:0] dv;
        begin
            q  = $random(seed);
            dv = $random(seed);
            model_wr(addr, dv, 4'hF);
            axi_wr(addr, dv, 4'hF, q[1:0], q[3:2], q[5:4]);
        end
    endtask

    // Watchdog
    initial begin
        #2_000_000_000;
        $display("RESULT: FAIL (timeout)");
        $finish;
    end

endmodule
