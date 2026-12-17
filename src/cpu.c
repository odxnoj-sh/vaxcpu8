#include "cpu.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char *cpu_phase_name(CpuPhase phase)
{
    switch (phase) {
    case PHASE_FETCH:   return "FETCH";
    case PHASE_DECODE:  return "DECODE";
    case PHASE_OPERAND: return "OPERAND";
    case PHASE_EXECUTE: return "EXECUTE";
    case PHASE_NONE:
    default:            return "NONE";
    }
}

void cpu_format_signals(uint32_t mask, char *buf, size_t bufsz)
{
    static const char *const names[] = {
        "MEM_RD", "MEM_WR", "IO_WR", "MAR_LOAD", "MDR_LOAD",
        "IR_LOAD", "PC_INC", "PC_LOAD", "SP_DEC", "SP_INC",
        "A_LOAD", "B_LOAD", "A_ALU", "FLAGS_LOAD", "HALT"
    };
    size_t used = 0;
    int first = 1;
    int i;

    if (bufsz == 0) return;
    buf[0] = '\0';
    for (i = 0; i < 15; i++) {
        if (mask & (1u << i)) {
            int n = snprintf(buf + used, bufsz - used, "%s%s",
                             first ? "" : "|", names[i]);
            if (n < 0 || (size_t)n >= bufsz - used) {
                break;
            }
            used += (size_t)n;
            first = 0;
        }
    }
    if (first) {
        snprintf(buf, bufsz, "none");
    }
}

void cpu_format_flags(uint8_t flags, char *buf, size_t bufsz)
{
    snprintf(buf, bufsz, "Z=%d C=%d N=%d V=%d",
             (flags & CPU_FLAG_Z) ? 1 : 0,
             (flags & CPU_FLAG_C) ? 1 : 0,
             (flags & CPU_FLAG_N) ? 1 : 0,
             (flags & CPU_FLAG_V) ? 1 : 0);
}

void cpu_reset(CPU *cpu)
{
    uint64_t max_cycles;
    void (*output)(void *, char);
    void *output_ctx;

    if (cpu == NULL) return;
    max_cycles = cpu->max_cycles;
    output = cpu->output;
    output_ctx = cpu->output_ctx;

    memset(cpu, 0, sizeof(*cpu));
    cpu->max_cycles = max_cycles;
    cpu->output = output;
    cpu->output_ctx = output_ctx;

    cpu->SP = CPU_SP_INIT;
    cpu->stage = STAGE_FETCH;
    cpu->phase = PHASE_NONE;
    cpu->cur_info = NULL;
    snprintf(cpu->uop_text, sizeof(cpu->uop_text), "reset: PC=0x0000 SP=0x%02X",
             (unsigned)cpu->SP);
}

void cpu_init(CPU *cpu, uint64_t max_cycles)
{
    if (cpu == NULL) return;
    memset(cpu, 0, sizeof(*cpu));
    cpu->max_cycles = max_cycles;
    cpu_reset(cpu);
}

void cpu_set_max_cycles(CPU *cpu, uint64_t max_cycles)
{
    if (cpu != NULL) cpu->max_cycles = max_cycles;
}

int cpu_load(CPU *cpu, const uint8_t *data, size_t len, uint16_t origin)
{
    if (cpu == NULL || (data == NULL && len > 0)) return -1;
    if (origin > 0xFF || len > (size_t)(ISA_MEM_SIZE - origin)) return -1;
    cpu_reset(cpu);
    if (len > 0) {
        memcpy(cpu->ram + origin, data, len);
    }
    cpu->PC = origin;
    return 0;
}

static void cpu_fault(CPU *cpu, const char *fmt, ...)
{
    va_list ap;
    cpu->faulted = 1;
    cpu->halted = 0;
    cpu->stage = STAGE_STOPPED;
    cpu->instr_active = 0;
    va_start(ap, fmt);
    vsnprintf(cpu->error, sizeof(cpu->error), fmt, ap);
    va_end(ap);
}

static uint8_t bus_read(CPU *cpu, uint8_t addr)
{
    cpu->MAR = addr;
    cpu->MDR = cpu->ram[addr];
    cpu->bus = cpu->MDR;
    return cpu->MDR;
}

static void bus_write(CPU *cpu, uint8_t addr, uint8_t value)
{
    cpu->MAR = addr;
    cpu->MDR = value;
    cpu->bus = value;
    cpu->ram[addr] = value;

    if (addr == CPU_IO_ASCII) {
        if (cpu->output != NULL) cpu->output(cpu->output_ctx, (char)value);
    } else if (addr == CPU_IO_DECIMAL) {
        char tmp[8];
        int n = snprintf(tmp, sizeof(tmp), "%u", (unsigned)value);
        int i;
        if (cpu->output != NULL) {
            for (i = 0; i < n; i++) cpu->output(cpu->output_ctx, tmp[i]);
        }
    }
}

static uint8_t stack_next_sp(uint8_t sp)
{
    return (sp == 0xFF) ? 0xFC : (uint8_t)(sp - 1);
}

static uint8_t stack_prev_sp(uint8_t sp)
{
    return (sp == 0xFC) ? 0xFF : (uint8_t)(sp + 1);
}

int cpu_stack_depth(const CPU *cpu)
{
    if (cpu == NULL) return 0;
    if (cpu->SP == 0xFF) return 0;
    return (int)0xFD - (int)cpu->SP;
}

int cpu_stack_top_addr(const CPU *cpu)
{
    int depth = cpu_stack_depth(cpu);
    if (depth <= 0) return -1;
    if (cpu->SP == 0xFC) return 0xFF;
    if (cpu->SP == 0x00) return 0x01;
    return (int)cpu->SP + 1;
}

int cpu_stack_peek(const CPU *cpu, int index, uint8_t *addr, uint8_t *value)
{
    int depth = cpu_stack_depth(cpu);
    int top;
    int a;
    int i;

    if (depth <= 0 || index < 0 || index >= depth) return -1;
    top = cpu_stack_top_addr(cpu);
    if (top < 0) return -1;
    a = top;
    for (i = 0; i < index; i++) {
        if (a == 0xFF) return -1;
        else if (a == 0xFC) a = 0xFF;
        else a++;
    }
    if (addr != NULL) *addr = (uint8_t)a;
    if (value != NULL) *value = cpu->ram[a];
    return 0;
}

static void set_flags(CPU *cpu, int z, int c, int n, int v)
{
    cpu->FLAGS = (uint8_t)((z ? CPU_FLAG_Z : 0) |
                           (c ? CPU_FLAG_C : 0) |
                           (n ? CPU_FLAG_N : 0) |
                           (v ? CPU_FLAG_V : 0));
}

static uint8_t alu_add(CPU *cpu, uint8_t lhs, uint8_t rhs)
{
    uint16_t sum = (uint16_t)lhs + (uint16_t)rhs;
    uint8_t res = (uint8_t)(sum & 0xFFu);
    int carry = (sum > 0xFFu);
    int overflow = (((~(lhs ^ rhs)) & (lhs ^ res) & 0x80u) != 0);
    cpu->A = res;
    set_flags(cpu, res == 0, carry, (res & 0x80u) != 0, overflow);
    return res;
}

static uint8_t alu_sub(CPU *cpu, uint8_t lhs, uint8_t rhs, int store)
{
    int diff = (int)lhs - (int)rhs;
    uint8_t res = (uint8_t)(diff & 0xFF);
    int no_borrow = (lhs >= rhs);
    int overflow = (((lhs ^ rhs) & (lhs ^ res) & 0x80u) != 0);
    set_flags(cpu, res == 0, no_borrow, (res & 0x80u) != 0, overflow);
    if (store) cpu->A = res;
    return res;
}

static uint8_t alu_logic(CPU *cpu, uint8_t res, int store)
{
    set_flags(cpu, res == 0, 0, (res & 0x80u) != 0, 0);
    if (store) cpu->A = res;
    return res;
}

static void finish_alu(CPU *cpu, const char *mnemonic, const char *src,
                       uint8_t lhs, uint8_t rhs, uint8_t res, int writes_a)
{
    uint32_t sig = CS_FLAGS_LOAD;
    if (writes_a) sig |= CS_A_ALU;
    cpu->control = sig;
    cpu->bus = res;
    snprintf(cpu->uop_text, sizeof(cpu->uop_text),
             "ALU %s %s: 0x%02X, 0x%02X -> 0x%02X [Z=%d C=%d N=%d V=%d]",
             mnemonic, src, (unsigned)lhs, (unsigned)rhs, (unsigned)res,
             (cpu->FLAGS & CPU_FLAG_Z) ? 1 : 0,
             (cpu->FLAGS & CPU_FLAG_C) ? 1 : 0,
             (cpu->FLAGS & CPU_FLAG_N) ? 1 : 0,
             (cpu->FLAGS & CPU_FLAG_V) ? 1 : 0);
}

static void finish_unary(CPU *cpu, const char *text, uint8_t res)
{
    cpu->control = CS_A_ALU | CS_FLAGS_LOAD;
    cpu->bus = res;
    snprintf(cpu->uop_text, sizeof(cpu->uop_text), "%s -> 0x%02X [Z=%d C=%d N=%d V=%d]",
             text, (unsigned)res,
             (cpu->FLAGS & CPU_FLAG_Z) ? 1 : 0,
             (cpu->FLAGS & CPU_FLAG_C) ? 1 : 0,
             (cpu->FLAGS & CPU_FLAG_N) ? 1 : 0,
             (cpu->FLAGS & CPU_FLAG_V) ? 1 : 0);
}

static int execute_uop(CPU *cpu, MicroOp uop)
{
    int io_wr;
    int free_slots;
    uint8_t old_sp;
    uint8_t old_a;
    uint8_t rhs;
    uint8_t res;

    switch (uop) {
    case UO_NOP:
        cpu->control = 0;
        cpu->bus = 0;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "NOP: no operation");
        return 0;

    case UO_HALT:
        cpu->control = CS_HALT;
        cpu->halted = 1;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "HLT: processor halted");
        return 0;

    case UO_LDI:
        cpu->A = cpu->operand;
        cpu->bus = cpu->operand;
        cpu->control = CS_A_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "A <- 0x%02X (immediate)",
                 (unsigned)cpu->operand);
        return 0;

    case UO_MEM_READ:
        (void)bus_read(cpu, cpu->operand);
        cpu->control = CS_MAR_LOAD | CS_MEM_RD | CS_MDR_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "read RAM[0x%02X] -> MDR (0x%02X)",
                 (unsigned)cpu->operand, (unsigned)cpu->MDR);
        return 0;

    case UO_A_FROM_MDR:
        cpu->A = cpu->MDR;
        cpu->bus = cpu->MDR;
        cpu->control = CS_A_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "A <- MDR (0x%02X)",
                 (unsigned)cpu->MDR);
        return 0;

    case UO_STA:
        bus_write(cpu, cpu->operand, cpu->A);
        io_wr = (cpu->operand == CPU_IO_ASCII || cpu->operand == CPU_IO_DECIMAL);
        cpu->control = CS_MAR_LOAD | CS_MDR_LOAD | CS_MEM_WR |
                       (io_wr ? CS_IO_WR : 0u);
        if (cpu->operand == CPU_IO_ASCII) {
            snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                     "write A=0x%02X -> 0xFE (ASCII output)", (unsigned)cpu->A);
        } else if (cpu->operand == CPU_IO_DECIMAL) {
            snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                     "write A=0x%02X -> 0xFD (decimal output: %u)",
                     (unsigned)cpu->A, (unsigned)cpu->A);
        } else {
            snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                     "write A=0x%02X -> RAM[0x%02X]",
                     (unsigned)cpu->A, (unsigned)cpu->operand);
        }
        return 0;

    case UO_JMP:
        cpu->PC = cpu->operand;
        cpu->bus = cpu->operand;
        cpu->control = CS_PC_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "JMP: PC <- 0x%04X",
                 (unsigned)cpu->PC);
        return 0;

    case UO_JZ:
    case UO_JNZ:
    case UO_JC: {
        int taken;
        const char *name = (uop == UO_JZ) ? "JZ" : (uop == UO_JNZ) ? "JNZ" : "JC";
        if (uop == UO_JZ) taken = (cpu->FLAGS & CPU_FLAG_Z) != 0;
        else if (uop == UO_JNZ) taken = (cpu->FLAGS & CPU_FLAG_Z) == 0;
        else taken = (cpu->FLAGS & CPU_FLAG_C) != 0;
        cpu->bus = cpu->operand;
        if (taken) {
            cpu->PC = cpu->operand;
            cpu->control = CS_PC_LOAD;
        } else {
            cpu->control = 0;
        }
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "%s: %s, PC <- 0x%04X",
                 name, taken ? "taken" : "not taken", (unsigned)cpu->PC);
        return 0;
    }

    case UO_PUSH:
        free_slots = CPU_STACK_CAPACITY - cpu_stack_depth(cpu);
        if (free_slots < 1) {
            cpu->control = 0;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "stack overflow");
            cpu_fault(cpu, "stack overflow in PUSH at 0x%04X (stack full, capacity %d)",
                      (unsigned)cpu->instr_pc, CPU_STACK_CAPACITY);
            return -1;
        }
        old_sp = cpu->SP;
        bus_write(cpu, old_sp, cpu->A);
        cpu->SP = stack_next_sp(old_sp);
        cpu->control = CS_MAR_LOAD | CS_MDR_LOAD | CS_MEM_WR | CS_SP_DEC;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "PUSH A=0x%02X -> RAM[0x%02X]; SP 0x%02X -> 0x%02X",
                 (unsigned)cpu->A, (unsigned)old_sp, (unsigned)old_sp,
                 (unsigned)cpu->SP);
        return 0;

    case UO_POP:
        if (cpu_stack_depth(cpu) < 1) {
            cpu->control = 0;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "stack underflow");
            cpu_fault(cpu, "stack underflow in POP at 0x%04X (stack empty)",
                      (unsigned)cpu->instr_pc);
            return -1;
        }
        old_sp = cpu->SP;
        cpu->SP = stack_prev_sp(old_sp);
        (void)bus_read(cpu, cpu->SP);
        cpu->A = cpu->MDR;
        cpu->control = CS_SP_INC | CS_MAR_LOAD | CS_MEM_RD | CS_MDR_LOAD | CS_A_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "POP RAM[0x%02X] -> A (0x%02X); SP 0x%02X -> 0x%02X",
                 (unsigned)cpu->SP, (unsigned)cpu->A, (unsigned)old_sp,
                 (unsigned)cpu->SP);
        return 0;

    case UO_MOV_AB:
        cpu->B = cpu->A;
        cpu->bus = cpu->A;
        cpu->control = CS_B_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "MOV_AB: B <- A (0x%02X)",
                 (unsigned)cpu->B);
        return 0;

    case UO_MOV_BA:
        cpu->A = cpu->B;
        cpu->bus = cpu->B;
        cpu->control = CS_A_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "MOV_BA: A <- B (0x%02X)",
                 (unsigned)cpu->A);
        return 0;

    case UO_NOT:
        old_a = cpu->A;
        res = (uint8_t)(~old_a);
        cpu->A = res;
        set_flags(cpu, res == 0, 0, (res & 0x80u) != 0, 0);
        finish_unary(cpu, "NOT ~A", res);
        return 0;

    case UO_SHL:
        old_a = cpu->A;
        res = (uint8_t)(old_a << 1);
        cpu->A = res;
        set_flags(cpu, res == 0, (old_a & 0x80u) != 0, (res & 0x80u) != 0,
                  ((old_a >> 7) & 1u) != ((res >> 7) & 1u));
        finish_unary(cpu, "SHL A << 1", res);
        return 0;

    case UO_SHR:
        old_a = cpu->A;
        res = (uint8_t)(old_a >> 1);
        cpu->A = res;
        set_flags(cpu, res == 0, (old_a & 0x01u) != 0, (res & 0x80u) != 0, 0);
        finish_unary(cpu, "SHR A >> 1", res);
        return 0;

    case UO_ADD_B:
        old_a = cpu->A; rhs = cpu->B;
        res = alu_add(cpu, old_a, rhs);
        finish_alu(cpu, "ADD", "B", old_a, rhs, res, 1);
        return 0;

    case UO_SUB_B:
        old_a = cpu->A; rhs = cpu->B;
        res = alu_sub(cpu, old_a, rhs, 1);
        finish_alu(cpu, "SUB", "B", old_a, rhs, res, 1);
        return 0;

    case UO_AND_B:
        old_a = cpu->A; rhs = cpu->B; res = (uint8_t)(old_a & rhs);
        alu_logic(cpu, res, 1);
        finish_alu(cpu, "AND", "B", old_a, rhs, res, 1);
        return 0;

    case UO_OR_B:
        old_a = cpu->A; rhs = cpu->B; res = (uint8_t)(old_a | rhs);
        alu_logic(cpu, res, 1);
        finish_alu(cpu, "OR", "B", old_a, rhs, res, 1);
        return 0;

    case UO_XOR_B:
        old_a = cpu->A; rhs = cpu->B; res = (uint8_t)(old_a ^ rhs);
        alu_logic(cpu, res, 1);
        finish_alu(cpu, "XOR", "B", old_a, rhs, res, 1);
        return 0;

    case UO_CMP_B:
        old_a = cpu->A; rhs = cpu->B;
        res = alu_sub(cpu, old_a, rhs, 0);
        finish_alu(cpu, "CMP", "B", old_a, rhs, res, 0);
        return 0;

    case UO_ADD_MEM:
        old_a = cpu->A; rhs = cpu->MDR;
        res = alu_add(cpu, old_a, rhs);
        finish_alu(cpu, "ADD", "MDR", old_a, rhs, res, 1);
        return 0;

    case UO_SUB_MEM:
        old_a = cpu->A; rhs = cpu->MDR;
        res = alu_sub(cpu, old_a, rhs, 1);
        finish_alu(cpu, "SUB", "MDR", old_a, rhs, res, 1);
        return 0;

    case UO_AND_MEM:
        old_a = cpu->A; rhs = cpu->MDR; res = (uint8_t)(old_a & rhs);
        alu_logic(cpu, res, 1);
        finish_alu(cpu, "AND", "MDR", old_a, rhs, res, 1);
        return 0;

    case UO_OR_MEM:
        old_a = cpu->A; rhs = cpu->MDR; res = (uint8_t)(old_a | rhs);
        alu_logic(cpu, res, 1);
        finish_alu(cpu, "OR", "MDR", old_a, rhs, res, 1);
        return 0;

    case UO_XOR_MEM:
        old_a = cpu->A; rhs = cpu->MDR; res = (uint8_t)(old_a ^ rhs);
        alu_logic(cpu, res, 1);
        finish_alu(cpu, "XOR", "MDR", old_a, rhs, res, 1);
        return 0;

    case UO_CMP_MEM:
        old_a = cpu->A; rhs = cpu->MDR;
        res = alu_sub(cpu, old_a, rhs, 0);
        finish_alu(cpu, "CMP", "MDR", old_a, rhs, res, 0);
        return 0;

    case UO_OUT:
        old_a = cpu->A;
        bus_write(cpu, CPU_IO_ASCII, old_a);
        cpu->control = CS_MAR_LOAD | CS_MDR_LOAD | CS_MEM_WR | CS_IO_WR;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "OUT: A=0x%02X -> 0xFE (ASCII output)", (unsigned)old_a);
        return 0;

    case UO_CALL_HI:
        free_slots = CPU_STACK_CAPACITY - cpu_stack_depth(cpu);
        if (free_slots < 2) {
            cpu->control = 0;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "stack overflow (CALL)");
            cpu_fault(cpu, "stack overflow in CALL at 0x%04X (need 2 bytes, free=%d)",
                      (unsigned)cpu->instr_pc, free_slots);
            return -1;
        }
        old_sp = cpu->SP;
        bus_write(cpu, old_sp, (uint8_t)((cpu->PC >> 8) & 0xFF));
        cpu->SP = stack_next_sp(old_sp);
        cpu->control = CS_MAR_LOAD | CS_MDR_LOAD | CS_MEM_WR | CS_SP_DEC;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "CALL push PCH=0x%02X -> RAM[0x%02X]; SP 0x%02X -> 0x%02X",
                 (unsigned)cpu->MDR, (unsigned)old_sp,
                 (unsigned)old_sp, (unsigned)cpu->SP);
        return 0;

    case UO_CALL_LO:
        if (CPU_STACK_CAPACITY - cpu_stack_depth(cpu) < 1) {
            cpu->control = 0;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "stack overflow (CALL)");
            cpu_fault(cpu, "stack overflow in CALL at 0x%04X while pushing PCL",
                      (unsigned)cpu->instr_pc);
            return -1;
        }
        old_sp = cpu->SP;
        bus_write(cpu, old_sp, (uint8_t)(cpu->PC & 0xFF));
        cpu->SP = stack_next_sp(old_sp);
        cpu->control = CS_MAR_LOAD | CS_MDR_LOAD | CS_MEM_WR | CS_SP_DEC;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "CALL push PCL=0x%02X -> RAM[0x%02X]; SP 0x%02X -> 0x%02X",
                 (unsigned)cpu->MDR, (unsigned)old_sp,
                 (unsigned)old_sp, (unsigned)cpu->SP);
        return 0;

    case UO_CALL_PC: {
        uint16_t ret = cpu->PC;
        cpu->PC = cpu->operand;
        cpu->bus = cpu->operand;
        cpu->control = CS_PC_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "CALL 0x%02X: PC 0x%04X -> 0x%04X",
                 (unsigned)cpu->operand, (unsigned)ret, (unsigned)cpu->PC);
        return 0;
    }

    case UO_RET_LO:
        if (cpu_stack_depth(cpu) < 2) {
            cpu->control = 0;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "stack underflow (RET)");
            cpu_fault(cpu, "stack underflow in RET at 0x%04X (need 2 bytes, depth=%d)",
                      (unsigned)cpu->instr_pc, cpu_stack_depth(cpu));
            return -1;
        }
        old_sp = cpu->SP;
        cpu->SP = stack_prev_sp(old_sp);
        (void)bus_read(cpu, cpu->SP);
        cpu->tmp_lo = cpu->MDR;
        cpu->control = CS_SP_INC | CS_MAR_LOAD | CS_MEM_RD | CS_MDR_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "RET pop PCL=0x%02X <- RAM[0x%02X]; SP 0x%02X -> 0x%02X",
                 (unsigned)cpu->MDR, (unsigned)cpu->SP,
                 (unsigned)old_sp, (unsigned)cpu->SP);
        return 0;

    case UO_RET_HI:
        if (cpu_stack_depth(cpu) < 1) {
            cpu->control = 0;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "stack underflow (RET)");
            cpu_fault(cpu, "stack underflow in RET at 0x%04X while popping PCH",
                      (unsigned)cpu->instr_pc);
            return -1;
        }
        old_sp = cpu->SP;
        cpu->SP = stack_prev_sp(old_sp);
        (void)bus_read(cpu, cpu->SP);
        cpu->PC = (uint16_t)(((uint16_t)cpu->MDR << 8) | cpu->tmp_lo);
        cpu->control = CS_SP_INC | CS_MAR_LOAD | CS_MEM_RD | CS_MDR_LOAD | CS_PC_LOAD;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "RET pop PCH=0x%02X <- RAM[0x%02X]; PC <- 0x%04X (SP 0x%02X -> 0x%02X)",
                 (unsigned)cpu->MDR, (unsigned)cpu->SP, (unsigned)cpu->PC,
                 (unsigned)old_sp, (unsigned)cpu->SP);
        return 0;

    default:
        cpu->control = 0;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text), "internal error: bad micro-op");
        cpu_fault(cpu, "internal emulator error: unknown micro-op %d", (int)uop);
        return -1;
    }
}

int cpu_step_micro(CPU *cpu)
{
    if (cpu == NULL || cpu->halted || cpu->faulted) return 0;

    if (cpu->max_cycles > 0 && cpu->cycles >= cpu->max_cycles) {
        cpu_fault(cpu, "cycle limit exceeded: maximum %llu cycles reached at PC=0x%04X",
                  (unsigned long long)cpu->max_cycles, (unsigned)cpu->PC);
        return 0;
    }

    cpu->control = 0;

    switch (cpu->stage) {
    case STAGE_FETCH: {
        uint8_t addr;
        if (cpu->PC > 0xFF) {
            cpu->phase = PHASE_FETCH;
            snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                     "fetch out of range: PC=0x%04X", (unsigned)cpu->PC);
            cpu_fault(cpu, "program counter out of range at fetch: PC=0x%04X (valid 0x0000-0x00FF)",
                      (unsigned)cpu->PC);
            break;
        }
        addr = (uint8_t)(cpu->PC & 0xFF);
        cpu->instr_pc = cpu->PC;
        cpu->instr_active = 1;
        cpu->step_no = 1;
        cpu->step_total = 0;
        cpu->exec_index = 0;
        cpu->operand = 0;
        cpu->cur_opcode = 0;
        cpu->cur_info = NULL;
        cpu->phase = PHASE_FETCH;

        cpu->MAR = addr;
        cpu->MDR = cpu->ram[addr];
        cpu->bus = cpu->MDR;
        cpu->PC++;
        cpu->control = CS_MAR_LOAD | CS_MEM_RD | CS_MDR_LOAD | CS_PC_INC;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "fetch opcode @0x%04X -> 0x%02X", (unsigned)addr, (unsigned)cpu->MDR);
        cpu->stage = STAGE_DECODE;
        break;
    }

    case STAGE_DECODE: {
        const OpcodeInfo *info;
        cpu->phase = PHASE_DECODE;
        cpu->step_no = 2;
        cpu->IR = cpu->MDR;
        cpu->cur_opcode = cpu->IR;
        cpu->bus = cpu->IR;
        cpu->control = CS_IR_LOAD;
        info = isa_decode(cpu->IR);
        if (info == NULL) {
            snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                     "decode invalid opcode 0x%02X", (unsigned)cpu->IR);
            cpu_fault(cpu, "invalid opcode 0x%02X at 0x%04X",
                      (unsigned)cpu->IR, (unsigned)cpu->instr_pc);
            break;
        }
        cpu->cur_info = info;
        cpu->step_total = 2 + (info->size == 2 ? 1 : 0) + (int)info->nuops;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "decode 0x%02X -> %s%s (%u-byte, %u cycles)",
                 (unsigned)cpu->IR, info->mnemonic,
                 info->operand_kind == OP_REG_B ? " B" : "",
                 (unsigned)info->size, (unsigned)info->cycles);
        if (info->size == 2) {
            cpu->stage = STAGE_OPERAND;
        } else {
            cpu->stage = STAGE_EXECUTE;
            cpu->exec_index = 0;
        }
        break;
    }

    case STAGE_OPERAND: {
        uint8_t addr;
        cpu->phase = PHASE_OPERAND;
        cpu->step_no = 3;
        if (cpu->PC > 0xFF) {
            snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                     "operand fetch out of range: PC=0x%04X", (unsigned)cpu->PC);
            cpu_fault(cpu, "operand fetch out of range for %s at 0x%04X (PC=0x%04X)",
                      cpu->cur_info ? cpu->cur_info->mnemonic : "?",
                      (unsigned)cpu->instr_pc, (unsigned)cpu->PC);
            break;
        }
        addr = (uint8_t)(cpu->PC & 0xFF);
        cpu->MAR = addr;
        cpu->operand = cpu->ram[addr];
        cpu->MDR = cpu->operand;
        cpu->bus = cpu->operand;
        cpu->PC++;
        cpu->control = CS_MAR_LOAD | CS_MEM_RD | CS_MDR_LOAD | CS_PC_INC;
        snprintf(cpu->uop_text, sizeof(cpu->uop_text),
                 "fetch operand @0x%04X -> 0x%02X", (unsigned)addr,
                 (unsigned)cpu->operand);
        cpu->stage = STAGE_EXECUTE;
        cpu->exec_index = 0;
        break;
    }

    case STAGE_EXECUTE: {
        const OpcodeInfo *info = cpu->cur_info;
        MicroOp uop;
        int rc;

        if (info == NULL) {
            snprintf(cpu->uop_text, sizeof(cpu->uop_text), "internal error: no decoded instruction");
            cpu_fault(cpu, "internal emulator error: execute without decoded instruction");
            break;
        }
        cpu->phase = PHASE_EXECUTE;
        cpu->step_no = 3 + (info->size == 2 ? 1 : 0) + cpu->exec_index;
        uop = info->uops[cpu->exec_index];
        rc = execute_uop(cpu, uop);
        if (rc == 0) {
            if (cpu->exec_index + 1 >= (int)info->nuops) {
                cpu->instructions++;
                cpu->instr_active = 0;
                cpu->stage = cpu->halted ? STAGE_STOPPED : STAGE_FETCH;
            } else {
                cpu->exec_index++;
            }
        }
        break;
    }

    case STAGE_STOPPED:
    default:
        return 0;
    }

    cpu->cycles++;
    return 1;
}

int cpu_step_instruction(CPU *cpu)
{
    int ran;
    if (cpu == NULL || cpu->halted || cpu->faulted) return 0;
    ran = cpu_step_micro(cpu);
    if (!ran) return 0;
    while (cpu->instr_active && !cpu->halted && !cpu->faulted) {
        if (!cpu_step_micro(cpu)) break;
    }
    return 1;
}

int cpu_run(CPU *cpu)
{
    if (cpu == NULL) return -1;
    while (!cpu->halted && !cpu->faulted) {
        if (!cpu_step_instruction(cpu)) break;
    }
    return (cpu->halted && !cpu->faulted) ? 0 : -1;
}
