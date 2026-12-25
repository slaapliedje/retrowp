/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <setjmp.h>
#include "test.h"

int g_test_failures = 0;

static jmp_buf g_skip;
static const char *g_skip_why;

void test_skip(const char *why)
{
    g_skip_why = why;
    longjmp(g_skip, 1);
}

int test_run_all(const test_case *cases, int count)
{
    /* static: their values have to survive a longjmp. */
    static int i, failed_cases, skipped;

    failed_cases = skipped = 0;
    for (i = 0; i < count; i++) {
        g_test_failures = 0;
        if (setjmp(g_skip) != 0) {
            printf("SKIP %s (%s)\n", cases[i].name, g_skip_why);
            skipped++;
            /* Flushed like a PASS: when a suite dies on a slow machine,
               out.txt's last line must be the last case that ended. */
            (void)fflush(stdout);
            continue;
        }
        cases[i].fn();
        if (g_test_failures == 0) {
            printf("PASS %s\n", cases[i].name);
        } else {
            printf("FAIL %s (%d assertion failure(s))\n", cases[i].name, g_test_failures);
            failed_cases++;
        }
        (void)fflush(stdout);
    }

    printf("---\n%d/%d test cases passed", count - skipped - failed_cases, count - skipped);
    if (skipped > 0) printf(" (%d skipped)", skipped);
    printf("\n");
    return (failed_cases == 0) ? 0 : 1;
}
