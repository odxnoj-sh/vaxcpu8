# VaxCPU-8 ISA

This is the instruction set I made up for my little 8-bit CPU. It is small on
purpose: 31 opcodes, 25 mnemonics, and every instruction is 1 or 2 bytes.

## Registers

| Register | Width | Reset | What it does |
|----------|-------|-------|--------------|
| `A` | 8 | `0x00` | Main accumulator |
| `B` | 8 | `0x00` | Second operand register |
| `PC` | 16* | `0x0000` | Program counter. The address bus only uses the low 8 bits |
| `SP` | 8 | `0xFF` | Stack pointer. Points at the next free stack slot |
| `IR` | 8 | `0x00` | Current opcode |
| `FLAGS` | 8 | `0x00` | `Z`, `C`, `N`, `V` in bits 0 to 3 |
| `MAR` | 8 | `0x00` | Memory address register |
| `MDR` | 8 | `0x00` | Memory data register |
| `BUS` | 8 | `0x00` | Last value put on the data bus |

`PC` is 16 bits inside the CPU so I can catch a fetch that runs past `0xFF`
instead of letting it wrap. The address bus still only sees the low byte.

Reset clears `A`, `B`, `PC`, `IR`, `FLAGS`, `MAR`, `MDR`, `BUS` and all 256
bytes of RAM. It sets `SP` to `0xFF`. It keeps the cycle limit and the output
callback.

## Flags

| Bit | Mask | Name | Meaning |
|-----|------|------|---------|
| 0 | `0x01` | `Z` | Result was zero |
| 1 | `0x02` | `C` | Carry out of ADD, or no borrow from SUB/CMP |
| 2 | `0x04` | `N` | Result bit 7 is set |
| 3 | `0x08` | `V` | Signed overflow |

Bits 4 to 7 are always zero. The tools print flags like this:
`Z=0 C=1 N=0 V=1 (0x2)`.

## Memory map

| Address | Use |
|---------|-----|
| `0x00` to `0xFC` | Normal RAM. Program, data and stack all share it |
| `0xFD` | Decimal output port |
| `0xFE` | ASCII output port |
| `0xFF` | Normal RAM. This is the first stack slot |

The memory is one 256-byte array. The two I/O addresses are just cells in that
array with a side effect when you write them.

Writing `0xFE` prints the byte as one ASCII character. Writing `0xFD` prints
the byte as unsigned decimal, from `0` to `255`, with no leading zeros and no
extra newline. `OUT` does the same as writing `A` to `0xFE`.

Reading `0xFD` or `0xFE` just gives you the byte that was stored there last.
It does not print anything. Memory ALU instructions only read memory, so
`ADD 0xFD` reads the latch and does not print. The stack never uses `0xFD` or
`0xFE`.

## Encoding

One-byte instructions are just an opcode. Two-byte instructions have an opcode
and then one operand byte.

```
 7 6 5 4 3 2 1 0
+---------------+
|    opcode     |
+---------------+

+---------------+---------------+
|    opcode     |    operand    |
+---------------+---------------+
```

The operand byte comes from the address right after the opcode. For address
operands it is a direct 8-bit address. For `LDI` it is an 8-bit immediate.

## Opcodes

| Opcode | Mnemonic | Bytes | Operand | Cycles | What happens |
|--------|----------|-------|---------|--------|--------------|
| `0x00` | `NOP` | 1 | none | 3 | Do nothing |
| `0x01` | `HLT` | 1 | none | 3 | Stop the CPU |
| `0x02` | `RET` | 1 | none | 4 | Pop PCL, then PCH |
| `0x03` | `OUT` | 1 | none | 3 | Print `A` on `0xFE` |
| `0x04` | `PUSH` | 1 | none | 3 | Push `A` |
| `0x05` | `POP` | 1 | none | 3 | Pop into `A` |
| `0x06` | `MOV_AB` | 1 | none | 3 | `B <- A` |
| `0x07` | `MOV_BA` | 1 | none | 3 | `A <- B` |
| `0x08` | `NOT` | 1 | none | 3 | `A <- ~A` |
| `0x09` | `SHL` | 1 | none | 3 | `A <- A << 1` |
| `0x0A` | `SHR` | 1 | none | 3 | `A <- A >> 1` |
| `0x10` | `LDI` | 2 | `#imm` | 4 | `A <- imm` |
| `0x11` | `LDA` | 2 | `addr` | 5 | Read memory into `A` |
| `0x12` | `STA` | 2 | `addr` | 4 | Write `A` to memory |
| `0x13` | `JMP` | 2 | `addr` | 4 | Jump |
| `0x14` | `JZ` | 2 | `addr` | 4 | Jump if `Z=1` |
| `0x15` | `JNZ` | 2 | `addr` | 4 | Jump if `Z=0` |
| `0x16` | `JC` | 2 | `addr` | 4 | Jump if `C=1` |
| `0x17` | `CALL` | 2 | `addr` | 6 | Push return address, then jump |
| `0x20` | `ADD` | 1 | `B` | 3 | `A <- A + B` |
| `0x21` | `SUB` | 1 | `B` | 3 | `A <- A - B` |
| `0x22` | `AND` | 1 | `B` | 3 | `A <- A & B` |
| `0x23` | `OR` | 1 | `B` | 3 | `A <- A | B` |
| `0x24` | `XOR` | 1 | `B` | 3 | `A <- A ^ B` |
| `0x25` | `CMP` | 1 | `B` | 3 | Flags from `A - B` |
| `0x30` | `ADD` | 2 | `addr` | 5 | `A <- A + RAM[addr]` |
| `0x31` | `SUB` | 2 | `addr` | 5 | `A <- A - RAM[addr]` |
| `0x32` | `AND` | 2 | `addr` | 5 | `A <- A & RAM[addr]` |
| `0x33` | `OR` | 2 | `addr` | 5 | `A <- A | RAM[addr]` |
| `0x34` | `XOR` | 2 | `addr` | 5 | `A <- A ^ RAM[addr]` |
| `0x35` | `CMP` | 2 | `addr` | 5 | Flags from `A - RAM[addr]` |

Every other opcode is invalid. If the CPU fetches one it stops with
`invalid opcode 0xNN at 0xPPPP`.

## Cycles and micro-ops

Every instruction goes through fetch, decode, optional operand fetch, and
execute. Each micro-step is one cycle.

1. `FETCH`: `MAR <- PC`, read `RAM[MAR]` into `MDR` and `BUS`, put the opcode
   in `IR`, and increment `PC`. This always takes one cycle.
2. `DECODE`: work out what `IR` means. This always takes one cycle. A bad
   opcode faults here.
3. `OPERAND`: only for 2-byte instructions. `MAR <- PC`, read the operand into
   `MDR` and `BUS`, save it, and increment `PC`. One cycle.
4. `EXECUTE`: run the instruction's micro-ops. This is one cycle for most
   instructions, two cycles for `RET`, `LDA` and memory ALU, and three cycles
   for `CALL`.

The total is `fetch + decode + operand + execute`, so it matches the cycle
column in the opcode table. The debugger shows `Step x/y` for the current
execute step.

The control signals are `MEM_RD`, `MEM_WR`, `IO_WR`, `MAR_LOAD`, `MDR_LOAD`,
`IR_LOAD`, `PC_INC`, `PC_LOAD`, `SP_DEC`, `SP_INC`, `A_LOAD`, `B_LOAD`,
`A_ALU`, `FLAGS_LOAD`, and `HALT`. The last micro-step's signal mask is shown
in the debugger and trace output.

## Flag rules

These instructions leave the flags alone: `LDA`, `STA`, `LDI`, `MOV_AB`,
`MOV_BA`, `PUSH`, `POP`, `OUT`, `JMP`, `JZ`, `JNZ`, `JC`, `CALL`, `RET`,
`NOP`, and `HLT`.

### ADD

```
sum = A + rhs
C = bit 8 of sum
res = sum & 0xFF
Z = (res == 0)
N = res bit 7
V = (~(A ^ rhs) & (A ^ res) & 0x80) != 0
A = res
```

So `0x7F + 0x01 = 0x80` sets `V=1`, `N=1` and `C=0`. `0xFF + 0x01 = 0x00`
sets `C=1` and `Z=1`. `0x80 + 0x80 = 0x00` sets `C=1`, `V=1` and `Z=1`.

### SUB and CMP

```
diff = A - rhs
C = (A >= rhs)
res = (A - rhs) & 0xFF
Z = (res == 0)
N = res bit 7
V = ((A ^ rhs) & (A ^ res) & 0x80) != 0
```

`SUB` stores `res` in `A`. `CMP` only changes the flags. For example,
`0x00 - 0x01 = 0xFF` sets `C=0`, `N=1` and `Z=0`. `0x80 - 0x01 = 0x7F` sets
`V=1`, `N=0` and `C=1`. `0x05 - 0x05 = 0x00` sets `Z=1` and `C=1`.

### AND, OR, XOR

The result is stored in `A`. `Z` and `N` come from the result. `C` and `V` are
always cleared.

### NOT

`A <- ~A`. `Z` and `N` come from the new `A`. `C` and `V` are cleared.

### SHL

```
old = A
res = (A << 1) & 0xFF
A = res
C = old bit 7
Z = (res == 0)
N = res bit 7
V = old bit 7 XOR new bit 7
```

### SHR

```
old = A
res = A >> 1
A = res
C = old bit 0
Z = (res == 0)
N = 0
V = 0
```

## Stack

The stack grows down. It starts at `0xFF` and skips the two I/O addresses.

- `SP` points to the next free slot. It starts at `0xFF`, which means empty.
- `PUSH` and `CALL` write to `RAM[SP]`, then move `SP` from `0xFF` to `0xFC`
  or subtract one. That means pushes use `0xFF`, then `0xFC`, `0xFB`, down to
  `0x01`.
- `POP` and `RET` move `SP` up first (`0xFC` to `0xFF`, or add one), then read
  `RAM[SP]`.
- The stack never touches `0xFE` or `0xFD`.
- Capacity is 253 bytes.
- Depth is `0` when `SP` is `0xFF`, otherwise `0xFD - SP`. When the stack is
  full, `SP` is `0x00` and depth is 253.
- The top address is `0xFF` when `SP` is `0xFC`, `0x01` when `SP` is `0x00`,
  and `SP + 1` otherwise.

`PUSH` pushes `A`. `POP` pops into `A`. They fault instead of wrapping when
the stack is full or empty.

`CALL` needs at least two free slots. It checks before pushing anything, so a
failed call does not change the stack. It pushes the return address, which is
the address after `CALL`, as high byte first and low byte second. Then it sets
`PC` to the target.

`RET` needs at least two bytes on the stack. It checks before popping. It pops
the low byte first, then the high byte, and rebuilds `PC` as
`(PCH << 8) | PCL`.

## Faults

When the CPU faults it stops and will not run more micro-steps. The message
goes into `cpu.error`.

| Fault | When | Message |
|-------|------|---------|
| Bad opcode | `IR` does not decode | `invalid opcode 0xNN at 0xPPPP` |
| Fetch range | fetch with `PC > 0xFF` | `program counter out of range at fetch: PC=0xPPPP (valid 0x0000-0x00FF)` |
| Operand range | 2-byte instruction with `PC > 0xFF` | `operand fetch out of range for MNEMONIC at 0xPPPP (PC=0xQQQQ)` |
| Cycle limit | next step would go over the limit | `cycle limit exceeded: maximum N cycles reached at PC=0xPPPP` |
| Stack full | `PUSH` at depth 253, or `CALL` with fewer than 2 free slots | `stack overflow in PUSH ...` or `stack overflow in CALL ...` |
| Stack empty | `POP` at depth 0, or `RET` at depth less than 2 | `stack underflow in POP ...` or `stack underflow in RET ...` |

The cycle limit is checked before the next micro-step runs. The cycle count
stays at the limit and the step does not happen. A limit of `0` means no limit.

## Reset and running

Reset clears RAM and the registers, sets `SP` to `0xFF`, clears halt and fault
state, and resets the counters. It keeps `max_cycles` and the output callback.
`cpu_load` resets the CPU and copies an image to `origin`. Execution starts at
`origin`.

`HLT` takes 3 cycles and sets `halted`. `PC` then points to the instruction
after it. Running stops on `HLT`, on a fault, or when the cycle limit is hit.
`NOP` takes 3 cycles and changes nothing.
