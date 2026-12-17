#include "debugger.h"
#include "cpu.h"
#include "isa.h"

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define DBG_OUTPUT_CAP 8192
#define DBG_MAX_LABELS 1024
#define DBG_SPEED_LEVELS 9
#define DBG_CMD_MAX 1024

static const int speed_delay_us[DBG_SPEED_LEVELS] = {
    0, 1000000, 500000, 250000, 100000, 50000, 20000, 5000, 1000
};
static const char *const speed_labels[DBG_SPEED_LEVELS] = {
    "MAX", "1/s", "2/s", "4/s", "10/s", "20/s", "50/s", "200/s", "1000/s"
};

typedef struct {
    char name[64];
    uint8_t addr;
} DbgLabel;

typedef struct Debugger {
    CPU cpu;
    const char *image_path;
    uint8_t image[ISA_MEM_SIZE];
    size_t image_len;
    uint16_t origin;
    uint64_t initial_max_cycles;

    char output[DBG_OUTPUT_CAP];
    size_t output_len;
    int output_truncated;

    int breakpoints[ISA_MEM_SIZE];
    DbgLabel labels[DBG_MAX_LABELS];
    int nlabels;

    int speed;
    int run_unit;
    int interactive;
    int use_color;
    int quit;
    int show_help;

    char message[256];
    int message_is_error;

    struct termios orig_termios;
    int term_raw;
} Debugger;

static volatile sig_atomic_t g_interrupted = 0;

static void handle_signal(int sig)
{
    (void)sig;
    g_interrupted = 1;
}

static int dbg_ci_equal(const char *a, const char *b)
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

static char *dbg_trim(char *s)
{
    size_t n;
    while (*s && isspace((unsigned char)*s)) s++;
    n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static void set_message(Debugger *d, int is_error, const char *fmt, ...)
{
    va_list ap;
    d->message_is_error = is_error;
    va_start(ap, fmt);
    vsnprintf(d->message, sizeof(d->message), fmt, ap);
    va_end(ap);
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static void dbg_output_cb(void *ctx, char ch)
{
    Debugger *d = (Debugger *)ctx;
    if (d->output_len + 1 < sizeof(d->output)) {
        d->output[d->output_len++] = ch;
        d->output[d->output_len] = '\0';
    } else {
        d->output_truncated = 1;
    }
}

static DbgLabel *find_label(Debugger *d, const char *name)
{
    int i;
    for (i = 0; i < d->nlabels; i++) {
        if (dbg_ci_equal(d->labels[i].name, name)) return &d->labels[i];
    }
    return NULL;
}

static const char *label_for_addr(Debugger *d, int addr)
{
    int i;
    for (i = 0; i < d->nlabels; i++) {
        if ((int)d->labels[i].addr == addr) return d->labels[i].name;
    }
    return NULL;
}

static void replace_extension(const char *path, const char *ext, char *out, size_t outsz)
{
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    size_t keep = (dot != NULL && dot != base) ? (size_t)(dot - path) : strlen(path);
    if (keep + strlen(ext) + 1 > outsz) {
        snprintf(out, outsz, "%s", ext);
        return;
    }
    memcpy(out, path, keep);
    strcpy(out + keep, ext);
}

static int parse_u8_literal(const char *tok, int *out)
{
    const char *p = tok;
    unsigned long v = 0;
    if (*p == '\0') return -1;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        if (*p == '\0') return -1;
        for (; *p; p++) {
            int dv;
            if (*p >= '0' && *p <= '9') dv = *p - '0';
            else if (*p >= 'a' && *p <= 'f') dv = *p - 'a' + 10;
            else if (*p >= 'A' && *p <= 'F') dv = *p - 'A' + 10;
            else return -1;
            if (v <= 0xFFFFul) v = v * 16ul + (unsigned long)dv;
        }
    } else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) {
        p += 2;
        if (*p == '\0') return -1;
        for (; *p; p++) {
            if (*p != '0' && *p != '1') return -1;
            if (v <= 0xFFFFul) v = v * 2ul + (unsigned long)(*p - '0');
        }
    } else {
        if (!isdigit((unsigned char)*p)) return -1;
        for (; *p; p++) {
            if (!isdigit((unsigned char)*p)) return -1;
            if (v <= 0xFFFFul) v = v * 10ul + (unsigned long)(*p - '0');
        }
    }
    if (v > 255ul) return -1;
    *out = (int)v;
    return 0;
}

static int resolve_address(Debugger *d, const char *arg, int *out)
{
    char token[128];
    char *t;
    DbgLabel *lab;
    if (strlen(arg) >= sizeof(token)) {
        set_message(d, 1, "Address/label is too long");
        return -1;
    }
    strcpy(token, arg);
    t = dbg_trim(token);
    if (*t == '\0') {
        set_message(d, 1, "Missing address or label");
        return -1;
    }
    if (isdigit((unsigned char)*t)) {
        if (parse_u8_literal(t, out) != 0) {
            set_message(d, 1, "Invalid address '%s' (use 0..255, 0xNN, or 0bNNNNNNNN)", t);
            return -1;
        }
        return 0;
    }
    lab = find_label(d, t);
    if (lab == NULL) {
        if (d->nlabels == 0) {
            set_message(d, 1, "Unknown label or address '%s' (no listing symbols loaded)", t);
        } else {
            set_message(d, 1, "Unknown label or address '%s'", t);
        }
        return -1;
    }
    *out = (int)lab->addr;
    return 0;
}

static int load_listing(Debugger *d, const char *path, int explicit_path)
{
    FILE *f;
    char line[1024];
    int in_symbols = 0;

    f = fopen(path, "r");
    if (f == NULL) {
        if (explicit_path) {
            fprintf(stderr, "vaxcpu8: error: cannot open listing '%s': %s\n",
                    path, strerror(errno));
            return -1;
        }
        return 0;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char *p = dbg_trim(line);
        if (!in_symbols) {
            if (strncmp(p, "Symbols:", 8) == 0) in_symbols = 1;
            continue;
        }
        if (*p == '\0') continue;
        {
            char name[64];
            unsigned int value = 0;
            if (sscanf(p, "%63[A-Za-z0-9_] = 0x%x", name, &value) == 2) {
                if (value <= 255u && d->nlabels < DBG_MAX_LABELS && find_label(d, name) == NULL) {
                    snprintf(d->labels[d->nlabels].name, sizeof(d->labels[d->nlabels].name),
                             "%s", name);
                    d->labels[d->nlabels].addr = (uint8_t)value;
                    d->nlabels++;
                }
            }
        }
    }
    fclose(f);
    return 0;
}

static void dbg_do_reset(Debugger *d)
{
    d->output_len = 0;
    d->output[0] = '\0';
    d->output_truncated = 0;
    (void)cpu_load(&d->cpu, d->image, d->image_len, d->origin);
    d->cpu.output = dbg_output_cb;
    d->cpu.output_ctx = d;
}

static void cmd_reset(Debugger *d)
{
    dbg_do_reset(d);
    set_message(d, 0, "Reset: image reloaded (%zu bytes at 0x%04X), PC=0x%04X SP=0x00FF",
                d->image_len, (unsigned)d->origin, (unsigned)d->cpu.PC);
}

static void cmd_add_breakpoint(Debugger *d, const char *arg)
{
    int addr = 0;
    const char *lab;
    if (resolve_address(d, arg, &addr) != 0) return;
    if (d->breakpoints[addr]) {
        set_message(d, 0, "Breakpoint already set at 0x%04X", (unsigned)addr);
        return;
    }
    d->breakpoints[addr] = 1;
    lab = label_for_addr(d, addr);
    if (lab != NULL) set_message(d, 0, "Breakpoint set at 0x%04X (%s)", (unsigned)addr, lab);
    else set_message(d, 0, "Breakpoint set at 0x%04X", (unsigned)addr);
}

static void cmd_remove_breakpoint(Debugger *d, const char *arg)
{
    int addr = 0;
    if (resolve_address(d, arg, &addr) != 0) return;
    if (!d->breakpoints[addr]) {
        set_message(d, 1, "No breakpoint set at 0x%04X", (unsigned)addr);
        return;
    }
    d->breakpoints[addr] = 0;
    set_message(d, 0, "Breakpoint removed at 0x%04X", (unsigned)addr);
}

static void cmd_speed_delta(Debugger *d, int dir)
{
    int ns = d->speed;
    if (dir > 0) {
        if (d->speed == 0) {
            set_message(d, 0, "Speed already at MAX (fastest)");
            return;
        }
        ns = (d->speed >= DBG_SPEED_LEVELS - 1) ? 0 : d->speed + 1;
    } else {
        if (d->speed == 1) {
            set_message(d, 0, "Speed already at 1/s (slowest)");
            return;
        }
        ns = (d->speed == 0) ? DBG_SPEED_LEVELS - 1 : d->speed - 1;
    }
    d->speed = ns;
    set_message(d, 0, "Speed: %s (level %d/%d)", speed_labels[d->speed], d->speed,
                DBG_SPEED_LEVELS - 1);
}

static void cmd_set_speed(Debugger *d, const char *arg)
{
    char token[64];
    char *end = NULL;
    long v;
    if (arg == NULL || *arg == '\0') {
        set_message(d, 1, "Usage: speed N (0=max, 1=1/s, 4=10/s, 8=1000/s)");
        return;
    }
    snprintf(token, sizeof(token), "%s", arg);
    errno = 0;
    v = strtol(dbg_trim(token), &end, 10);
    if (errno != 0 || end == token || *end != '\0' || v < 0 || v >= DBG_SPEED_LEVELS) {
        set_message(d, 1, "Invalid speed level '%s' (expected 0..%d; 0=max, 1=1/s slowest, %d=1000/s)",
                    arg, DBG_SPEED_LEVELS - 1, DBG_SPEED_LEVELS - 1);
        return;
    }
    d->speed = (int)v;
    set_message(d, 0, "Speed: %s (level %d/%d)", speed_labels[d->speed], d->speed,
                DBG_SPEED_LEVELS - 1);
}

static void cmd_set_limit(Debugger *d, const char *arg)
{
    char token[64];
    char *end = NULL;
    unsigned long long v;
    if (arg == NULL || *arg == '\0') {
        set_message(d, 1, "Usage: limit N (unsigned cycles, 0 = unlimited)");
        return;
    }
    snprintf(token, sizeof(token), "%s", arg);
    errno = 0;
    v = strtoull(dbg_trim(token), &end, 0);
    if (errno != 0 || end == token || *end != '\0') {
        set_message(d, 1, "Invalid cycle limit '%s'", arg);
        return;
    }
    cpu_set_max_cycles(&d->cpu, (uint64_t)v);
    if (v == 0) set_message(d, 0, "Cycle limit disabled (unlimited)");
    else set_message(d, 0, "Cycle limit set to %llu cycles", v);
}

static void cmd_toggle_unit(Debugger *d)
{
    d->run_unit = d->run_unit ? 0 : 1;
    set_message(d, 0, "Continuous run unit: %s",
                d->run_unit ? "micro-cycle" : "instruction");
}

static void cmd_set_unit(Debugger *d, const char *arg)
{
    if (arg == NULL || *arg == '\0') {
        cmd_toggle_unit(d);
    } else if (dbg_ci_equal(arg, "instr") || dbg_ci_equal(arg, "instruction")) {
        d->run_unit = 0;
        set_message(d, 0, "Continuous run unit: instruction");
    } else if (dbg_ci_equal(arg, "micro") || dbg_ci_equal(arg, "micro-cycle") ||
               dbg_ci_equal(arg, "cycle")) {
        d->run_unit = 1;
        set_message(d, 0, "Continuous run unit: micro-cycle");
    } else {
        set_message(d, 1, "Usage: unit [instr|micro]");
    }
}

static void cmd_step_instruction(Debugger *d)
{
    uint64_t before;
    uint16_t at;
    int ran;
    if (d->cpu.halted || d->cpu.faulted) {
        set_message(d, 1, "CPU is stopped; press z (reset) before stepping");
        return;
    }
    before = d->cpu.cycles;
    at = d->cpu.PC;
    ran = cpu_step_instruction(&d->cpu);
    if (!ran) {
        if (d->cpu.faulted) set_message(d, 1, "Fault: %s", d->cpu.error);
        else set_message(d, 1, "Instruction was not executed");
        return;
    }
    if (d->cpu.faulted) {
        set_message(d, 1, "Fault at 0x%04X after %llu cycles: %s", (unsigned)at,
                    (unsigned long long)(d->cpu.cycles - before), d->cpu.error);
    } else if (d->cpu.halted) {
        set_message(d, 0, "Stepped 0x%04X (%llu cycles); CPU halted",
                    (unsigned)at, (unsigned long long)(d->cpu.cycles - before));
    } else {
        set_message(d, 0, "Stepped 0x%04X (%llu cycles); next PC=0x%04X",
                    (unsigned)at, (unsigned long long)(d->cpu.cycles - before),
                    (unsigned)d->cpu.PC);
    }
}

static void cmd_step_micro(Debugger *d)
{
    uint64_t before;
    int ran;
    if (d->cpu.halted || d->cpu.faulted) {
        set_message(d, 1, "CPU is stopped; press z (reset) before stepping");
        return;
    }
    before = d->cpu.cycles;
    ran = cpu_step_micro(&d->cpu);
    if (!ran) {
        if (d->cpu.faulted) set_message(d, 1, "Fault: %s", d->cpu.error);
        else set_message(d, 1, "No micro-cycle executed");
        return;
    }
    if (d->cpu.faulted) {
        set_message(d, 1, "Fault after micro-step %llu: %s",
                    (unsigned long long)(d->cpu.cycles - before), d->cpu.error);
    } else {
        set_message(d, 0, "Micro-step %s (cycle %llu%s): %.90s",
                    cpu_phase_name(d->cpu.phase),
                    (unsigned long long)d->cpu.cycles,
                    d->cpu.instr_active ? "" : ", instruction complete",
                    d->cpu.uop_text);
    }
}

#define COL_RESET  "\x1b[0m"
#define COL_CYAN   "\x1b[1;36m"
#define COL_GREEN  "\x1b[1;32m"
#define COL_RED    "\x1b[1;31m"
#define COL_YELLOW "\x1b[1;33m"
#define COL_DIM    "\x1b[2m"
#define COL_MAGENTA "\x1b[1;35m"

static int use_c(Debugger *d, const char *code, FILE *out)
{
    if (code != NULL && d->use_color && out == stdout) {
        fputs(code, out);
        return 1;
    }
    return 0;
}

static void cprintf(Debugger *d, FILE *out, const char *color, const char *fmt, ...)
{
    va_list ap;
    int colored = use_c(d, color, out);
    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);
    if (colored) fputs(COL_RESET, out);
    fputc('\n', out);
}

static void format_instruction(const CPU *cpu, uint16_t addr, char *bytes, size_t bytessz,
                               char *dis, size_t dissz)
{
    int len = 0;
    bytes[0] = '\0';
    if (addr > 0xFF) {
        snprintf(dis, dissz, "<PC out of range>");
        return;
    }
    (void)isa_disassemble(cpu->ram, addr, dis, dissz, &len);
    if (len <= 0) len = 1;
    if (len == 1) {
        snprintf(bytes, bytessz, "%02X", (unsigned)cpu->ram[addr]);
    } else {
        snprintf(bytes, bytessz, "%02X %02X", (unsigned)cpu->ram[addr],
                 (unsigned)cpu->ram[(addr + 1) & 0xFF]);
    }
}

static void format_stack_line(const CPU *cpu, char *buf, size_t bufsz)
{
    int depth = cpu_stack_depth(cpu);
    size_t used;
    int i;
    if (depth == 0) {
        snprintf(buf, bufsz, "Stack: empty (SP=0x%02X, capacity %d)", (unsigned)cpu->SP,
                 CPU_STACK_CAPACITY);
        return;
    }
    used = (size_t)snprintf(buf, bufsz, "Stack: depth=%d/%d, SP=0x%02X, TOS:",
                            depth, CPU_STACK_CAPACITY, (unsigned)cpu->SP);
    for (i = 0; i < 3 && i < depth && used < bufsz; i++) {
        uint8_t a = 0, v = 0;
        if (cpu_stack_peek(cpu, i, &a, &v) != 0) break;
        {
            int n = snprintf(buf + used, bufsz - used, " 0x%02X @0x%02X",
                             (unsigned)v, (unsigned)a);
            if (n < 0 || (size_t)n >= bufsz - used) break;
            used += (size_t)n;
        }
    }
    if (depth > 3 && used < bufsz) {
        snprintf(buf + used, bufsz - used, " +%d more", depth - 3);
    }
}

static void format_breakpoints(Debugger *d, char *buf, size_t bufsz)
{
    size_t used = 0;
    int i, count = 0;
    buf[0] = '\0';
    for (i = 0; i < ISA_MEM_SIZE; i++) {
        if (d->breakpoints[i]) {
            const char *lab = label_for_addr(d, i);
            int n;
            count++;
            if (count > 6) {
                snprintf(buf + used, bufsz - used, " ...");
                break;
            }
            if (lab != NULL) {
                n = snprintf(buf + used, bufsz - used, "%s0x%04X (%s)",
                             count == 1 ? "" : ", ", (unsigned)i, lab);
            } else {
                n = snprintf(buf + used, bufsz - used, "%s0x%04X",
                             count == 1 ? "" : ", ", (unsigned)i);
            }
            if (n < 0 || (size_t)n >= bufsz - used) break;
            used += (size_t)n;
        }
    }
    if (count == 0) snprintf(buf, bufsz, "(none)");
}

static void hexdump_around(Debugger *d, FILE *out, int center, int highlight)
{
    const CPU *c = &d->cpu;
    int ctr = center & 0xFF;
    int start = (ctr & ~0x0F) - 0x10;
    int row, col;
    if (start < 0) start = 0;
    if (start > ISA_MEM_SIZE - 48) start = ISA_MEM_SIZE - 48;
    for (row = 0; row < 3; row++) {
        int base = start + row * 16;
        fprintf(out, "  %04X: ", (unsigned)base);
        for (col = 0; col < 16; col++) {
            int a = base + col;
            if (a == highlight) {
                int colored = use_c(d, COL_YELLOW, out);
                if (colored) fputs("\x1b[7m", out);
                fprintf(out, "%02X", (unsigned)c->ram[a]);
                if (colored) fputs(COL_RESET, out);
            } else {
                fprintf(out, "%02X", (unsigned)c->ram[a]);
            }
            if (col != 15) fputc(' ', out);
        }
        fputs("  |", out);
        for (col = 0; col < 16; col++) {
            unsigned char ch = c->ram[base + col];
            fputc((ch >= 32 && ch < 127) ? (int)ch : '.', out);
        }
        fputs("|\n", out);
    }
}

static void render_output(Debugger *d, FILE *out, int max_lines)
{
    char clean[DBG_OUTPUT_CAP];
    const char *starts[DBG_OUTPUT_CAP / 2 + 4];
    int nlines = 0;
    size_t i;
    int first_line;

    for (i = 0; i < d->output_len && i + 1 < sizeof(clean); i++) {
        unsigned char ch = (unsigned char)d->output[i];
        if (ch == '\n') clean[i] = '\n';
        else if (ch == '\r') clean[i] = '\n';
        else if (ch == '\t') clean[i] = ' ';
        else if (ch >= 32 && ch < 127) clean[i] = (char)ch;
        else clean[i] = '.';
    }
    clean[i] = '\0';

    if (i == 0) {
        fprintf(out, "  (no output yet)\n");
        return;
    }

    starts[nlines++] = clean;
    for (i = 0; clean[i] != '\0' && nlines < (int)(sizeof(starts) / sizeof(starts[0])); i++) {
        if (clean[i] == '\n') {
            clean[i] = '\0';
            if (clean[i + 1] != '\0') starts[nlines++] = clean + i + 1;
        }
    }
    first_line = nlines > max_lines ? nlines - max_lines : 0;
    for (i = (size_t)first_line; i < (size_t)nlines; i++) {
        const char *ln = starts[i];
        size_t len = strlen(ln);
        if (len > 74) {
            fprintf(out, "  | %.71s...\n", ln);
        } else {
            fprintf(out, "  | %s\n", ln);
        }
    }
}

static void render_snapshot(Debugger *d, FILE *out, int interactive)
{
    CPU *c = &d->cpu;
    char flags[40];
    char signals[256];
    char stackline[200];
    char bplist[256];
    char bytes[16];
    char dis[96];
    const char *status;
    const char *status_color;
    int dis_pc;
    int pc_highlight;

    if (interactive) {
        fputs("\x1b[H\x1b[2J", out);
    }

    cpu_format_flags(c->FLAGS, flags, sizeof(flags));
    cpu_format_signals(c->control, signals, sizeof(signals));
    format_stack_line(c, stackline, sizeof(stackline));
    format_breakpoints(d, bplist, sizeof(bplist));

    if (c->faulted) { status = "FAULT"; status_color = COL_RED; }
    else if (c->halted) { status = "HALTED"; status_color = COL_GREEN; }
    else { status = "PAUSED"; status_color = COL_CYAN; }

    cprintf(d, out, status_color,
            "VaxCPU-8 Debugger | %.24s | %s | speed %s | run:%s",
            base_name(d->image_path), status, speed_labels[d->speed],
            d->run_unit ? "micro" : "instr");

    if (c->max_cycles == 0) {
        cprintf(d, out, COL_DIM,
                "Cycles: %llu  Instructions: %llu  Max cycles: unlimited",
                (unsigned long long)c->cycles, (unsigned long long)c->instructions);
    } else {
        cprintf(d, out, COL_DIM,
                "Cycles: %llu  Instructions: %llu  Max cycles: %llu",
                (unsigned long long)c->cycles, (unsigned long long)c->instructions,
                (unsigned long long)c->max_cycles);
    }

    if (!interactive) {
        cprintf(d, out, COL_CYAN, "\nRegisters:");
        cprintf(d, out, NULL, "  A=0x%02X (%u)  B=0x%02X (%u)  PC=0x%04X  SP=0x%02X  IR=0x%02X",
                (unsigned)c->A, (unsigned)c->A, (unsigned)c->B, (unsigned)c->B,
                (unsigned)c->PC, (unsigned)c->SP, (unsigned)c->IR);
        cprintf(d, out, NULL, "  FLAGS: %s (0x%X)", flags, (unsigned)c->FLAGS);
        cprintf(d, out, NULL, "  MAR=0x%02X  MDR=0x%02X  BUS=0x%02X  Phase=%s  Step=%d/%d",
                (unsigned)c->MAR, (unsigned)c->MDR, (unsigned)c->bus,
                cpu_phase_name(c->phase), c->step_no,
                c->step_total > 0 ? c->step_total : 0);
        cprintf(d, out, NULL, "  Signals: %s", signals);
        cprintf(d, out, NULL, "  Micro-op: %s", c->uop_text);
        cprintf(d, out, COL_CYAN, "\nCurrent instruction:");
    } else {
        cprintf(d, out, NULL,
                "A=0x%02X B=0x%02X PC=0x%04X SP=0x%02X IR=0x%02X | %s",
                (unsigned)c->A, (unsigned)c->B, (unsigned)c->PC, (unsigned)c->SP,
                (unsigned)c->IR, flags);
        cprintf(d, out, NULL, "MAR=0x%02X MDR=0x%02X BUS=0x%02X Phase=%s Step=%d/%d",
                (unsigned)c->MAR, (unsigned)c->MDR, (unsigned)c->bus,
                cpu_phase_name(c->phase), c->step_no, c->step_total);
        cprintf(d, out, COL_DIM, "Signals: %s", signals);
        cprintf(d, out, COL_DIM, "Micro-op: %.96s", c->uop_text);
    }

    if (c->faulted) {
        format_instruction(c, c->instr_pc, bytes, sizeof(bytes), dis, sizeof(dis));
        if (!interactive) {
            cprintf(d, out, COL_RED, "  FAULT @ 0x%04X: %s", (unsigned)c->instr_pc, c->error);
            cprintf(d, out, NULL, "  Instruction: %s  %s", bytes, dis);
        } else {
            cprintf(d, out, COL_RED, "FAULT @ 0x%04X: %s", (unsigned)c->instr_pc, c->error);
            cprintf(d, out, NULL, "  Last instruction: %s  %s", bytes, dis);
        }
        dis_pc = c->instr_pc;
    } else if (c->halted) {
        format_instruction(c, c->instr_pc, bytes, sizeof(bytes), dis, sizeof(dis));
        if (!interactive) {
            cprintf(d, out, COL_GREEN, "  HALTED after 0x%04X: %s  %s",
                    (unsigned)c->instr_pc, bytes, dis);
        } else {
            cprintf(d, out, COL_GREEN, "HALTED @ 0x%04X: %s  %s (PC=0x%04X)",
                    (unsigned)c->instr_pc, bytes, dis, (unsigned)c->PC);
        }
        dis_pc = c->instr_pc;
    } else if (c->instr_active) {
        format_instruction(c, c->instr_pc, bytes, sizeof(bytes), dis, sizeof(dis));
        if (!interactive) {
            cprintf(d, out, COL_YELLOW, "  Active @ 0x%04X: %s  %s  [step %d/%d, %s]",
                    (unsigned)c->instr_pc, bytes, dis, c->step_no, c->step_total,
                    cpu_phase_name(c->phase));
        } else {
            cprintf(d, out, COL_YELLOW, "Active @ 0x%04X: %s  %s [%d/%d %s]",
                    (unsigned)c->instr_pc, bytes, dis, c->step_no, c->step_total,
                    cpu_phase_name(c->phase));
        }
        dis_pc = c->instr_pc;
    } else {
        format_instruction(c, c->PC, bytes, sizeof(bytes), dis, sizeof(dis));
        if (!interactive) {
            cprintf(d, out, COL_YELLOW, "  Next @ 0x%04X: %s  %s",
                    (unsigned)c->PC, bytes, dis);
        } else {
            cprintf(d, out, COL_YELLOW, "Current @ 0x%04X: %s  %s",
                    (unsigned)c->PC, bytes, dis);
        }
        dis_pc = c->PC;
    }

    if (!interactive) cprintf(d, out, COL_CYAN, "\nStack:");

    if (!interactive) {
        cprintf(d, out, NULL, "  %s", stackline);
    } else {
        cprintf(d, out, NULL, "%.80s", stackline);
    }

    if (!interactive) cprintf(d, out, COL_CYAN, "\nRAM around PC (0x%04X):", (unsigned)c->PC);
    else cprintf(d, out, COL_CYAN, "RAM around PC (0x%04X):", (unsigned)c->PC);
    pc_highlight = (c->PC <= 0xFF) ? (int)c->PC : -1;
    hexdump_around(d, out, c->PC <= 0xFF ? (int)c->PC : 0xFF, pc_highlight);

    if (!interactive) cprintf(d, out, COL_CYAN, "\nRAM around SP (0x%02X):", (unsigned)c->SP);
    else cprintf(d, out, COL_CYAN, "RAM around SP (0x%02X):", (unsigned)c->SP);
    hexdump_around(d, out, (int)c->SP, (int)c->SP);

    if (!interactive) {
        cprintf(d, out, COL_CYAN, "\nBreakpoints:");
        cprintf(d, out, NULL, "  %s", bplist);
        cprintf(d, out, COL_CYAN, "\nOutput (%zu bytes%s):", d->output_len,
                d->output_truncated ? ", truncated" : "");
        render_output(d, out, 12);
        if (d->message[0] != '\0') {
            cprintf(d, out, d->message_is_error ? COL_RED : COL_GREEN, "\nMessage: %s", d->message);
        }
    } else {
        cprintf(d, out, COL_CYAN, "Breakpoints: %s", bplist);
        cprintf(d, out, COL_CYAN, "Output (%zu bytes%s):", d->output_len,
                d->output_truncated ? ", truncated" : "");
        render_output(d, out, 2);
        cprintf(d, out, d->message_is_error ? COL_RED : COL_GREEN, "Msg: %.96s", d->message);
        cprintf(d, out, COL_DIM,
                "s=step m=micro r=run b=brk u=unbrk z=reset +/-=spd g=unit h=help q=quit");
    }
    (void)dis_pc;
    fflush(out);
}

static void print_help(FILE *out)
{
    fprintf(out,
            "VaxCPU-8 Debugger commands\n"
            "  s, step, n            Step one whole instruction\n"
            "  m, micro, t           Step one micro-cycle (FETCH/DECODE/OPERAND/EXECUTE)\n"
            "  r, run, c             Run until breakpoint, HLT, fault, or cycle limit\n"
            "  b, break ADDR|LABEL   Add a breakpoint (number, label, or 0xNN)\n"
            "  u, unbreak ADDR|LABEL Remove a breakpoint\n"
            "  z, reset              Reset CPU and reload the image (keeps breakpoints)\n"
            "  + / -                 Speed up / slow down continuous runs\n"
            "  speed N               Set speed level 0..8 (0=MAX, 4=10/s, 8=1000/s)\n"
            "  g, unit [instr|micro] Toggle/select the continuous run unit\n"
            "  limit N               Set maximum cycles before a fault (0=unlimited)\n"
            "  h, help, ?            Show this help\n"
            "  q, quit               Quit the debugger\n"
            "\n"
            "Interactive TUI single keys mirror the short commands. While a run is in\n"
            "progress, press p or space to pause, +/- to change speed live, q to quit.\n"
            "Breakpoints are checked between instructions. Labels are loaded from the\n"
            "listing file passed with --listing (or a sibling .lst file).\n"
            "The program's output is captured in the Output panel instead of being\n"
            "written directly to the terminal.\n");
}

static int poll_key_nonblocking(Debugger *d, int timeout_ms)
{
    fd_set rfds;
    struct timeval tv;
    int r;
    unsigned char ch;
    ssize_t n;

    if (!d->interactive) return 0;
    FD_ZERO(&rfds);
    FD_SET(STDIN_FILENO, &rfds);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    r = select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv);
    if (r < 0) {
        if (errno == EINTR) return 0;
        return 0;
    }
    if (r == 0 || !FD_ISSET(STDIN_FILENO, &rfds)) return 0;
    n = read(STDIN_FILENO, &ch, 1);
    if (n == 0) return 'q';
    if (n < 0) return 0;
    return (int)ch;
}

static uint64_t monotonic_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000);
}

static int sleep_with_keys(Debugger *d, int delay_us)
{
    uint64_t end = monotonic_us() + (uint64_t)delay_us;
    for (;;) {
        uint64_t now = monotonic_us();
        uint64_t remain;
        int wait_ms;
        int key;
        if (g_interrupted) return 'q';
        if (now >= end) return 0;
        remain = end - now;
        wait_ms = (int)(remain / 1000);
        if (wait_ms > 50) wait_ms = 50;
        if (wait_ms < 1) wait_ms = 1;
        key = poll_key_nonblocking(d, wait_ms);
        if (key == 0) continue;
        if (key == 'p' || key == ' ' || key == 'q' || key == '+' || key == '=' || key == '-') {
            return key;
        }
    }
}

static void batch_run(Debugger *d)
{
    uint64_t start_cycles = d->cpu.cycles;
    int hit = -1;
    if (d->cpu.halted || d->cpu.faulted) {
        set_message(d, 1, "CPU is stopped; reset (z) before running");
        return;
    }
    for (;;) {
        int ran;
        if (d->run_unit == 0) ran = cpu_step_instruction(&d->cpu);
        else ran = cpu_step_micro(&d->cpu);
        if (!ran) break;
        if (d->cpu.halted || d->cpu.faulted) break;
        if (!d->cpu.instr_active && d->cpu.PC <= 0xFF && d->breakpoints[d->cpu.PC]) {
            hit = (int)d->cpu.PC;
            break;
        }
    }
    if (d->cpu.faulted) {
        set_message(d, 1, "Runtime error after %llu cycles: %s",
                    (unsigned long long)(d->cpu.cycles - start_cycles), d->cpu.error);
    } else if (d->cpu.halted) {
        set_message(d, 0, "Halted at PC=0x%04X after %llu cycles (+%llu)",
                    (unsigned)d->cpu.PC, (unsigned long long)d->cpu.cycles,
                    (unsigned long long)(d->cpu.cycles - start_cycles));
    } else if (hit >= 0) {
        const char *lab = label_for_addr(d, hit);
        if (lab != NULL) {
            set_message(d, 0, "Breakpoint hit at 0x%04X (%s) after %llu cycles",
                        (unsigned)hit, lab, (unsigned long long)(d->cpu.cycles - start_cycles));
        } else {
            set_message(d, 0, "Breakpoint hit at 0x%04X after %llu cycles",
                        (unsigned)hit, (unsigned long long)(d->cpu.cycles - start_cycles));
        }
    } else {
        set_message(d, 1, "Execution stopped unexpectedly");
    }
}

static int interactive_run(Debugger *d)
{
    uint64_t start_cycles = d->cpu.cycles;
    int stop_reason = 0;
    int hit = -1;
    int steps_since_draw = 0;

    if (d->cpu.halted || d->cpu.faulted) {
        set_message(d, 1, "CPU is stopped; press z to reset");
        return 0;
    }

    while (!d->cpu.halted && !d->cpu.faulted && !g_interrupted && !d->quit) {
        int ran;
        int delay;
        if (d->run_unit == 0) ran = cpu_step_instruction(&d->cpu);
        else ran = cpu_step_micro(&d->cpu);
        if (!ran) break;
        if (d->cpu.faulted) { stop_reason = 3; break; }
        if (d->cpu.halted) { stop_reason = 2; break; }
        if (!d->cpu.instr_active && d->cpu.PC <= 0xFF && d->breakpoints[d->cpu.PC]) {
            hit = (int)d->cpu.PC;
            stop_reason = 1;
            break;
        }

        delay = speed_delay_us[d->speed];
        if (delay == 0) {
            int key;
            steps_since_draw++;
            if ((steps_since_draw & 0x3FF) != 0) continue;
            render_snapshot(d, stdout, 1);
            key = poll_key_nonblocking(d, 0);
            if (key == 'q') { d->quit = 1; return 0; }
            if (key == 'p' || key == ' ') { stop_reason = 0; break; }
            if (key == '+' || key == '=') cmd_speed_delta(d, +1);
            if (key == '-') cmd_speed_delta(d, -1);
        } else {
            int key;
            steps_since_draw = 0;
            render_snapshot(d, stdout, 1);
            key = sleep_with_keys(d, delay);
            if (key == 'q') { d->quit = 1; return 0; }
            if (key == 'p' || key == ' ') { stop_reason = 0; break; }
            if (key == '+' || key == '=') cmd_speed_delta(d, +1);
            if (key == '-') cmd_speed_delta(d, -1);
        }
    }
    if (g_interrupted) return 0;
    if (d->cpu.halted) stop_reason = 2;
    if (d->cpu.faulted) stop_reason = 3;

    if (stop_reason == 1) {
        const char *lab = label_for_addr(d, hit);
        if (lab != NULL) {
            set_message(d, 0, "Breakpoint hit at 0x%04X (%s) (+%llu cycles)",
                        (unsigned)hit, lab, (unsigned long long)(d->cpu.cycles - start_cycles));
        } else {
            set_message(d, 0, "Breakpoint hit at 0x%04X (+%llu cycles)",
                        (unsigned)hit, (unsigned long long)(d->cpu.cycles - start_cycles));
        }
    } else if (stop_reason == 2) {
        set_message(d, 0, "Halted at PC=0x%04X after %llu cycles (+%llu)",
                    (unsigned)d->cpu.PC, (unsigned long long)d->cpu.cycles,
                    (unsigned long long)(d->cpu.cycles - start_cycles));
    } else if (stop_reason == 3) {
        set_message(d, 1, "Runtime error after %llu cycles: %s",
                    (unsigned long long)(d->cpu.cycles - start_cycles), d->cpu.error);
    } else {
        set_message(d, 0, "Paused at PC=0x%04X (+%llu cycles)",
                    (unsigned)d->cpu.PC,
                    (unsigned long long)(d->cpu.cycles - start_cycles));
    }
    return 0;
}

static void term_leave(Debugger *d)
{
    if (d->term_raw) {
        tcsetattr(STDIN_FILENO, TCSANOW, &d->orig_termios);
        fputs("\x1b[?25h\x1b[?1049l", stdout);
        fflush(stdout);
        d->term_raw = 0;
    }
}

static int term_enter(Debugger *d)
{
    struct termios raw;
    if (tcgetattr(STDIN_FILENO, &d->orig_termios) != 0) return -1;
    raw = d->orig_termios;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) return -1;
    fputs("\x1b[?1049h\x1b[?25l", stdout);
    fflush(stdout);
    d->term_raw = 1;
    return 0;
}

static int tui_read_key(void)
{
    unsigned char ch;
    ssize_t n;
    for (;;) {
        if (g_interrupted) return -2;
        n = read(STDIN_FILENO, &ch, 1);
        if (n == 1) return (int)ch;
        if (n == 0) return -1;
        if (errno == EINTR) {
            if (g_interrupted) return -2;
            continue;
        }
        return -1;
    }
}

static int tui_read_line(char *buf, size_t bufsz)
{
    size_t len = 0;
    for (;;) {
        int ch = tui_read_key();
        if (ch == -2) return -1;
        if (ch < 0) return -1;
        if (ch == '\r' || ch == '\n') {
            fputs("\r\n", stdout);
            fflush(stdout);
            buf[len] = '\0';
            return (int)len;
        }
        if (ch == 27) {
            fputs("^C\r\n", stdout);
            fflush(stdout);
            return -1;
        }
        if (ch == 127 || ch == 8) {
            if (len > 0) {
                len--;
                fputs("\b \b", stdout);
                fflush(stdout);
            }
            continue;
        }
        if (ch >= 32 && ch < 127 && len + 1 < bufsz) {
            buf[len++] = (char)ch;
            fputc(ch, stdout);
            fflush(stdout);
        }
    }
}

static void tui_prompt(Debugger *d, const char *prompt, int is_break)
{
    char buf[256];
    int n;
    fputs(COL_RESET, stdout);
    fputs(prompt, stdout);
    fflush(stdout);
    n = tui_read_line(buf, sizeof(buf));
    if (n < 0) {
        set_message(d, 0, "Cancelled");
        return;
    }
    if (is_break) cmd_add_breakpoint(d, buf);
    else cmd_remove_breakpoint(d, buf);
}

static void draw_help_tui(Debugger *d)
{
    FILE *out = stdout;
    fputs("\x1b[H\x1b[2J", out);
    cprintf(d, out, COL_CYAN, "VaxCPU-8 Debugger Help");
    print_help(out);
    cprintf(d, out, COL_YELLOW, "\nPress any key to return to the debugger...");
    fflush(out);
}

static void handle_tui_key(Debugger *d, int ch)
{
    switch (ch) {
    case 's':
    case 'n':
    case ' ':
    case '\r':
    case '\n':
        cmd_step_instruction(d);
        break;
    case 'm':
    case 't':
        cmd_step_micro(d);
        break;
    case 'r':
    case 'c':
        if (d->cpu.halted || d->cpu.faulted) {
            set_message(d, 1, "CPU is stopped; press z to reset");
        } else {
            interactive_run(d);
        }
        break;
    case 'z':
    case 'x':
        cmd_reset(d);
        break;
    case 'b':
        tui_prompt(d, "Breakpoint address or label: ", 1);
        break;
    case 'u':
        tui_prompt(d, "Remove breakpoint address or label: ", 0);
        break;
    case '+':
    case '=':
        cmd_speed_delta(d, +1);
        break;
    case '-':
    case '_':
        cmd_speed_delta(d, -1);
        break;
    case 'g':
        cmd_toggle_unit(d);
        break;
    case 'h':
    case '?':
        d->show_help = 1;
        break;
    case 'q':
    case 3:
        d->quit = 1;
        break;
    default:
        if (ch >= 32 && ch < 127) {
            set_message(d, 1, "Unknown key '%c' (press h for help)", ch);
        }
        break;
    }
}

static void print_usage_line(FILE *out, const char *cmd)
{
    if (strcmp(cmd, "b") == 0 || strcmp(cmd, "break") == 0) {
        fprintf(out, "Usage: b <address|label>\n");
    } else if (strcmp(cmd, "u") == 0 || strcmp(cmd, "unbreak") == 0) {
        fprintf(out, "Usage: u <address|label>\n");
    } else if (strcmp(cmd, "speed") == 0) {
        fprintf(out, "Usage: speed N   (0=max ... 8=1000/s)\n");
    } else if (strcmp(cmd, "limit") == 0) {
        fprintf(out, "Usage: limit N   (0=unlimited)\n");
    }
}

static void batch_execute_line(Debugger *d, char *line)
{
    char *p = dbg_trim(line);
    char *cmd;
    char *arg;
    char *sp;

    if (*p == '\0') return;
    cmd = p;
    sp = p;
    while (*sp && !isspace((unsigned char)*sp)) sp++;
    if (*sp) {
        *sp = '\0';
        arg = dbg_trim(sp + 1);
    } else {
        arg = sp;
    }

    if (dbg_ci_equal(cmd, "q") || dbg_ci_equal(cmd, "quit") || dbg_ci_equal(cmd, "exit")) {
        d->quit = 1;
        return;
    }
    if (dbg_ci_equal(cmd, "h") || dbg_ci_equal(cmd, "help") || strcmp(cmd, "?") == 0) {
        print_help(stdout);
        return;
    }
    if (dbg_ci_equal(cmd, "s") || dbg_ci_equal(cmd, "step") || dbg_ci_equal(cmd, "n") ||
        dbg_ci_equal(cmd, "next")) {
        cmd_step_instruction(d);
    } else if (dbg_ci_equal(cmd, "m") || dbg_ci_equal(cmd, "micro") ||
               dbg_ci_equal(cmd, "t") || dbg_ci_equal(cmd, "cycle")) {
        cmd_step_micro(d);
    } else if (dbg_ci_equal(cmd, "r") || dbg_ci_equal(cmd, "run") ||
               dbg_ci_equal(cmd, "c") || dbg_ci_equal(cmd, "continue")) {
        batch_run(d);
    } else if (dbg_ci_equal(cmd, "b") || dbg_ci_equal(cmd, "break")) {
        if (*arg == '\0') {
            set_message(d, 1, "Missing address or label for breakpoint");
            print_usage_line(stdout, "b");
        } else {
            cmd_add_breakpoint(d, arg);
        }
    } else if (dbg_ci_equal(cmd, "u") || dbg_ci_equal(cmd, "unbreak") ||
               dbg_ci_equal(cmd, "delete")) {
        if (*arg == '\0') {
            set_message(d, 1, "Missing address or label for unbreak");
            print_usage_line(stdout, "u");
        } else {
            cmd_remove_breakpoint(d, arg);
        }
    } else if (dbg_ci_equal(cmd, "breaks") || dbg_ci_equal(cmd, "breakpoints")) {
        char bplist[256];
        format_breakpoints(d, bplist, sizeof(bplist));
        set_message(d, 0, "Breakpoints: %s", bplist);
    } else if (dbg_ci_equal(cmd, "z") || dbg_ci_equal(cmd, "reset")) {
        cmd_reset(d);
    } else if (strcmp(cmd, "+") == 0) {
        cmd_speed_delta(d, +1);
    } else if (strcmp(cmd, "-") == 0) {
        cmd_speed_delta(d, -1);
    } else if (dbg_ci_equal(cmd, "speed")) {
        if (*arg == '\0') {
            set_message(d, 1, "Usage: speed N (0=max, 1=1/s, 8=1000/s)");
        } else {
            cmd_set_speed(d, arg);
        }
    } else if (dbg_ci_equal(cmd, "g") || dbg_ci_equal(cmd, "unit")) {
        cmd_set_unit(d, arg);
    } else if (dbg_ci_equal(cmd, "limit")) {
        if (*arg == '\0') {
            set_message(d, 1, "Usage: limit N (0=unlimited)");
        } else {
            cmd_set_limit(d, arg);
        }
    } else {
        set_message(d, 1, "Unknown command '%s' (type 'help' for commands)", cmd);
    }
    (void)print_usage_line;

    if (!d->quit) {
        render_snapshot(d, stdout, 0);
    }
}

int debugger_run(const uint8_t *image, size_t image_len, uint16_t origin,
                 uint64_t max_cycles, const char *image_path, const char *listing_path)
{
    Debugger d;
    char auto_listing[1024];
    struct sigaction sa, old_int, old_term;
    int sig_installed = 0;
    int rc = 0;

    memset(&d, 0, sizeof(d));
    if (image_len > ISA_MEM_SIZE || origin > 0xFF || image_len > (size_t)(ISA_MEM_SIZE - origin)) {
        fprintf(stderr, "vaxcpu8: error: image does not fit in 256-byte memory\n");
        return 1;
    }
    memcpy(d.image, image, image_len);
    d.image_len = image_len;
    d.origin = origin;
    d.image_path = (image_path != NULL) ? image_path : "memory";
    d.initial_max_cycles = max_cycles;
    d.speed = 4;
    d.run_unit = 0;

    if (listing_path != NULL) {
        if (load_listing(&d, listing_path, 1) != 0) return 1;
    } else if (image_path != NULL) {
        replace_extension(image_path, ".lst", auto_listing, sizeof(auto_listing));
        (void)load_listing(&d, auto_listing, 0);
    }

    cpu_init(&d.cpu, max_cycles);
    d.cpu.output = dbg_output_cb;
    d.cpu.output_ctx = &d;
    dbg_do_reset(&d);

    d.interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    d.use_color = d.interactive && getenv("NO_COLOR") == NULL;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGINT, &sa, &old_int) == 0) {
        if (sigaction(SIGTERM, &sa, &old_term) == 0) sig_installed = 1;
    }

    set_message(&d, 0, "Loaded %zu bytes at 0x%04X%s; s=step m=micro h=help",
                d.image_len, (unsigned)d.origin,
                d.nlabels > 0 ? " with labels" : "");

    if (d.interactive) {
        if (term_enter(&d) != 0) {
            d.interactive = 0;
            d.use_color = 0;
        }
    }

    if (d.interactive) {
        while (!d.quit && !g_interrupted) {
            if (d.show_help) {
                draw_help_tui(&d);
                (void)tui_read_key();
                d.show_help = 0;
                continue;
            }
            render_snapshot(&d, stdout, 1);
            {
                int ch = tui_read_key();
                if (ch == -2 || ch == -1) break;
                handle_tui_key(&d, ch);
            }
        }
    } else {
        char line[DBG_CMD_MAX];
        render_snapshot(&d, stdout, 0);
        while (!d.quit && !g_interrupted && fgets(line, sizeof(line), stdin) != NULL) {
            batch_execute_line(&d, line);
        }
    }

    term_leave(&d);
    if (sig_installed) {
        sigaction(SIGINT, &old_int, NULL);
        sigaction(SIGTERM, &old_term, NULL);
    }
    if (g_interrupted) rc = 130;
    return rc;
}
