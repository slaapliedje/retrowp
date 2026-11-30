/* SPDX-License-Identifier: GPL-2.0-or-later */
/* BENCH.PRG: times RetroWP's hot paths on an Atari (wp_atari_bench in
   platform/atari/app_shell.c, built only into this program), for
   comparing one build of the same source with another -- -O2 against
   -Os, say. Opens a window as RetroWP does, runs the bench, and reports
   the ticks (200 Hz) through Hatari's NF_STDERR when it is there, and
   always into BENCH.TXT beside the program, so the same binary times a
   real machine. Hatari's ST and STE are cycle-exact enough to compare
   builds; a real machine says what a writer would feel. */

#include <gem.h>
#include <mint/osbind.h>
#include <string.h>
#include "types.h"
#include "app_shell_internal.h"

__attribute__((noipa))
static long nf_get_id(const char *name)
{
    long id;
    __asm__ volatile(".word 0x7300\n\t" : "=d"(id) : "g"(name) : "cc", "memory");
    return id;
}

__attribute__((noipa))
static long nf_call1(long id, long arg1)
{
    long ret;
    __asm__ volatile(".word 0x7301\n\t" : "=d"(ret) : "g"(id), "g"(arg1) : "cc", "memory");
    return ret;
}

static long g_nf_stderr_id, g_nf_exit_id;
static char g_out[400];
static u32 g_out_len;

static void out(const char *s)
{
    u32 n = (u32)strlen(s);
    if (g_out_len + n < sizeof(g_out)) { memcpy(g_out + g_out_len, s, n); g_out_len += n; g_out[g_out_len] = '\0'; }
}

static void out_long(const char *label, long v)
{
    char buf[16];
    int i = 15;
    unsigned long uv = v < 0 ? (unsigned long)-v : (unsigned long)v;

    buf[i--] = '\0';
    do { buf[i--] = (char)('0' + uv % 10); uv /= 10; } while (uv > 0 && i > 0);
    if (v < 0) buf[i--] = '-';
    out(label);
    out(&buf[i + 1]);
    out("\r\n");
}

/* Each figure as it comes: to Hatari's console at once, and into BENCH.TXT. */
static void note(const char *what, long v)
{
    u32 from = g_out_len;
    out_long(what, v);
    if (g_nf_stderr_id) nf_call1(g_nf_stderr_id, (long)(g_out + from));
}

int main(int argc, char **argv)
{
    short work_in[11], work_out[57], dummy, wcell, hcell, win;
    VdiHdl vdi;
    GRECT desk;
    long ticks[4];
    wp_bool ok, real = (wp_bool)(argc > 1);
    long fh;

    /* Native Features are an illegal opcode, which bombs a real machine:
       BENCH.PRG given any argument is on one, and only writes BENCH.TXT. */
    if (!real) {
        g_nf_stderr_id = nf_get_id("NF_STDERR");
        g_nf_exit_id = nf_get_id("NF_EXIT");
    }
    appl_init();
    vdi = graf_handle(&wcell, &hcell, &dummy, &dummy);
    for (dummy = 0; dummy < 10; dummy++) work_in[dummy] = 1;
    work_in[10] = 2;
    v_opnvwk(work_in, &vdi, work_out);
    wp_menu_tree_init(wcell, hcell, (short)(work_out[0] + 1), (short)(work_out[1] + 1));
    wind_get_grect(0, WF_WORKXYWH, &desk);
    win = wind_create_grect(NAME | MOVER | CLOSER | SIZER | VSLIDE | UPARROW | DNARROW, &desk);
    wind_open_grect(win, &desk);
    graf_mouse(ARROW, (const MFORM *)0);

    note("BENCH: start ", 0);
    ok = wp_atari_bench(win, vdi, ticks, note);
    out(ok ? "BENCH: ok\r\n" : "BENCH: setup failed\r\n");
    if (g_nf_stderr_id) nf_call1(g_nf_stderr_id, (long)(ok ? "BENCH: ok\r\n" : "BENCH: setup failed\r\n"));
    fh = Fcreate("BENCH.TXT", 0);
    if (fh >= 0) { Fwrite((short)fh, (long)g_out_len, g_out); Fclose((short)fh); }

    wind_close(win);
    wind_delete(win);
    v_clsvwk(vdi);
    appl_exit();
    if (g_nf_exit_id) nf_call1(g_nf_exit_id, ok ? 0 : 1);
    return ok ? 0 : 1;
}
