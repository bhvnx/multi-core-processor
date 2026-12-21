# Multi-Core PicoRV32 — Detailed Design Specification

> Source of truth for HW/FW interface details. See `README.md` for the overview and block diagram.
> Reference spec: `RISCV_HW_FW_Interface_Spec_v1.2.docx` (DRAFT 1.1, 2026-10-27, Bhavana HW / Brunda FW)

---

## 1. PicoRV32 Core Configuration

Each of the 4 cores is an instance of `picorv32` from [rtl/picorv32.v](../rtl/picorv32.v).

| Parameter | Value | Reason |
|---|---|---|
| `ENABLE_REGS_16_31` | 1 | Full RV32I register file |
| `ENABLE_MUL` | 1 | Software multiply support |
| `ENABLE_DIV` | 1 | Software divide support |
| `ENABLE_IRQ` | 1 | Per-core interrupt handling |
| `ENABLE_IRQ_TIMER` | 0 | Disabled for now; IRQ[1] kept reserved so the built-in timer can be enabled later without renumbering |
| `CATCH_MISALIGN` | 1 | Trap misaligned accesses |
| `CATCH_ILLINSN` | 1 | Trap illegal instructions |
| `COMPRESSED_ISA` | 0 | RV32I only (no RVC) |
| `PROGADDR_RESET` | TBD | Per-core boot address |
| `STACKADDR` | TBD | Per-core stack pointer |

Each core drives the standard PicoRV32 memory bus:
- **Request:** `mem_valid`, `mem_addr`, `mem_wdata`, `mem_wstrb`, `mem_instr`
- **Response:** `mem_ready`, `mem_rdata`

---

## 2. Bus Arbiter

[rtl/bus_arbiter.v](../rtl/bus_arbiter.v) sits between the 4 cores and the single shared memory port.

### Inputs
- 4× `mem_valid` — one per core indicating a pending memory request
- 4× `mem_addr[31:0]` — address from each core
- 4× `mem_wdata[31:0]` — write data from each core
- 4× `mem_wstrb[3:0]` — write strobes from each core
- 4× `mem_instr` — instruction-fetch flag from each core
- `mem_ready` — acknowledgement from downstream (via addr decoder)

### Outputs
- 4× `mem_ready` — forwarded ready signal to the selected core (others held low)
- `grant_id[1:0]` — index of the core currently holding the bus (fed to addr_decoder for Core ID register)
- `mem_valid` — forwarded to addr decoder (high when any core is granted and requesting)
- `mem_addr[31:0]`, `mem_wdata[31:0]`, `mem_wstrb[3:0]`, `mem_instr` — muxed from the granted core
- `mem_rdata[31:0]` — broadcast from downstream to all cores (only the granted core acts on it)

### Arbitration Policy

**Round-Robin:**

The arbiter cycles through cores 0→1→2→3→0. A core is skipped if `mem_valid == 0`. The pointer advances only after the current grant completes (`mem_ready` asserted).

```
Priority pointer: next_grant
On each completed transaction:
  scan from (next_grant + 1) mod 4 onwards
  grant to first core with mem_valid == 1
  update next_grant
```

**Properties:**
- Starvation-free: every core is guaranteed service within 4 transactions
- No priority inversion between cores
- Single-cycle grant decision (combinational priority logic)

**Future policies (not in scope for v1):** weighted round-robin, LRU, fixed priority with aging

---

## 3. Address Decoder

[rtl/addr_decoder.v](../rtl/addr_decoder.v) sits between the bus arbiter output and all downstream targets.

### What it does
1. Decodes `in_addr` into a one-hot target select
2. Gates each target's `mem_valid` so only the selected target sees a request
3. Muxes `mem_ready` / `mem_rdata` back to the arbiter from the responding target

Address, wdata, and wstrb are shared wires — each target receives the same signals; only valid is gated. Targets use `in_addr[7:0]` as their register offset.

### Special handling
- **Core ID** (`0xFFFF_FFFC`) — handled inline; returns `grant_id` (the granted core index) with zero latency. Firmware reads this to get `mhartid`.
- **GPIO stub** (`0x1004_0xxx`) — address decoded and acknowledged immediately with `rdata=0`; prevents the Phase-2-reserved block from aliasing into DSRAM.
- **Unmapped addresses** — acknowledged immediately with `rdata=0`; the granted core never hangs.

### Decode conditions

All constants are defined in [rtl/memory_map.vh](../rtl/memory_map.vh).

| Target | Bits compared | Match value |
|---|---|---|
| DSRAM | `addr[31:16]` | `16'h0000` |
| UART | `addr[31:8]` | `24'h10_0000` |
| Timer | `addr[31:8]` | `24'h10_0100` |
| Spinlock | `addr[31:8]` | `24'h10_0200` |
| PLIC | `addr[31:8]` | `24'h10_0300` |
| GPIO | `addr[31:8]` | `24'h10_0400` |
| Core ID | `addr[31:2]` | `30'h3FFF_FFFF` |

---

## 4. Memory Architecture

### Design: distributed instruction SRAMs + one shared data SRAM

Each core has a private instruction SRAM it accesses directly (no arbitration). The shared data SRAM is accessed through the bus arbiter. Routing is done at the per-core level using `mem_instr`:

```
mem_instr == 1  →  routed to that core's private ISRAM
mem_instr == 0  →  routed to bus arbiter → addr decoder → shared DSRAM (or peripherals)
```

Instruction fetches never block data accesses; each core can fetch its next instruction while another core waits for a data response.

### Instruction SRAMs (×4, private)

| Property | Value |
|---|---|
| Width | 32 bits |
| Depth | 16 KB (`SRAM_AWIDTH = 12`, 4K × 32-bit words) |
| Interface | PicoRV32 native (valid/ready) |
| Latency | 1 cycle |
| Arbitration | None — core has exclusive access |

Each core's `PROGADDR_RESET` is `0x0000_0000` locally (the SRAM's own address space starts at zero from the core's perspective).

### Shared Data SRAM (×1)

| Property | Value |
|---|---|
| Width | 32 bits |
| Depth | 64 KB (`SRAM_AWIDTH = 14`, 16K × 32-bit words) |
| Interface | PicoRV32 native (valid/ready) |
| Latency | 1 cycle + arbitration wait |
| Base address | `0x0000_0000` (from arbiter's perspective) |

### Full Address Map

```
Instruction SRAMs (private — each core sees its own):
  0x0000_0000 – 0x0000_3FFF   16 KB  (direct, no arbiter)

Data bus address space (all cores, via arbiter → addr decoder):
  0x0000_0000 – 0x0000_FFFF   64 KB  Shared data SRAM          addr[31:16] == 0x0000
    ├── 0x0000_0000 – 0x0000_0FFF   Core 0 stack / locals
    ├── 0x0000_1000 – 0x0000_1FFF   Core 1 stack / locals
    ├── 0x0000_2000 – 0x0000_2FFF   Core 2 stack / locals
    ├── 0x0000_3000 – 0x0000_3FFF   Core 3 stack / locals
    └── 0x0000_4000 – 0x0000_FFFF   Inter-core shared (mailboxes, IPC)

  0x1000_0000 – 0x1000_00FF  256 B  UART 0 (console)           addr[31:8] == 0x10_0000
  0x1001_0000 – 0x1001_00FF  256 B  System timer (MTIME+CMP)   addr[31:8] == 0x10_0100
  0x1002_0000 – 0x1002_00FF  256 B  Hardware spinlocks (×8)    addr[31:8] == 0x10_0200
  0x1003_0000 – 0x1003_00FF  256 B  PLIC / IRQ controller      addr[31:8] == 0x10_0300
  0x1004_0000 – 0x1004_00FF  256 B  GPIO  [Phase 2 — reserved] addr[31:8] == 0x10_0400
  0xFFFF_FFFC – 0xFFFF_FFFF    4 B  Core ID register (mhartid) addr[31:2] == 0x3FFF_FFFF
```

> The instruction and data address spaces are separate physical memories. `STACKADDR` points into the data SRAM range. All base addresses are defined in `rtl/memory_map.vh`; firmware's `memory_map.h` must mirror them exactly.

---

## 5. Peripheral Register Maps

All base addresses and register offsets are in [rtl/memory_map.vh](../rtl/memory_map.vh). This section is a human-readable summary.

### 5.1 UART (base `0x1000_0000`) — §3.2.1

| Offset | Name | Access | Description |
|---|---|---|---|
| `0x00` | `TX_DATA` | W | Byte to transmit [7:0]; poll STATUS[0] first |
| `0x04` | `RX_DATA` | R | Received byte [7:0]; bit[31]=1 means valid |
| `0x08` | `STATUS` | R/W1C | Live status + sticky error flags (see below); write 1 to a bit in [6:4] to clear it; reset=`0x0000_0001` |
| `0x0C` | `BAUD_DIV` | R/W | baud = clk_freq / BAUD_DIV; default 434 (50 MHz / 115200) |
| `0x10` | `IRQ_EN` | R/W | bit[0]=TX-empty IRQ en, bit[1]=RX-ready IRQ en; reset=0 |
| `0x14` | `PARITY_CFG` | R/W | bits[1:0]: `00`=none (8N1), `01`=odd, `10`=even, `11`=reserved; reset=0 |

FIFO depth: 16 bytes TX and RX (Q7 open — not confirmed).

#### STATUS register (`0x08`) — as implemented in `rtl/uart.v`

| Bit | Name | Type | Meaning |
|---|---|---|---|
| 0 | `TX_READY` | live | TX FIFO holds < 16 bytes. Does **not** mean the transmitter is idle. A `TX_DATA` write while 0 is silently dropped (no error flag). |
| 1 | `RX_AVAIL` | live | RX FIFO holds ≥ 1 byte (same condition as `RX_DATA[31]`). |
| 2 | `TX_BUSY` | live | Transmitter is sending a frame: from FIFO pop until the **start** of the stop bit. Reads 0 during the stop bit, and for up to one bit period after a byte is written to an empty FIFO. |
| 3 | `RX_BUSY` | live | From the first low sample of a start bit until mid-stop-bit, when the byte enters the RX FIFO. A short glitch sets it briefly with no byte received. |
| 4 | `FRAME_ERR` | sticky, W1C | A stop bit was sampled as 0. |
| 5 | `PARITY_ERR` | sticky, W1C | Received parity mismatch (only when `PARITY_CFG` ≠ 0). |
| 6 | `RX_OVF` | sticky, W1C | A byte arrived while the RX FIFO was full; the new byte is discarded, queued bytes kept. |
| 31:7 | — | — | Reserved, read as 0. |

Behaviour firmware must account for:
- **Reads have no side effects.** Mask the bit you test (`STATUS & 0x1`); never compare the whole register.
- **Clearing (write-1-to-clear):** a write to `STATUS` clears each of bits[6:4] that is 1 in the written value; writing 0 to a bit leaves it set, so `STATUS = 0` clears nothing. The write must enable byte lane 0 (`wstrb[0]`). Bits[3:0] ignore writes. If an error is detected on the same edge as the clear, the error wins and stays set.
- **Recommended pattern:** `s = STATUS; if (s & 0x70) { handle(s); STATUS = s & 0x70; }` — clears exactly the errors seen, so one arriving between the read and the write is kept.
- **No per-byte error info:** bytes with frame or parity errors are still placed in the RX FIFO, and `RX_DATA` has no per-byte error flag. Firmware only knows *some* byte since the last clear was bad.
- **Break (line held low):** the receiver restarts immediately after each frame error and keeps delivering `0x00` bytes with `FRAME_ERR` set until the line returns high.
- **No "TX FIFO empty" status bit.** `TX_BUSY = 0` does not prove the line is idle. To know transmission has finished (e.g. before changing `BAUD_DIV` or `PARITY_CFG`), use the TX-empty interrupt (`IRQ_EN[0]`) and then wait one more frame time.
- **Frame timing:** the transmitter adds one extra idle bit after every stop bit, so each byte takes 11 bit periods (12 with parity), ≈ 95 µs at 115200 baud.

#### PARITY_CFG register (`0x14`) — as implemented in `rtl/uart.v`

One setting applies to both TX and RX. Only bits[1:0] are stored; bits[31:2] ignore writes and read as 0. The frame is otherwise fixed at 8 data bits + 1 stop bit (no 7-bit or 2-stop-bit option).

| Value | Mode | Frame |
|---|---|---|
| `00` (reset) | None | start · 8 data (LSB first) · stop. `STATUS[5]` can never be set. |
| `01` | Odd | start · 8 data · parity · stop. Data + parity bit contain an odd number of 1s. |
| `10` | Even | As odd, but an even number of 1s. |
| `11` | Reserved | Not rejected by hardware; currently behaves exactly like `10`. Do not rely on this. |

- **Takes effect immediately:** there is no shadow register. Writing it mid-frame can produce one frame with a missing, extra or wrong parity bit and set `FRAME_ERR`/`PARITY_ERR`. Change it only while the UART is idle (TX FIFO drained, `TX_BUSY = 0`, `RX_BUSY = 0`), normally once at boot, then write `0x70` to `STATUS` to clear the error flags.
- **Both ends must match:** e.g. `PARITY_CFG = 01` against a terminal set to 8N1 gives garbled bytes and sets `PARITY_ERR` and/or `FRAME_ERR`.
- **Bad bytes are kept:** a byte that fails the parity check is still placed in the RX FIFO; only the sticky `PARITY_ERR` flag records it.

### 5.2 System Timer (base `0x1001_0000`) — §3.2.2

One shared 64-bit MTIME counter; four independent MTIMECMP registers. Core N's registers start at `base + N × 0x10`.

| Offset within core block | Name | Access | Description |
|---|---|---|---|
| `+0x0` | `MTIME_LO` | R | Lower 32 bits of shared free-running counter |
| `+0x4` | `MTIME_HI` | R | Upper 32 bits of shared free-running counter |
| `+0x8` | `MTIMECMP_LO` | R/W | Lower 32 bits of per-core compare register |
| `+0xC` | `MTIMECMP_HI` | R/W | Upper 32 bits; IRQ[0] fires when MTIME ≥ MTIMECMP |

MTIMECMP reset value: `0xFFFF_FFFF_FFFF_FFFF` (no spurious IRQ at boot).

Offsets `0x40–0xFF` reserved: read as 0, writes ignored. They do not alias onto the core blocks (the RTL decodes `addr[7:6]`).

### 5.3 Hardware Spinlocks (base `0x1002_0000`) — §3.2.3

8 locks; `LOCK[n]` at offset `n × 4`.

- **Read:** atomically test-and-set — returns 0 (acquired, was free) or 1 (busy)
- **Write 0:** release; writing 1 has no effect

Offsets `0x20–0xFF` reserved for up to 56 additional locks (Q5 open — 8 locks sufficient?). A read there returns 1 (busy) with no side effect and a write is ignored; they do not alias onto `LOCK[0–7]` (the RTL decodes `addr[7:5]`).

### 5.4 PLIC (base `0x1003_0000`) — §3.2.4

| Offset | Name | Access | Description |
|---|---|---|---|
| `0x00` | `PENDING` | R | bits[7:0] = pending interrupt sources (un-claimed) |
| `0x04` | `ENABLE0` | R/W | enable mask for core 0; bit N enables source N; reset=0 |
| `0x08` | `ENABLE1` | R/W | enable mask for core 1 |
| `0x0C` | `ENABLE2` | R/W | enable mask for core 2 |
| `0x10` | `ENABLE3` | R/W | enable mask for core 3 |
| `0x14` | `PRIORITY` | R/W | 4-bit priority per source, packed: bits[3:0]=unused…bits[31:28]=src7 |
| `0x18` | `CLAIM0` | R/W | core 0: read=highest pending enabled source ID (0=none); write=ack |
| `0x1C` | `CLAIM1` | R/W | core 1 |
| `0x20` | `CLAIM2` | R/W | core 2 |
| `0x24` | `CLAIM3` | R/W | core 3 |

> **Note:** PRIORITY moved from `+0x10` → `+0x14` vs. v1.0 to remove conflict with ENABLE3.

**PLIC source IDs:**

| ID | Source |
|---|---|
| 0 | *(reserved)* — CLAIM value 0 means no interrupt |
| 1 | UART RX data available |
| 2 | UART TX FIFO empty |
| 3–7 | Reserved — Phase 2 (GPIO, SPI) |

> Timer IRQs are not PLIC sources: `irq_timer[N]` drives core N's `IRQ[0]` directly (§6).

---

## 6. PicoRV32 IRQ Line Assignments

| IRQ | Source | Notes |
|---|---|---|
| IRQ[0] | External timer (MTIMECMP match) | Highest priority |
| IRQ[1] | *(reserved)* | PicoRV32 built-in timer (`ENABLE_IRQ_TIMER`). Currently disabled; kept free to avoid renumbering if enabled later. |
| IRQ[2] | UART RX data available | |
| IRQ[3] | UART TX FIFO empty | |
| IRQ[4] | Spinlock released | Phase 2 — tie to 0 for now |
| IRQ[5:31] | *(reserved)* | Tie to 0 |

---

## 7. Top-Level Interface

The top-level module (`multi_core_top`) exposes:

| Signal | Direction | Width | Description |
|---|---|---|---|
| `clk` | in | 1 | System clock |
| `resetn` | in | 1 | Active-low synchronous reset |
| `trap` | out | 4 | Per-core trap signals |
| `irq` | in | 32 | IRQ lines (shared across cores, TBD) |

Internal connectivity between the arbiter and memory is not exposed externally.

---

## 8. Open Design Questions

| # | Question | Options | Status |
|---|---|---|---|
| Q1 | Clock frequency | Recommended 50 MHz; BAUD_DIV=434 | Not confirmed |
| Q2 | Peripheral base addresses (§3.1) | As in memory_map.vh | Needs Marpa FW sign-off |
| Q3 | MTIME topology | One shared counter, 4 independent MTIMECMP | Not confirmed |
| Q4 | ENABLE_IRQ_TIMER | 0 on all cores | **Closed** |
| Q5 | Spinlock count | 8 for Phase 1 | Not confirmed |
| Q6 | GPIO phase | Deferred to Phase 2; address 0x1004_0000 reserved | Not confirmed |
| Q7 | UART FIFO depth | 16 bytes each | Not confirmed |
| — | Boot address per core | All at 0x0, per-core region, or shared reset vector | Open |
| — | Stack placement | Private per-core stacks vs. shared region | Open |
| — | IRQ routing | Independent per-core lines vs. shared with SW dispatch | Open |
| — | Arbitration fairness | Round-robin vs. weighted | Open (round-robin for v1) |
| — | Memory latency model | 1-cycle, 2-cycle, or variable | Open (1-cycle for v1) |
