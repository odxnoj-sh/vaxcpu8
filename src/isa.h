#ifndef VAXCPU8_ISA_H
#define VAXCPU8_ISA_H

#include <stddef.h>
#include <stdint.h>

#define ISA_MEM_SIZE 256

typedef enum {
    OP_NONE = 0,
    OP_IMM,
    OP_ADDR,
    OP_REG_B
} IsaOperandKind;

typedef enum {
    UO_NOP = 0,
    UO_HALT,
    UO_RET_LO,
    UO_RET_HI,
    UO_OUT,
    UO_PUSH,
    UO_POP,
    UO_MOV_AB,
    UO_MOV_BA,
    UO_NOT,
    UO_SHL,
    UO_SHR,
    UO_LDI,
    UO_MEM_READ,
    UO_A_FROM_MDR,
    UO_STA,
    UO_JMP,
    UO_JZ,
    UO_JNZ,
    UO_JC,
    UO_CALL_HI,
    UO_CALL_LO,
    UO_CALL_PC,
    UO_ADD_B,
    UO_SUB_B,
    UO_AND_B,
    UO_OR_B,
    UO_XOR_B,
    UO_CMP_B,
    UO_ADD_MEM,
    UO_SUB_MEM,
    UO_AND_MEM,
    UO_OR_MEM,
    UO_XOR_MEM,
    UO_CMP_MEM
} MicroOp;

#define ISA_MAX_UOPS 3

typedef struct {
    const char *mnemonic;
    uint8_t size;
    IsaOperandKind operand_kind;
    MicroOp uops[ISA_MAX_UOPS];
    uint8_t nuops;
    uint8_t cycles;
} OpcodeInfo;

extern const OpcodeInfo isa_table[256];

const OpcodeInfo *isa_decode(uint8_t opcode);

int isa_lookup(const char *mnemonic, IsaOperandKind kind, uint8_t *opcode);

int isa_disassemble(const uint8_t *mem, uint16_t addr, char *buf, size_t bufsz,
                    int *length);

#endif
