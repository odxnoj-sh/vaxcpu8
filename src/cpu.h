#ifndef VAXCPU8_CPU_H
#define VAXCPU8_CPU_H

#include <stddef.h>
#include <stdint.h>

#include "isa.h"

#define CPU_IO_DECIMAL 0xFD
#define CPU_IO_ASCII   0xFE
#define CPU_SP_INIT    0xFF
#define CPU_STACK_CAPACITY 253
#define CPU_FLAG_Z 0x01u
#define CPU_FLAG_C 0x02u
#define CPU_FLAG_N 0x04u
#define CPU_FLAG_V 0x08u

typedef enum {
    CS_MEM_RD     = 1u << 0,
    CS_MEM_WR     = 1u << 1,
    CS_IO_WR      = 1u << 2,
    CS_MAR_LOAD   = 1u << 3,
    CS_MDR_LOAD   = 1u << 4,
    CS_IR_LOAD    = 1u << 5,
    CS_PC_INC     = 1u << 6,
    CS_PC_LOAD    = 1u << 7,
    CS_SP_DEC     = 1u << 8,
    CS_SP_INC     = 1u << 9,
    CS_A_LOAD     = 1u << 10,
    CS_B_LOAD     = 1u << 11,
    CS_A_ALU      = 1u << 12,
    CS_FLAGS_LOAD = 1u << 13,
    CS_HALT       = 1u << 14
} ControlSignal;

typedef enum {
    PHASE_NONE = 0,
    PHASE_FETCH,
    PHASE_DECODE,
    PHASE_OPERAND,
    PHASE_EXECUTE
} CpuPhase;

typedef enum {
    STAGE_FETCH = 0,
    STAGE_DECODE,
    STAGE_OPERAND,
    STAGE_EXECUTE,
    STAGE_STOPPED
} CpuStage;

typedef struct CPU {
    uint8_t ram[ISA_MEM_SIZE];
    uint8_t A;
    uint8_t B;
    uint16_t PC;
    uint8_t SP;
    uint8_t IR;
    uint8_t FLAGS;

    uint8_t MAR;
    uint8_t MDR;
    uint8_t bus;
    uint32_t control;
    CpuStage stage;

    uint64_t cycles;
    uint64_t instructions;
    uint64_t max_cycles;

    int halted;
    int faulted;
    char error[256];

    void (*output)(void *ctx, char ch);
    void *output_ctx;

    int instr_active;
    uint16_t instr_pc;
    uint8_t cur_opcode;
    uint8_t operand;
    const OpcodeInfo *cur_info;
    int exec_index;
    int step_no;
    int step_total;
    uint8_t tmp_lo;
    CpuPhase phase;
    char uop_text[160];
} CPU;

void cpu_init(CPU *cpu, uint64_t max_cycles);
void cpu_reset(CPU *cpu);
void cpu_set_max_cycles(CPU *cpu, uint64_t max_cycles);

int cpu_load(CPU *cpu, const uint8_t *data, size_t len, uint16_t origin);

int cpu_step_micro(CPU *cpu);

int cpu_step_instruction(CPU *cpu);

int cpu_run(CPU *cpu);

int cpu_stack_depth(const CPU *cpu);
int cpu_stack_top_addr(const CPU *cpu);
int cpu_stack_peek(const CPU *cpu, int index, uint8_t *addr, uint8_t *value);

const char *cpu_phase_name(CpuPhase phase);
void cpu_format_signals(uint32_t mask, char *buf, size_t bufsz);
void cpu_format_flags(uint8_t flags, char *buf, size_t bufsz);

#endif
