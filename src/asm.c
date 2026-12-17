#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "isa.h"

#define ASM_MAX_SYMBOLS 1024
#define ASM_MAX_NAME 64
#define ASM_LINE_MAX 2048
#define ASM_TOKEN_MAX 1024

typedef struct {
    char name[ASM_MAX_NAME];
    uint8_t value;
    int line;
} AsmSymbol;

typedef struct {
    const char *filename;
    char *source;
    size_t source_len;
    int pass;
    int line_no;
    int pc;
    uint8_t image[ISA_MEM_SIZE];
    uint8_t used[ISA_MEM_SIZE];
    AsmSymbol symbols[ASM_MAX_SYMBOLS];
    int nsymbols;
    FILE *lst;

    int failed;
    int error_line;
    char error[512];

    int line_bytes[ISA_MEM_SIZE];
    int line_byte_count;
    int line_addr_valid;
    int line_addr;
} Assembler;

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a;
        unsigned char cb = (unsigned char)*b;
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 'a' + 'A');
        if (ca != cb) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static char *trim_left(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    return s;
}

static void trim_right(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) {
        s[--n] = '\0';
    }
}

static char *trim(char *s)
{
    s = trim_left(s);
    trim_right(s);
    return s;
}

static int asm_error(Assembler *a, int line, const char *fmt, ...)
{
    va_list ap;
    if (a->failed) return -1;
    a->failed = 1;
    a->error_line = line;
    va_start(ap, fmt);
    vsnprintf(a->error, sizeof(a->error), fmt, ap);
    va_end(ap);
    return -1;
}

static int valid_identifier(const char *s)
{
    size_t i;
    if (s[0] == '\0') return 0;
    if (!(isalpha((unsigned char)s[0]) || s[0] == '_')) return 0;
    for (i = 1; s[i] != '\0'; i++) {
        if (!(isalnum((unsigned char)s[i]) || s[i] == '_')) return 0;
    }
    return 1;
}

static AsmSymbol *find_symbol(Assembler *a, const char *name)
{
    int i;
    for (i = 0; i < a->nsymbols; i++) {
        if (ci_equal(a->symbols[i].name, name)) return &a->symbols[i];
    }
    return NULL;
}

static int define_symbol(Assembler *a, const char *name, int line)
{
    AsmSymbol *existing;
    AsmSymbol *sym;
    if (strlen(name) >= ASM_MAX_NAME) {
        return asm_error(a, line, "label '%s' is too long (max %d characters)",
                         name, ASM_MAX_NAME - 1);
    }
    if (ci_equal(name, "B")) {
        return asm_error(a, line, "label '%s' is reserved for register B", name);
    }
    if (a->pc > 0xFF) {
        return asm_error(a, line,
                         "cannot define label '%s': address space exhausted (PC=0x%X)",
                         name, a->pc);
    }
    existing = find_symbol(a, name);
    if (existing != NULL) {
        return asm_error(a, line, "duplicate label '%s' (first defined at line %d)",
                         name, existing->line);
    }
    if (a->nsymbols >= ASM_MAX_SYMBOLS) {
        return asm_error(a, line, "too many symbols (limit %d)", ASM_MAX_SYMBOLS);
    }
    sym = &a->symbols[a->nsymbols++];
    snprintf(sym->name, sizeof(sym->name), "%s", name);
    sym->value = (uint8_t)a->pc;
    sym->line = line;
    return 0;
}

static int parse_number(const char *tok, unsigned *value, char *err, size_t errsz)
{
    const char *p = tok;
    unsigned long v = 0;
    int base = 10;

    if (tok[0] == '\0') {
        snprintf(err, errsz, "missing numeric value");
        return -1;
    }
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
        if (*p == '\0') {
            snprintf(err, errsz, "invalid hexadecimal literal '%s'", tok);
            return -1;
        }
        for (; *p; p++) {
            int d;
            if (*p >= '0' && *p <= '9') d = *p - '0';
            else if (*p >= 'a' && *p <= 'f') d = *p - 'a' + 10;
            else if (*p >= 'A' && *p <= 'F') d = *p - 'A' + 10;
            else {
                snprintf(err, errsz, "invalid hexadecimal literal '%s'", tok);
                return -1;
            }
            if (v <= 0xFFFFul) v = v * (unsigned long)base + (unsigned long)d;
        }
    } else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) {
        base = 2;
        p += 2;
        if (*p == '\0') {
            snprintf(err, errsz, "invalid binary literal '%s'", tok);
            return -1;
        }
        for (; *p; p++) {
            if (*p != '0' && *p != '1') {
                snprintf(err, errsz, "invalid binary literal '%s'", tok);
                return -1;
            }
            if (v <= 0xFFFFul) v = v * 2ul + (unsigned long)(*p - '0');
        }
    } else {
        if (!isdigit((unsigned char)*p)) {
            snprintf(err, errsz, "invalid numeric literal '%s'", tok);
            return -1;
        }
        for (; *p; p++) {
            if (!isdigit((unsigned char)*p)) {
                snprintf(err, errsz, "invalid numeric literal '%s'", tok);
                return -1;
            }
            if (v <= 0xFFFFul) v = v * 10ul + (unsigned long)(*p - '0');
        }
    }
    if (v > 255ul) {
        snprintf(err, errsz, "value %lu out of range (0..255)", v);
        return -1;
    }
    *value = (unsigned)v;
    return 0;
}

static int decode_escape(char c)
{
    switch (c) {
    case 'n':  return '\n';
    case 't':  return '\t';
    case 'r':  return '\r';
    case '0':  return '\0';
    case '\\': return '\\';
    case '\'': return '\'';
    case '"':  return '"';
    default:   return -1;
    }
}

static int parse_char_literal(const char *tok, unsigned *value, char *err, size_t errsz)
{
    size_t i = 1;
    int c;
    unsigned char out;

    if (tok[0] != '\'') {
        snprintf(err, errsz, "invalid character literal '%s'", tok);
        return -1;
    }
    if (tok[i] == '\0') {
        snprintf(err, errsz, "unterminated character literal");
        return -1;
    }
    if (tok[i] == '\'') {
        snprintf(err, errsz, "empty character literal");
        return -1;
    }
    if (tok[i] == '\\') {
        i++;
        if (tok[i] == '\0') {
            snprintf(err, errsz, "unterminated character literal");
            return -1;
        }
        c = decode_escape(tok[i]);
        if (c < 0) {
            snprintf(err, errsz, "unknown escape sequence '\\%c'", tok[i]);
            return -1;
        }
        out = (unsigned char)c;
        i++;
    } else {
        out = (unsigned char)tok[i];
        i++;
    }
    if (tok[i] != '\'') {
        if (tok[i] == '\0') snprintf(err, errsz, "unterminated character literal");
        else snprintf(err, errsz, "character literal must contain exactly one character");
        return -1;
    }
    i++;
    if (tok[i] != '\0') {
        snprintf(err, errsz, "unexpected characters after character literal");
        return -1;
    }
    *value = (unsigned)out;
    return 0;
}

static int parse_string_literal(const char *tok, uint8_t *out, int max,
                                int *out_len, char *err, size_t errsz)
{
    size_t i = 1;
    int n = 0;

    if (tok[0] != '"') {
        snprintf(err, errsz, "invalid string literal");
        return -1;
    }
    while (tok[i] != '"') {
        unsigned char c;
        if (tok[i] == '\0') {
            snprintf(err, errsz, "unterminated string literal");
            return -1;
        }
        if (tok[i] == '\\') {
            int e;
            i++;
            if (tok[i] == '\0') {
                snprintf(err, errsz, "unterminated string literal");
                return -1;
            }
            e = decode_escape(tok[i]);
            if (e < 0) {
                snprintf(err, errsz, "unknown escape sequence '\\%c'", tok[i]);
                return -1;
            }
            c = (unsigned char)e;
            i++;
        } else {
            c = (unsigned char)tok[i];
            i++;
        }
        if (n >= max) {
            snprintf(err, errsz, "string literal too long (max %d bytes)", max);
            return -1;
        }
        out[n++] = c;
    }
    i++;
    while (tok[i] != '\0' && isspace((unsigned char)tok[i])) i++;
    if (tok[i] != '\0') {
        snprintf(err, errsz, "unexpected characters after string literal");
        return -1;
    }
    *out_len = n;
    return 0;
}

static int parse_atom(Assembler *a, const char *text, int line,
                      unsigned *value)
{
    char token[ASM_TOKEN_MAX];
    char err[256];
    size_t len = strlen(text);
    unsigned v = 0;

    if (len == 0) {
        return asm_error(a, line, "missing operand");
    }
    if (len >= sizeof(token)) {
        return asm_error(a, line, "operand is too long");
    }
    memcpy(token, text, len + 1);
    {
        char *t = trim(token);
        if (t != token) memmove(token, t, strlen(t) + 1);
    }
    if (token[0] == '\0') {
        return asm_error(a, line, "missing operand");
    }

    if (token[0] == '\'') {
        if (parse_char_literal(token, &v, err, sizeof(err)) != 0) {
            return asm_error(a, line, "%s", err);
        }
        *value = v;
        return 0;
    }
    if (token[0] == '"') {
        return asm_error(a, line, "string literal is only allowed in .byte");
    }
    if (isdigit((unsigned char)token[0])) {
        if (parse_number(token, &v, err, sizeof(err)) != 0) {
            return asm_error(a, line, "%s", err);
        }
        *value = v;
        return 0;
    }
    if (token[0] == '-' || token[0] == '+') {
        return asm_error(a, line,
                         "invalid operand '%s' (unsigned values 0..255 only)", token);
    }
    if (token[0] == '#') {
        return asm_error(a, line, "unexpected '#' in operand '%s'", token);
    }

    {
        char *plus = strchr(token, '+');
        char *minus = strchr(token, '-');
        char *op = NULL;
        if (plus != NULL || minus != NULL) {
            char left[ASM_TOKEN_MAX];
            char right[ASM_TOKEN_MAX];
            char *lhs;
            char *rhs;
            char *op_pos;
            char op_char;
            unsigned offset = 0;
            AsmSymbol *sym;
            int result;

            if (plus != NULL && (minus == NULL || plus < minus)) op = plus;
            else op = minus;
            op_pos = op;
            op_char = *op;
            *op_pos = '\0';
            snprintf(left, sizeof(left), "%s", token);
            snprintf(right, sizeof(right), "%s", op_pos + 1);
            lhs = trim(left);
            rhs = trim(right);
            if (!valid_identifier(lhs)) {
                return asm_error(a, line, "invalid operand expression '%s%c%s'",
                                 lhs, op_char, rhs);
            }
            if (ci_equal(lhs, "B")) {
                return asm_error(a, line, "'B' is a register name, not a label");
            }
            if (strlen(lhs) >= ASM_MAX_NAME) {
                return asm_error(a, line, "symbol name '%s' is too long", lhs);
            }
            if (*rhs == '\0') {
                return asm_error(a, line, "missing number after '%c' in operand", op_char);
            }
            if (parse_number(rhs, &offset, err, sizeof(err)) != 0) {
                return asm_error(a, line, "%s", err);
            }
            if (a->pass == 1) {
                *value = 0;
                return 0;
            }
            sym = find_symbol(a, lhs);
            if (sym == NULL) {
                return asm_error(a, line, "undefined symbol '%s'", lhs);
            }
            result = (op_char == '+') ? ((int)sym->value + (int)offset)
                                      : ((int)sym->value - (int)offset);
            if (result < 0 || result > 255) {
                return asm_error(a, line,
                                 "expression '%s%c%s' resolves to %d, outside 0..255",
                                 lhs, op_char, rhs, result);
            }
            *value = (unsigned)result;
            return 0;
        }
    }

    if (!valid_identifier(token)) {
        return asm_error(a, line, "invalid operand '%s'", token);
    }
    if (strlen(token) >= ASM_MAX_NAME) {
        return asm_error(a, line, "symbol name '%s' is too long", token);
    }
    if (ci_equal(token, "B")) {
        return asm_error(a, line, "'B' is a register name, not a label");
    }
    if (a->pass == 1) {
        *value = 0;
        return 0;
    }
    {
        AsmSymbol *sym = find_symbol(a, token);
        if (sym == NULL) {
            return asm_error(a, line, "undefined symbol '%s'", token);
        }
        *value = sym->value;
    }
    return 0;
}

static void listing_write_line(Assembler *a, const char *source)
{
    int offset = 0;
    if (a->lst == NULL) return;

    if (a->line_byte_count == 0) {
        if (a->line_addr_valid) {
            fprintf(a->lst, "%04X  %-23s  %s\n", (unsigned)a->line_addr, "", source);
        } else {
            fprintf(a->lst, "      %-23s  %s\n", "", source);
        }
        return;
    }

    while (offset < a->line_byte_count) {
        char bytes[32];
        size_t used = 0;
        int chunk = a->line_byte_count - offset;
        int i;
        if (chunk > 8) chunk = 8;
        bytes[0] = '\0';
        for (i = 0; i < chunk; i++) {
            int n = snprintf(bytes + used, sizeof(bytes) - used, "%s%02X",
                             i == 0 ? "" : " ",
                             (unsigned)a->line_bytes[offset + i]);
            if (n < 0 || (size_t)n >= sizeof(bytes) - used) break;
            used += (size_t)n;
        }
        if (offset == 0) {
            fprintf(a->lst, "%04X  %-23s  %s\n",
                    (unsigned)(a->line_addr + offset), bytes, source);
        } else {
            fprintf(a->lst, "%04X  %-23s  %s\n",
                    (unsigned)(a->line_addr + offset), bytes, "");
        }
        offset += chunk;
    }
}

static int symbol_cmp(const void *pa, const void *pb)
{
    const AsmSymbol *a = *(const AsmSymbol *const *)pa;
    const AsmSymbol *b = *(const AsmSymbol *const *)pb;
    if (a->value != b->value) return (int)a->value - (int)b->value;
    return strcmp(a->name, b->name);
}

static void listing_write_symbols(Assembler *a)
{
    const AsmSymbol *sorted[ASM_MAX_SYMBOLS];
    int i;
    if (a->lst == NULL) return;
    for (i = 0; i < a->nsymbols; i++) sorted[i] = &a->symbols[i];
    qsort(sorted, (size_t)a->nsymbols, sizeof(sorted[0]), symbol_cmp);
    fprintf(a->lst, "\nSymbols:\n");
    for (i = 0; i < a->nsymbols; i++) {
        fprintf(a->lst, "  %s = 0x%04X\n", sorted[i]->name, (unsigned)sorted[i]->value);
    }
}

static int emit_byte(Assembler *a, int line, uint8_t value)
{
    if (a->pc < 0 || a->pc > 0xFF) {
        return asm_error(a, line,
                         "address space exhausted: cannot emit byte at address 0x%X (max 0xFF)",
                         a->pc);
    }
    if (a->pass == 2) {
        a->image[a->pc] = value;
        a->used[a->pc] = 1;
        if (!a->line_addr_valid) {
            a->line_addr_valid = 1;
            a->line_addr = a->pc;
        }
        if (a->line_byte_count < (int)(sizeof(a->line_bytes) / sizeof(a->line_bytes[0]))) {
            a->line_bytes[a->line_byte_count++] = value;
        }
    }
    a->pc++;
    return 0;
}

static int strip_comment(Assembler *a, char *s, int line)
{
    char quote = 0;
    size_t i;
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (quote != 0) {
            if (c == '\\' && s[i + 1] != '\0') {
                i++;
            } else if (c == quote) {
                quote = 0;
            }
        } else {
            if (c == '\'' || c == '"') {
                quote = c;
            } else if (c == ';') {
                s[i] = '\0';
                return 0;
            }
        }
    }
    if (quote != 0) {
        return asm_error(a, line, "unterminated %s literal",
                         quote == '"' ? "string" : "character");
    }
    return 0;
}

static int find_colon_outside_quotes(const char *s)
{
    char quote = 0;
    int i;
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (quote != 0) {
            if (c == '\\' && s[i + 1] != '\0') i++;
            else if (c == quote) quote = 0;
        } else {
            if (c == '\'' || c == '"') quote = c;
            else if (c == ':') return i;
        }
    }
    return -1;
}

static int parse_org(Assembler *a, const char *operand, int line)
{
    char token[ASM_TOKEN_MAX];
    char err[256];
    unsigned v;
    char *t;
    size_t len;

    if (operand == NULL) return asm_error(a, line, "'.org' requires an address");
    len = strlen(operand);
    if (len == 0) return asm_error(a, line, "'.org' requires an address");
    if (len >= sizeof(token)) return asm_error(a, line, "'.org' operand is too long");
    memcpy(token, operand, len + 1);
    t = trim(token);
    if (t != token) memmove(token, t, strlen(t) + 1);
    if (token[0] == '\0') return asm_error(a, line, "'.org' requires an address");
    if (!isdigit((unsigned char)token[0])) {
        return asm_error(a, line,
                         "'.org' requires a numeric constant (labels are not allowed)");
    }
    if (parse_number(token, &v, err, sizeof(err)) != 0) {
        return asm_error(a, line, "%s", err);
    }
    if ((int)v < a->pc) {
        return asm_error(a, line,
                         "'.org' cannot move backwards (current address 0x%02X, requested 0x%02X)",
                         (unsigned)a->pc, v);
    }
    a->pc = (int)v;
    return 0;
}

static int find_comma_outside_quotes(const char *s)
{
    char quote = 0;
    int i;
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (quote != 0) {
            if (c == '\\' && s[i + 1] != '\0') i++;
            else if (c == quote) quote = 0;
        } else {
            if (c == '\'' || c == '"') quote = c;
            else if (c == ',') return i;
        }
    }
    return -1;
}

static int parse_byte_directive(Assembler *a, const char *operand, int line)
{
    const char *p = operand;
    int count = 0;

    if (p == NULL) return asm_error(a, line, "'.byte' requires at least one value");
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '\0') return asm_error(a, line, "'.byte' requires at least one value");

    for (;;) {
        int comma = find_comma_outside_quotes(p);
        size_t raw_len = (comma >= 0) ? (size_t)comma : strlen(p);
        const char *start = p;
        const char *end = p + raw_len;
        char token[ASM_TOKEN_MAX];
        size_t len;
        char *t;

        while (start < end && isspace((unsigned char)*start)) start++;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        len = (size_t)(end - start);
        if (len == 0) {
            return asm_error(a, line, "empty value in '.byte' directive");
        }
        if (len >= sizeof(token)) {
            return asm_error(a, line, "'.byte' value is too long");
        }
        memcpy(token, start, len);
        token[len] = '\0';
        t = token;

        if (token[0] == '"') {
            uint8_t sbuf[ISA_MEM_SIZE];
            int slen = 0;
            int i;
            char err[256];
            if (parse_string_literal(t, sbuf, (int)sizeof(sbuf), &slen, err, sizeof(err)) != 0) {
                return asm_error(a, line, "%s", err);
            }
            for (i = 0; i < slen; i++) {
                if (emit_byte(a, line, a->pass == 2 ? sbuf[i] : 0) != 0) return -1;
                count++;
            }
        } else {
            unsigned value = 0;
            if (parse_atom(a, t, line, &value) != 0) return -1;
            if (emit_byte(a, line, a->pass == 2 ? (uint8_t)value : 0) != 0) return -1;
            count++;
        }

        if (comma < 0) break;
        p += (size_t)comma + 1;
    }
    if (count == 0) {
        return asm_error(a, line, "'.byte' emitted no bytes");
    }
    return 0;
}

static int parse_instruction(Assembler *a, const char *mnemonic, const char *operand,
                             int line)
{
    uint8_t op = 0;
    char operand_copy[ASM_LINE_MAX];
    char *opnd;

    if (operand == NULL) operand_copy[0] = '\0';
    else snprintf(operand_copy, sizeof(operand_copy), "%s", operand);
    opnd = trim(operand_copy);

    if (isa_lookup(mnemonic, OP_NONE, &op) == 0) {
        if (*opnd != '\0') {
            return asm_error(a, line, "'%s' takes no operands (found '%s')", mnemonic, opnd);
        }
        if (emit_byte(a, line, op) != 0) return -1;
        return 0;
    }

    {
        uint8_t op_b = 0;
        uint8_t op_a = 0;
        if (isa_lookup(mnemonic, OP_REG_B, &op_b) == 0 &&
            isa_lookup(mnemonic, OP_ADDR, &op_a) == 0) {
            unsigned value = 0;
            if (*opnd == '\0') {
                return asm_error(a, line,
                                 "missing operand for '%s' (expected 'B' or a memory address)",
                                 mnemonic);
            }
            if (ci_equal(opnd, "B")) {
                if (emit_byte(a, line, op_b) != 0) return -1;
                return 0;
            }
            if (opnd[0] == '#') {
                return asm_error(a, line,
                                 "immediate '#' is not allowed with '%s' (use LDI first)", mnemonic);
            }
            if (parse_atom(a, opnd, line, &value) != 0) return -1;
            if (emit_byte(a, line, op_a) != 0) return -1;
            if (emit_byte(a, line, a->pass == 2 ? (uint8_t)value : 0) != 0) return -1;
            return 0;
        }
    }

    if (isa_lookup(mnemonic, OP_IMM, &op) == 0) {
        unsigned value = 0;
        char *imm;
        if (*opnd == '\0') {
            return asm_error(a, line, "missing immediate operand for 'LDI'");
        }
        imm = opnd;
        if (*imm == '#') {
            imm++;
            imm = trim_left(imm);
        }
        if (*imm == '\0') {
            return asm_error(a, line, "missing immediate operand for 'LDI'");
        }
        if (parse_atom(a, imm, line, &value) != 0) return -1;
        if (emit_byte(a, line, op) != 0) return -1;
        if (emit_byte(a, line, a->pass == 2 ? (uint8_t)value : 0) != 0) return -1;
        return 0;
    }

    if (isa_lookup(mnemonic, OP_ADDR, &op) == 0) {
        unsigned value = 0;
        if (*opnd == '\0') {
            return asm_error(a, line, "missing address operand for '%s'", mnemonic);
        }
        if (*opnd == '#') {
            return asm_error(a, line, "immediate '#' is only allowed with LDI");
        }
        if (parse_atom(a, opnd, line, &value) != 0) return -1;
        if (emit_byte(a, line, op) != 0) return -1;
        if (emit_byte(a, line, a->pass == 2 ? (uint8_t)value : 0) != 0) return -1;
        return 0;
    }

    return asm_error(a, line, "unknown mnemonic '%s'", mnemonic);
}

static int process_line(Assembler *a, const char *original, int line)
{
    char work[ASM_LINE_MAX];
    char *p;
    char *colon;

    if (strlen(original) >= sizeof(work)) {
        return asm_error(a, line, "source line is too long (max %d characters)",
                         ASM_LINE_MAX - 1);
    }
    snprintf(work, sizeof(work), "%s", original);

    if (a->pass == 2) {
        a->line_byte_count = 0;
        a->line_addr_valid = 0;
        a->line_addr = 0;
    }

    if (strip_comment(a, work, line) != 0) return -1;

    p = trim_left(work);

    while ((colon = strchr(p, ':')) != NULL) {
        char *lbl;
        char saved;
        int idx = find_colon_outside_quotes(p);
        if (idx < 0) break;
        colon = p + idx;
        saved = *colon;
        *colon = '\0';
        lbl = trim(p);
        if (!valid_identifier(lbl)) {
            int rc = asm_error(a, line, "invalid label '%s' before ':'", lbl);
            *colon = saved;
            return rc;
        }
        if (a->pass == 1) {
            if (define_symbol(a, lbl, line) != 0) {
                *colon = saved;
                return -1;
            }
        }
        if (a->pass == 2) {
            a->line_addr_valid = 1;
            a->line_addr = a->pc;
        }
        *colon = saved;
        p = trim_left(colon + 1);
    }
    trim_right(p);
    if (*p == '\0') {
        if (a->pass == 2) listing_write_line(a, original);
        return 0;
    }

    if (*p == '.') {
        char *dir_end = p;
        char *dir;
        char *operand;
        while (*dir_end && !isspace((unsigned char)*dir_end)) dir_end++;
        if (*dir_end) {
            *dir_end = '\0';
            operand = trim_left(dir_end + 1);
            trim_right(operand);
        } else {
            operand = dir_end;
        }
        dir = p;
        if (ci_equal(dir, ".org")) {
            if (parse_org(a, operand, line) != 0) return -1;
        } else if (ci_equal(dir, ".byte")) {
            if (parse_byte_directive(a, operand, line) != 0) return -1;
        } else {
            return asm_error(a, line, "unknown directive '%s'", dir);
        }
    } else {
        char *mnem_end = p;
        char *mnemonic;
        char *operand;
        while (*mnem_end && !isspace((unsigned char)*mnem_end)) mnem_end++;
        if (*mnem_end) {
            *mnem_end = '\0';
            operand = trim_left(mnem_end + 1);
            trim_right(operand);
        } else {
            operand = mnem_end;
        }
        mnemonic = p;
        if (!valid_identifier(mnemonic)) {
            return asm_error(a, line, "invalid mnemonic '%s'", mnemonic);
        }
        if (parse_instruction(a, mnemonic, operand, line) != 0) return -1;
    }

    if (a->pass == 2) listing_write_line(a, original);
    return 0;
}

static int run_pass(Assembler *a, int pass)
{
    const char *cursor = a->source;
    int line = 0;

    a->pass = pass;
    a->pc = 0;
    a->failed = 0;
    a->error_line = 0;
    a->error[0] = '\0';

    for (;;) {
        const char *nl = strchr(cursor, '\n');
        size_t len;
        char linebuf[ASM_LINE_MAX];
        if (nl != NULL) {
            len = (size_t)(nl - cursor);
        } else {
            if (*cursor == '\0') break;
            len = strlen(cursor);
        }
        line++;
        if (len >= sizeof(linebuf)) {
            return asm_error(a, line, "source line is too long (max %d characters)",
                             ASM_LINE_MAX - 1);
        }
        memcpy(linebuf, cursor, len);
        linebuf[len] = '\0';
        if (len > 0 && linebuf[len - 1] == '\r') linebuf[len - 1] = '\0';
        if (process_line(a, linebuf, line) != 0) return -1;
        if (nl == NULL) break;
        cursor = nl + 1;
    }
    return 0;
}

static char *read_file(const char *path, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    char *buf = NULL;
    size_t cap = 0;
    size_t len = 0;

    if (f == NULL) return NULL;
    for (;;) {
        size_t n;
        if (len + 4096 + 1 > cap) {
            size_t new_cap = cap == 0 ? 8192 : cap * 2;
            char *nb = (char *)realloc(buf, new_cap);
            if (nb == NULL) {
                free(buf);
                fclose(f);
                errno = ENOMEM;
                return NULL;
            }
            buf = nb;
            cap = new_cap;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            if (ferror(f)) {
                free(buf);
                fclose(f);
                return NULL;
            }
            break;
        }
    }
    fclose(f);
    buf[len] = '\0';
    *len_out = len;
    return buf;
}

static int write_binary(const char *path, const uint8_t *image)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) return -1;
    if (fwrite(image, 1, ISA_MEM_SIZE, f) != ISA_MEM_SIZE) {
        fclose(f);
        return -1;
    }
    if (fclose(f) != 0) return -1;
    return 0;
}

static int write_hex(const char *path, const uint8_t *image)
{
    FILE *f = fopen(path, "w");
    int row, col;
    if (f == NULL) return -1;
    for (row = 0; row < 16; row++) {
        fprintf(f, "%04X:", (unsigned)(row * 16));
        for (col = 0; col < 16; col++) {
            fprintf(f, " %02X", (unsigned)image[row * 16 + col]);
        }
        fputc('\n', f);
    }
    if (ferror(f) || fclose(f) != 0) return -1;
    return 0;
}

static void base_no_ext(const char *path, char *out, size_t outsz)
{
    const char *base = strrchr(path, '/');
    const char *dot;
    size_t n;
    base = base ? base + 1 : path;
    dot = strrchr(base, '.');
    if (dot != NULL && dot != base) n = (size_t)(dot - base);
    else n = strlen(base);
    if (n >= outsz) n = outsz - 1;
    memcpy(out, base, n);
    out[n] = '\0';
}

static void replace_ext(const char *path, const char *new_ext, char *out, size_t outsz)
{
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    size_t keep;
    if (dot != NULL && dot != base) keep = (size_t)(dot - path);
    else keep = strlen(path);
    if (keep + strlen(new_ext) + 1 > outsz) {
        snprintf(out, outsz, "%s", new_ext);
        return;
    }
    memcpy(out, path, keep);
    strcpy(out + keep, new_ext);
}

static void print_usage(FILE *f, const char *prog)
{
    fprintf(f,
            "Usage: %s [options] <input.asm>\n"
            "VaxCPU-8 two-pass assembler (produces a 256-byte memory image).\n\n"
            "Options:\n"
            "  -o, --output FILE   binary memory image (default: <input-base>.bin)\n"
            "      --hex FILE      hexadecimal memory image (default: derived from binary)\n"
            "      --lst FILE      listing file (default: derived from binary)\n"
            "  -h, --help          show this help\n",
            prog);
}

int main(int argc, char **argv)
{
    const char *input = NULL;
    const char *bin_arg = NULL;
    const char *hex_arg = NULL;
    const char *lst_arg = NULL;
    int hex_explicit = 0;
    int lst_explicit = 0;
    char bin_path[1024];
    char hex_path[1024];
    char lst_path[1024];
    char *source = NULL;
    size_t source_len = 0;
    Assembler a;
    FILE *lst = NULL;
    int i;
    int rc = 1;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            print_usage(stdout, argv[0]);
            return 0;
        } else if (strcmp(arg, "-o") == 0 || strcmp(arg, "--output") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: error: option '%s' requires an argument\n", argv[0], arg);
                return 1;
            }
            bin_arg = argv[++i];
        } else if (strncmp(arg, "--output=", 9) == 0) {
            bin_arg = arg + 9;
        } else if (strcmp(arg, "--hex") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: error: option '%s' requires an argument\n", argv[0], arg);
                return 1;
            }
            hex_arg = argv[++i];
            hex_explicit = 1;
        } else if (strncmp(arg, "--hex=", 6) == 0) {
            hex_arg = arg + 6;
            hex_explicit = 1;
        } else if (strcmp(arg, "--lst") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: error: option '%s' requires an argument\n", argv[0], arg);
                return 1;
            }
            lst_arg = argv[++i];
            lst_explicit = 1;
        } else if (strncmp(arg, "--lst=", 6) == 0) {
            lst_arg = arg + 6;
            lst_explicit = 1;
        } else if (arg[0] == '-' && arg[1] != '\0') {
            fprintf(stderr, "%s: error: unknown option '%s'\n", argv[0], arg);
            print_usage(stderr, argv[0]);
            return 1;
        } else {
            if (input != NULL) {
                fprintf(stderr, "%s: error: multiple input files specified\n", argv[0]);
                return 1;
            }
            input = arg;
        }
    }

    if (input == NULL) {
        fprintf(stderr, "%s: error: no input file specified\n", argv[0]);
        print_usage(stderr, argv[0]);
        return 1;
    }
    if (bin_arg == NULL) {
        char base[512];
        base_no_ext(input, base, sizeof(base));
        if (strlen(base) + 5 >= sizeof(bin_path)) {
            fprintf(stderr, "%s: error: default output path is too long\n", argv[0]);
            return 1;
        }
        snprintf(bin_path, sizeof(bin_path), "%s.bin", base);
    } else {
        if (strlen(bin_arg) >= sizeof(bin_path)) {
            fprintf(stderr, "%s: error: output path is too long\n", argv[0]);
            return 1;
        }
        snprintf(bin_path, sizeof(bin_path), "%s", bin_arg);
    }
    if (hex_explicit) {
        if (strlen(hex_arg) >= sizeof(hex_path)) {
            fprintf(stderr, "%s: error: hex output path is too long\n", argv[0]);
            return 1;
        }
        snprintf(hex_path, sizeof(hex_path), "%s", hex_arg);
    } else {
        replace_ext(bin_path, ".hex", hex_path, sizeof(hex_path));
    }
    if (lst_explicit) {
        if (strlen(lst_arg) >= sizeof(lst_path)) {
            fprintf(stderr, "%s: error: listing output path is too long\n", argv[0]);
            return 1;
        }
        snprintf(lst_path, sizeof(lst_path), "%s", lst_arg);
    } else {
        replace_ext(bin_path, ".lst", lst_path, sizeof(lst_path));
    }
    if (bin_path[0] == '\0' || hex_path[0] == '\0' || lst_path[0] == '\0') {
        fprintf(stderr, "%s: error: output path must not be empty\n", argv[0]);
        return 1;
    }

    source = read_file(input, &source_len);
    if (source == NULL) {
        fprintf(stderr, "%s: error: cannot read '%s': %s\n", argv[0], input, strerror(errno));
        return 1;
    }

    memset(&a, 0, sizeof(a));
    a.filename = input;
    a.source = source;
    a.source_len = source_len;

    if (run_pass(&a, 1) != 0) {
        fprintf(stderr, "%s: %s:%d: error: %s\n", argv[0], input, a.error_line, a.error);
        free(source);
        return 1;
    }

    lst = fopen(lst_path, "w");
    if (lst == NULL) {
        fprintf(stderr, "%s: error: cannot open listing file '%s': %s\n",
                argv[0], lst_path, strerror(errno));
        free(source);
        return 1;
    }
    a.lst = lst;
    fprintf(lst, "; VaxCPU-8 assembler listing\n");
    fprintf(lst, "; Source: %s\n", input);
    fprintf(lst, "%-4s  %-23s  %s\n", "ADDR", "BYTES", "SOURCE");
    fprintf(lst, "%-4s  %-23s  %s\n", "----", "-----------------------",
            "----------------------------------------");

    if (run_pass(&a, 2) != 0) {
        fprintf(stderr, "%s: %s:%d: error: %s\n", argv[0], input, a.error_line, a.error);
        fclose(lst);
        remove(lst_path);
        free(source);
        return 1;
    }
    listing_write_symbols(&a);
    if (ferror(lst) || fclose(lst) != 0) {
        fprintf(stderr, "%s: error: failed writing listing file '%s'\n", argv[0], lst_path);
        remove(lst_path);
        free(source);
        return 1;
    }
    a.lst = NULL;

    if (write_binary(bin_path, a.image) != 0) {
        fprintf(stderr, "%s: error: failed writing binary image '%s': %s\n",
                argv[0], bin_path, strerror(errno));
        remove(bin_path);
    } else if (write_hex(hex_path, a.image) != 0) {
        fprintf(stderr, "%s: error: failed writing hex image '%s': %s\n",
                argv[0], hex_path, strerror(errno));
        remove(hex_path);
    } else {
        rc = 0;
    }

    free(source);
    return rc;
}
