/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_MOTIF_APP_SHELL_H
#define WP_MOTIF_APP_SHELL_H

/* RetroWP under Motif (M28 T28.4): the X toolkit's start-up, the main
   window and its event loop, until the writer quits. argv as main()'s:
   X's own options (-display, -geometry ...) are taken out, and what is
   left after the program's name is a document to open. */
void app_shell_main(int argc, char **argv);

/* argv[0]: the clipart and the Japanese files are looked for beside it. */
void app_shell_set_home(const char *program);
/* A document named on the command line, opened in place of the sample. */
void app_shell_set_start_file(const char *path);

#endif /* WP_MOTIF_APP_SHELL_H */
