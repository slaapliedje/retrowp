/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WP_EFL_APP_SHELL_H
#define WP_EFL_APP_SHELL_H

/* RetroWP on the Enlightenment libraries: the window and its event loop,
   until the writer quits. The first argument that is not an option is a
   document to open. The exit status: 0, or 1 when there is no display. */
int app_shell_main(int argc, char **argv);

#endif /* WP_EFL_APP_SHELL_H */
