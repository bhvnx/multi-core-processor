# ============================================================================
# post_bitstream.tcl — impl_1 hook: publish the new bitstream to fpga/out/
#
# Registered by create_project.tcl as the write_bitstream tcl.post script, so
# it runs after every bitstream build, GUI or batch, in any project made from
# create_project.tcl.  Vivado runs it inside the run directory
# (<project>/<name>.runs/impl_1), where the bitstream has just been written.
#
# Copies into fpga/out/ (the defaults of sw/tools/load.tcl):
#   <top>.bit     -> multi_core_top.bit
#   ps7_init.tcl  -> ps7_init.tcl
# ============================================================================

set repo_dir [file normalize [file join [file dirname [info script]] ..]]
set out_dir  [file join $repo_dir fpga out]
file mkdir $out_dir

# Bitstream just written by this run
set top [get_property TOP [current_design]]
set bit [file join [pwd] $top.bit]
if {![file exists $bit]} { error "post_bitstream: $bit not found" }
file copy -force $bit [file join $out_dir multi_core_top.bit]
puts "post_bitstream: copied $bit -> $out_dir/multi_core_top.bit"

# ps7_init.tcl from the PS7 IP of this project (run dir is <name>.runs/impl_1)
set ps7_init [lindex [glob -nocomplain [file join [pwd] .. .. *.gen \
    sources_1 bd ps_sys ip * ps7_init.tcl]] 0]
if {$ps7_init ne ""} {
    file copy -force $ps7_init [file join $out_dir ps7_init.tcl]
    puts "post_bitstream: copied ps7_init.tcl -> $out_dir/ps7_init.tcl"
} else {
    puts "WARNING: post_bitstream: ps7_init.tcl not found, fpga/out/ps7_init.tcl not updated"
}
