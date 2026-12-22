/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "app_shell.h"

/* A document named on the command line is opened at start-up:
   EX win1_retrowp;"win1_sheet_rtf", the way SuperBASIC passes a
   program its command line. */
int main(int argc, char **argv)
{
    app_shell_set_home(argc > 0 ? argv[0] : (const char *)0);
    app_shell_set_start_file(argc > 1 ? argv[1] : (const char *)0);
    app_shell_run();
    return 0;
}
