#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "debugger.h"
#include "isa.h"

#define DEFAULT_MAX_CYCLES 1000000ull

typedef enum { MODE_RUN, MODE_DEBUG, MODE_DISASM } Mode;

typedef struct {
    const char *image_path;
    const char *listing_path;
    uint64_t max_cycles;
    uint16_t origin;
    int trace;
    int stats;
} CliOptions;

static void print_usage(FILE *f, const char *prog)
{
    fprintf(f,
            "Usage:\n"
            "  %s run <image.bin> [--max-cycles N] [--origin ADDR] [--trace] [--stats]\n"
            "  %s debug <image.bin> [--max-cycles N] [--origin ADDR] [--listing FILE]\n"
            "  %s disasm <image.bin> [--origin ADDR]\n"
            "  %s --help\n\n"
            "VaxCPU-8: 8-bit CPU emulator, debugger and disassembler.\n\n"
            "Commands:\n"
            "  run      Execute a raw 256-byte memory image until HLT. Program output\n"
            "           goes to stdout; errors and optional trace/stats go to stderr.\n"
            "  debug    Launch the interactive visual debugger (line-command mode when\n"
            "           stdin/stdout are not a terminal). Labels load from --listing or\n"
            "           a sibling .lst file.\n"
            "  disasm   Disassemble the loaded bytes.\n\n"
            "Options:\n"
            "  --max-cycles N   Micro-cycle limit (default %llu; 0 = unlimited)\n"
            "  --origin ADDR    Load raw image at ADDR (default 0, execution starts there)\n"
            "  --trace          Print every micro-cycle to stderr (run)\n"
            "  --stats          Print cycle/register summary to stderr (run)\n"
            "  --listing FILE   Symbol listing for breakpoints by label (debug)\n"
            "  -h, --help       Show this help\n",
            prog, prog, prog, prog, (unsigned long long)DEFAULT_MAX_CYCLES);
}

static int parse_ull(const char *s, uint64_t *out)
{
    char *end = NULL;
    unsigned long long v;
    if (s == NULL || *s == '\0' || *s == '-') return -1;
    errno = 0;
    v = strtoull(s, &end, 0);
    if (errno != 0 || end == s || *end != '\0') return -1;
    *out = (uint64_t)v;
    return 0;
}

static int parse_options(int argc, char **argv, int start, Mode mode, CliOptions *o,
                         const char *prog)
{
    int i;
    o->image_path = NULL;
    o->listing_path = NULL;
    o->max_cycles = DEFAULT_MAX_CYCLES;
    o->origin = 0;
    o->trace = 0;
    o->stats = 0;

    for (i = start; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            print_usage(stdout, prog);
            return 1;
        }
        if (strcmp(arg, "--max-cycles") == 0 || strncmp(arg, "--max-cycles=", 13) == 0) {
            const char *val;
            uint64_t v;
            if (mode != MODE_RUN && mode != MODE_DEBUG) {
                fprintf(stderr, "%s: error: option '--max-cycles' is not valid here\n", prog);
                return -1;
            }
            if (strncmp(arg, "--max-cycles=", 13) == 0) {
                val = arg + 13;
            } else {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: error: option '--max-cycles' requires a value\n", prog);
                    return -1;
                }
                val = argv[++i];
            }
            if (parse_ull(val, &v) != 0) {
                fprintf(stderr, "%s: error: invalid value for --max-cycles: '%s'\n", prog, val);
                return -1;
            }
            o->max_cycles = v;
        } else if (strcmp(arg, "--origin") == 0 || strncmp(arg, "--origin=", 9) == 0) {
            const char *val;
            uint64_t v;
            if (strncmp(arg, "--origin=", 9) == 0) {
                val = arg + 9;
            } else {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: error: option '--origin' requires a value\n", prog);
                    return -1;
                }
                val = argv[++i];
            }
            if (parse_ull(val, &v) != 0) {
                fprintf(stderr, "%s: error: invalid value for --origin: '%s'\n", prog, val);
                return -1;
            }
            if (v > 0xFF) {
                fprintf(stderr, "%s: error: --origin must be between 0 and 255\n", prog);
                return -1;
            }
            o->origin = (uint16_t)v;
        } else if (strcmp(arg, "--trace") == 0) {
            if (mode != MODE_RUN) {
                fprintf(stderr, "%s: error: option '--trace' is only valid with 'run'\n", prog);
                return -1;
            }
            o->trace = 1;
        } else if (strcmp(arg, "--stats") == 0) {
            if (mode != MODE_RUN) {
                fprintf(stderr, "%s: error: option '--stats' is only valid with 'run'\n", prog);
                return -1;
            }
            o->stats = 1;
        } else if (strcmp(arg, "--listing") == 0 || strncmp(arg, "--listing=", 10) == 0) {
            if (mode != MODE_DEBUG) {
                fprintf(stderr, "%s: error: option '--listing' is only valid with 'debug'\n", prog);
                return -1;
            }
            if (strncmp(arg, "--listing=", 10) == 0) {
                o->listing_path = arg + 10;
            } else {
                if (i + 1 >= argc) {
                    fprintf(stderr, "%s: error: option '--listing' requires a value\n", prog);
                    return -1;
                }
                o->listing_path = argv[++i];
            }
            if (o->listing_path[0] == '\0') {
                fprintf(stderr, "%s: error: --listing path must not be empty\n", prog);
                return -1;
            }
        } else if (arg[0] == '-' && arg[1] != '\0') {
            fprintf(stderr, "%s: error: unknown option '%s'\n", prog, arg);
            return -1;
        } else {
            if (o->image_path != NULL) {
                fprintf(stderr, "%s: error: multiple image files specified\n", prog);
                return -1;
            }
            o->image_path = arg;
        }
    }
    if (o->image_path == NULL) {
        fprintf(stderr, "%s: error: no image file specified\n", prog);
        return -1;
    }
    return 0;
}

static int read_image(const char *prog, const char *path, uint8_t **data_out, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    size_t len;

    if (f == NULL) {
        fprintf(stderr, "%s: error: cannot open image '%s': %s\n", prog, path, strerror(errno));
        return -1;
    }
    buf = (uint8_t *)malloc(ISA_MEM_SIZE + 1);
    if (buf == NULL) {
        fprintf(stderr, "%s: error: out of memory\n", prog);
        fclose(f);
        return -1;
    }
    len = fread(buf, 1, ISA_MEM_SIZE + 1, f);
    if (ferror(f)) {
        fprintf(stderr, "%s: error: failed reading image '%s'\n", prog, path);
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);
    if (len == 0) {
        fprintf(stderr, "%s: error: image '%s' is empty\n", prog, path);
        free(buf);
        return -1;
    }
    if (len > ISA_MEM_SIZE) {
        fprintf(stderr, "%s: error: image '%s' is larger than 256 bytes\n", prog, path);
        free(buf);
        return -1;
    }
    *data_out = buf;
    *len_out = len;
    return 0;
}

static void cli_output(void *ctx, char ch)
{
    (void)ctx;
    fputc((unsigned char)ch, stdout);
}

static void print_trace(const CPU *cpu)
{
    char signals[256];
    cpu_format_signals(cpu->control, signals, sizeof(signals));
    if (cpu->step_total > 0) {
        fprintf(stderr,
                "[%06" PRIu64 "] 0x%04X step %d/%d %-7s MAR=%02X MDR=%02X BUS=%02X SIG=%s | %s\n",
                cpu->cycles, (unsigned)cpu->instr_pc, cpu->step_no, cpu->step_total,
                cpu_phase_name(cpu->phase), (unsigned)cpu->MAR, (unsigned)cpu->MDR,
                (unsigned)cpu->bus, signals, cpu->uop_text);
    } else {
        fprintf(stderr,
                "[%06" PRIu64 "] 0x%04X step %d/? %-7s MAR=%02X MDR=%02X BUS=%02X SIG=%s | %s\n",
                cpu->cycles, (unsigned)cpu->instr_pc, cpu->step_no,
                cpu_phase_name(cpu->phase), (unsigned)cpu->MAR, (unsigned)cpu->MDR,
                (unsigned)cpu->bus, signals, cpu->uop_text);
    }
}

static int cmd_run(const CliOptions *o, const char *prog)
{
    uint8_t *data = NULL;
    size_t len = 0;
    CPU cpu;
    char flags[40];

    if (read_image(prog, o->image_path, &data, &len) != 0) return 1;
    if (len > (size_t)(ISA_MEM_SIZE - o->origin)) {
        fprintf(stderr, "%s: error: image (%zu bytes) does not fit at origin 0x%02X\n",
                prog, len, (unsigned)o->origin);
        free(data);
        return 1;
    }
    cpu_init(&cpu, o->max_cycles);
    cpu.output = cli_output;
    cpu.output_ctx = NULL;
    if (cpu_load(&cpu, data, len, o->origin) != 0) {
        fprintf(stderr, "%s: error: failed to load image\n", prog);
        free(data);
        return 1;
    }
    free(data);

    if (o->trace) {
        while (!cpu.halted && !cpu.faulted) {
            if (!cpu_step_micro(&cpu)) break;
            print_trace(&cpu);
        }
    } else {
        (void)cpu_run(&cpu);
    }
    fflush(stdout);

    if (o->stats) {
        cpu_format_flags(cpu.FLAGS, flags, sizeof(flags));
        fprintf(stderr,
                "stats: cycles=%" PRIu64 " instructions=%" PRIu64
                " A=0x%02X B=0x%02X PC=0x%04X SP=0x%02X FLAGS=[%s]\n",
                cpu.cycles, cpu.instructions, (unsigned)cpu.A, (unsigned)cpu.B,
                (unsigned)cpu.PC, (unsigned)cpu.SP, flags);
    }
    if (cpu.faulted || !cpu.halted) {
        if (cpu.faulted) fprintf(stderr, "%s: runtime error: %s\n", prog, cpu.error);
        else fprintf(stderr, "%s: runtime error: CPU did not halt\n", prog);
        return 2;
    }
    return 0;
}

static int cmd_debug(const CliOptions *o, const char *prog)
{
    uint8_t *data = NULL;
    size_t len = 0;
    int rc;
    if (read_image(prog, o->image_path, &data, &len) != 0) return 1;
    if (len > (size_t)(ISA_MEM_SIZE - o->origin)) {
        fprintf(stderr, "%s: error: image (%zu bytes) does not fit at origin 0x%02X\n",
                prog, len, (unsigned)o->origin);
        free(data);
        return 1;
    }
    rc = debugger_run(data, len, o->origin, o->max_cycles, o->image_path, o->listing_path);
    free(data);
    return rc;
}

static int cmd_disasm(const CliOptions *o, const char *prog)
{
    uint8_t *data = NULL;
    size_t len = 0;
    uint8_t ram[ISA_MEM_SIZE];
    int addr;

    if (read_image(prog, o->image_path, &data, &len) != 0) return 1;
    if (len > (size_t)(ISA_MEM_SIZE - o->origin)) {
        fprintf(stderr, "%s: error: image (%zu bytes) does not fit at origin 0x%02X\n",
                prog, len, (unsigned)o->origin);
        free(data);
        return 1;
    }
    memset(ram, 0, sizeof(ram));
    memcpy(ram + o->origin, data, len);
    free(data);

    addr = (int)o->origin;
    while (addr < (int)o->origin + (int)len && addr <= 0xFF) {
        char dis[96];
        int ilen = 0;
        char bytes[16];
        int consumed = isa_disassemble(ram, (uint16_t)addr, dis, sizeof(dis), &ilen);
        if (ilen <= 0) ilen = 1;
        if (consumed == 2 && addr < 0xFF) {
            snprintf(bytes, sizeof(bytes), "%02X %02X", (unsigned)ram[addr],
                     (unsigned)ram[addr + 1]);
        } else {
            snprintf(bytes, sizeof(bytes), "%02X", (unsigned)ram[addr]);
        }
        printf("%04X  %-8s  %s\n", (unsigned)addr, bytes, dis);
        addr += ilen;
    }
    return 0;
}

int main(int argc, char **argv)
{
    Mode mode = MODE_RUN;
    int start = 2;
    CliOptions opts;
    int prc;

    if (argc < 2) {
        print_usage(stderr, argv[0]);
        return 1;
    }
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 ||
        strcmp(argv[1], "help") == 0) {
        print_usage(stdout, argv[0]);
        return 0;
    }
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "version") == 0) {
        printf("VaxCPU-8 1.0\n");
        return 0;
    }
    if (strcmp(argv[1], "run") == 0) {
        mode = MODE_RUN;
        start = 2;
    } else if (strcmp(argv[1], "debug") == 0) {
        mode = MODE_DEBUG;
        start = 2;
    } else if (strcmp(argv[1], "disasm") == 0) {
        mode = MODE_DISASM;
        start = 2;
    } else if (argv[1][0] == '-') {
        fprintf(stderr, "%s: error: unknown option '%s'\n", argv[0], argv[1]);
        print_usage(stderr, argv[0]);
        return 1;
    } else {
        mode = MODE_RUN;
        start = 1;
    }

    prc = parse_options(argc, argv, start, mode, &opts, argv[0]);
    if (prc > 0) return 0;
    if (prc < 0) return 1;

    if (mode == MODE_RUN) return cmd_run(&opts, argv[0]);
    if (mode == MODE_DEBUG) return cmd_debug(&opts, argv[0]);
    return cmd_disasm(&opts, argv[0]);
}
