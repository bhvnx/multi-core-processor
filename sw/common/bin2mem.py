#!/usr/bin/env python3
"""bin2mem.py — convert a raw binary image to a $readmemh memory file.

Output: one 32-bit little-endian word per line, 8 hex digits, no prefix.
This is the format sram.v's INIT_FILE expects (Vivado and simulators).

Usage: python bin2mem.py <input.bin> <output.mem>
"""
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit("Usage: bin2mem.py <input.bin> <output.mem>")
    data = open(sys.argv[1], "rb").read()
    data += b"\x00" * (-len(data) % 4)  # pad to a whole word
    with open(sys.argv[2], "w", newline="\n") as f:
        for i in range(0, len(data), 4):
            f.write("%08x\n" % int.from_bytes(data[i:i + 4], "little"))


if __name__ == "__main__":
    main()
