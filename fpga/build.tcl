# ============================================================================
# build.tcl — unattended build: project -> bitstream -> XSA + loader files
#
# Usage (from the repo root):
#   vivado -mode batch -source fpga/build.tcl
#   vivado -mode batch -source fpga/build.tcl -tclargs standalone.mem   (optional
#       ISRAM image baked into the bitstream; the board then runs it at power-up)
#
# Outputs in fpga/out/:
#   multi_core_top.xsa   hardware platform (Vitis / XSDB)
#   multi_core_top.bit   bitstream
#   ps7_init.tcl         PS initialisation used by sw/tools/load.tcl
#
# The Vivado project is created in ./vivado_build (not ./vivado_project, so an
# existing project is left alone).  Re-run this only when the hardware changes;
# firmware engineers never need to.
# ============================================================================

set skip_gui    1
set project_dir "./vivado_build"
set out_dir     [file normalize fpga/out]
file mkdir $out_dir

source fpga/create_project.tcl

launch_runs synth_1 -jobs 4
wait_on_run synth_1
if {[get_property PROGRESS [get_runs synth_1]] != "100%"} { error "Synthesis failed" }

launch_runs impl_1 -to_step write_bitstream -jobs 4
wait_on_run impl_1
if {[get_property PROGRESS [get_runs impl_1]] != "100%"} { error "Implementation failed" }

open_run impl_1
puts "WNS [get_property SLACK [get_timing_paths -max_paths 1 -setup]] ns"

set bit [file join [get_property DIRECTORY [get_runs impl_1]] top_zybo.bit]
file copy -force $bit [file join $out_dir multi_core_top.bit]
write_hw_platform -fixed -force -include_bit \
    -file [file join $out_dir multi_core_top.xsa]

# ps7_init.tcl is produced with the PS7 IP
set ps7_init [lindex [glob -nocomplain -directory \
    [file join $project_dir multi_core_top.gen sources_1 bd ps_sys ip] \
    */ps7_init.tcl] 0]
if {$ps7_init eq ""} { error "ps7_init.tcl not found" }
file copy -force $ps7_init [file join $out_dir ps7_init.tcl]
puts "Wrote $out_dir: multi_core_top.xsa, multi_core_top.bit, ps7_init.tcl"
