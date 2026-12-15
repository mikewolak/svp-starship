/*
 * ssp16sim.c -- instruction-set simulator of the SSP1601 subset used by this cartridge, for tracing and instruction
 * counts.  Semantics: svpdoc.txt section 2 (registers, pointer modifiers, PMC/PM4 programming, over-write mode) and
 * the MiSTer SSP160x core's decode (conditions always, z, n; mod shr, shl, neg, abs).  It counts instructions, program
 * words fetched and two-cycle instructions (extension word or program-memory operand); it models no wait states.
 *
 * IRAM: program words 0x0000-0x03FF are zero at the start and written through PM4 at PM address 0x1C8000-0x1C83FF
 * (mode 0x081C, svpdoc.txt section 3); instructions fetched from ROM (word 0x0400 and above) are counted apart.
 *
 * PM4 reads (DRAM, modes 0x0018 and 0x0818): a blind read (ld -, PM4) takes the PMC address and mode; each read
 * returns the DRAM word at the current address, then applies the increment.  A PM4 read at word 0x042A or 0x2789 is
 * refused: Genesis Plus GX treats a zero PM4 read at these addresses as an idle loop and suspends the SSP.
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"

static uint16_t prog[0x10000], ram[2][256], dram[0x10000];
static uint32_t A, PMC, pm_w4, pm_r4;
static uint16_t X, Y, ST, PC, stk[6], xst; static int sp, pmc_hi, pm_set_w, ca;
static uint8_t r[8];
static int fz, fn, trace, xst_written;
static unsigned long ninst, nwords, nlong, nrom, s_inst, s_words, s_long, ndram_rd; static int in_iram;

static int32_t Pv(void) { return (int32_t)(int16_t)X * (int16_t)Y * 2; }

static unsigned ptr(int p, int m)                      /* pointer value after the modifier; r3, r7: m selects 0..3 */
{
    unsigned v;
    if ((p & 3) == 3) return (unsigned)m;
    v = r[p];
    if (m == 1 || m == 3) r[p]++;
    else if (m == 2) r[p]--;
    return v;
}

static void pm_step(uint32_t *pm, uint32_t a, uint16_t mode)
{
    unsigned inc = (mode >> 11) & 7;
    if (inc) *pm = (*pm & 0xFFE00000u) | ((a + (inc == 7 ? 128u : 1u << (inc - 1))) & 0x1FFFFF);
}

static void pm4_write(uint16_t d)
{
    uint32_t a = pm_w4 & 0x1FFFFF; uint16_t mode = (uint16_t)(pm_w4 >> 16) & 0xFFE0;
    if ((a >> 16) == 0x18) {
        uint16_t *p = &dram[a & 0xFFFF];
        if (mode & 0x0400) { int s; for (s = 0; s < 16; s += 4) if (d & (0xF << s)) *p = (uint16_t)((*p & ~(0xF << s)) | (d & (0xF << s))); }
        else *p = d;
    } else if ((a & 0x1FFC00) == 0x1C8000 && !(mode & 0xC400)) {
        if (PC < 0x0400) cli_error(3, "IRAM write at %04X while executing from IRAM", (unsigned)(PC - 1));
        prog[a & 0x3FF] = d;
    } else cli_error(3, "PM4 write mode %04X address %06X not modelled at %04X", (unsigned)(pm_w4 >> 16), (unsigned)a,
                     (unsigned)(PC - 1));
    pm_step(&pm_w4, a, mode);
}

static uint16_t pm4_read(void)
{
    uint32_t a = pm_r4 & 0x1FFFFF; uint16_t mode = (uint16_t)(pm_r4 >> 16) & 0xFFE0, d = 0;
    if ((a >> 16) == 0x18 && !(mode & 0xC400)) { d = dram[a & 0xFFFF]; ndram_rd++; }
    else cli_error(3, "PM4 read mode %04X address %06X not modelled at %04X", (unsigned)(pm_r4 >> 16), (unsigned)a,
                   (unsigned)(PC - 1));
    pm_step(&pm_r4, a, mode);
    return d;
}

static void pm4_read_check(void)
{
    uint16_t at = (uint16_t)(PC - 1);
    if (at == 0x042A || at == 0x2789)
        cli_error(3, "PM4 read at word %04X (an idle-loop address of Genesis Plus GX)", at);
}

static uint16_t rd(int reg, int blind)
{
    switch (reg) {
    case 0: return 0xFFFF;
    case 1: return X;
    case 2: return Y;
    case 3: return (uint16_t)(A >> 16);
    case 4: return (uint16_t)((ST & 0x0FFF) | (fz << 13) | (fn << 15));
    case 5: sp = (sp + 5) % 6; return stk[sp];
    case 6: return PC;
    case 7: return (uint16_t)(Pv() >> 16);
    case 8: { uint16_t v = (uint16_t)(ca << 1); ca = 0; return v; }           /* PM0 as XST status */
    case 11: return xst;
    case 12: pm4_read_check(); if (blind) { pm_r4 = PMC; return 0; } return pm4_read();
    case 14: { uint16_t v = pmc_hi ? (uint16_t)(PMC >> 16) : (uint16_t)PMC; pmc_hi ^= 1; return v; }
    case 15: if (blind) { pmc_hi = 0; return 0; } return (uint16_t)A;
    default: cli_error(3, "read of register %d at %04X not modelled", reg, (unsigned)(PC - 1)); return 0;
    }
}

static void wr(int reg, uint16_t v, int blind, int is_p32)
{
    switch (reg) {
    case 0: break;
    case 1: X = v; break;
    case 2: Y = v; break;
    case 3: if (is_p32) A = (uint32_t)Pv(); else A = (A & 0xFFFF) | ((uint32_t)v << 16); break;
    case 4: ST = v; break;
    case 5: stk[sp] = v; sp = (sp + 1) % 6; break;
    case 6: PC = v; break;
    case 11: xst = v; xst_written = 1; break;
    case 12: if (blind) { pm_w4 = PMC; pm_set_w = 1; } else pm4_write(v); break;
    case 14: if (pmc_hi) PMC = (PMC & 0xFFFF) | ((uint32_t)v << 16); else PMC = (PMC & 0xFFFF0000u) | v; pmc_hi ^= 1; break;
    case 15: A = (A & 0xFFFF0000u) | v; break;
    default: cli_error(3, "write of register %d at %04X not modelled", reg, (unsigned)(PC - 1)); break;
    }
}

static void flags(void) { fz = A == 0; fn = (int)(A >> 31); }

static int cond(uint16_t op)
{
    int c = (op >> 4) & 15, f = (op >> 8) & 1;
    if (c == 0) return 1;
    if (c == 5) return fz == f;
    if (c == 7) return fn == f;
    cli_error(3, "condition %d at %04X not in the subset", c, (unsigned)(PC - 1));
    return 0;
}

static void alu(int o, uint32_t b)
{
    switch (o) {
    case 1: A -= b; break;
    case 3: { uint32_t t = A - b; fz = t == 0; fn = (int)(t >> 31); return; }
    case 4: A += b; break;
    case 5: A &= b; break;
    case 6: A |= b; break;
    case 7: A ^= b; break;
    default: cli_error(3, "ALU operation %d at %04X not modelled", o, (unsigned)(PC - 1)); break;
    }
    flags();
}

static void step(void)
{
    uint16_t op = prog[PC], pc0 = PC; int k = op >> 9, p = ((op >> 8) & 1) * 4 + (op & 3), m = (op >> 2) & 3;
    int d = (op >> 4) & 15, s = op & 15, o = op >> 13;
    if (pc0 < 0x0400 && !in_iram) { in_iram = 1; s_inst = ninst; s_words = nwords; s_long = nlong; }
    PC++; ninst++; nwords++; if (pc0 >= 0x0400) nrom++;
    if (trace) fprintf(stderr, "%04X %04X A=%08X X=%04X Y=%04X r0=%02X r4=%02X\n", pc0, op, (unsigned)A, X, Y, r[0], r[4]);
    switch (k) {
    case 0x00:
        if (op == 0x0065) { sp = (sp + 5) % 6; PC = stk[sp]; return; }
        if (d == 3 && s == 7) { A = (uint32_t)Pv(); return; }
        if (d == 3 && s == 3) return;
        wr(d, rd(s, d == 0), s == 0, 0); return;
    case 0x01: wr(d, ram[p >> 2][ptr(p, m)], 0, 0); return;
    case 0x02: { uint16_t v = rd(d, 0); ram[p >> 2][ptr(p, m)] = v; return; }
    case 0x03: A = (A & 0xFFFF) | ((uint32_t)ram[(op >> 8) & 1][op & 0xFF] << 16); return;
    case 0x04: nwords++; nlong++; wr(d, prog[PC++], 0, 0); return;
    case 0x05: { uint16_t *a = &ram[p >> 2][ptr(p, m)]; nlong++; wr(d, prog[*a], 0, 0); (*a)++; return; }
    case 0x06: nwords++; nlong++; ram[p >> 2][ptr(p, m)] = prog[PC++]; return;
    case 0x07: ram[(op >> 8) & 1][op & 0xFF] = (uint16_t)(A >> 16); return;
    case 0x09: wr(d, r[p], 0, 0); return;
    case 0x0a: r[p] = (uint8_t)rd(d, 0); return;
    case 0x0c: case 0x0d: case 0x0e: case 0x0f: r[(op >> 8) & 7] = (uint8_t)op; return;
    case 0x24: nwords++; nlong++; if (cond(op)) { stk[sp] = (uint16_t)(PC + 1); sp = (sp + 1) % 6; PC = prog[PC]; } else PC++; return;
    case 0x25: nlong++; wr(d, prog[A >> 16], 0, 0); return;
    case 0x26: nwords++; nlong++; if (cond(op)) PC = prog[PC]; else PC++; return;
    case 0x48:
        if (!cond(op)) return;
        switch (op & 7) {
        case 2: A = (uint32_t)((int32_t)A >> 1); break;
        case 3: A <<= 1; break;
        case 6: A = (uint32_t)-(int32_t)A; break;
        case 7: if ((int32_t)A < 0) A = (uint32_t)-(int32_t)A; break;
        default: cli_error(3, "mod operation %d at %04X not in the subset", op & 7, pc0); return;
        }
        flags(); return;
    default: break;
    }
    if (o == 1 || o >= 3) {
        switch (k & 0xF) {
        case 0x0: alu(o, s == 7 ? (uint32_t)Pv() : s == 3 ? A : (uint32_t)rd(s, 0) << 16); return;
        case 0x1: alu(o, (uint32_t)ram[p >> 2][ptr(p, m)] << 16); return;
        case 0x3: alu(o, (uint32_t)ram[(op >> 8) & 1][op & 0xFF] << 16); return;
        case 0x4: nwords++; nlong++; alu(o, (uint32_t)prog[PC++] << 16); return;
        case 0x9: alu(o, (uint32_t)r[p] << 16); return;
        case 0xc: alu(o, (uint32_t)(op & 0xFF) << 16); return;
        default: break;
        }
    }
    cli_error(3, "opcode %04X at %04X not modelled", op, pc0);
}

static void help(void)
{
    printf("Usage: %s [OPTION]... IMAGE K\n", cli_prog);
    printf("Run the SSP1601 program of the cartridge IMAGE from word 0x0400 for one\n");
    printf("command K (1..65535, the value the 68000 writes to XST) until the program\n");
    printf("writes XST.\n");
    printf("Default: SVP DRAM all zero, at most 100000000 instructions.\n\n");
    printf("Files:\n");
    printf("  -i FILE        load the 128 KB SVP DRAM (big-endian words) before the run\n");
    printf("  -o FILE        write the 128 KB SVP DRAM after the run\n\n");
    printf("Run:\n");
    printf("  -n MAX         stop after MAX instructions\n");
    printf("  -t             trace every instruction on standard error\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line: instructions executed, program words\n");
    printf("fetched, two-cycle instructions (extension word or program-memory operand),\n");
    printf("cycles (instructions + two-cycle instructions) and the instructions fetched\n");
    printf("from ROM (word 0x0400 and above), counted from the first instruction fetched\n");
    printf("from IRAM; then the instructions executed before it (start-up).  Diagnostics\n");
    printf("go to standard error.\n\n");
    printf("Exit status:\n");
    printf("  0  the program answered (wrote XST)\n  1  invalid command line\n");
    printf("  2  a file cannot be read or written\n");
    printf("  3  an instruction, register or memory access outside the modelled subset\n");
    printf("  4  MAX instructions executed without an answer\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

static void load(const char *name, unsigned char *b, size_t size, size_t *got)
{
    FILE *f = fopen(name, "rb");
    if (!f) cli_error(2, "%s: %s", name, strerror(errno));
    *got = fread(b, 1, size, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    static unsigned char raw[0x20000];
    const char *in = NULL, *out = NULL;
    unsigned long max = 100000000ul;
    long k, v;
    int c;
    FILE *f;
    size_t n, i;
    cli_begin(argc, argv, "ssp16sim", help, NULL);
    opterr = 0;
    while ((c = getopt(argc, argv, ":i:o:n:thV")) != -1) {
        switch (c) {
        case 'i': in = optarg; break;
        case 'o': out = optarg; break;
        case 'n': if (!cli_number(optarg, &v) || v <= 0) cli_usage("invalid instruction count '%s'", optarg);
                  max = (unsigned long)v; break;
        case 't': trace = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (argc - optind < 2) cli_usage(argc - optind ? "missing operand after '%s'" : "missing operand", argv[optind]);
    if (argc - optind > 2) cli_usage("extra operand '%s'", argv[optind + 2]);
    if (!cli_number(argv[optind + 1], &k) || k < 1 || k > 0xFFFF) cli_usage("invalid command '%s'", argv[optind + 1]);
    load(argv[optind], raw, sizeof raw, &n);
    for (i = 0x400; i < n / 2; i++) prog[i] = (uint16_t)(raw[2 * i] << 8 | raw[2 * i + 1]);
    if (in) {
        load(in, raw, sizeof raw, &n);
        if (n != sizeof raw) cli_error(2, "%s: not a 131072-byte DRAM image", in);
        for (i = 0; i < 0x10000; i++) dram[i] = (uint16_t)(raw[2 * i] << 8 | raw[2 * i + 1]);
    }
    xst = (uint16_t)k; ca = 1; PC = 0x0400;
    while (!xst_written && ninst < max) step();
    if (!in_iram) { s_inst = ninst; s_words = nwords; s_long = nlong; }
    printf("command %ld: %lu instructions, %lu words fetched, %lu two-cycle, %lu cycles, %lu from ROM, %lu DRAM "
           "reads; start-up %lu instructions\n", k, ninst - s_inst, nwords - s_words, nlong - s_long,
           ninst - s_inst + nlong - s_long, nrom - (in_iram ? s_inst : ninst), ndram_rd, s_inst);
    if (out) {
        f = fopen(out, "wb");
        if (!f) cli_error(2, "%s: %s", out, strerror(errno));
        for (i = 0; i < 0x10000; i++) { fputc(dram[i] >> 8, f); fputc(dram[i] & 0xFF, f); }
        if (ferror(f) || fclose(f)) cli_error(2, "%s: write error", out);
    }
    if (!xst_written) cli_error(4, "no answer after %lu instructions", max);
    return 0;
}
