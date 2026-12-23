# ============================================================================
# load.tcl — load and run a program on the multi-core PicoRV32 over JTAG
#
#   xsdb sw/tools/load.tcl -imem hello.bin [-dmem hello.dmem.bin] [options]
#
# What it does (hardware: rtl/axi_loader.v, see docs/jtag_loader.md):
#   1. programs the FPGA with the fixed bitstream and initialises the Zynq PS
#      (skipped with -skip_init when the board is already set up)
#   2. holds the four PicoRV32 cores in reset
#   3. writes the instruction image into every core's ISRAM, the data image
#      into the shared DSRAM and clears the core launch flags
#   4. reads everything back and compares (-noverify to skip)
#   5. releases the cores; program output appears on the UART (PMOD JE)
#
# The bitstream/XSA never changes between programs - only the images do.
#
# Options
#   -imem  <file>      instruction image, loaded into all four cores   (.bin)
#   -imem0..-imem3 <f> per-core override of -imem
#   -dmem  <file>      data image (.rodata/.data), written at -dmem_base
#   -dmem_base <addr>  DSRAM byte address of the data image (default 0x4010,
#                      must match DSRAM ORIGIN in sw/common/linker.ld)
#   -noload            do not write images; just clear flags and restart
#   -hold              leave the cores in reset after loading
#   -watch <seconds>   after release, poll the core trap flags for N seconds
#   -skip_init         do not program the FPGA / run ps7_init
#   -noverify          skip the read-back comparison
#   -bit <file>        bitstream   (default fpga/out/multi_core_top.bit)
#   -ps7init <file>    ps7_init.tcl (default fpga/out/ps7_init.tcl)
#   -url <host:port>   hw_server to connect to (default: local)
# ============================================================================

set script_dir [file dirname [file normalize [info script]]]
set repo_dir   [file normalize [file join $script_dir .. ..]]

# ---- Hardware constants (keep in sync with rtl/axi_loader.v) -----------------
set AXI_BASE   0x40000000
set OFF_ISRAM  0x00000     ;# + core * 0x4000
set OFF_DSRAM  0x10000
set OFF_ID     0x20000
set OFF_CTRL   0x20004
set OFF_STATUS 0x20008
set OFF_ISZ    0x2000C
set OFF_DSZ    0x20010
set ID_VALUE   0x4D435031
set FLAGS_OFF  0x4000     ;# launch flags in DSRAM (HW/FW spec 3.4)

# ---- Options -------------------------------------------------------------------
array set opt {
    imem "" dmem "" dmem_base 0x4010 noload 0 hold 0 watch 0
    skip_init 0 noverify 0 url ""
}
set opt(bit)     [file join $repo_dir fpga out multi_core_top.bit]
set opt(ps7init) [file join $repo_dir fpga out ps7_init.tcl]
for {set c 0} {$c < 4} {incr c} { set opt(imem$c) "" }

proc usage {} {
    puts "usage: xsdb load.tcl -imem <prog.bin> \[-dmem <prog.dmem.bin>\] \[-dmem_base 0x4010\]"
    puts "       \[-noload\] \[-hold\] \[-watch <sec>\] \[-skip_init\] \[-noverify\]"
    puts "       \[-bit f\] \[-ps7init f\] \[-url host:port\]"
    exit 2
}

set args $argv
while {[llength $args] > 0} {
    set a [string trimleft [lindex $args 0] -]
    set args [lrange $args 1 end]
    switch -regexp -- $a {
        {^(noload|hold|skip_init|noverify)$} { set opt($a) 1 }
        {^(imem[0-3]?|dmem|dmem_base|watch|bit|ps7init|url)$} {
            if {[llength $args] == 0} { puts "missing value for -$a"; usage }
            set opt($a) [lindex $args 0]
            set args [lrange $args 1 end]
        }
        default { puts "unknown option -$a"; usage }
    }
}
if {!$opt(noload)} {
    set have 0
    foreach k {imem imem0 imem1 imem2 imem3} { if {$opt($k) ne ""} { set have 1 } }
    if {!$have} { puts "no instruction image given (-imem)"; usage }
}

# ---- Helpers --------------------------------------------------------------------
proc fail {msg} { puts "ERROR: $msg"; catch {disconnect}; exit 1 }

proc axi {off} { return [format 0x%08X [expr {$::AXI_BASE + $off}]] }

proc rd32 {addr} {
    return [expr {[lindex [mrd -force -value $addr] 0] & 0xFFFFFFFF}]
}
proc wr32 {addr val} { mwr -force $addr $val }

# Copy a binary, padded with zeros to a whole number of words
proc padded_copy {file} {
    set n [file size $file]
    set tmp [file join [pwd] .load_[pid]_[file tail $file].pad]
    set in [open $file rb]; set data [read $in]; close $in
    append data [string repeat \x00 [expr {(4 - $n % 4) % 4}]]
    set out [open $tmp wb]; puts -nonewline $out $data; close $out
    return $tmp
}

# Write an image and optionally verify it by reading it back
proc write_image {name file addr verify} {
    set n [file size $file]
    if {$n == 0} { puts "  $name: empty, skipped"; return }
    set tmp [padded_copy $file]
    set words [expr {([file size $tmp])/4}]
    puts [format "  %-8s %6d bytes -> %s" $name $n $addr]
    dow -data $tmp $addr
    if {$verify} {
        set rb [file join [pwd] .load_[pid]_readback.bin]
        mrd -force -bin -file $rb $addr $words
        set f1 [open $tmp rb]; set d1 [read $f1]; close $f1
        set f2 [open $rb rb];  set d2 [read $f2]; close $f2
        file delete $rb
        if {$d1 ne $d2} {
            file delete $tmp
            fail "read-back mismatch for $name at $addr"
        }
    }
    file delete $tmp
}

# ---- Connect, program, initialise ---------------------------------------------------
if {$opt(url) ne ""} { connect -url $opt(url) } else { connect }

if {!$opt(skip_init)} {
    foreach f [list $opt(bit) $opt(ps7init)] {
        if {![file exists $f]} {
            fail "$f not found (build it with: vivado -mode batch -source fpga/build.tcl)"
        }
    }
    puts "Programming FPGA: $opt(bit)"
    targets -set -nocase -filter {name =~ "xc7z*"}
    fpga -file $opt(bit)
    puts "Initialising PS: $opt(ps7init)"
    targets -set -nocase -filter {name =~ "arm*#0"}
    source $opt(ps7init)
    ps7_init
    ps7_post_config
} else {
    targets -set -nocase -filter {name =~ "arm*#0"}
}
catch {configparams force-mem-accesses 1}

# ---- Check the loader is there -------------------------------------------------------
if {[catch {set id [rd32 [axi $OFF_ID]]} err]} {
    fail "no response from the loader at [axi $OFF_ID] ($err).\
          Is the multi_core_top bitstream loaded and the PS initialised? Try without -skip_init."
}
if {$id != $ID_VALUE} {
    fail [format "loader ID is 0x%08X, expected 0x%08X - wrong bitstream?" $id $ID_VALUE]
}
set isram_bytes [rd32 [axi $OFF_ISZ]]
set dsram_bytes [rd32 [axi $OFF_DSZ]]
puts "Loader found: ISRAM $isram_bytes B per core, DSRAM $dsram_bytes B"

# ---- Hold the cores, load -------------------------------------------------------------
wr32 [axi $OFF_CTRL] 0
if {[rd32 [axi $OFF_CTRL]] != 0} { fail "could not hold the cores in reset" }
puts "Cores held in reset."

set verify [expr {!$opt(noverify)}]
if {!$opt(noload)} {
    puts "Loading:"
    for {set c 0} {$c < 4} {incr c} {
        set f $opt(imem$c)
        if {$f eq ""} { set f $opt(imem) }
        if {$f eq ""} { continue }
        if {![file exists $f]} { fail "$f not found" }
        if {[file size $f] > $isram_bytes} {
            fail "$f is [file size $f] bytes; ISRAM holds $isram_bytes"
        }
        write_image "core$c" $f [axi [expr {$OFF_ISRAM + $c * 0x4000}]] $verify
    }
    if {$opt(dmem) ne ""} {
        if {![file exists $opt(dmem)]} { fail "$opt(dmem) not found" }
        set base [expr {$opt(dmem_base)}]
        if {$base < 0x4010} { fail "-dmem_base must be >= 0x4010 (stacks and launch flags below)" }
        if {$base + [file size $opt(dmem)] > $dsram_bytes} { fail "data image does not fit in DSRAM" }
        write_image "data" $opt(dmem) [axi [expr {$OFF_DSRAM + $base}]] $verify
    }
}

# Launch flags must be 0 or the secondary cores would skip the boot handshake
mwr -force [axi [expr {$OFF_DSRAM + $FLAGS_OFF}]] {0 0 0 0}
puts "Launch flags cleared."

# ---- Release -------------------------------------------------------------------------------
if {$opt(hold)} {
    puts "Done. Cores left in reset (-hold)."
} else {
    wr32 [axi $OFF_CTRL] 1
    if {[rd32 [axi $OFF_CTRL]] != 1} { fail "could not release the cores" }
    puts "Cores running. UART output: PMOD JE1 (TX), 115200 8N1."

    if {$opt(watch) > 0} {
        set end [expr {[clock milliseconds] + int($opt(watch) * 1000)}]
        set last ""
        while {[clock milliseconds] < $end} {
            set st [rd32 [axi $OFF_STATUS]]
            set now [format "trap(core3..0)=%04b" [expr {$st & 0xF}]]
            if {$now ne $last} { puts "  $now"; set last $now }
            after 200
        }
        if {([rd32 [axi $OFF_STATUS]] & 0xF) != 0} {
            puts "WARNING: at least one core trapped (illegal instruction / misaligned access)."
        }
    }
}
disconnect
exit 0
