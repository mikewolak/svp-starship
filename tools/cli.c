/*
 * cli.c -- command-line conventions shared by the host tools (see cli.h).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cli.h"

const char *cli_prog = "?";
static void (*help_fn)(void);
static const char *third_line;

void cli_help(void) { help_fn(); exit(0); }

void cli_version(void)
{
    printf("%s (svp-starship) %s\n", cli_prog, PROG_VERSION);
    printf("Copyright (C) 2026 Mike Wolak, EPROM Foundry Inc.\n");
    printf("License GPLv3: GNU GPL version 3 <https://gnu.org/licenses/gpl.html>.\n");
    printf("This is free software: you are free to change and redistribute it.\n");
    printf("There is NO WARRANTY, to the extent permitted by law.\n");
    if (third_line) printf("%s\n", third_line);
    printf("\nWritten by Mike Wolak.\n");
    exit(0);
}

void cli_begin(int argc, char **argv, const char *prog, void (*help)(void), const char *third)
{
    int i;
    cli_prog = prog; help_fn = help; third_line = third;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--")) break;
        if (!strcmp(argv[i], "--help")) cli_help();
        if (!strcmp(argv[i], "--version")) cli_version();
        if (argv[i][0] == '-' && argv[i][1] == '-' && argv[i][2]) cli_usage("unrecognized option '%s'", argv[i]);
    }
}

void cli_usage(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s: ", cli_prog);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fprintf(stderr, "\nTry '%s --help' for more information.\n", cli_prog);
    exit(1);
}

void cli_bad_option(int c, int missing)
{
    if (missing) cli_usage("option requires an argument -- '%c'", c);
    cli_usage("invalid option -- '%c'", c);
}

void cli_error(int status, const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s: ", cli_prog);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
    exit(status);
}

void cli_warn(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s: warning: ", cli_prog);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}

int cli_number(const char *s, long *v)
{
    char *e;
    if (!*s) return 0;
    *v = strtol(s, &e, 0);
    return *e == 0;
}
