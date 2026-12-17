#!/bin/sh

set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd) || exit 1
cd "$ROOT" || exit 1

TMP=$(mktemp -d "${TMPDIR:-/tmp}/vaxcpu8-tests.XXXXXX") || exit 1
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

PASS=0
FAIL=0

pass() { PASS=$((PASS + 1)); }
fail() { FAIL=$((FAIL + 1)); printf 'FAIL: %s\n' "$*" >&2; }

check_eq() {
    if [ "$2" = "$3" ]; then pass; else fail "$1: expected [$3], got [$2]"; fi
}

check_contains() {
    case "$2" in
        *"$3"*) pass ;;
        *) fail "$1: missing [$3] in [$2]" ;;
    esac
}

check_not_contains() {
    case "$2" in
        *"$3"*) fail "$1: unexpected [$3] in [$2]" ;;
        *) pass ;;
    esac
}

check_files_eq() {
    if cmp -s "$2" "$3"; then
        pass
    else
        fail "$1: files differ ($2 vs $3)"
        diff -u "$3" "$2" >&2 2>/dev/null || true
    fi
}

check_file_empty() {
    if [ -s "$2" ]; then
        fail "$1: expected empty file, got [$(cat "$2")]"
    else
        pass
    fi
}

check_exists() {
    if [ -e "$2" ]; then pass; else fail "$1: missing file $2"; fi
}

check_absent() {
    if [ -e "$2" ]; then fail "$1: file should not exist: $2"; else pass; fi
}

hex_at() {

    od -An -v -tx1 -j "$2" -N "$3" "$1" | tr -d ' \n' | tr 'a-f' 'A-F'
}

if [ ! -x "$ROOT/asm" ] || [ ! -x "$ROOT/vaxcpu8" ]; then
    echo "FAIL: binaries asm/vaxcpu8 missing; run 'make test-build' first" >&2
    exit 1
fi
for p in fib mul sort; do
    if [ ! -f "$ROOT/build/programs/$p.bin" ]; then
        echo "FAIL: build/programs/$p.bin missing; run 'make test-build' first" >&2
        exit 1
    fi
done

printf '0 1 1 2 3 5 8 13 21 34 55 89 144 233\n' > "$TMP/fib.expected"
printf '143\n' > "$TMP/mul.expected"
printf '0 3 7 7 42 99 128 255\n' > "$TMP/sort.expected"

for p in fib mul sort; do
    "$ROOT/vaxcpu8" run "build/programs/$p.bin" > "$TMP/$p.out" 2> "$TMP/$p.err"
    rc=$?
    check_eq "$p run exit" "$rc" "0"
    check_files_eq "$p exact stdout" "$TMP/$p.out" "$TMP/$p.expected"
    check_file_empty "$p run stderr" "$TMP/$p.err"
done

"$ROOT/vaxcpu8" run build/programs/fib.bin --stats > "$TMP/fib.out" 2> "$TMP/fib.err"
check_eq "fib --stats exit" "$?" "0"
check_files_eq "fib --stats stdout" "$TMP/fib.out" "$TMP/fib.expected"
check_contains "fib --stats" "$(cat "$TMP/fib.err")" "cycles=602 instructions=157 A=0x0A B=0xE9 PC=0x001C SP=0xFF"
check_contains "fib --stats flags" "$(cat "$TMP/fib.err")" "FLAGS=[Z=0 C=1 N=0 V=1]"

"$ROOT/vaxcpu8" run build/programs/mul.bin --stats > "$TMP/mul.out" 2> "$TMP/mul.err"
check_eq "mul --stats exit" "$?" "0"
check_files_eq "mul --stats stdout" "$TMP/mul.out" "$TMP/mul.expected"
check_contains "mul --stats" "$(cat "$TMP/mul.err")" "cycles=421 instructions=105"

"$ROOT/vaxcpu8" run build/programs/sort.bin --stats > "$TMP/sort.out" 2> "$TMP/sort.err"
check_eq "sort --stats exit" "$?" "0"
check_files_eq "sort --stats stdout" "$TMP/sort.out" "$TMP/sort.expected"
check_contains "sort --stats" "$(cat "$TMP/sort.err")" "cycles=4762 instructions=1060"

"$ROOT/vaxcpu8" build/programs/mul.bin > "$TMP/mul2.out" 2> "$TMP/mul2.err"
check_eq "mul shorthand exit" "$?" "0"
check_files_eq "mul shorthand stdout" "$TMP/mul2.out" "$TMP/mul.expected"
check_file_empty "mul shorthand stderr" "$TMP/mul2.err"

"$ROOT/vaxcpu8" run build/programs/fib.bin --trace > "$TMP/fib.trace.out" 2> "$TMP/fib.trace.err"
check_eq "fib --trace exit" "$?" "0"
check_files_eq "fib --trace stdout" "$TMP/fib.trace.out" "$TMP/fib.expected"
trace_text=$(cat "$TMP/fib.trace.err")
check_contains "trace fetch" "$trace_text" "SIG=MEM_RD|MAR_LOAD|MDR_LOAD|PC_INC"
check_contains "trace decode" "$trace_text" "decode 0x10 -> LDI (2-byte, 4 cycles)"
check_contains "trace execute" "$trace_text" "A <- 0x20 (immediate)"
check_contains "trace halt" "$trace_text" "SIG=HALT | HLT: processor halted"
trace_lines=$(wc -l < "$TMP/fib.trace.err")
if [ "$trace_lines" -eq 602 ]; then pass; else fail "trace line count: expected 602, got $trace_lines"; fi

"$ROOT/vaxcpu8" run build/programs/fib.bin --max-cycles 5 > "$TMP/lim.out" 2> "$TMP/lim.err"
check_eq "max-cycles exit" "$?" "2"
check_contains "max-cycles message" "$(cat "$TMP/lim.err")" "cycle limit exceeded: maximum 5 cycles"
check_file_empty "max-cycles partial output" "$TMP/lim.out"

"$ROOT/vaxcpu8" run build/programs/fib.bin --max-cycles 0 > "$TMP/unlim.out" 2> "$TMP/unlim.err"
check_eq "max-cycles=0 exit" "$?" "0"
check_files_eq "max-cycles=0 stdout" "$TMP/unlim.out" "$TMP/fib.expected"

printf '\020\110\003\001' > "$TMP/raw_hello.bin"
"$ROOT/vaxcpu8" run "$TMP/raw_hello.bin" --origin 0x10 --stats > "$TMP/raw.out" 2> "$TMP/raw.err"
check_eq "raw hello exit" "$?" "0"
printf 'H' > "$TMP/h.expected"
check_files_eq "raw hello stdout" "$TMP/raw.out" "$TMP/h.expected"
check_contains "raw hello stats" "$(cat "$TMP/raw.err")" "cycles=10 instructions=3 A=0x48"
check_contains "raw hello PC" "$(cat "$TMP/raw.err")" "PC=0x0014"

"$ROOT/vaxcpu8" run "$TMP/raw_hello.bin" --origin=0xFD > "$TMP/bad.out" 2> "$TMP/bad.err"
check_eq "origin overflow exit" "$?" "1"
check_contains "origin overflow message" "$(cat "$TMP/bad.err")" "does not fit at origin 0xFD"

"$ROOT/vaxcpu8" run "$TMP/raw_hello.bin" --origin 256 > "$TMP/bad.out" 2> "$TMP/bad.err"
check_eq "origin 256 exit" "$?" "1"
check_contains "origin 256 message" "$(cat "$TMP/bad.err")" "between 0 and 255"

"$ROOT/vaxcpu8" disasm "$TMP/raw_hello.bin" --origin 0x10 > "$TMP/dis.out" 2> "$TMP/dis.err"
check_eq "disasm exit" "$?" "0"
check_file_empty "disasm stderr" "$TMP/dis.err"
dis_text=$(cat "$TMP/dis.out")
check_contains "disasm addr" "$dis_text" "0010  10 48     LDI #0x48"
check_contains "disasm OUT" "$dis_text" "0012  03        OUT"
check_contains "disasm HLT" "$dis_text" "0013  01        HLT"

"$ROOT/vaxcpu8" disasm build/programs/fib.bin > "$TMP/disasm_fib.out" 2> "$TMP/disasm_fib.err"
check_eq "disasm fib exit" "$?" "0"
check_contains "disasm fib LDA" "$(cat "$TMP/disasm_fib.out")" "LDA 0x40"
check_contains "disasm fib STA" "$(cat "$TMP/disasm_fib.out")" "STA 0xFD"

printf '\377\377' > "$TMP/badop.bin"
"$ROOT/vaxcpu8" run "$TMP/badop.bin" > "$TMP/badop.out" 2> "$TMP/badop.err"
check_eq "invalid opcode exit" "$?" "2"
check_contains "invalid opcode message" "$(cat "$TMP/badop.err")" "invalid opcode 0xFF at 0x0000"
check_file_empty "invalid opcode stdout" "$TMP/badop.out"

printf '\020\050\003\001' > "$TMP/badop2.bin"
"$ROOT/vaxcpu8" run "$TMP/badop2.bin" > "$TMP/ok2.out" 2> "$TMP/ok2.err"
check_eq "raw paren exit" "$?" "0"
printf '(' > "$TMP/paren.expected"
check_files_eq "raw paren stdout" "$TMP/ok2.out" "$TMP/paren.expected"

: > "$TMP/empty.bin"
"$ROOT/vaxcpu8" run "$TMP/empty.bin" > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "empty image exit" "$?" "1"
check_contains "empty image message" "$(cat "$TMP/e.err")" "is empty"

dd if=/dev/zero of="$TMP/big.bin" bs=257 count=1 2>/dev/null
"$ROOT/vaxcpu8" run "$TMP/big.bin" > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "oversize image exit" "$?" "1"
check_contains "oversize image message" "$(cat "$TMP/e.err")" "larger than 256 bytes"

"$ROOT/vaxcpu8" run "$TMP/does_not_exist.bin" > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "missing image exit" "$?" "1"
check_contains "missing image message" "$(cat "$TMP/e.err")" "cannot open image"

"$ROOT/vaxcpu8" run build/programs/fib.bin --bogus > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "unknown option exit" "$?" "1"
check_contains "unknown option message" "$(cat "$TMP/e.err")" "unknown option '--bogus'"

"$ROOT/vaxcpu8" run build/programs/fib.bin --max-cycles nope > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "bad max-cycles exit" "$?" "1"
check_contains "bad max-cycles message" "$(cat "$TMP/e.err")" "invalid value for --max-cycles"

"$ROOT/vaxcpu8" run > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "run missing image exit" "$?" "1"
check_contains "run missing image message" "$(cat "$TMP/e.err")" "no image file specified"

"$ROOT/vaxcpu8" run build/programs/fib.bin --listing x > "$TMP/e.out" 2> "$TMP/e.err"
check_eq "listing with run exit" "$?" "1"
check_contains "listing with run message" "$(cat "$TMP/e.err")" "only valid with 'debug'"

"$ROOT/vaxcpu8" --help > "$TMP/help.out" 2> "$TMP/help.err"
check_eq "vaxcpu8 --help exit" "$?" "0"
check_contains "vaxcpu8 --help usage" "$(cat "$TMP/help.out")" "Usage:"
check_file_empty "vaxcpu8 --help stderr" "$TMP/help.err"

"$ROOT/vaxcpu8" --version > "$TMP/ver.out" 2> "$TMP/ver.err"
check_eq "vaxcpu8 --version exit" "$?" "0"
check_eq "vaxcpu8 --version text" "$(cat "$TMP/ver.out")" "VaxCPU-8 1.0"

"$ROOT/vaxcpu8" > "$TMP/none.out" 2> "$TMP/none.err"
check_eq "vaxcpu8 no args exit" "$?" "1"
check_contains "vaxcpu8 no args usage" "$(cat "$TMP/none.err")" "Usage:"

cat > "$TMP/feat.asm" <<'EOF'

.org 0x00
main:
    LDI #'A'
    OUT
    LDI #0x0a
    STA 0xFD
    ldi #0b101010
    LDI 42
    add b
    ADD data
    JMP DONE
    .BYTE 1, 0xFF, 0b1010, 'Z', '\n', "Hi;:"
    .byte main, done, data, main+1, done-1
.org 0x20
Data:   .byte 0, 1
.org 0x30
done:   Nop
        Hlt
.org 0x34
first: second: .byte 0x77
EOF

"$ROOT/asm" "$TMP/feat.asm" -o "$TMP/feat.bin" --hex "$TMP/feat.hex" --lst "$TMP/feat.lst" > "$TMP/asm.out" 2> "$TMP/asm.err"
check_eq "feat assemble exit" "$?" "0"
check_file_empty "feat assemble stdout" "$TMP/asm.out"
check_file_empty "feat assemble stderr" "$TMP/asm.err"
check_exists "feat bin" "$TMP/feat.bin"
check_exists "feat hex" "$TMP/feat.hex"
check_exists "feat lst" "$TMP/feat.lst"
check_eq "feat bin size" "$(wc -c < "$TMP/feat.bin" | tr -d ' ')" "256"
check_eq "feat hex size" "$(wc -c < "$TMP/feat.hex" | tr -d ' ')" "864"
check_eq "feat hex lines" "$(wc -l < "$TMP/feat.hex" | tr -d ' ')" "16"

check_eq "feat bytes 0x00..0x0F" "$(hex_at "$TMP/feat.bin" 0 16)" "104103100A12FD102A102A2030201330"
check_eq "feat bytes 0x10..0x1D" "$(hex_at "$TMP/feat.bin" 16 14)" "01FF0A5A0A48693B3A003020012F"
check_eq "feat bytes 0x20..0x21" "$(hex_at "$TMP/feat.bin" 32 2)" "0001"
check_eq "feat gap zeroed" "$(hex_at "$TMP/feat.bin" 34 14)" "0000000000000000000000000000"
check_eq "feat bytes 0x30..0x31" "$(hex_at "$TMP/feat.bin" 48 2)" "0001"
check_eq "feat bytes 0x34" "$(hex_at "$TMP/feat.bin" 52 1)" "77"
check_eq "feat bytes 0x35..0xFF zero" "$(hex_at "$TMP/feat.bin" 53 203 | tr -d '0')" ""

check_eq "feat hex line 0" "$(head -n 1 "$TMP/feat.hex")" "0000: 10 41 03 10 0A 12 FD 10 2A 10 2A 20 30 20 13 30"
check_eq "feat hex line 15" "$(tail -n 1 "$TMP/feat.hex")" "00F0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00"

lst=$(cat "$TMP/feat.lst")
check_contains "listing header" "$lst" "ADDR  BYTES"
check_contains "listing source" "$lst" "LDI #'A'"
check_contains "listing wrap first" "$lst" "0010  01 FF 0A 5A 0A 48 69 3B"
check_contains "listing wrap second" "$lst" "0018  3A"
check_contains "listing comma values" "$lst" "0019  00 30 20 01 2F"
check_contains "listing symbols header" "$lst" "Symbols:"
check_contains "listing symbol main" "$lst" "  main = 0x0000"
check_contains "listing symbol Data" "$lst" "  Data = 0x0020"
check_contains "listing symbol done" "$lst" "  done = 0x0030"
check_contains "listing symbol first" "$lst" "  first = 0x0034"
check_contains "listing symbol second" "$lst" "  second = 0x0034"

"$ROOT/vaxcpu8" run "$TMP/feat.bin" > "$TMP/feat.out" 2> "$TMP/feat.err"
check_eq "feat run exit" "$?" "0"
printf 'A10' > "$TMP/feat.expected"
check_files_eq "feat run stdout" "$TMP/feat.out" "$TMP/feat.expected"
check_file_empty "feat run stderr" "$TMP/feat.err"

cat > "$TMP/colon.asm" <<'EOF'
LDI #':'
OUT
HLT
EOF
"$ROOT/asm" "$TMP/colon.asm" -o "$TMP/colon.bin" > /dev/null 2> "$TMP/colon.err"
check_eq "colon assemble exit" "$?" "0"
"$ROOT/vaxcpu8" run "$TMP/colon.bin" > "$TMP/colon.out" 2> /dev/null
check_eq "colon run exit" "$?" "0"
printf ':' > "$TMP/colon.expected"
check_files_eq "colon output" "$TMP/colon.out" "$TMP/colon.expected"

cat > "$TMP/quotes.asm" <<'EOF'
.org 0x00
.byte "a;b", ';', ':', "x:y"
.byte '\'', "\"\\"
EOF
"$ROOT/asm" "$TMP/quotes.asm" -o "$TMP/quotes.bin" > /dev/null 2> "$TMP/quotes.err"
check_eq "quotes assemble exit" "$?" "0"
check_eq "quotes bytes" "$(hex_at "$TMP/quotes.bin" 0 11)" "613B623B3A783A7927225C"

mkdir -p "$TMP/def/in" "$TMP/def/out"
cp "$TMP/feat.asm" "$TMP/def/in/sample.asm"
cp "$TMP/feat.asm" "$TMP/def/in/other.asm"
( cd "$TMP/def/out" && "$ROOT/asm" ../in/sample.asm > stdout.txt 2> stderr.txt )
check_eq "default naming exit" "$?" "0"
check_exists "default bin" "$TMP/def/out/sample.bin"
check_exists "default hex" "$TMP/def/out/sample.hex"
check_exists "default lst" "$TMP/def/out/sample.lst"
check_eq "default bin size" "$(wc -c < "$TMP/def/out/sample.bin" | tr -d ' ')" "256"

( cd "$TMP/def/out" && "$ROOT/asm" ../in/other.asm > /dev/null 2>&1 )
check_eq "default nested input exit" "$?" "0"
check_exists "default nested bin" "$TMP/def/out/other.bin"
check_exists "default nested hex" "$TMP/def/out/other.hex"
check_exists "default nested lst" "$TMP/def/out/other.lst"

"$ROOT/asm" "$TMP/feat.asm" -o "$TMP/derived.bin" > /dev/null 2> "$TMP/derived.err"
check_eq "derived outputs exit" "$?" "0"
check_exists "derived bin" "$TMP/derived.bin"
check_exists "derived hex" "$TMP/derived.hex"
check_exists "derived lst" "$TMP/derived.lst"
"$ROOT/asm" "$TMP/feat.asm" "--output=$TMP/eq.bin" "--hex=$TMP/eq.hex" "--lst=$TMP/eq.lst" > /dev/null 2>&1
check_eq "equals options exit" "$?" "0"
check_files_eq "equals output" "$TMP/eq.bin" "$TMP/feat.bin"
check_files_eq "equals hex" "$TMP/eq.hex" "$TMP/feat.hex"

"$ROOT/asm" > "$TMP/ae.out" 2> "$TMP/ae.err"
check_eq "asm no input exit" "$?" "1"
check_contains "asm no input message" "$(cat "$TMP/ae.err")" "no input file specified"

"$ROOT/asm" "$TMP/feat.asm" -o > "$TMP/ae.out" 2> "$TMP/ae.err"
check_eq "asm -o missing arg exit" "$?" "1"
check_contains "asm -o missing arg message" "$(cat "$TMP/ae.err")" "requires an argument"

"$ROOT/asm" "$TMP/feat.asm" --weird > "$TMP/ae.out" 2> "$TMP/ae.err"
check_eq "asm unknown option exit" "$?" "1"
check_contains "asm unknown option message" "$(cat "$TMP/ae.err")" "unknown option '--weird'"

"$ROOT/asm" "$TMP/feat.asm" "$TMP/feat.asm" > "$TMP/ae.out" 2> "$TMP/ae.err"
check_eq "asm multiple inputs exit" "$?" "1"
check_contains "asm multiple inputs message" "$(cat "$TMP/ae.err")" "multiple input files"

"$ROOT/asm" "$TMP/nope.asm" > "$TMP/ae.out" 2> "$TMP/ae.err"
check_eq "asm missing file exit" "$?" "1"
check_contains "asm missing file message" "$(cat "$TMP/ae.err")" "cannot read"

"$ROOT/asm" --help > "$TMP/ae.out" 2> "$TMP/ae.err"
check_eq "asm --help exit" "$?" "0"
check_contains "asm --help usage" "$(cat "$TMP/ae.out")" "Usage:"

expect_asm_error() {
    _name=$1
    _src=$2
    _line=$3
    _needle=$4
    printf '%s' "$_src" > "$TMP/err.asm"
    rm -f "$TMP/err.bin" "$TMP/err.hex" "$TMP/err.lst"
    "$ROOT/asm" "$TMP/err.asm" -o "$TMP/err.bin" --hex "$TMP/err.hex" --lst "$TMP/err.lst" \
        > "$TMP/err.out" 2> "$TMP/err.err"
    _rc=$?
    if [ "$_rc" -eq 1 ]; then pass; else fail "$_name: expected exit 1, got $_rc"; fi
    _msg=$(cat "$TMP/err.err")
    case "$_msg" in
        *"err.asm:${_line}: error:"*) pass ;;
        *) fail "$_name: expected line ${_line} error, got [$_msg]" ;;
    esac
    case "$_msg" in
        *"$_needle"*) pass ;;
        *) fail "$_name: missing [$_needle] in [$_msg]" ;;
    esac
    if [ -e "$TMP/err.bin" ] || [ -e "$TMP/err.hex" ] || [ -e "$TMP/err.lst" ]; then
        fail "$_name: output files left behind"
    else
        pass
    fi
}

expect_asm_error "undefined symbol" 'LDI #1
JMP nowhere
' 2 "undefined symbol 'nowhere'"

expect_asm_error "duplicate label" 'loop: NOP
NOP
loop: HLT
' 3 "duplicate label 'loop'"

expect_asm_error "reserved label B" 'B: NOP
' 1 "reserved for register B"

expect_asm_error "lowercase reserved label b" 'b: NOP
' 1 "reserved for register B"

expect_asm_error "invalid label" '123abc: NOP
' 1 "invalid label '123abc' before ':'"

expect_asm_error "unknown mnemonic" 'NOP
FOO B
' 2 "unknown mnemonic 'FOO'"

expect_asm_error "invalid mnemonic char" 'NOP
@bad
' 2 "invalid mnemonic '@bad'"

expect_asm_error "unknown directive" '.foo 1
' 1 "unknown directive '.foo'"

expect_asm_error "immediate out of range" 'NOP
LDI #256
' 2 "value 256 out of range"

expect_asm_error "invalid binary literal" 'LDI #0b102
' 1 "invalid binary literal '0b102'"

expect_asm_error "invalid hex literal" 'LDI #0xZZ
' 1 "invalid hexadecimal literal '0xZZ'"

expect_asm_error "invalid decimal literal" 'LDI #12abc
' 1 "invalid numeric literal '12abc'"

expect_asm_error "org backwards" '.org 0x10
.byte 0
.org 0x00
' 3 "cannot move backwards"

expect_asm_error "org label rejected" '.org start
' 1 "requires a numeric constant"

expect_asm_error "org missing operand" '.org
' 1 "'.org' requires an address"

expect_asm_error "org out of range" '.org 0x100
' 1 "value 256 out of range"

expect_asm_error "address exhausted" '.org 0xFF
.byte 1, 2
' 2 "address space exhausted"

expect_asm_error "byte missing operand" '.byte
' 1 "'.byte' requires at least one value"

expect_asm_error "byte empty value" '.byte 1,
' 1 "empty value in '.byte' directive"

expect_asm_error "byte out of range" '.byte 256
' 1 "value 256 out of range"

expect_asm_error "unterminated string" 'LDI #1
.byte "abc
' 2 "unterminated string literal"

expect_asm_error "unterminated char" "LDI #'A
" 1 "unterminated character literal"

expect_asm_error "unknown escape" '.byte "a\q"
' 1 "unknown escape sequence '\\q'"

expect_asm_error "empty char literal" "LDI #''
" 1 "empty character literal"

expect_asm_error "multi char literal" "LDI #'AB'
" 1 "exactly one character"

expect_asm_error "missing LDI operand" 'LDI
' 1 "missing immediate operand for 'LDI'"

expect_asm_error "implied operand" '.org 0
NOP 1
' 2 "takes no operands"

expect_asm_error "ADD immediate" 'ADD #5
' 1 "immediate '#' is not allowed"

expect_asm_error "address immediate" 'JMP #5
' 1 "immediate '#' is only allowed with LDI"

expect_asm_error "missing address operand" 'JMP
' 1 "missing address operand for 'JMP'"

expect_asm_error "missing ALU operand" 'ADD
' 1 "missing operand for 'ADD'"

printf 's\nm\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg1.out" 2> "$TMP/dbg1.err"
check_eq "debug basic exit" "$?" "0"
check_file_empty "debug basic stderr" "$TMP/dbg1.err"
dtext=$(cat "$TMP/dbg1.out")
check_contains "debug header" "$dtext" "VaxCPU-8 Debugger | fib.bin | PAUSED | speed 10/s | run:instr"
check_contains "debug labels loaded" "$dtext" "Loaded 256 bytes at 0x0000 with labels"
check_contains "debug registers panel" "$dtext" "Registers:"
check_contains "debug flags panel" "$dtext" "FLAGS: Z=0 C=0 N=0 V=0 (0x0)"
check_contains "debug bus panel" "$dtext" "MAR=0x00  MDR=0x00  BUS=0x00  Phase=NONE  Step=0/0"
check_contains "debug signals panel" "$dtext" "Signals: none"
check_contains "debug micro-op panel" "$dtext" "Micro-op: reset: PC=0x0000 SP=0xFF"
check_contains "debug current instruction" "$dtext" "Next @ 0x0000: 11 40  LDA 0x40"
check_contains "debug stack panel" "$dtext" "Stack: empty (SP=0xFF, capacity 253)"
check_contains "debug RAM PC panel" "$dtext" "RAM around PC (0x0000):"
check_contains "debug RAM SP panel" "$dtext" "RAM around SP (0xFF):"
check_contains "debug breakpoint panel" "$dtext" "Breakpoints:"
check_contains "debug output panel" "$dtext" "Output (0 bytes):"
check_contains "debug step state" "$dtext" "Cycles: 5  Instructions: 1  Max cycles: 1000000"
check_contains "debug step PC" "$dtext" "PC=0x0002"
check_contains "debug step disasm" "$dtext" "Next @ 0x0002: 12 FD  STA 0xFD"
check_contains "debug step message" "$dtext" "Stepped 0x0000 (5 cycles); next PC=0x0002"
check_contains "debug micro cycles" "$dtext" "Cycles: 6  Instructions: 1  Max cycles: 1000000"
check_contains "debug micro phase" "$dtext" "Phase=FETCH"
check_contains "debug micro bus" "$dtext" "MAR=0x02  MDR=0x12  BUS=0x12"
check_contains "debug micro signals" "$dtext" "Signals: MEM_RD|MAR_LOAD|MDR_LOAD|PC_INC"
check_contains "debug micro op" "$dtext" "Micro-op: fetch opcode @0x0002 -> 0x12"
check_contains "debug micro message" "$dtext" "Micro-step FETCH (cycle 6): fetch opcode @0x0002 -> 0x12"

printf 'm\nm\nm\nm\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbgm.out" 2> "$TMP/dbgm.err"
check_eq "debug micro x4 exit" "$?" "0"
mtext=$(cat "$TMP/dbgm.out")
check_contains "debug micro 4 decode" "$mtext" "Micro-step DECODE (cycle 2): decode 0x11 -> LDA (2-byte, 5 cycles)"
check_contains "debug micro 4 operand" "$mtext" "Micro-step OPERAND (cycle 3): fetch operand @0x0001 -> 0x40"
check_contains "debug micro 4 execute" "$mtext" "Micro-step EXECUTE (cycle 4): read RAM[0x40] -> MDR (0x00)"
check_contains "debug micro 4 state" "$mtext" "Cycles: 4  Instructions: 0  Max cycles: 1000000"
check_contains "debug micro 4 phase" "$mtext" "Phase=EXECUTE  Step=4/5"

printf 'b loop\nr\nr\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg2.out" 2> "$TMP/dbg2.err"
check_eq "debug breakpoint exit" "$?" "0"
check_file_empty "debug breakpoint stderr" "$TMP/dbg2.err"
btext=$(cat "$TMP/dbg2.out")
check_contains "breakpoint set message" "$btext" "Breakpoint set at 0x0004 (loop)"
check_contains "breakpoint hit 1" "$btext" "Breakpoint hit at 0x0004 (loop) after 9 cycles"
check_contains "breakpoint hit 1 state" "$btext" "Cycles: 9  Instructions: 2  Max cycles: 1000000"
check_contains "breakpoint hit 1 PC" "$btext" "PC=0x0004"
check_contains "breakpoint hit 1 disasm" "$btext" "Next @ 0x0004: 10 20  LDI #0x20"
check_contains "breakpoint hit 1 output" "$btext" "Output (1 bytes):"
check_contains "breakpoint hit 2" "$btext" "Breakpoint hit at 0x0004 (loop) after 46 cycles"
check_contains "breakpoint hit 2 state" "$btext" "Cycles: 55  Instructions: 14  Max cycles: 1000000"
check_contains "breakpoint hit 2 output" "$btext" "Output (3 bytes):"
check_contains "breakpoint hit 2 panel" "$btext" "| 0 1"

printf 'b 4\nb 0x0004\nu loop\nbreaks\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg3.out" 2> "$TMP/dbg3.err"
check_eq "debug breakpoint edit exit" "$?" "0"
b3=$(cat "$TMP/dbg3.out")
check_contains "breakpoint number" "$b3" "Breakpoint set at 0x0004 (loop)"
check_contains "breakpoint duplicate" "$b3" "Breakpoint already set at 0x0004"
check_contains "breakpoint removed" "$b3" "Breakpoint removed at 0x0004"
check_contains "breakpoints empty" "$b3" "Breakpoints: (none)"
printf 'b nosuch\nb 0x99\nu 0x44\ng bogus\nlimit nope\nspeed 42\nbogus\nq\n' | \
    "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg4.out" 2> "$TMP/dbg4.err"
check_eq "debug errors exit" "$?" "0"
b4=$(cat "$TMP/dbg4.out")
check_contains "bad label" "$b4" "Unknown label or address 'nosuch'"
check_contains "bogus unit" "$b4" "Usage: unit [instr|micro]"
check_contains "bad limit" "$b4" "Invalid cycle limit 'nope'"
check_contains "bad speed" "$b4" "Invalid speed level '42'"
check_contains "unknown command" "$b4" "Unknown command 'bogus'"

printf 'b 0x50\nb 0x50\nu 0x51\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg5.out" 2> "$TMP/dbg5.err"
check_eq "debug numeric breakpoint exit" "$?" "0"
b5=$(cat "$TMP/dbg5.out")
check_contains "numeric b set" "$b5" "Breakpoint set at 0x0050"
check_contains "numeric b duplicate" "$b5" "Breakpoint already set at 0x0050"
check_contains "numeric b missing" "$b5" "No breakpoint set at 0x0051"

printf 'b loop\ns\nz\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg6.out" 2> "$TMP/dbg6.err"
check_eq "debug reset exit" "$?" "0"
b6=$(cat "$TMP/dbg6.out")
check_contains "reset message" "$b6" "Reset: image reloaded (256 bytes at 0x0000), PC=0x0000 SP=0x00FF"
reset_zero=$(grep -cF 'Cycles: 0  Instructions: 0  Max cycles: 1000000' "$TMP/dbg6.out")
check_eq "reset restores zero cycles" "$reset_zero" "3"
kept_bp=$(grep -cF '  0x0004 (loop)' "$TMP/dbg6.out")
check_eq "reset keeps breakpoint in snapshots" "$kept_bp" "3"

printf 'b mul8\nr\nq\n' | "$ROOT/vaxcpu8" debug build/programs/mul.bin > "$TMP/dbg7.out" 2> "$TMP/dbg7.err"
check_eq "debug stack exit" "$?" "0"
b7=$(cat "$TMP/dbg7.out")
check_contains "debug stack depth" "$b7" "Stack: depth=2/253, SP=0xFB, TOS: 0x0A @0xFC 0x00 @0xFF"
check_contains "debug stack PC" "$b7" "PC=0x0012"

printf 'r\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg8.out" 2> "$TMP/dbg8.err"
check_eq "debug run halt exit" "$?" "0"
b8=$(cat "$TMP/dbg8.out")
check_contains "debug halted header" "$b8" "VaxCPU-8 Debugger | fib.bin | HALTED | speed 10/s | run:instr"
check_contains "debug halted message" "$b8" "Halted at PC=0x001C after 602 cycles (+602)"
check_contains "debug halted cycles" "$b8" "Cycles: 602  Instructions: 157  Max cycles: 1000000"
check_contains "debug halted disasm" "$b8" "HALTED after 0x001B: 01  HLT"
check_contains "debug halted output size" "$b8" "Output (37 bytes):"
check_contains "debug halted output text" "$b8" "| 0 1 1 2 3 5 8 13 21 34 55 89 144 233"
printf 'r\ns\nz\nr\nq\n' | "$ROOT/vaxcpu8" debug build/programs/mul.bin > "$TMP/dbg9.out" 2> "$TMP/dbg9.err"
check_eq "debug rerun after reset exit" "$?" "0"
b9=$(cat "$TMP/dbg9.out")
check_contains "debug stopped step message" "$b9" "CPU is stopped; press z (reset) before stepping"
check_contains "debug captured mul output" "$b9" "143"

printf 'limit 3\nr\nlimit 0\nlimit 20\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg10.out" 2> "$TMP/dbg10.err"
check_eq "debug limit exit" "$?" "0"
b10=$(cat "$TMP/dbg10.out")
check_contains "debug limit set" "$b10" "Cycle limit set to 3 cycles"
check_contains "debug fault status" "$b10" "VaxCPU-8 Debugger | fib.bin | FAULT | speed 10/s | run:instr"
check_contains "debug fault message" "$b10" "cycle limit exceeded: maximum 3 cycles reached at PC=0x0002"
check_contains "debug limit disabled" "$b10" "Cycle limit disabled (unlimited)"
check_contains "debug limit 20" "$b10" "Max cycles: 20"

printf '+\n-\nspeed 0\n+\n-\nspeed 1\n-\n+\nspeed 8\n+\nspeed 9\nq\n' | \
    "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg11.out" 2> "$TMP/dbg11.err"
check_eq "debug speed exit" "$?" "0"
b11=$(cat "$TMP/dbg11.out")
check_contains "speed default" "$b11" "speed 10/s | run:instr"
check_contains "speed up" "$b11" "Speed: 20/s (level 5/8)"
check_contains "speed down" "$b11" "Speed: 10/s (level 4/8)"
check_contains "speed max" "$b11" "Speed: MAX (level 0/8)"
check_contains "speed at max" "$b11" "Speed already at MAX (fastest)"
check_contains "speed max down" "$b11" "Speed: 1000/s (level 8/8)"
check_contains "speed slowest" "$b11" "Speed: 1/s (level 1/8)"
check_contains "speed at slowest" "$b11" "Speed already at 1/s (slowest)"
check_contains "speed 8 up wraps to max" "$b11" "Speed: MAX (level 0/8)"
check_contains "speed invalid" "$b11" "Invalid speed level '9'"

printf 'g\ng micro\ng instr\nhelp\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg12.out" 2> "$TMP/dbg12.err"
check_eq "debug unit/help exit" "$?" "0"
b12=$(cat "$TMP/dbg12.out")
check_contains "unit toggle header" "$b12" "run:micro"
check_contains "unit micro message" "$b12" "Continuous run unit: micro-cycle"
check_contains "unit instr message" "$b12" "Continuous run unit: instruction"
check_contains "debugger help" "$b12" "VaxCPU-8 Debugger commands"

printf 'b loop\nq\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin --listing build/programs/fib.lst \
    > "$TMP/dbg13.out" 2> "$TMP/dbg13.err"
check_eq "debug explicit listing exit" "$?" "0"
check_contains "debug explicit listing labels" "$(cat "$TMP/dbg13.out")" "Breakpoint set at 0x0004 (loop)"

printf 'q\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin --listing "$TMP/missing.lst" \
    > "$TMP/dbg14.out" 2> "$TMP/dbg14.err"
check_eq "debug missing listing exit" "$?" "1"
check_contains "debug missing listing message" "$(cat "$TMP/dbg14.err")" "cannot open listing"

cp build/programs/fib.bin "$TMP/nolabel.bin"
printf 'b loop\nq\n' | "$ROOT/vaxcpu8" debug "$TMP/nolabel.bin" > "$TMP/dbg15.out" 2> "$TMP/dbg15.err"
check_eq "debug no listing exit" "$?" "0"
b15=$(cat "$TMP/dbg15.out")
check_contains "debug no listing load" "$b15" "Loaded 256 bytes at 0x0000;"
check_contains "debug no listing labels" "$b15" "Unknown label or address 'loop' (no listing symbols loaded)"

printf 'r\nq\n' | "$ROOT/vaxcpu8" debug "$TMP/raw_hello.bin" --origin 0x10 --max-cycles 100 \
    > "$TMP/dbg16.out" 2> "$TMP/dbg16.err"
check_eq "debug origin exit" "$?" "0"
b16=$(cat "$TMP/dbg16.out")
check_contains "debug origin load" "$b16" "Loaded 4 bytes at 0x0010;"
check_contains "debug origin halt" "$b16" "Halted at PC=0x0014 after 10 cycles (+10)"
check_contains "debug origin output" "$b16" "| H"
check_contains "debug max cycles cli" "$b16" "Max cycles: 100"

printf 'q\n' | "$ROOT/vaxcpu8" debug "$TMP/missing_img.bin" > "$TMP/dbg17.out" 2> "$TMP/dbg17.err"
check_eq "debug missing image exit" "$?" "1"
check_contains "debug missing image message" "$(cat "$TMP/dbg17.err")" "cannot open image"

printf 's\n' | "$ROOT/vaxcpu8" debug build/programs/fib.bin > "$TMP/dbg18.out" 2> "$TMP/dbg18.err"
check_eq "debug EOF exit" "$?" "0"
check_contains "debug EOF stepped" "$(cat "$TMP/dbg18.out")" "Cycles: 5  Instructions: 1"
check_file_empty "debug EOF stderr" "$TMP/dbg18.err"

"$ROOT/asm" examples/hello.asm -o "$TMP/hello.bin" --hex "$TMP/hello.hex" --lst "$TMP/hello.lst" > /dev/null 2> "$TMP/hello.err"
check_eq "hello assemble exit" "$?" "0"
"$ROOT/vaxcpu8" run "$TMP/hello.bin" > "$TMP/hello.out" 2> "$TMP/hello.err"
check_eq "hello run exit" "$?" "0"
printf 'Hello, VaxCPU-8!\n' > "$TMP/hello.expected"
check_files_eq "hello output" "$TMP/hello.out" "$TMP/hello.expected"

if [ "$FAIL" -eq 0 ]; then
    printf 'Integration tests: all %d checks passed\n' "$PASS"
    exit 0
fi
printf 'Integration tests: %d of %d checks FAILED\n' "$FAIL" "$((PASS + FAIL))" >&2
exit 1
