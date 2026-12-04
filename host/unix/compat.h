/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Forced ahead of the host tests on SVR4 (Makefile, "AMIX and Atari
   System V"): what they take from a later Unix. */
#ifndef WP_UNIX_COMPAT_H
#define WP_UNIX_COMPAT_H
#include <sys/types.h>
#include <stdlib.h>

typedef int wp_compat_socklen;
#define socklen_t wp_compat_socklen
#define ssize_t int

struct sockaddr;
int socket(int, int, int);
int bind(int, struct sockaddr *, int);
int listen(int, int);
int accept(int, struct sockaddr *, int *);
int connect(int, struct sockaddr *, int);
int getsockname(int, struct sockaddr *, int *);
int setsockopt(int, int, int, const void *, int);

int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);
#endif
