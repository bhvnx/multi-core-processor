# Makefile — uart_echo: interrupt-driven UART RX echo
#
#   make           build uart_echo.elf / .bin / .dmem.bin / .mem
#   make load      run it on the board over JTAG (docs/jtag_loader.md)
#   make clean
#
# ../../common/irq.c provides the irq_handler() dispatcher (PLIC claim/ack).

TARGET = uart_echo
SRCS   = main.c ../../common/irq.c
include ../../common/app.mk
