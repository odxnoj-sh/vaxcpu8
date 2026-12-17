#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "isa.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { \
        g_failures++; \
        fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n"); \
    } \
} while (0)

#define F(z, c, n, v) ((uint8_t)(((z) ? CPU_FLAG_Z : 0) | ((c) ? CPU_FLAG_C : 0) | \
                                 ((n) ? CPU_FLAG_N : 0) | ((v) ? CPU_FLAG_V : 0)))

typedef struct {
    char data[4096];
    size_t len;
} Capture;

static void cap_reset(Capture *c)
{
    c->len = 0;
    c->data[0] = '\0';
}

static void cap_cb(void *ctx, char ch)
{
    Capture *c = (Capture *)ctx;
    if (c->len + 1 < sizeof(c->data)) {
        c->data[c->len++] = ch;
        c->data[c->len] = '\0';
    }
}

static void load_mem(CPU *cpu, Capture *cap, const uint8_t *mem, int len)
{
    cap_reset(cap);
    cpu_init(cpu, 0);
    if (cpu_load(cpu, mem, (size_t)len, 0) != 0) {
        g_failures++;
        fprintf(stderr, "FAIL: cpu_load failed for len=%d\n", len);
    }
    cpu->output = cap_cb;
    cpu->output_ctx = cap;
}

static uint8_t emit(uint8_t *mem, int *pc, const char *mnem, IsaOperandKind kind, int operand)
{
    uint8_t op = 0;
    if (isa_lookup(mnem, kind, &op) != 0) {
        g_failures++;
        fprintf(stderr, "FAIL: isa_lookup failed for %s kind %d\n", mnem, (int)kind);
        return 0;
    }
    mem[(*pc)++] = op;
    if (isa_table[op].size == 2) {
        mem[(*pc)++] = (uint8_t)operand;
    }
    return op;
}

static void test_isa_table(void)
{
    uint8_t op = 0;
    uint8_t mem[256];
    char buf[64];
    int len = 0;
    int valid = 0;
    int i;

    for (i = 0; i < 256; i++) {
        if (isa_table[i].mnemonic != NULL) valid++;
    }
    CHECK(valid == 31, "expected 31 valid opcodes, got %d", valid);
    CHECK(isa_decode(0x77) == NULL, "0x77 should be invalid");
    CHECK(isa_decode(0xFF) == NULL, "0xFF should be invalid");
    CHECK(isa_decode(0x00) == &isa_table[0x00], "decode 0x00");

    CHECK(isa_lookup("NOP", OP_NONE, &op) == 0 && op == 0x00, "NOP encoding");
    CHECK(isa_lookup("HLT", OP_NONE, &op) == 0 && op == 0x01, "HLT encoding");
    CHECK(isa_lookup("RET", OP_NONE, &op) == 0 && op == 0x02, "RET encoding");
    CHECK(isa_lookup("OUT", OP_NONE, &op) == 0 && op == 0x03, "OUT encoding");
    CHECK(isa_lookup("PUSH", OP_NONE, &op) == 0 && op == 0x04, "PUSH encoding");
    CHECK(isa_lookup("POP", OP_NONE, &op) == 0 && op == 0x05, "POP encoding");
    CHECK(isa_lookup("MOV_AB", OP_NONE, &op) == 0 && op == 0x06, "MOV_AB encoding");
    CHECK(isa_lookup("MOV_BA", OP_NONE, &op) == 0 && op == 0x07, "MOV_BA encoding");
    CHECK(isa_lookup("NOT", OP_NONE, &op) == 0 && op == 0x08, "NOT encoding");
    CHECK(isa_lookup("SHL", OP_NONE, &op) == 0 && op == 0x09, "SHL encoding");
    CHECK(isa_lookup("SHR", OP_NONE, &op) == 0 && op == 0x0A, "SHR encoding");
    CHECK(isa_lookup("LDI", OP_IMM, &op) == 0 && op == 0x10, "LDI encoding");
    CHECK(isa_lookup("LDA", OP_ADDR, &op) == 0 && op == 0x11, "LDA encoding");
    CHECK(isa_lookup("STA", OP_ADDR, &op) == 0 && op == 0x12, "STA encoding");
    CHECK(isa_lookup("JMP", OP_ADDR, &op) == 0 && op == 0x13, "JMP encoding");
    CHECK(isa_lookup("JZ", OP_ADDR, &op) == 0 && op == 0x14, "JZ encoding");
    CHECK(isa_lookup("JNZ", OP_ADDR, &op) == 0 && op == 0x15, "JNZ encoding");
    CHECK(isa_lookup("JC", OP_ADDR, &op) == 0 && op == 0x16, "JC encoding");
    CHECK(isa_lookup("CALL", OP_ADDR, &op) == 0 && op == 0x17, "CALL encoding");
    CHECK(isa_lookup("ADD", OP_REG_B, &op) == 0 && op == 0x20, "ADD B encoding");
    CHECK(isa_lookup("SUB", OP_REG_B, &op) == 0 && op == 0x21, "SUB B encoding");
    CHECK(isa_lookup("AND", OP_REG_B, &op) == 0 && op == 0x22, "AND B encoding");
    CHECK(isa_lookup("OR", OP_REG_B, &op) == 0 && op == 0x23, "OR B encoding");
    CHECK(isa_lookup("XOR", OP_REG_B, &op) == 0 && op == 0x24, "XOR B encoding");
    CHECK(isa_lookup("CMP", OP_REG_B, &op) == 0 && op == 0x25, "CMP B encoding");
    CHECK(isa_lookup("ADD", OP_ADDR, &op) == 0 && op == 0x30, "ADD addr encoding");
    CHECK(isa_lookup("SUB", OP_ADDR, &op) == 0 && op == 0x31, "SUB addr encoding");
    CHECK(isa_lookup("AND", OP_ADDR, &op) == 0 && op == 0x32, "AND addr encoding");
    CHECK(isa_lookup("OR", OP_ADDR, &op) == 0 && op == 0x33, "OR addr encoding");
    CHECK(isa_lookup("XOR", OP_ADDR, &op) == 0 && op == 0x34, "XOR addr encoding");
    CHECK(isa_lookup("CMP", OP_ADDR, &op) == 0 && op == 0x35, "CMP addr encoding");

    CHECK(isa_lookup("ldi", OP_IMM, &op) == 0 && op == 0x10, "case-insensitive LDI");
    CHECK(isa_lookup("AdD", OP_REG_B, &op) == 0 && op == 0x20, "case-insensitive ADD");
    CHECK(isa_lookup("ADD", OP_NONE, &op) != 0, "ADD with no operand must fail");
    CHECK(isa_lookup("LDI", OP_NONE, &op) != 0, "LDI with wrong operand must fail");
    CHECK(isa_lookup("BOGUS", OP_NONE, &op) != 0, "unknown mnemonic must fail");
    CHECK(isa_lookup(NULL, OP_NONE, &op) != 0, "NULL mnemonic must fail");
    CHECK(isa_lookup("NOP", OP_NONE, NULL) != 0, "NULL opcode output must fail");

    CHECK(isa_table[0x00].size == 1 && isa_table[0x00].cycles == 3, "NOP size/cycles");
    CHECK(isa_table[0x01].size == 1 && isa_table[0x01].cycles == 3, "HLT size/cycles");
    CHECK(isa_table[0x02].size == 1 && isa_table[0x02].cycles == 4, "RET size/cycles");
    CHECK(isa_table[0x03].size == 1 && isa_table[0x03].cycles == 3, "OUT size/cycles");
    CHECK(isa_table[0x04].size == 1 && isa_table[0x04].cycles == 3, "PUSH size/cycles");
    CHECK(isa_table[0x05].size == 1 && isa_table[0x05].cycles == 3, "POP size/cycles");
    CHECK(isa_table[0x06].size == 1 && isa_table[0x06].cycles == 3, "MOV_AB size/cycles");
    CHECK(isa_table[0x07].size == 1 && isa_table[0x07].cycles == 3, "MOV_BA size/cycles");
    CHECK(isa_table[0x08].size == 1 && isa_table[0x08].cycles == 3, "NOT size/cycles");
    CHECK(isa_table[0x09].size == 1 && isa_table[0x09].cycles == 3, "SHL size/cycles");
    CHECK(isa_table[0x0A].size == 1 && isa_table[0x0A].cycles == 3, "SHR size/cycles");
    CHECK(isa_table[0x10].size == 2 && isa_table[0x10].cycles == 4, "LDI size/cycles");
    CHECK(isa_table[0x11].size == 2 && isa_table[0x11].cycles == 5, "LDA size/cycles");
    CHECK(isa_table[0x12].size == 2 && isa_table[0x12].cycles == 4, "STA size/cycles");
    CHECK(isa_table[0x13].size == 2 && isa_table[0x13].cycles == 4, "JMP size/cycles");
    CHECK(isa_table[0x14].size == 2 && isa_table[0x14].cycles == 4, "JZ size/cycles");
    CHECK(isa_table[0x15].size == 2 && isa_table[0x15].cycles == 4, "JNZ size/cycles");
    CHECK(isa_table[0x16].size == 2 && isa_table[0x16].cycles == 4, "JC size/cycles");
    CHECK(isa_table[0x17].size == 2 && isa_table[0x17].cycles == 6, "CALL size/cycles");
    for (i = 0x20; i <= 0x25; i++) {
        CHECK(isa_table[i].size == 1 && isa_table[i].cycles == 3 &&
              isa_table[i].operand_kind == OP_REG_B, "ALU-reg opcode 0x%02X", i);
    }
    for (i = 0x30; i <= 0x35; i++) {
        CHECK(isa_table[i].size == 2 && isa_table[i].cycles == 5 &&
              isa_table[i].operand_kind == OP_ADDR, "ALU-mem opcode 0x%02X", i);
    }

    memset(mem, 0, sizeof(mem));
    mem[0] = 0x10; mem[1] = 0x2A;
    mem[2] = 0x12; mem[3] = 0x40;
    mem[4] = 0x20; mem[5] = 0x00;
    mem[6] = 0x77;
    mem[7] = 0x14; mem[8] = 0x80;
    mem[9] = 0x11; mem[10] = 0x00;

    CHECK(isa_disassemble(mem, 0, buf, sizeof(buf), &len) == 2, "disasm LDI len");
    CHECK(strcmp(buf, "LDI #0x2A") == 0 && len == 2, "disasm LDI got '%s'", buf);
    CHECK(strcmp((isa_disassemble(mem, 2, buf, sizeof(buf), &len), buf), "STA 0x40") == 0 &&
          len == 2, "disasm STA");
    CHECK(strcmp((isa_disassemble(mem, 4, buf, sizeof(buf), &len), buf), "ADD B") == 0 &&
          len == 1, "disasm ADD B");
    CHECK(strcmp((isa_disassemble(mem, 6, buf, sizeof(buf), &len), buf), "DB 0x77") == 0 &&
          len == 1, "disasm invalid");
    CHECK(strcmp((isa_disassemble(mem, 7, buf, sizeof(buf), &len), buf), "JZ 0x80") == 0 &&
          len == 2, "disasm JZ");
    CHECK(strcmp((isa_disassemble(mem, 9, buf, sizeof(buf), &len), buf), "LDA 0x00") == 0 &&
          len == 2, "disasm LDA");

    memset(mem, 0, sizeof(mem));
    mem[0xFF] = 0x10;
    CHECK(isa_disassemble(mem, 0xFF, buf, sizeof(buf), &len) == 1, "truncated len");
    CHECK(strcmp(buf, "LDI #<?>") == 0 && len == 1, "truncated disasm got '%s'", buf);
    CHECK(isa_disassemble(mem, 0x100, buf, sizeof(buf), &len) == 0 && len == 0,
          "out-of-range disasm address");
    CHECK(isa_disassemble(mem, 0, buf, 0, &len) == 0, "zero-size buffer disasm");
}

static void test_micro_engine(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];

    memset(mem, 0, sizeof(mem));
    {
        int pc = 0;
        emit(mem, &pc, "LDI", OP_IMM, 0xAB);
        emit(mem, &pc, "HLT", OP_NONE, 0);
    }
    cap_reset(&cap);
    cpu_init(&cpu, 100);
    CHECK(cpu.SP == 0xFF, "initial SP is 0xFF");
    CHECK(cpu.PC == 0 && cpu.A == 0 && cpu.B == 0 && cpu.IR == 0, "initial regs zero");
    CHECK(cpu.FLAGS == 0, "initial flags zero");
    CHECK(cpu_stack_depth(&cpu) == 0 && cpu_stack_top_addr(&cpu) == -1, "empty stack");
    cpu.output = cap_cb;
    cpu.output_ctx = &cap;
    CHECK(cpu_load(&cpu, mem, 3, 0) == 0, "cpu_load basic");
    CHECK(cpu.PC == 0 && cpu.SP == 0xFF && cpu.cycles == 0, "load state");

    CHECK(cpu_step_micro(&cpu) == 1, "fetch micro step");
    CHECK(cpu.cycles == 1 && cpu.phase == PHASE_FETCH && cpu.step_no == 1, "fetch phase");
    CHECK(cpu.MAR == 0 && cpu.MDR == 0x10 && cpu.bus == 0x10, "fetch bus state");
    CHECK(cpu.PC == 1, "fetch increments PC");
    CHECK(strcmp(cpu_phase_name(cpu.phase), "FETCH") == 0, "phase name");
    CHECK((cpu.control & (CS_MEM_RD | CS_MAR_LOAD | CS_MDR_LOAD | CS_PC_INC)) ==
          (CS_MEM_RD | CS_MAR_LOAD | CS_MDR_LOAD | CS_PC_INC), "fetch control signals");
    CHECK(cpu.instr_active == 1, "instruction active after fetch");
    {
        char sig[128];
        cpu_format_signals(cpu.control, sig, sizeof(sig));
        CHECK(strcmp(sig, "MEM_RD|MAR_LOAD|MDR_LOAD|PC_INC") == 0,
              "signal formatting got '%s'", sig);
    }

    CHECK(cpu_step_micro(&cpu) == 1, "decode micro step");
    CHECK(cpu.cycles == 2 && cpu.phase == PHASE_DECODE && cpu.step_no == 2, "decode phase");
    CHECK(cpu.IR == 0x10 && cpu.control == CS_IR_LOAD, "decode IR load");
    CHECK(cpu.step_total == 4, "LDI total micro-steps = 4, got %d", cpu.step_total);

    CHECK(cpu_step_micro(&cpu) == 1, "operand micro step");
    CHECK(cpu.cycles == 3 && cpu.phase == PHASE_OPERAND && cpu.step_no == 3, "operand phase");
    CHECK(cpu.PC == 2 && cpu.operand == 0xAB && cpu.MDR == 0xAB && cpu.bus == 0xAB,
          "operand fetch");
    CHECK(cpu.MAR == 1, "operand MAR");

    CHECK(cpu_step_micro(&cpu) == 1, "execute micro step");
    CHECK(cpu.cycles == 4 && cpu.phase == PHASE_EXECUTE && cpu.step_no == 4, "execute phase");
    CHECK(cpu.A == 0xAB && cpu.instructions == 1, "LDI result");
    CHECK(cpu.instr_active == 0, "instruction finished");
    CHECK(cpu.control == CS_A_LOAD, "LDI execute control");
    CHECK(cpu.cycles == 4, "LDI takes 4 cycles");

    CHECK(cpu_step_instruction(&cpu) == 1, "HLT step instruction");
    CHECK(cpu.halted == 1 && cpu.faulted == 0, "HLT halted");
    CHECK(cpu.cycles == 7 && cpu.instructions == 2, "HLT cycles/instructions");
    CHECK((cpu.control & CS_HALT) != 0, "HLT asserts CS_HALT");
    CHECK(cpu_step_micro(&cpu) == 0, "no micro steps after halt");
    CHECK(cpu_step_instruction(&cpu) == 0, "no instruction steps after halt");
    CHECK(cpu_run(&cpu) == 0, "run on halted CPU returns 0");
}

static void test_load_store_mov(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc = 0;
    uint8_t op;

    memset(mem, 0, sizeof(mem));
    emit(mem, &pc, "LDI", OP_IMM, 0x12);
    emit(mem, &pc, "STA", OP_ADDR, 0x80);
    emit(mem, &pc, "LDI", OP_IMM, 0x00);
    emit(mem, &pc, "LDA", OP_ADDR, 0x80);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x34);
    emit(mem, &pc, "MOV_BA", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);

    load_mem(&cpu, &cap, mem, pc);

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x12 && cpu.cycles == 4, "LDI 0x12");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.ram[0x80] == 0x12, "STA stores A");
    CHECK(cpu.cycles == 8 && cpu.PC == 4, "STA cycles/PC");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0 && cpu.cycles == 12, "LDI 0");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x12, "LDA loads");
    CHECK(cpu.cycles == 17 && cpu.PC == 8 && cpu.MAR == 0x80 && cpu.MDR == 0x12,
          "LDA cycles/bus");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.B == 0x12 && cpu.A == 0x12, "MOV_AB");
    CHECK(cpu.cycles == 20 && cpu.FLAGS == 0, "MOV_AB cycles/flags");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x34 && cpu.cycles == 24, "LDI 0x34");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x12 && cpu.B == 0x12, "MOV_BA");
    CHECK(cpu.cycles == 27 && cpu.FLAGS == 0, "MOV_BA cycles/flags");
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.halted, "HLT at end");
    CHECK(cpu.cycles == 30 && cpu.instructions == 8, "final counts");

    load_mem(&cpu, &cap, mem, pc);
    cpu.FLAGS = F(1, 1, 0, 1);
    cpu.B = 0x77;
    cpu_step_instruction(&cpu);
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "LDI preserves flags");
    cpu_step_instruction(&cpu);
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "STA preserves flags");
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "LDA preserves flags");
    cpu.A = 0x55;
    cpu.B = 0xAA;
    cpu_step_instruction(&cpu);
    CHECK(cpu.FLAGS == F(1, 1, 0, 1) && cpu.B == 0x55, "MOV_AB flags");
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x55 && cpu.B == 0x55, "MOV_BA moves B to A");
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "MOV_BA preserves flags");
    (void)op;

    {
        uint8_t mem2[256];
        int p = 0;
        memset(mem2, 0, sizeof(mem2));
        emit(mem2, &p, "LDI", OP_IMM, 0xAB);
        emit(mem2, &p, "STA", OP_ADDR, 0xFF);
        emit(mem2, &p, "HLT", OP_NONE, 0);
        load_mem(&cpu, &cap, mem2, p);
        cpu.B = 0x5A;
        (void)cpu_run(&cpu);
        CHECK(cpu.ram[0xFF] == 0xAB && cpu.ram[0xFE] == 0 && cap.len == 0,
              "STA 0xFF is plain RAM, no output");
        CHECK(cpu.B == 0x5A, "LDI leaves B intact");
    }
}

static void test_not_shift(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc;

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x0F);
    emit(mem, &pc, "NOT", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    CHECK(cpu_step_instruction(&cpu) == 1, "step NOT");
    CHECK(cpu.A == 0xF0 && cpu.FLAGS == F(0, 0, 1, 0), "NOT 0x0F -> 0xF0 N=1");
    CHECK(cpu.cycles == 7, "NOT cycles 3");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0xFF);
    emit(mem, &pc, "NOT", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x00 && cpu.FLAGS == F(1, 0, 0, 0), "NOT 0xFF -> 0 Z=1");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x5A);
    emit(mem, &pc, "NOT", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu.FLAGS = F(1, 1, 0, 1);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0xA5 && cpu.FLAGS == F(0, 0, 1, 0), "NOT clears C and V");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x81);
    emit(mem, &pc, "SHL", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    CHECK(cpu_step_instruction(&cpu) == 1, "step SHL");
    CHECK(cpu.A == 0x02 && cpu.FLAGS == F(0, 1, 0, 1), "SHL 0x81 flags=%02X", cpu.FLAGS);
    CHECK(cpu.cycles == 7, "SHL cycles 3");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x40);
    emit(mem, &pc, "SHL", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x80 && cpu.FLAGS == F(0, 0, 1, 1), "SHL 0x40 flags=%02X", cpu.FLAGS);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x80);
    emit(mem, &pc, "SHL", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x00 && cpu.FLAGS == F(1, 1, 0, 1), "SHL 0x80 flags=%02X", cpu.FLAGS);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x00);
    emit(mem, &pc, "SHL", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu.FLAGS = F(0, 1, 1, 1);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x00 && cpu.FLAGS == F(1, 0, 0, 0), "SHL 0x00 flags=%02X", cpu.FLAGS);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x81);
    emit(mem, &pc, "SHR", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    CHECK(cpu_step_instruction(&cpu) == 1, "step SHR");
    CHECK(cpu.A == 0x40 && cpu.FLAGS == F(0, 1, 0, 0), "SHR 0x81 flags=%02X", cpu.FLAGS);
    CHECK(cpu.cycles == 7, "SHR cycles 3");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x01);
    emit(mem, &pc, "SHR", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x00 && cpu.FLAGS == F(1, 1, 0, 0), "SHR 0x01 flags=%02X", cpu.FLAGS);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0xFF);
    emit(mem, &pc, "SHR", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu.FLAGS = F(1, 0, 1, 1);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x7F && cpu.FLAGS == F(0, 1, 0, 0), "SHR 0xFF flags=%02X", cpu.FLAGS);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x80);
    emit(mem, &pc, "SHR", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu_step_instruction(&cpu);
    cpu_step_instruction(&cpu);
    CHECK(cpu.A == 0x40 && cpu.FLAGS == F(0, 0, 0, 0), "SHR 0x80 flags=%02X", cpu.FLAGS);
}

static void check_alu_b(const char *mnem, uint8_t a, uint8_t b, uint8_t preset,
                        uint8_t exp_a, uint8_t exp_flags)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc = 0;

    memset(mem, 0, sizeof(mem));
    emit(mem, &pc, mnem, OP_REG_B, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.A = a;
    cpu.B = b;
    cpu.FLAGS = preset;
    CHECK(cpu_step_instruction(&cpu) == 1, "%s B step", mnem);
    CHECK(cpu.A == exp_a, "%s B A=0x%02X B=0x%02X: A=0x%02X expected 0x%02X",
          mnem, a, b, cpu.A, exp_a);
    CHECK(cpu.FLAGS == exp_flags,
          "%s B A=0x%02X B=0x%02X: flags=0x%02X expected 0x%02X",
          mnem, a, b, cpu.FLAGS, exp_flags);
    CHECK(cpu.cycles == 3, "%s B cycles=%llu expected 3", mnem,
          (unsigned long long)cpu.cycles);
    CHECK(cpu.B == b, "%s B must not modify B", mnem);
    CHECK(cpu.PC == 1, "%s B PC", mnem);
}

static void check_alu_mem(const char *mnem, uint8_t a, uint8_t value, uint8_t preset,
                          uint8_t exp_a, uint8_t exp_flags)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc = 0;

    memset(mem, 0, sizeof(mem));
    emit(mem, &pc, mnem, OP_ADDR, 0x90);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.ram[0x90] = value;
    cpu.A = a;
    cpu.B = 0x5A;
    cpu.FLAGS = preset;
    CHECK(cpu_step_instruction(&cpu) == 1, "%s 0x90 step", mnem);
    CHECK(cpu.A == exp_a, "%s 0x90 A=0x%02X [0x90]=0x%02X: A=0x%02X expected 0x%02X",
          mnem, a, value, cpu.A, exp_a);
    CHECK(cpu.FLAGS == exp_flags,
          "%s 0x90 A=0x%02X [0x90]=0x%02X: flags=0x%02X expected 0x%02X",
          mnem, a, value, cpu.FLAGS, exp_flags);
    CHECK(cpu.cycles == 5, "%s addr cycles=%llu expected 5", mnem,
          (unsigned long long)cpu.cycles);
    CHECK(cpu.B == 0x5A, "%s addr must not modify B", mnem);
    CHECK(cpu.ram[0x90] == value, "%s addr must not modify memory", mnem);
    CHECK(cpu.PC == 2, "%s addr PC", mnem);
}

static void test_alu_reg_b(void)
{
    check_alu_b("ADD", 0x64, 0x3A, F(1, 1, 0, 0), 0x9E, F(0, 0, 1, 1));
    check_alu_b("ADD", 0x7F, 0x00, F(1, 1, 1, 1), 0x7F, F(0, 0, 0, 0));
    check_alu_b("ADD", 0xFF, 0x01, F(0, 0, 0, 0), 0x00, F(1, 1, 0, 0));
    check_alu_b("ADD", 0x7F, 0x01, F(0, 0, 0, 0), 0x80, F(0, 0, 1, 1));
    check_alu_b("ADD", 0x80, 0x80, F(0, 0, 0, 0), 0x00, F(1, 1, 0, 1));
    check_alu_b("ADD", 0x00, 0x00, F(1, 1, 1, 1), 0x00, F(1, 0, 0, 0));
    check_alu_b("ADD", 0x80, 0x7F, F(0, 0, 0, 0), 0xFF, F(0, 0, 1, 0));
    check_alu_b("ADD", 0xFE, 0x03, F(1, 0, 1, 1), 0x01, F(0, 1, 0, 0));
    check_alu_b("ADD", 0x50, 0x50, F(0, 0, 0, 0), 0xA0, F(0, 0, 1, 1));

    check_alu_b("SUB", 0x64, 0x3A, F(1, 0, 1, 1), 0x2A, F(0, 1, 0, 0));
    check_alu_b("SUB", 0x00, 0x01, F(0, 0, 0, 0), 0xFF, F(0, 0, 1, 0));
    check_alu_b("SUB", 0x05, 0x05, F(0, 0, 1, 1), 0x00, F(1, 1, 0, 0));
    check_alu_b("SUB", 0x80, 0x01, F(0, 0, 0, 0), 0x7F, F(0, 1, 0, 1));
    check_alu_b("SUB", 0x7F, 0xFF, F(0, 0, 0, 0), 0x80, F(0, 0, 1, 1));
    check_alu_b("SUB", 0xFF, 0xFF, F(0, 0, 0, 0), 0x00, F(1, 1, 0, 0));
    check_alu_b("SUB", 0x00, 0x80, F(0, 0, 0, 0), 0x80, F(0, 0, 1, 1));
    check_alu_b("SUB", 0x80, 0x80, F(0, 0, 0, 0), 0x00, F(1, 1, 0, 0));
    check_alu_b("SUB", 0x03, 0x05, F(0, 1, 0, 1), 0xFE, F(0, 0, 1, 0));
    check_alu_b("SUB", 0x7F, 0x01, F(1, 0, 1, 1), 0x7E, F(0, 1, 0, 0));

    check_alu_b("AND", 0xF0, 0x0F, F(0, 1, 1, 1), 0x00, F(1, 0, 0, 0));
    check_alu_b("AND", 0xAA, 0xCC, F(1, 1, 0, 1), 0x88, F(0, 0, 1, 0));
    check_alu_b("AND", 0x0F, 0x55, F(0, 1, 1, 1), 0x05, F(0, 0, 0, 0));
    check_alu_b("OR",  0xF0, 0x0F, F(1, 1, 0, 1), 0xFF, F(0, 0, 1, 0));
    check_alu_b("OR",  0x00, 0x00, F(0, 1, 1, 1), 0x00, F(1, 0, 0, 0));
    check_alu_b("OR",  0x50, 0x0A, F(1, 1, 1, 1), 0x5A, F(0, 0, 0, 0));
    check_alu_b("XOR", 0xAA, 0x55, F(1, 1, 0, 0), 0xFF, F(0, 0, 1, 0));
    check_alu_b("XOR", 0xFF, 0xFF, F(0, 1, 1, 1), 0x00, F(1, 0, 0, 0));
    check_alu_b("XOR", 0xAA, 0xFF, F(1, 1, 1, 1), 0x55, F(0, 0, 0, 0));

    check_alu_b("CMP", 0x05, 0x07, F(1, 1, 0, 1), 0x05, F(0, 0, 1, 0));
    check_alu_b("CMP", 0x07, 0x05, F(1, 0, 1, 1), 0x07, F(0, 1, 0, 0));
    check_alu_b("CMP", 0x05, 0x05, F(0, 0, 1, 1), 0x05, F(1, 1, 0, 0));
    check_alu_b("CMP", 0x80, 0x01, F(0, 0, 0, 0), 0x80, F(0, 1, 0, 1));
    check_alu_b("CMP", 0x7F, 0xFF, F(0, 0, 0, 0), 0x7F, F(0, 0, 1, 1));
    check_alu_b("CMP", 0x00, 0x00, F(0, 0, 0, 0), 0x00, F(1, 1, 0, 0));
}

static void test_alu_mem(void)
{
    check_alu_mem("ADD", 0x64, 0x3A, F(1, 0, 0, 0), 0x9E, F(0, 0, 1, 1));
    check_alu_mem("ADD", 0xFF, 0x01, F(0, 0, 0, 0), 0x00, F(1, 1, 0, 0));
    check_alu_mem("SUB", 0x00, 0x01, F(0, 0, 0, 0), 0xFF, F(0, 0, 1, 0));
    check_alu_mem("SUB", 0x80, 0x01, F(0, 0, 0, 0), 0x7F, F(0, 1, 0, 1));
    check_alu_mem("AND", 0xF0, 0x3C, F(1, 1, 1, 1), 0x30, F(0, 0, 0, 0));
    check_alu_mem("OR",  0x01, 0x80, F(1, 1, 0, 1), 0x81, F(0, 0, 1, 0));
    check_alu_mem("XOR", 0xAA, 0x55, F(1, 1, 1, 1), 0xFF, F(0, 0, 1, 0));
    check_alu_mem("CMP", 0x80, 0x01, F(1, 0, 0, 0), 0x80, F(0, 1, 0, 1));
    check_alu_mem("CMP", 0x42, 0x42, F(0, 0, 1, 1), 0x42, F(1, 1, 0, 0));

    {
        CPU cpu;
        Capture cap;
        uint8_t mem[256];
        int pc = 0;
        memset(mem, 0, sizeof(mem));
        emit(mem, &pc, "ADD", OP_ADDR, 0x90);
        emit(mem, &pc, "HLT", OP_NONE, 0);
        load_mem(&cpu, &cap, mem, pc);
        cpu.ram[0x90] = 0x22;
        cpu.A = 0x11;
        (void)cpu_step_micro(&cpu);
        (void)cpu_step_micro(&cpu);
        (void)cpu_step_micro(&cpu);
        CHECK(cpu.MAR == 1 && cpu.MDR == 0x90 && cpu.operand == 0x90 && cpu.PC == 2,
              "operand fetch addr MAR=%02X MDR=%02X operand=%02X PC=%04X",
              cpu.MAR, cpu.MDR, cpu.operand, cpu.PC);
        CHECK(cpu_step_micro(&cpu) == 1, "ADD mem micro read");
        CHECK(cpu.phase == PHASE_EXECUTE && cpu.MAR == 0x90 && cpu.MDR == 0x22 &&
              cpu.bus == 0x22 && (cpu.control & CS_MEM_RD), "ADD mem read bus cycle");
        CHECK(cpu.step_no == 4 && cpu.step_total == 5, "ADD mem step numbering");
        CHECK(cpu_step_micro(&cpu) == 1, "ADD mem execute");
        CHECK(cpu.A == 0x33 && cpu.cycles == 5 && cpu.instructions == 1, "ADD mem result");
    }
}

static void test_jumps_branches(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc;

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x11);
    emit(mem, &pc, "JMP", OP_ADDR, 6);
    emit(mem, &pc, "LDI", OP_IMM, 0xEE);
    emit(mem, &pc, "LDI", OP_IMM, 0x42);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x42 && cpu.cycles == 15,
          "JMP took A=0x%02X cycles=%llu", cpu.A, (unsigned long long)cpu.cycles);
    CHECK(cpu.PC == 9 && cpu.instructions == 4, "JMP final PC/instr count");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0);
    emit(mem, &pc, "AND", OP_REG_B, 0);
    emit(mem, &pc, "JZ", OP_ADDR, 7);
    emit(mem, &pc, "LDI", OP_IMM, 0xEE);
    emit(mem, &pc, "LDI", OP_IMM, 0x55);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x55 && cpu.cycles == 18,
          "JZ taken A=0x%02X cycles=%llu", cpu.A, (unsigned long long)cpu.cycles);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "AND", OP_REG_B, 0);
    emit(mem, &pc, "JZ", OP_ADDR, 11);
    emit(mem, &pc, "LDI", OP_IMM, 0x33);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x99);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x33, "JZ not taken A=0x%02X", cpu.A);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "AND", OP_REG_B, 0);
    emit(mem, &pc, "JNZ", OP_ADDR, 11);
    emit(mem, &pc, "LDI", OP_IMM, 0xEE);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x44);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x44, "JNZ taken A=0x%02X", cpu.A);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0);
    emit(mem, &pc, "AND", OP_REG_B, 0);
    emit(mem, &pc, "JNZ", OP_ADDR, 8);
    emit(mem, &pc, "LDI", OP_IMM, 0x33);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x99);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x33, "JNZ not taken A=0x%02X", cpu.A);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0xFF);
    emit(mem, &pc, "ADD", OP_REG_B, 0);
    emit(mem, &pc, "JC", OP_ADDR, 11);
    emit(mem, &pc, "LDI", OP_IMM, 0xEE);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x55);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x55, "JC taken A=0x%02X", cpu.A);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 1);
    emit(mem, &pc, "ADD", OP_REG_B, 0);
    emit(mem, &pc, "JC", OP_ADDR, 11);
    emit(mem, &pc, "LDI", OP_IMM, 0x33);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x99);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.A == 0x33, "JC not taken A=0x%02X", cpu.A);

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "JMP", OP_ADDR, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.FLAGS = F(1, 0, 1, 0);
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.PC == 0 && cpu.cycles == 4,
          "JMP cycle count/PC");
    CHECK(cpu.FLAGS == F(1, 0, 1, 0), "JMP preserves flags");

    {
        struct {
            const char *mnem;
            uint8_t preset;
            uint16_t exp_pc;
        } cases[6] = {
            { "JZ",  F(0, 0, 0, 0), 0x02 },
            { "JZ",  F(1, 0, 0, 0), 0x20 },
            { "JNZ", F(0, 0, 0, 0), 0x20 },
            { "JNZ", F(1, 0, 0, 0), 0x02 },
            { "JC",  F(0, 0, 0, 0), 0x02 },
            { "JC",  F(0, 1, 0, 0), 0x20 }
        };
        int k;
        uint8_t op = 0;
        for (k = 0; k < 6; k++) {
            memset(mem, 0, sizeof(mem));
            CHECK(isa_lookup(cases[k].mnem, OP_ADDR, &op) == 0, "%s lookup", cases[k].mnem);
            mem[0] = op;
            mem[1] = 0x20;
            mem[2] = 0x01;
            load_mem(&cpu, &cap, mem, 3);
            cpu.A = 0x12;
            cpu.B = 0x34;
            cpu.FLAGS = cases[k].preset;
            CHECK(cpu_step_instruction(&cpu) == 1, "%s step", cases[k].mnem);
            CHECK(cpu.PC == cases[k].exp_pc, "%s case %d PC=%04X expected %04X",
                  cases[k].mnem, k, cpu.PC, cases[k].exp_pc);
            CHECK(cpu.FLAGS == cases[k].preset, "%s case %d preserves flags", cases[k].mnem, k);
            CHECK(cpu.cycles == 4, "%s cycles 4", cases[k].mnem);
            CHECK(cpu.A == 0x12 && cpu.B == 0x34, "%s preserves A/B", cases[k].mnem);
        }
    }
}

static void test_push_pop(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc = 0;
    uint8_t addr = 0;
    uint8_t value = 0;

    memset(mem, 0, sizeof(mem));
    emit(mem, &pc, "LDI", OP_IMM, 0x11);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x22);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "POP", OP_NONE, 0);
    emit(mem, &pc, "POP", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.FLAGS = F(1, 1, 0, 1);

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x11 && cpu.cycles == 4, "PUSH setup LDI");
    CHECK(cpu_step_instruction(&cpu) == 1, "first PUSH");
    CHECK(cpu.cycles == 7 && cpu.SP == 0xFC && cpu.ram[0xFF] == 0x11, "first PUSH state");
    CHECK(cpu_stack_depth(&cpu) == 1 && cpu_stack_top_addr(&cpu) == 0xFF, "depth 1");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == 0 && addr == 0xFF && value == 0x11,
          "peek top");
    CHECK(cpu_stack_peek(&cpu, 1, &addr, &value) == -1, "peek out of range");
    CHECK(cpu_stack_peek(&cpu, -1, &addr, &value) == -1, "peek negative");
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "PUSH preserves flags");
    CHECK(cpu.ram[0xFD] == 0 && cpu.ram[0xFE] == 0 && cap.len == 0, "PUSH no MMIO");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x22 && cpu.cycles == 11, "second LDI");
    CHECK(cpu_step_instruction(&cpu) == 1, "second PUSH");
    CHECK(cpu.cycles == 14 && cpu.SP == 0xFB && cpu.ram[0xFC] == 0x22, "second PUSH state");
    CHECK(cpu_stack_depth(&cpu) == 2 && cpu_stack_top_addr(&cpu) == 0xFC, "depth 2");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == 0 && addr == 0xFC && value == 0x22,
          "peek second top");
    CHECK(cpu_stack_peek(&cpu, 1, &addr, &value) == 0 && addr == 0xFF && value == 0x11,
          "peek second older");
    CHECK(cpu_stack_peek(&cpu, 2, &addr, &value) == -1, "peek third out of range");
    CHECK(cpu_stack_peek(&cpu, 0, NULL, NULL) == 0, "peek NULL outputs allowed");

    CHECK(cpu_step_instruction(&cpu) == 1, "first POP");
    CHECK(cpu.cycles == 17 && cpu.A == 0x22 && cpu.SP == 0xFC, "first POP result");
    CHECK(cpu_stack_depth(&cpu) == 1 && cpu_stack_top_addr(&cpu) == 0xFF, "depth 1 after POP");
    CHECK(cpu_step_instruction(&cpu) == 1, "second POP");
    CHECK(cpu.cycles == 20 && cpu.A == 0x11 && cpu.SP == 0xFF, "second POP result");
    CHECK(cpu_stack_depth(&cpu) == 0 && cpu_stack_top_addr(&cpu) == -1, "stack empty after POPs");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == -1, "peek empty");
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "POP preserves flags");
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.halted && cpu.cycles == 23, "PUSH/POP HLT");
    CHECK(cpu.ram[0xFD] == 0 && cpu.ram[0xFE] == 0 && cap.len == 0, "no MMIO writes");
}

static void test_stack_limits(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc;
    uint8_t addr = 0;
    uint8_t value = 0;

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "POP", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.SP = 0xFC;
    cpu.ram[0xFF] = 0x99;
    cpu.FLAGS = F(0, 1, 1, 0);
    CHECK(cpu_step_instruction(&cpu) == 1, "POP depth 1");
    CHECK(cpu.A == 0x99 && cpu.SP == 0xFF && cpu_stack_depth(&cpu) == 0,
          "POP depth 1 state A=%02X SP=%02X", cpu.A, cpu.SP);
    CHECK(cpu.FLAGS == F(0, 1, 1, 0), "POP depth 1 flags");

    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == -1, "POP underflow returns -1");
    CHECK(cpu.faulted && !cpu.halted, "POP underflow fault flags");
    CHECK(strstr(cpu.error, "stack underflow in POP") != NULL,
          "POP underflow msg '%s'", cpu.error);
    CHECK(cpu.SP == 0xFF && cpu_stack_depth(&cpu) == 0, "POP underflow SP unchanged");
    CHECK(cpu.instructions == 0, "faulted POP not counted");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x77);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.SP = 0x01;
    CHECK(cpu_run(&cpu) == 0 && cpu.halted, "PUSH into last slot");
    CHECK(cpu.SP == 0x00 && cpu.ram[0x01] == 0x77 && cpu_stack_depth(&cpu) == 253,
          "full stack state SP=%02X depth=%d", cpu.SP, cpu_stack_depth(&cpu));
    CHECK(cpu_stack_top_addr(&cpu) == 0x01, "full stack top 0x01");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == 0 && addr == 0x01 && value == 0x77,
          "full stack peek 0");
    CHECK(cpu_stack_peek(&cpu, 1, &addr, &value) == 0 && addr == 0x02, "full stack peek 1");
    CHECK(cpu_stack_peek(&cpu, 251, &addr, &value) == 0 && addr == 0xFC, "full stack peek 251");
    CHECK(cpu_stack_peek(&cpu, 252, &addr, &value) == 0 && addr == 0xFF, "full stack peek 252");
    CHECK(cpu_stack_peek(&cpu, 253, &addr, &value) == -1, "full stack peek out of range");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.SP = 0x00;
    cpu.A = 0x5A;
    CHECK(cpu_run(&cpu) == -1, "PUSH overflow returns -1");
    CHECK(cpu.faulted && !cpu.halted, "PUSH overflow faulted");
    CHECK(strstr(cpu.error, "stack overflow in PUSH") != NULL,
          "PUSH overflow msg '%s'", cpu.error);
    CHECK(cpu.SP == 0x00 && cpu_stack_depth(&cpu) == 253, "PUSH overflow state preserved");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0x11);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x22);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.SP = 0x02;
    CHECK(cpu_run(&cpu) == 0 && cpu.halted, "two pushes fill stack exactly");
    CHECK(cpu.SP == 0x00 && cpu_stack_depth(&cpu) == 253, "exact fill depth");
    CHECK(cpu.ram[0x02] == 0x11 && cpu.ram[0x01] == 0x22, "exact fill values");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == 0 && addr == 0x01 && value == 0x22,
          "exact fill peek top");
    CHECK(cpu_stack_peek(&cpu, 1, &addr, &value) == 0 && addr == 0x02 && value == 0x11,
          "exact fill peek second");
    CHECK(cpu_stack_peek(&cpu, 2, &addr, &value) == 0 && addr == 0x03, "exact fill peek third");
    CHECK(cpu.ram[0xFD] == 0 && cpu.ram[0xFE] == 0, "stack never touches MMIO ports");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 0xAA);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "POP", OP_NONE, 0);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0x00);
    emit(mem, &pc, "POP", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.SP = 0xFF;
    CHECK(cpu_run(&cpu) == -1, "POP after one push underflows");
    CHECK(strstr(cpu.error, "stack underflow in POP") != NULL,
          "wrap POP underflow msg '%s'", cpu.error);
    CHECK(cpu.B == 0xAA, "wrap PUSH/POP value round trip");
    CHECK(cpu.SP == 0xFF && cpu.ram[0xFF] == 0xAA, "wrap PUSH wrote 0xFF and restored SP");
    CHECK(cpu.ram[0xFD] == 0 && cpu.ram[0xFE] == 0, "wrap left MMIO untouched");
}

static void test_call_ret_nested(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc = 0;
    int i;
    uint8_t addr = 0;
    uint8_t value = 0;

    memset(mem, 0, sizeof(mem));
    emit(mem, &pc, "CALL", OP_ADDR, 8);
    emit(mem, &pc, "LDI", OP_IMM, 0x99);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    emit(mem, &pc, "NOP", OP_NONE, 0);
    emit(mem, &pc, "NOP", OP_NONE, 0);
    emit(mem, &pc, "NOP", OP_NONE, 0);

    emit(mem, &pc, "LDI", OP_IMM, 0x11);
    emit(mem, &pc, "PUSH", OP_NONE, 0);
    emit(mem, &pc, "CALL", OP_ADDR, 16);
    emit(mem, &pc, "POP", OP_NONE, 0);
    emit(mem, &pc, "RET", OP_NONE, 0);
    emit(mem, &pc, "NOP", OP_NONE, 0);

    emit(mem, &pc, "LDI", OP_IMM, 0x22);
    emit(mem, &pc, "RET", OP_NONE, 0);
    CHECK(pc == 19, "nested program length");

    load_mem(&cpu, &cap, mem, pc);

    CHECK(cpu_step_instruction(&cpu) == 1, "main CALL");
    CHECK(cpu.cycles == 6 && cpu.PC == 8 && cpu.SP == 0xFB, "main CALL state");
    CHECK(cpu_stack_depth(&cpu) == 2 && cpu_stack_top_addr(&cpu) == 0xFC, "CALL depth 2");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == 0 && addr == 0xFC && value == 0x02,
          "CALL pushed PCL");
    CHECK(cpu_stack_peek(&cpu, 1, &addr, &value) == 0 && addr == 0xFF && value == 0x00,
          "CALL pushed PCH");
    CHECK(cpu.ram[0xFD] == 0 && cpu.ram[0xFE] == 0, "CALL avoids MMIO");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x11 && cpu.PC == 10, "sub1 LDI");
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.PC == 11 && cpu.SP == 0xFA, "sub1 PUSH");
    CHECK(cpu_stack_depth(&cpu) == 3, "depth 3 after PUSH");

    CHECK(cpu_step_instruction(&cpu) == 1, "nested CALL");
    CHECK(cpu.cycles == 19 && cpu.PC == 16 && cpu.SP == 0xF8, "nested CALL state");
    CHECK(cpu_stack_depth(&cpu) == 5, "depth 5 after nested CALL");
    CHECK(cpu_stack_peek(&cpu, 0, &addr, &value) == 0 && addr == 0xF9 && value == 0x0D,
          "nested PCL=0x0D");
    CHECK(cpu_stack_peek(&cpu, 1, &addr, &value) == 0 && addr == 0xFA && value == 0x00,
          "nested PCH=0x00");
    CHECK(cpu_stack_peek(&cpu, 2, &addr, &value) == 0 && addr == 0xFB && value == 0x11,
          "nested saved A");
    CHECK(cpu_stack_peek(&cpu, 3, &addr, &value) == 0 && addr == 0xFC && value == 0x02,
          "nested outer PCL");
    CHECK(cpu_stack_peek(&cpu, 4, &addr, &value) == 0 && addr == 0xFF && value == 0x00,
          "nested outer PCH");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x22 && cpu.PC == 18, "sub2 LDI");
    CHECK(cpu_step_instruction(&cpu) == 1, "sub2 RET");
    CHECK(cpu.cycles == 27 && cpu.PC == 0x0D && cpu.SP == 0xFA, "sub2 RET state");
    CHECK(cpu_stack_depth(&cpu) == 3 && cpu.ram[0xFB] == 0x11, "sub2 RET depth");

    CHECK(cpu_step_instruction(&cpu) == 1, "POP after nested call");
    CHECK(cpu.A == 0x11 && cpu.PC == 14 && cpu.SP == 0xFB && cpu.cycles == 30,
          "POP restored A=0x%02X", cpu.A);
    CHECK(cpu_stack_depth(&cpu) == 2, "depth 2 after POP");

    CHECK(cpu_step_instruction(&cpu) == 1, "sub1 RET");
    CHECK(cpu.PC == 2 && cpu.SP == 0xFF && cpu.cycles == 34, "sub1 RET state");
    CHECK(cpu_stack_depth(&cpu) == 0 && cpu_stack_top_addr(&cpu) == -1, "empty after RET");

    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.A == 0x99 && cpu.PC == 4, "main LDI");
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.halted, "main HLT");
    CHECK(cpu.cycles == 41 && cpu.instructions == 10, "nested totals cycles=%llu instr=%llu",
          (unsigned long long)cpu.cycles, (unsigned long long)cpu.instructions);

    for (i = 0; i < pc; i++) {
        if (mem[i] != cpu.ram[i]) {
            CHECK(0, "unexpected RAM modification at 0x%02X", i);
            break;
        }
    }
    CHECK(cpu.ram[0xFD] == 0 && cpu.ram[0xFE] == 0, "stack/RET leave MMIO untouched");
}

static void test_call_ret_limits(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc;

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "CALL", OP_ADDR, 0x10);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    mem[0x10] = 0x01;
    cpu.ram[0x10] = 0x01;
    cpu.SP = 0x01;
    CHECK(cpu_run(&cpu) == -1, "CALL overflow returns -1");
    CHECK(cpu.faulted && !cpu.halted, "CALL overflow faulted");
    CHECK(strstr(cpu.error, "stack overflow in CALL") != NULL,
          "CALL overflow msg '%s'", cpu.error);
    CHECK(cpu.SP == 0x01 && cpu.ram[0x01] == 0x10 && cpu.ram[0xFC] == 0,
          "CALL overflow leaves stack untouched");
    CHECK(cpu_stack_depth(&cpu) == 252, "CALL overflow depth still 252");

    load_mem(&cpu, &cap, mem, pc);
    cpu.ram[0x10] = 0x01;
    cpu.SP = 0x02;
    CHECK(cpu_run(&cpu) == 0 && cpu.halted, "CALL into last two slots");
    CHECK(cpu.SP == 0x00 && cpu_stack_depth(&cpu) == 253, "CALL fills stack");
    CHECK(cpu.ram[0x02] == 0x00 && cpu.ram[0x01] == 0x02, "CALL pushed return 0x0002");
    CHECK(cpu.PC == 0x11 && cpu.cycles == 9, "CALL target HLT state");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "RET", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.SP = 0xFC;
    cpu.ram[0xFF] = 0x12;
    CHECK(cpu_step_instruction(&cpu) == 1, "depth-1 RET cycle ran");
    CHECK(cpu.faulted && !cpu.halted, "depth-1 RET faulted");
    CHECK(strstr(cpu.error, "stack underflow in RET") != NULL &&
          strstr(cpu.error, "depth=1") != NULL, "depth-1 RET msg '%s'", cpu.error);
    CHECK(cpu.SP == 0xFC && cpu_stack_depth(&cpu) == 1, "depth-1 RET SP preserved");

    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_step_instruction(&cpu) == 1, "depth-0 RET cycle ran");
    CHECK(cpu.faulted && strstr(cpu.error, "stack underflow in RET") != NULL,
          "depth-0 RET msg '%s'", cpu.error);
    CHECK(cpu.SP == 0xFF && cpu_stack_depth(&cpu) == 0, "depth-0 RET SP preserved");

    memset(mem, 0, sizeof(mem));
    mem[0] = 0x02;
    mem[0x40] = 0x00;
    load_mem(&cpu, &cap, mem, 1);
    cpu.SP = 0xFB;
    cpu.ram[0xFC] = 0x40;
    cpu.ram[0xFF] = 0x00;
    CHECK(cpu_step_instruction(&cpu) == 1, "valid RET step");
    CHECK(!cpu.faulted && cpu.halted == 0, "valid RET no fault");
    CHECK(cpu.PC == 0x40 && cpu.SP == 0xFF && cpu_stack_depth(&cpu) == 0,
          "valid RET PC=%04X SP=%02X", cpu.PC, cpu.SP);
    CHECK(cpu.cycles == 4, "valid RET cycles=4");
}

static void test_mmio(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int pc = 0;
    const char *expected = "A091099100255!";
    int v;

    memset(mem, 0, sizeof(mem));
    emit(mem, &pc, "LDI", OP_IMM, 'A');
    emit(mem, &pc, "OUT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 0);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "LDI", OP_IMM, 9);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "LDI", OP_IMM, 10);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "LDI", OP_IMM, 99);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "LDI", OP_IMM, 100);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "LDI", OP_IMM, 255);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "LDI", OP_IMM, '!');
    emit(mem, &pc, "STA", OP_ADDR, 0xFE);
    emit(mem, &pc, "LDA", OP_ADDR, 0xFD);
    emit(mem, &pc, "STA", OP_ADDR, 0x91);
    emit(mem, &pc, "LDA", OP_ADDR, 0xFE);
    emit(mem, &pc, "STA", OP_ADDR, 0x92);
    emit(mem, &pc, "HLT", OP_NONE, 0);

    load_mem(&cpu, &cap, mem, pc);
    CHECK(cpu_run(&cpu) == 0 && cpu.halted, "MMIO program halts");
    CHECK(strcmp(cap.data, expected) == 0, "MMIO output '%s' expected '%s'",
          cap.data, expected);
    CHECK(cap.len == strlen(expected), "MMIO output length %zu", cap.len);
    CHECK(cpu.ram[0xFD] == 255 && cpu.ram[0xFE] == '!', "MMIO RAM latches");
    CHECK(cpu.ram[0x91] == 255 && cpu.ram[0x92] == '!', "LDA reads MMIO latch");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "OUT", OP_NONE, 0);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.A = 90;
    cpu.FLAGS = F(1, 1, 0, 1);
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.cycles == 3, "OUT step");
    CHECK(strcmp(cap.data, "Z") == 0, "OUT ASCII output '%s'", cap.data);
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "OUT preserves flags");
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.cycles == 7, "STA 0xFD step");
    CHECK(strcmp(cap.data, "Z90") == 0, "STA decimal output '%s'", cap.data);
    CHECK(cpu.FLAGS == F(1, 1, 0, 1), "STA 0xFD preserves flags");
    CHECK(cpu_step_instruction(&cpu) == 1 && cpu.halted && cpu.cycles == 10, "MMIO HLT");

    for (v = 0; v < 256; v++) {
        char expect[8];
        uint8_t prog[3];
        cap_reset(&cap);
        cpu_init(&cpu, 0);
        cpu.output = cap_cb;
        cpu.output_ctx = &cap;
        prog[0] = 0x12;
        prog[1] = 0xFD;
        prog[2] = 0x01;
        CHECK(cpu_load(&cpu, prog, 3, 0) == 0, "decimal load %d", v);
        cpu.A = (uint8_t)v;
        CHECK(cpu_step_instruction(&cpu) == 1, "decimal STA %d", v);
        snprintf(expect, sizeof(expect), "%u", (unsigned)v);
        if (strcmp(cap.data, expect) != 0) {
            CHECK(0, "decimal output for %d was '%s' expected '%s'", v, cap.data, expect);
        }
    }

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 'A');
    emit(mem, &pc, "OUT", OP_NONE, 0);
    emit(mem, &pc, "LDI", OP_IMM, 123);
    emit(mem, &pc, "STA", OP_ADDR, 0xFD);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    cpu_init(&cpu, 0);
    CHECK(cpu_load(&cpu, mem, (size_t)pc, 0) == 0, "NULL callback load");
    CHECK(cpu_run(&cpu) == 0 && cpu.halted, "NULL callback run");
    CHECK(cpu.ram[0xFE] == 'A' && cpu.ram[0xFD] == 123, "NULL callback latches");

    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDA", OP_ADDR, 0xFE);
    emit(mem, &pc, "MOV_AB", OP_NONE, 0);
    emit(mem, &pc, "LDA", OP_ADDR, 0xFD);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    load_mem(&cpu, &cap, mem, pc);
    cpu.ram[0xFE] = 'Q';
    cpu.ram[0xFD] = 0x42;
    cpu.B = 0;
    CHECK(cpu_run(&cpu) == 0, "MMIO read run");
    CHECK(cpu.A == 0x42 && cpu.B == 'Q' && cap.len == 0, "MMIO read A=%02X B=%02X out='%s'",
          cpu.A, cpu.B, cap.data);
}

static void test_faults(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int i;
    static const uint8_t bad_ops[] = { 0x0B, 0x0F, 0x18, 0x1F, 0x26, 0x2F, 0x36, 0x77, 0xFF };

    for (i = 0; i < (int)sizeof(bad_ops); i++) {
        uint64_t cyc;
        memset(mem, 0, sizeof(mem));
        mem[0] = bad_ops[i];
        load_mem(&cpu, &cap, mem, 1);
        CHECK(cpu_run(&cpu) == -1, "invalid opcode 0x%02X returns -1", bad_ops[i]);
        CHECK(cpu.faulted && !cpu.halted, "invalid opcode 0x%02X fault flags", bad_ops[i]);
        CHECK(cpu.IR == bad_ops[i] && cpu.instr_pc == 0, "invalid opcode IR/instr_pc");
        CHECK(cpu.cycles == 2 && cpu.instructions == 0, "invalid opcode cycles=%llu",
              (unsigned long long)cpu.cycles);
        CHECK(strstr(cpu.error, "invalid opcode") != NULL,
              "invalid opcode message '%s'", cpu.error);
        cyc = cpu.cycles;
        CHECK(cpu_step_micro(&cpu) == 0 && cpu.cycles == cyc, "stopped after fault");
    }

    memset(mem, 0, sizeof(mem));
    mem[0] = 0xFE;
    load_mem(&cpu, &cap, mem, 1);
    CHECK(cpu_run(&cpu) == -1, "invalid 0xFE faults");
    CHECK(strcmp(cpu.error, "invalid opcode 0xFE at 0x0000") == 0,
          "invalid opcode exact message '%s'", cpu.error);

    memset(mem, 0, sizeof(mem));
    mem[0xFF] = 0x00;
    cap_reset(&cap);
    cpu_init(&cpu, 0);
    cpu.output = cap_cb;
    cpu.output_ctx = &cap;
    CHECK(cpu_load(&cpu, &mem[0xFF], 1, 0xFF) == 0, "load at 0xFF");
    CHECK(cpu_run(&cpu) == -1, "fetch out of range returns -1");
    CHECK(cpu.faulted && !cpu.halted, "fetch out of range faulted");
    CHECK(cpu.PC == 0x0100 && cpu.cycles == 4 && cpu.instructions == 1,
          "fetch out of range PC=%04X cycles=%llu", cpu.PC,
          (unsigned long long)cpu.cycles);
    CHECK(strstr(cpu.error, "program counter out of range at fetch") != NULL,
          "fetch out of range message '%s'", cpu.error);

    memset(mem, 0, sizeof(mem));
    mem[0xFF] = 0x10;
    cap_reset(&cap);
    cpu_init(&cpu, 0);
    cpu.output = cap_cb;
    cpu.output_ctx = &cap;
    CHECK(cpu_load(&cpu, &mem[0xFF], 1, 0xFF) == 0, "load LDI at 0xFF");
    CHECK(cpu_run(&cpu) == -1, "operand out of range returns -1");
    CHECK(cpu.faulted && cpu.instructions == 0 && cpu.cycles == 3,
          "operand out of range cycles=%llu", (unsigned long long)cpu.cycles);
    CHECK(strstr(cpu.error, "operand fetch out of range for LDI") != NULL,
          "operand out of range message '%s'", cpu.error);

    memset(mem, 0, sizeof(mem));
    mem[0] = 0x00;
    mem[1] = 0x01;
    cap_reset(&cap);
    cpu_init(&cpu, 3);
    CHECK(cpu_load(&cpu, mem, 2, 0) == 0, "cycle limit load");
    CHECK(cpu_run(&cpu) == -1, "cycle limit returns -1");
    CHECK(cpu.faulted && !cpu.halted, "cycle limit faulted");
    CHECK(cpu.cycles == 3 && cpu.instructions == 1 && cpu.PC == 1,
          "cycle limit state cycles=%llu instr=%llu",
          (unsigned long long)cpu.cycles, (unsigned long long)cpu.instructions);
    CHECK(strstr(cpu.error, "cycle limit exceeded: maximum 3 cycles") != NULL,
          "cycle limit message '%s'", cpu.error);
    CHECK(cpu_step_micro(&cpu) == 0 && cpu.cycles == 3, "cycle limit stays stopped");

    cpu_init(&cpu, 1);
    CHECK(cpu_load(&cpu, mem, 2, 0) == 0, "limit 1 load");
    CHECK(cpu_run(&cpu) == -1, "limit 1 returns -1");
    CHECK(cpu.faulted && cpu.cycles == 1 && cpu.instructions == 0,
          "limit 1 state cycles=%llu", (unsigned long long)cpu.cycles);

    memset(mem, 0x00, sizeof(mem));
    mem[254] = 0x01;
    load_mem(&cpu, &cap, mem, 255);
    CHECK(cpu_run(&cpu) == 0 && cpu.halted, "unlimited run halts");
    CHECK(cpu.cycles == 254ull * 3 + 3 && cpu.instructions == 255 && cpu.PC == 255,
          "unlimited run counts cycles=%llu PC=%04X",
          (unsigned long long)cpu.cycles, cpu.PC);

    cpu_init(&cpu, 0);
    CHECK(cpu_load(NULL, mem, 1, 0) == -1, "cpu_load NULL cpu");
    CHECK(cpu_load(&cpu, NULL, 1, 0) == -1, "cpu_load NULL data with len");
    CHECK(cpu_load(&cpu, mem, 1, 0x100) == -1, "cpu_load origin 0x100");
    CHECK(cpu_load(&cpu, mem, 17, 0xF0) == -1, "cpu_load overflow end");
    CHECK(cpu_load(&cpu, mem, 0x100, 0) == 0, "cpu_load full 256 bytes");
    mem[0] = 0xAA;
    mem[15] = 0x55;
    CHECK(cpu_load(&cpu, mem, 16, 0xF0) == 0 && cpu.PC == 0xF0, "cpu_load at 0xF0");
    CHECK(cpu.ram[0xF0] == 0xAA && cpu.ram[0xFF] == 0x55 && cpu.ram[0xEF] == 0x00,
          "cpu_load at 0xF0 data got %02X/%02X", cpu.ram[0xF0], cpu.ram[0xFF]);
    CHECK(cpu_load(&cpu, NULL, 0, 0) == 0 && cpu.PC == 0, "cpu_load empty image");
}

static void test_reset_and_formatters(void)
{
    CPU cpu;
    Capture cap;
    uint8_t mem[256];
    int i;
    char buf[128];
    int pc = 0;

    cpu_init(NULL, 5);
    cpu_reset(NULL);
    cpu_set_max_cycles(NULL, 9);
    CHECK(cpu_step_micro(NULL) == 0, "step_micro NULL");
    CHECK(cpu_step_instruction(NULL) == 0, "step_instruction NULL");
    CHECK(cpu_run(NULL) == -1, "run NULL");
    CHECK(cpu_stack_depth(NULL) == 0, "depth NULL");
    CHECK(cpu_stack_top_addr(NULL) == -1, "top NULL");
    CHECK(cpu_stack_peek(NULL, 0, NULL, NULL) == -1, "peek NULL");

    cap_reset(&cap);
    cpu_init(&cpu, 77);
    cpu.output = cap_cb;
    cpu.output_ctx = &cap;
    memset(mem, 0, sizeof(mem));
    pc = 0;
    emit(mem, &pc, "LDI", OP_IMM, 'R');
    emit(mem, &pc, "OUT", OP_NONE, 0);
    emit(mem, &pc, "HLT", OP_NONE, 0);
    CHECK(cpu_load(&cpu, mem, (size_t)pc, 0) == 0, "reset test load");
    CHECK(cpu_run(&cpu) == 0 && strcmp(cap.data, "R") == 0, "pre-reset output");

    cpu.A = 1; cpu.B = 2; cpu.IR = 3; cpu.FLAGS = 4; cpu.MAR = 5; cpu.MDR = 6;
    cpu.bus = 7; cpu.PC = 9; cpu.SP = 0x80; cpu.ram[0x55] = 0xAA;
    cpu.halted = 1; cpu.faulted = 1; cpu.error[0] = 'x'; cpu.instructions = 12;
    cpu.cycles = 99;
    cpu_reset(&cpu);
    CHECK(cpu.A == 0 && cpu.B == 0 && cpu.IR == 0 && cpu.FLAGS == 0 &&
          cpu.MAR == 0 && cpu.MDR == 0 && cpu.bus == 0 && cpu.PC == 0,
          "reset clears registers");
    CHECK(cpu.SP == 0xFF && cpu.SP == CPU_SP_INIT, "reset sets SP=0xFF");
    CHECK(cpu.halted == 0 && cpu.faulted == 0 && cpu.cycles == 0 &&
          cpu.instructions == 0, "reset clears counters and stop state");
    CHECK(cpu.error[0] == '\0', "reset clears error");
    CHECK(cpu.stage == STAGE_FETCH && cpu.phase == PHASE_NONE, "reset stage/phase");
    CHECK(cpu.max_cycles == 77, "reset preserves max_cycles");
    CHECK(strncmp(cpu.uop_text, "reset:", 6) == 0, "reset uop text '%s'", cpu.uop_text);
    for (i = 0; i < 256; i++) {
        if (cpu.ram[i] != 0) {
            CHECK(0, "reset clears RAM at 0x%02X", i);
            break;
        }
    }
    CHECK(cpu.output == cap_cb && cpu.output_ctx == &cap, "reset preserves callback");
    cpu_set_max_cycles(&cpu, 5);
    CHECK(cpu.max_cycles == 5, "set_max_cycles updates");
    cpu_set_max_cycles(&cpu, 0);

    cap_reset(&cap);
    CHECK(cpu_load(&cpu, mem, (size_t)pc, 0) == 0, "post-reset load");
    CHECK(cpu_run(&cpu) == 0 && strcmp(cap.data, "R") == 0, "post-reset output");

    CHECK(strcmp(cpu_phase_name(PHASE_NONE), "NONE") == 0 &&
          strcmp(cpu_phase_name(PHASE_FETCH), "FETCH") == 0 &&
          strcmp(cpu_phase_name(PHASE_DECODE), "DECODE") == 0 &&
          strcmp(cpu_phase_name(PHASE_OPERAND), "OPERAND") == 0 &&
          strcmp(cpu_phase_name(PHASE_EXECUTE), "EXECUTE") == 0, "phase names");
    cpu_format_flags(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "Z=0 C=0 N=0 V=0") == 0, "flags zero '%s'", buf);
    cpu_format_flags(0xFF, buf, sizeof(buf));
    CHECK(strcmp(buf, "Z=1 C=1 N=1 V=1") == 0, "flags all '%s'", buf);
    cpu_format_flags(CPU_FLAG_Z | CPU_FLAG_V, buf, sizeof(buf));
    CHECK(strcmp(buf, "Z=1 C=0 N=0 V=1") == 0, "flags Z|V '%s'", buf);
    cpu_format_signals(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "none") == 0, "signals none '%s'", buf);
    cpu_format_signals(CS_MEM_RD | CS_PC_INC, buf, sizeof(buf));
    CHECK(strcmp(buf, "MEM_RD|PC_INC") == 0, "signals pair '%s'", buf);
    cpu_format_signals(CS_A_LOAD | CS_HALT, buf, sizeof(buf));
    CHECK(strcmp(buf, "A_LOAD|HALT") == 0, "signals A_LOAD|HALT '%s'", buf);
    cpu_format_signals(CS_IO_WR | CS_SP_DEC | CS_FLAGS_LOAD, buf, sizeof(buf));
    CHECK(strcmp(buf, "IO_WR|SP_DEC|FLAGS_LOAD") == 0, "signals triple '%s'", buf);
    cpu_format_signals(0, buf, 0);
    cpu_format_flags(0, buf, 0);
}

int main(void)
{
    test_isa_table();
    test_micro_engine();
    test_load_store_mov();
    test_not_shift();
    test_alu_reg_b();
    test_alu_mem();
    test_jumps_branches();
    test_push_pop();
    test_stack_limits();
    test_call_ret_nested();
    test_call_ret_limits();
    test_mmio();
    test_faults();
    test_reset_and_formatters();

    if (g_failures == 0) {
        printf("C unit tests: all %d checks passed\n", g_checks);
        return 0;
    }
    printf("C unit tests: %d of %d checks FAILED\n", g_failures, g_checks);
    return 1;
}
