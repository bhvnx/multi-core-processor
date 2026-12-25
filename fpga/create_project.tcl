# ============================================================================
# create_project.tcl — Vivado 2022.x project for multi-core PicoRV32
#                      Target: Digilent Zybo Z7-20 (xc7z020clg400-1)
#
# Usage (Vivado Tcl console or batch mode):
#   cd <repo_root>
#   vivado -mode batch -source fpga/create_project.tcl
#   -- or --
#   source fpga/create_project.tcl   (from Vivado Tcl console)
#
# For an unattended build that also exports the XSA, bitstream and ps7_init
# for the JTAG loader, use fpga/build.tcl instead.
# ============================================================================

set project_name "multi_core_top"
if {![info exists project_dir]} { set project_dir "./vivado_project" }
set part         "xc7z020clg400-1"

# Create project
create_project $project_name $project_dir -part $part -force

# Set project properties
set_property simulator_language Verilog [current_project]
set_property target_language    Verilog [current_project]

# ---------------------------------------------------------------------------
# RTL sources
# ---------------------------------------------------------------------------
# Verilog header (memory_map.vh) is in rtl/ — add as include dir
set_property include_dirs [list [file normalize rtl]] [current_fileset]

# Add all RTL files
add_files -norecurse [glob rtl/*.v]

# FPGA wrapper (top_zybo.v)
add_files -norecurse [list fpga/top_zybo.v]

# Mark picorv32.v as not needing synthesis warnings about Xilinx primitives
set_property file_type {Verilog} [get_files rtl/picorv32.v]

# ---------------------------------------------------------------------------
# Optional instruction SRAM image ($readmemh format, one 32-bit word per line)
#   Batch : vivado -mode batch -source fpga/create_project.tcl -tclargs <file>
#   GUI   : set isram_init <file>; source fpga/create_project.tcl
# Without it the instruction SRAMs are left empty.
# ---------------------------------------------------------------------------
if {[llength $argv] > 0} { set isram_init [lindex $argv 0] }
if {[info exists isram_init] && $isram_init ne ""} {
    set isram_path [file normalize $isram_init]
    if {![file exists $isram_path]} {
        error "Instruction SRAM image not found: $isram_path"
    }
    add_files -norecurse [list $isram_path]
    set_property file_type {Memory File} [get_files $isram_path]
    set_property generic "ISRAM_INIT_FILE=\"$isram_path\"" [current_fileset]
}

# ---------------------------------------------------------------------------
# Zynq PS block design (JTAG access path to the SRAMs / core reset)
# ---------------------------------------------------------------------------
source [file join [file dirname [info script]] create_bd.tcl]

# ---------------------------------------------------------------------------
# Constraints
# ---------------------------------------------------------------------------
add_files -fileset constrs_1 -norecurse fpga/zybo_z7.xdc

# ---------------------------------------------------------------------------
# Top module
# ---------------------------------------------------------------------------
set_property top top_zybo [current_fileset]
update_compile_order -fileset sources_1

# ---------------------------------------------------------------------------
# Synthesis settings
# ---------------------------------------------------------------------------
set_property strategy "Vivado Synthesis Defaults" [get_runs synth_1]
# Flatten hierarchy: "none" preserves hierarchy for ILA insertion later
set_property STEPS.SYNTH_DESIGN.ARGS.FLATTEN_HIERARCHY none \
    [get_runs synth_1]

# ---------------------------------------------------------------------------
# Implementation settings
# ---------------------------------------------------------------------------
set_property strategy "Performance_ExplorePostRoutePhysOpt" [get_runs impl_1]

# After every bitstream build (GUI or batch), copy the bitstream and
# ps7_init.tcl into fpga/out/, where sw/tools/load.tcl looks for them
set_property STEPS.WRITE_BITSTREAM.TCL.POST \
    [file normalize [file join [file dirname [info script]] post_bitstream.tcl]] \
    [get_runs impl_1]

# ---------------------------------------------------------------------------
# Optional: launch synthesis now (comment out to open GUI first)
# ---------------------------------------------------------------------------
# launch_runs synth_1 -jobs 4
# wait_on_run synth_1
# if {[get_property PROGRESS [get_runs synth_1]] != "100%"} {
#     error "Synthesis failed"
# }
# launch_runs impl_1 -to_step write_bitstream -jobs 4
# wait_on_run impl_1

# ---------------------------------------------------------------------------
# Open GUI (fpga/build.tcl sets skip_gui for unattended builds)
# ---------------------------------------------------------------------------
if {![info exists skip_gui]} { start_gui }
