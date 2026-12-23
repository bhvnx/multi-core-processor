# ============================================================================
# create_bd.tcl — block design "ps_sys": Zynq PS7 + AXI4-Lite master port
#
# The PS exists only to give the JTAG cable (XSDB) a path into the PL: its
# M_AXI_GP0 reaches rtl/axi_loader.v at 0x4000_0000, which reads/writes the
# instruction and data SRAMs and releases the cores.
#
#   PS7 M_AXI_GP0 (AXI3) -> SmartConnect -> M_AXI (AXI4-Lite, external)
#
# The AXI clock is the PL's 50 MHz core clock (port "clk"), not FCLK_CLK0, so
# the loader and the cores share one clock domain.
#
# The PS is configured with the minimum needed for JTAG access: DDR and all
# MIO peripherals are disabled so ps7_init cannot fail on board-specific DDR
# settings.  To use DDR / Linux later, apply the Zybo Z7 board preset instead.
#
# Run inside an open Vivado project.  Creates ps_sys.bd, generates its
# wrapper (ps_sys_wrapper) and adds it to sources_1.
# ============================================================================

set bd_name ps_sys
create_bd_design $bd_name

# ---- Processing system ------------------------------------------------------
set ps [create_bd_cell -type ip -vlnv xilinx.com:ip:processing_system7 ps7]
set_property -dict [list \
    CONFIG.PCW_USE_M_AXI_GP0              {1} \
    CONFIG.PCW_UIPARAM_DDR_ENABLE         {0} \
    CONFIG.PCW_FPGA0_PERIPHERAL_FREQMHZ   {50} \
    CONFIG.PCW_EN_CLK0_PORT               {1} \
    CONFIG.PCW_EN_RST0_PORT               {1} \
] $ps

# ---- AXI3 -> AXI4-Lite -------------------------------------------------------
set sc [create_bd_cell -type ip -vlnv xilinx.com:ip:smartconnect sc]
set_property -dict [list CONFIG.NUM_SI {1} CONFIG.NUM_MI {1}] $sc

# ---- Reset synchroniser (PS reset, released only once the MMCM is locked) ---
set rst [create_bd_cell -type ip -vlnv xilinx.com:ip:proc_sys_reset rst]

# ---- External ports ------------------------------------------------------------
set clk_p    [create_bd_port -dir I -type clk -freq_hz 50000000 clk]
set locked_p [create_bd_port -dir I locked]
set arstn_p  [create_bd_port -dir O -type rst aresetn]
set m_axi    [create_bd_intf_port -mode Master \
                  -vlnv xilinx.com:interface:aximm_rtl:1.0 M_AXI]
set_property -dict [list CONFIG.PROTOCOL {AXI4LITE} \
                         CONFIG.FREQ_HZ  {50000000}] $m_axi
set_property CONFIG.ASSOCIATED_BUSIF {M_AXI} $clk_p

# PS dedicated pins (MIO, PS_CLK, PS_PORB, PS_SRSTB, ...)
make_bd_intf_pins_external [get_bd_intf_pins ps7/FIXED_IO]
set_property name FIXED_IO [get_bd_intf_ports FIXED_IO_0]
if {[llength [get_bd_intf_pins -quiet ps7/DDR]] > 0 && \
    [get_property CONFIG.PCW_UIPARAM_DDR_ENABLE $ps] == 1} {
    make_bd_intf_pins_external [get_bd_intf_pins ps7/DDR]
}

# ---- Connections --------------------------------------------------------------
connect_bd_net $clk_p [get_bd_pins ps7/M_AXI_GP0_ACLK]
connect_bd_net $clk_p [get_bd_pins sc/aclk]
connect_bd_net $clk_p [get_bd_pins rst/slowest_sync_clk]
connect_bd_net $locked_p [get_bd_pins rst/dcm_locked]
connect_bd_net [get_bd_pins ps7/FCLK_RESET0_N] [get_bd_pins rst/ext_reset_in]
connect_bd_net [get_bd_pins rst/peripheral_aresetn] [get_bd_pins sc/aresetn]
connect_bd_net [get_bd_pins rst/peripheral_aresetn] $arstn_p
connect_bd_intf_net [get_bd_intf_pins ps7/M_AXI_GP0] [get_bd_intf_pins sc/S00_AXI]
connect_bd_intf_net [get_bd_intf_pins sc/M00_AXI] $m_axi

# ---- Address map: 256 KB loader window at 0x4000_0000 ---------------------------
assign_bd_address -offset 0x40000000 -range 256K -force \
    -target_address_space [get_bd_addr_spaces ps7/Data] \
    [get_bd_addr_segs M_AXI/Reg]

validate_bd_design
save_bd_design

set bd_file [get_files ${bd_name}.bd]
make_wrapper -files $bd_file -top
add_files -norecurse [file normalize \
    [file join [get_property DIRECTORY [current_project]] \
        [current_project].gen sources_1 bd $bd_name hdl ${bd_name}_wrapper.v]]
generate_target all $bd_file
