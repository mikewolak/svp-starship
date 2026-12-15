/*
 * mkrom.c -- cartridge image finisher: pads the image with zero bytes to a power-of-two size of at least 256 KB,
 * writes the ROM end address (size - 1) at 0x1A4 and the header checksum at 0x18E (16-bit sum of the big-endian words
 * from 0x200 to the end).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cli.h"

#define MAX_ROM 0x800000ul

static void help(void)
{
    printf("Usage: %s [OPTION]... IN OUT\n", cli_prog);
    printf("Pad the Mega Drive cartridge image IN to a power-of-two size of at least\n");
    printf("256 KB, write the ROM end address at 0x1A4 and the header checksum at 0x18E,\n");
    printf("and write OUT.\n\n");
    printf("Options:\n");
    printf("  -q             print nothing but errors\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line (file, size, checksum); diagnostics\ngo to standard error.\n\n");
    printf("Exit status:\n");
    printf("  0  success\n  1  invalid command line\n  2  IN cannot be read or OUT cannot be written\n");
    printf("  3  IN is larger than 8 MB\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

int main(int argc, char **argv)
{
    static unsigned char d[MAX_ROM + 1];
    unsigned long n = 0x40000ul, len, i, end;
    unsigned sum = 0;
    int ch, quiet = 0;
    FILE *f;
    cli_begin(argc, argv, "mkrom", help, NULL);
    opterr = 0;
    while ((ch = getopt(argc, argv, ":qhV")) != -1) {
        switch (ch) {
        case 'q': quiet = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (argc - optind < 2) cli_usage(argc - optind ? "missing operand after '%s'" : "missing operand", argv[optind]);
    if (argc - optind > 2) cli_usage("extra operand '%s'", argv[optind + 2]);
    f = fopen(argv[optind], "rb");
    if (!f) cli_error(2, "%s: %s", argv[optind], strerror(errno));
    len = (unsigned long)fread(d, 1, sizeof d, f);
    fclose(f);
    if (len > MAX_ROM) cli_error(3, "%s: larger than 8 MB", argv[optind]);
    while (n < len) n *= 2;
    memset(d + len, 0, n - len);
    end = n - 1;
    d[0x1A4] = (unsigned char)(end >> 24); d[0x1A5] = (unsigned char)(end >> 16);
    d[0x1A6] = (unsigned char)(end >> 8); d[0x1A7] = (unsigned char)end;
    for (i = 0x200; i < n; i += 2) sum += (unsigned)(d[i] << 8 | d[i + 1]);
    sum &= 0xFFFF;
    d[0x18E] = (unsigned char)(sum >> 8); d[0x18F] = (unsigned char)sum;
    f = fopen(argv[optind + 1], "wb");
    if (!f) cli_error(2, "%s: %s", argv[optind + 1], strerror(errno));
    if (fwrite(d, 1, n, f) != n || fclose(f)) cli_error(2, "%s: write error", argv[optind + 1]);
    if (!quiet) printf("%s: %lu bytes, checksum %04X\n", argv[optind + 1], n, sum);
    return 0;
}
