#include "isa.h"

#include <stdio.h>
#include <string.h>

#define ENTRY(op, mn, sz, kind, cy, cnt, ...) \
    [op] = { mn, sz, kind, { __VA_ARGS__ }, cnt, cy }

const OpcodeInfo isa_table[256] = {
    ENTRY(0x00, "NOP",    1, OP_NONE, 3, 1, UO_NOP),
    ENTRY(0x01, "HLT",    1, OP_NONE, 3, 1, UO_HALT),
    ENTRY(0x02, "RET",    1, OP_NONE, 4, 2, UO_RET_LO, UO_RET_HI),
    ENTRY(0x03, "OUT",    1, OP_NONE, 3, 1, UO_OUT),
    ENTRY(0x04, "PUSH",   1, OP_NONE, 3, 1, UO_PUSH),
    ENTRY(0x05, "POP",    1, OP_NONE, 3, 1, UO_POP),
    ENTRY(0x06, "MOV_AB", 1, OP_NONE, 3, 1, UO_MOV_AB),
    ENTRY(0x07, "MOV_BA", 1, OP_NONE, 3, 1, UO_MOV_BA),
    ENTRY(0x08, "NOT",    1, OP_NONE, 3, 1, UO_NOT),
    ENTRY(0x09, "SHL",    1, OP_NONE, 3, 1, UO_SHL),
    ENTRY(0x0A, "SHR",    1, OP_NONE, 3, 1, UO_SHR),

    ENTRY(0x10, "LDI",    2, OP_IMM,  4, 1, UO_LDI),
    ENTRY(0x11, "LDA",    2, OP_ADDR, 5, 2, UO_MEM_READ, UO_A_FROM_MDR),
    ENTRY(0x12, "STA",    2, OP_ADDR, 4, 1, UO_STA),
    ENTRY(0x13, "JMP",    2, OP_ADDR, 4, 1, UO_JMP),
    ENTRY(0x14, "JZ",     2, OP_ADDR, 4, 1, UO_JZ),
    ENTRY(0x15, "JNZ",    2, OP_ADDR, 4, 1, UO_JNZ),
    ENTRY(0x16, "JC",     2, OP_ADDR, 4, 1, UO_JC),
    ENTRY(0x17, "CALL",   2, OP_ADDR, 6, 3, UO_CALL_HI, UO_CALL_LO, UO_CALL_PC),

    ENTRY(0x20, "ADD",    1, OP_REG_B, 3, 1, UO_ADD_B),
    ENTRY(0x21, "SUB",    1, OP_REG_B, 3, 1, UO_SUB_B),
    ENTRY(0x22, "AND",    1, OP_REG_B, 3, 1, UO_AND_B),
    ENTRY(0x23, "OR",     1, OP_REG_B, 3, 1, UO_OR_B),
    ENTRY(0x24, "XOR",    1, OP_REG_B, 3, 1, UO_XOR_B),
    ENTRY(0x25, "CMP",    1, OP_REG_B, 3, 1, UO_CMP_B),

    ENTRY(0x30, "ADD",    2, OP_ADDR, 5, 2, UO_MEM_READ, UO_ADD_MEM),
    ENTRY(0x31, "SUB",    2, OP_ADDR, 5, 2, UO_MEM_READ, UO_SUB_MEM),
    ENTRY(0x32, "AND",    2, OP_ADDR, 5, 2, UO_MEM_READ, UO_AND_MEM),
    ENTRY(0x33, "OR",     2, OP_ADDR, 5, 2, UO_MEM_READ, UO_OR_MEM),
    ENTRY(0x34, "XOR",    2, OP_ADDR, 5, 2, UO_MEM_READ, UO_XOR_MEM),
    ENTRY(0x35, "CMP",    2, OP_ADDR, 5, 2, UO_MEM_READ, UO_CMP_MEM)
};

#undef ENTRY

const OpcodeInfo *isa_decode(uint8_t opcode)
{
    if (isa_table[opcode].mnemonic == NULL) {
        return NULL;
    }
    return &isa_table[opcode];
}

static int ascii_casecmp(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a;
        unsigned char cb = (unsigned char)*b;
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 'a' + 'A');
        if (ca != cb) return (int)ca - (int)cb;
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int isa_lookup(const char *mnemonic, IsaOperandKind kind, uint8_t *opcode)
{
    int i;
    if (mnemonic == NULL || opcode == NULL) return -1;
    for (i = 0; i < 256; i++) {
        const OpcodeInfo *info = &isa_table[i];
        if (info->mnemonic != NULL && info->operand_kind == kind &&
            ascii_casecmp(info->mnemonic, mnemonic) == 0) {
            *opcode = (uint8_t)i;
            return 0;
        }
    }
    return -1;
}

int isa_disassemble(const uint8_t *mem, uint16_t addr, char *buf, size_t bufsz,
                    int *length)
{
    uint8_t op;
    const OpcodeInfo *info;
    uint8_t operand;

    if (bufsz == 0) return 0;
    if (addr > 0xFF) {
        snprintf(buf, bufsz, "<address out of range>");
        if (length) *length = 0;
        return 0;
    }

    op = mem[addr];
    info = isa_decode(op);
    if (info == NULL) {
        snprintf(buf, bufsz, "DB 0x%02X", (unsigned)op);
        if (length) *length = 1;
        return 1;
    }

    if (info->size == 2 && addr == 0xFF) {
        if (info->operand_kind == OP_IMM)
            snprintf(buf, bufsz, "%s #<?>", info->mnemonic);
        else
            snprintf(buf, bufsz, "%s <?>", info->mnemonic);
        if (length) *length = 1;
        return 1;
    }

    operand = (info->size == 2) ? mem[(addr + 1) & 0xFF] : 0;
    switch (info->operand_kind) {
    case OP_NONE:
        snprintf(buf, bufsz, "%s", info->mnemonic);
        break;
    case OP_IMM:
        snprintf(buf, bufsz, "%s #0x%02X", info->mnemonic, (unsigned)operand);
        break;
    case OP_ADDR:
        snprintf(buf, bufsz, "%s 0x%02X", info->mnemonic, (unsigned)operand);
        break;
    case OP_REG_B:
        snprintf(buf, bufsz, "%s B", info->mnemonic);
        break;
    default:
        snprintf(buf, bufsz, "%s", info->mnemonic);
        break;
    }
    if (length) *length = (int)info->size;
    return (int)info->size;
}
