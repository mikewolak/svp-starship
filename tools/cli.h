/*
 * cli.h -- command-line conventions shared by the host tools of svp-starship (GNU program form: --help, --version,
 * diagnostics "PROG: message" on standard error, exit status 1 for an invalid command line).
 * Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef CLI_H
#define CLI_H

#ifndef PROG_VERSION
#define PROG_VERSION "0.0.0"
#endif

extern const char *cli_prog;

/* Handles --help/-h and --version/-V given anywhere before "--", refuses any other "--word".  help() prints the
 * help text; third is the third-party line of --version or NULL. */
void cli_begin(int argc, char **argv, const char *prog, void (*help)(void), const char *third);
void cli_help(void);                                         /* help text, exit 0 */
void cli_version(void);                                      /* version text, exit 0 */
void cli_bad_option(int optopt_c, int missing);              /* getopt '?' or ':' result; exits 1 */
void cli_usage(const char *fmt, ...);                         /* "PROG: message" + Try line; exits 1 */
void cli_error(int status, const char *fmt, ...);             /* "PROG: message"; exits status */
void cli_warn(const char *fmt, ...);                          /* "PROG: warning: message" */
int cli_number(const char *s, long *v);                       /* strtol, base 0; 0 when s is not a whole number */

#endif
