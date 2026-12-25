/* the crisp OS — shared --help helper */
#ifndef _CRISP_HELP_H
#define _CRISP_HELP_H

/* If argv contains --help or -h, run crisp-help and return 1. */
int crisp_maybe_help(int argc, char **argv, const char *cmd);

#endif
