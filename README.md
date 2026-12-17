# vaxcpu8

I built a tiny 8-bit CPU for fun. It has 256 bytes of RAM, a stack, a couple
of output ports, an assembler, an emulator, a disassembler, and a debugger
that can step one micro-cycle at a time. Everything is in C99 and only uses
libc plus some POSIX terminal calls for the debugger. This repo is the whole
project.

## What is in here

- An 8-bit CPU with an 8-bit bus and a 256-byte address space. All RAM is one
  256-byte array. `0xFE` prints ASCII characters and `0xFD` prints unsigned
  decimal. The stack starts at `0xFF` and grows down. Full details are in
  [ISA.md](ISA.md).
- 31 opcodes and 25 mnemonics. Instructions are 1 or 2 bytes and take 3 to 6
  cycles, built from fetch, decode, operand fetch, and execute micro-steps.
- A C emulator that tracks `MAR`, `MDR`, `BUS`, control signals, cycles and a
  micro-op text string. It catches bad opcodes, bad fetch addresses, cycle
  limits and stack overflows/underflows.
- A two-pass assembler with labels, forward references, `.org` and `.byte`,
  plus decimal, hex, binary, char and string literals. It writes a 256-byte
  `.bin`, a `.hex` dump and a `.lst` listing with all the symbols.
- A debugger with a single-key terminal UI and a line-command mode for
  scripts. You can step instructions or micro-cycles, run at different
  speeds, set breakpoints by address or label, reset, and watch the registers,
  flags, bus, stack, RAM and program output.

## Files

```
src/        isa.[ch] cpu.[ch] asm.c debugger.[ch] main.c
programs/   fib.asm mul.asm sort.asm ball.asm
examples/   hello.asm
tests/      test_runner.c run_tests.sh
build/      generated programs and object files
```

## Build and test

```sh
make
make test
make demo
make clean
```

`make` builds `./asm` and `./vaxcpu8` in the repo root. `make test` builds the
showcase programs, runs the C unit tests, then runs the shell integration
tests. `make demo` assembles and runs `fib`, `mul` and `sort`.

## First program

Here is `examples/hello.asm`. It prints a string by patching the address byte
of its `LDA` instruction as it walks through the message.

```asm
.org 0x00
start:
    LDI #msg
    STA load_ch+1
loop:
load_ch:
    LDA msg
    CMP zero
    JZ done
    OUT
    LDA load_ch+1
    ADD one
    STA load_ch+1
    JMP loop
done:
    HLT

one:  .byte 1
zero: .byte 0

.org 0x40
msg:  .byte "Hello, VaxCPU-8!\n", 0
```

```sh
./asm examples/hello.asm -o hello.bin
./vaxcpu8 run hello.bin
```

It prints `Hello, VaxCPU-8!`.

## The assembler

```
./asm INPUT.asm [-o|--output OUT.bin] [--hex OUT.hex] [--lst OUT.lst]
```

If you leave out an output path, the files go in the current directory and
use the input file's base name. So `foo.asm` makes `foo.bin`, `foo.hex` and
`foo.lst`. If you pass `-o` without `--hex` or `--lst`, those names come from
the binary name instead.

The `.bin` and `.hex` files are always full 256-byte images. The `.hex` file
has 16 lines that look like `0000: 11 40 12 FD ...` with 16 bytes per line.

What the source supports:

- `;` starts a comment, unless it is inside quotes.
- Labels look like `name:` and are case-insensitive. `B` and `b` cannot be
  labels because `B` is a register. You can put more than one label on a line.
- `.org` takes a number, not a label, and you cannot move backwards.
- `.byte` takes a comma-separated list of numbers, chars, strings, labels,
  and expressions like `label+1` or `label-1`.
- Numbers can be decimal (`42`), hex (`0xFF`) or binary (`0b101010`).
- Char literals use single quotes and strings use double quotes. Escapes are
  `\n`, `\t`, `\r`, `\0`, `\\`, `\'` and `\"`.
- `LDI` takes `#imm` or just the immediate. ALU instructions take `B` or an
  address. Instructions with no operand just take nothing. Mnemonics and
  directives are case-insensitive.

Errors go to stderr in the form `./asm: FILE:LINE: error: MESSAGE` and exit
with status 1. If assembly fails, it removes any partial `.bin`, `.hex` and
`.lst` files.

The `.lst` file has `ADDR  BYTES  SOURCE` columns, then a `Symbols:` section
sorted by value and name. A symbol line looks like `  loop = 0x0004`.

## Running a program

```
./vaxcpu8 run IMAGE [--max-cycles N] [--origin ADDR] [--trace] [--stats]
./vaxcpu8 IMAGE [--max-cycles N] [--origin ADDR] [--trace] [--stats]
```

- `--max-cycles N` sets the micro-cycle limit. The default is `1000000`.
  `0` means no limit.
- `--origin ADDR` loads a raw image at that address. The default is `0`, and
  execution starts there. The image must be 1 to 256 bytes and fit below
  `0x100`.
- `run` sends only program output to stdout. Errors, `--trace` lines and
  `--stats` go to stderr.
- `--trace` prints one line per micro-cycle with PC, step number, phase,
  `MAR`, `MDR`, `BUS`, the signal mask and what the micro-op did.
- `--stats` prints a summary like:
  `stats: cycles=602 instructions=157 A=0x0A B=0xE9 PC=0x001C SP=0xFF FLAGS=[Z=0 C=1 N=0 V=1]`

Exit status is `0` when the program hits `HLT`, `2` when it faults (bad
opcode, cycle limit, stack fault, PC range), and `1` for a usage or load
error.

Other commands:

```
./vaxcpu8 disasm IMAGE [--origin ADDR]
./vaxcpu8 --help
./vaxcpu8 --version
```

`disasm` prints the address, bytes and disassembly for each instruction. Bad
bytes show up as `DB 0xNN`. `help` and `-h` also print usage, and `version`
also prints the version. `--version` prints `VaxCPU-8 1.0`. `./asm -h` and
`./asm --help` show the assembler usage.

## Debugger

```
./vaxcpu8 debug IMAGE [--max-cycles N] [--origin ADDR] [--listing FILE]
```

On a real terminal the debugger opens a single-key ANSI UI. If stdin or
stdout is piped, it reads one command per line and prints plain text, so you
can script it:

```sh
printf 'b loop\nr\ns\nq\n' | ./vaxcpu8 debug build/programs/fib.bin
```

The screen shows registers, flags, `MAR`/`MDR`/`BUS`/phase/step, signals, the
current and next instruction, stack contents and addresses, RAM around `PC`
and `SP`, breakpoints, captured output and a status message.

Labels come from a `.lst` file next to the image, or from `--listing FILE`.
That is how breakpoints by label work.

### Batch commands

| Command | What it does |
|---------|--------------|
| `s`, `step`, `n` | Step one whole instruction |
| `m`, `micro`, `t` | Step one micro-cycle (FETCH/DECODE/OPERAND/EXECUTE) |
| `r`, `run`, `c` | Run until a breakpoint, `HLT`, fault or cycle limit |
| `b`, `break ADDR\|LABEL` | Add a breakpoint by number, `0xNN` or label |
| `u`, `unbreak ADDR\|LABEL` | Remove a breakpoint |
| `z`, `reset` | Reset the CPU and reload the image, keeping breakpoints |
| `+` / `-` | Speed up / slow down continuous runs |
| `speed N` | Set speed level `0..8` (`0=MAX`, `4=10/s`, `8=1000/s`) |
| `g`, `unit [instr\|micro]` | Toggle or pick the continuous run unit |
| `limit N` | Set the cycle limit (`0=unlimited`) |
| `h`, `help`, `?` | Show help |
| `q`, `quit` | Quit (EOF also quits) |

Default speed is level 4, which is `10/s`. The levels are 0=MAX, 1=1/s,
2=2/s, 3=4/s, 4=10/s, 5=20/s, 6=50/s, 7=200/s, 8=1000/s.

In the terminal UI, the keys are `s` for step, `m` for micro-step, `r` to
start a run, `b` to add a breakpoint, `u` to remove one, `z` to reset, `+`
and `-` for speed, `g` to toggle the run unit, `h` or `?` for help, and `q`
to quit. Adding or removing a breakpoint asks for an address or label. While
a run is going, `p` or space pauses, `+` and `-` change speed live, and `q`
quits.

## Showcase programs

| File | What it does | Output |
|------|--------------|--------|
| `programs/fib.asm` | Prints Fibonacci numbers up to 233 | `0 1 1 2 3 5 8 13 21 34 55 89 144 233\n` |
| `programs/mul.asm` | Shift-and-add multiply routine `mul8`; demo inputs are `mul_a=13`, `mul_b=11` | `143\n` |
| `programs/sort.asm` | Bubble sorts the 8-byte array `42,7,255,0,128,3,99,7` by patching operands | `0 3 7 7 42 99 128 255\n` |

`make demo` assembles and runs those three. Running `make programs` puts
their `.bin`, `.hex` and `.lst` files in `build/programs/`.

A few notes if you want to change them:

- `fib.asm` stops before printing a value that would not fit in 8 bits.
- `mul.asm` multiplies the bytes at `mul_a` and `mul_b`, then prints the low
  byte in decimal through `0xFD`. With `13` and `11` that prints `143`.
- `sort.asm` sorts the bytes after the `array:` label and prints them with
  spaces and a newline.

There is also `programs/ball.asm`, a small ASCII animation. `make` does not
build it, so assemble it by hand if you want to try it.

## Tests

- `tests/test_runner.c` is the C unit test suite. It has 1227 checks covering
  the opcode table and encodings, the micro-cycle engine, every instruction,
  all the flag edge cases, branches, stack capacity and wrap-around, nested
  `CALL`/`RET`, MMIO decimal and ASCII output for all 256 byte values, fault
  messages, reset/load behavior and the formatting helpers.
- `tests/run_tests.sh` is the shell integration suite. It has 382 checks for
  the assembler features, listings and hex output, line-numbered errors with
  no leftover files, CLI modes and exit codes, debugger batch commands and
  panels, the example, and the exact showcase outputs and stats.

## How the code is laid out

- `src/isa.[ch]`: the opcode table, lookup and disassembler. The assembler,
  CPU, debugger and CLI all share it.
- `src/cpu.[ch]`: the CPU state, micro-op engine, stack helpers, MMIO output,
  faults and formatting helpers. It has both whole-instruction stepping
  (`cpu_step_instruction`, `cpu_run`) and single micro-step stepping
  (`cpu_step_micro`).
- `src/asm.c`: the two-pass assembler and its command-line interface.
- `src/main.c`: the `run`, `debug` and `disasm` commands.
- `src/debugger.c`: the terminal UI and the piped command mode.
