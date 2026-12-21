# ============================================================================
# zybo_z7.xdc — Zybo Z7-20 (xc7z020clg400-1) constraints
#
# Pin assignments from Digilent Zybo-Z7-20-Master.xdc rev B.
# Verify against your own master XDC before bitstream generation.
# ============================================================================

# ----------------------------------------------------------------------------
# Clock — 125 MHz crystal oscillator
# ----------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN K17 IOSTANDARD LVCMOS33} [get_ports sysclk]
create_clock -period 8.000 -name sysclk -waveform {0.000 4.000} [get_ports sysclk]

# 50 MHz MMCM output: Vivado derives it from the MMCM settings automatically;
# this only renames the derived clock to clk50 (no -source/-multiply/-divide,
# which would override the derivation and trigger Timing 38-3).
create_generated_clock -name clk50 [get_pins mmcm_inst/CLKOUT0]

# ----------------------------------------------------------------------------
# Reset — BTN0 (active-high)
# ----------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN K18 IOSTANDARD LVCMOS33} [get_ports btn0]
set_false_path -from [get_ports btn0]

# ----------------------------------------------------------------------------
# UART — PMOD JE (JE1 = TX, JE2 = RX)
# Connect JE1 → CP2104 TXI and JE2 → CP2104 RXO via jumper wire,
# or use a USB-TTL adapter on these pins.
# ----------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN V12 IOSTANDARD LVCMOS33} [get_ports uart_tx]
set_property -dict {PACKAGE_PIN W16 IOSTANDARD LVCMOS33} [get_ports uart_rx]

# UART runs at 115200 baud — I/O timing is not performance-critical
set_output_delay -clock clk50 -max 2.0 [get_ports uart_tx]
set_output_delay -clock clk50 -min 0.0 [get_ports uart_tx]
set_input_delay  -clock clk50 -max 2.0 [get_ports uart_rx]
set_input_delay  -clock clk50 -min 0.0 [get_ports uart_rx]

# ----------------------------------------------------------------------------
# Trap outputs → onboard LEDs LD0–LD3
# ----------------------------------------------------------------------------
set_property -dict {PACKAGE_PIN M14 IOSTANDARD LVCMOS33} [get_ports {led[0]}]
set_property -dict {PACKAGE_PIN M15 IOSTANDARD LVCMOS33} [get_ports {led[1]}]
set_property -dict {PACKAGE_PIN G14 IOSTANDARD LVCMOS33} [get_ports {led[2]}]
set_property -dict {PACKAGE_PIN D18 IOSTANDARD LVCMOS33} [get_ports {led[3]}]

set_output_delay -clock clk50 -max 2.0 [get_ports {led[*]}]
set_output_delay -clock clk50 -min 0.0 [get_ports {led[*]}]

# ----------------------------------------------------------------------------
# Bitstream settings
# ----------------------------------------------------------------------------
set_property BITSTREAM.GENERAL.COMPRESS TRUE  [current_design]
set_property BITSTREAM.CONFIG.UNUSEDPIN PULLDOWN [current_design]
