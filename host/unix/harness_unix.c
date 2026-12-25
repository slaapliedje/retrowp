/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The host test suite on AMIX and Atari System V (M28 T28.1): no gateway
   can be started there (Python, and the PC's own mock), and the clock
   cannot be pushed, so a case that asks for either is skipped. */
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "test.h"
#include "gateway_harness.h"
#include "timer_host.h"

wp_status gateway_start(const char *const *extra_args, gateway_handle *handle)
{
    (void)extra_args; (void)handle;
    test_skip("no gateway here");
    return WP_ERR;
}

wp_status gateway_start_bin(const char *binary, const char *const *extra_args, gateway_handle *handle)
{
    (void)binary;
    return gateway_start(extra_args, handle);
}

void gateway_kill(gateway_handle *handle) { (void)handle; }
void gateway_stop(gateway_handle *handle) { (void)handle; }

void timer_host_set_bias(u32 bias)
{
    if (bias != 0) test_skip("the clock cannot be set here");
}

/* Likewise the wall clock: the date this machine says can't be chosen. */
void timer_host_set_clock(const void *fixed)
{
    if (fixed != NULL) test_skip("the date cannot be set here");
}

/* SVR4 has putenv alone, and no way to take a name out: an empty value
   is as near as it comes. */
int setenv(const char *name, const char *value, int overwrite)
{
    char *s;

    /* The host backend's stand-in ports, which this backend has no use
       for: the case is the host's, and its dialog would wait forever for
       a port that is not there. */
    if (strncmp(name, "RP_HOST_", 8) == 0) test_skip("a host backend setting");
    if (!overwrite && getenv(name) != NULL) return 0;
    s = (char *)malloc(strlen(name) + strlen(value) + 2);   /* putenv keeps it */
    if (s == NULL) return -1;
    strcpy(s, name);
    strcat(s, "=");
    strcat(s, value);
    return putenv(s);
}

int unsetenv(const char *name)
{
    return setenv(name, "", 1);
}

/* Nor snprintf: a test's short strings, formatted whole and cut. */
int snprintf(char *out, size_t cap, const char *fmt, ...)
{
    static char big[4096];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsprintf(big, fmt, ap);
    va_end(ap);
    if (cap > 0) {
        strncpy(out, big, cap - 1);
        out[cap - 1] = '\0';
    }
    return n;
}
