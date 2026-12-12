/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * dsostub.c -- dsostub LIB OUT.c: write the C source of a link stub for
 * the big-endian ELF32 shared library LIB, and print LIB's soname.
 *
 * Why: amigaux's X11R6.3 and Motif for AMIX (https://amigaux.org) are
 * built by a current GCC. AMIX 2.1's own ld (1990) cannot link against
 * them: their symbols are in .dynsym alone, a section type it does not
 * know, and a library retyped to suit it still fails, in libelf
 * ("elf_ndxscn"). So link.sh links against stubs that AMIX's own cc and
 * ld -G build from this source: one empty function for each function
 * LIB exports, and one zeroed object of the same size for each data
 * object (the size matters: a program's copy relocation takes it from
 * here). Built with -h SONAME, a stub makes the program name amigaux's
 * library, which the run-time linker loads in its place; the stub never
 * runs. All at install time, from what is on the machine, so the
 * package carries nothing made from anyone else's binaries.
 *
 * Strict C89: it is compiled on AMIX, and on the test host.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHT_DYNAMIC 6
#define SHT_DYNSYM 11
#define DT_SONAME 14
#define SHDR 40                 /* bytes in an ELF32 section header */
#define SYM 16                  /* bytes in an ELF32 symbol */

static unsigned char *b;        /* LIB, whole */
static unsigned long n;         /* its length */

static unsigned long get32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}

static unsigned get16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

static int fail(const char *what, const char *name)
{
    free(b);
    b = 0;
    fprintf(stderr, "dsostub: %s: %s\n", name, what);
    return 1;
}

/* A name the stub can declare: a C identifier, and none of C's words. */
static int usable(const char *s)
{
    static const char *const words[] = {
        "auto", "break", "case", "char", "const", "continue", "default",
        "do", "double", "else", "enum", "extern", "float", "for", "goto",
        "if", "int", "long", "register", "return", "short", "signed",
        "sizeof", "static", "struct", "switch", "typedef", "union",
        "unsigned", "void", "volatile", "while", "main", "_init", "_fini",
        /* The linker's own: ld -G defines these in every stub itself, and
           amigaux's libraries export the first three as data. */
        "_etext", "_edata", "_end", "_DYNAMIC", "_GLOBAL_OFFSET_TABLE_",
        "_PROCEDURE_LINKAGE_TABLE_", 0
    };
    const char *p;
    int i;

    if (!*s || (*s >= '0' && *s <= '9')) return 0;
    for (p = s; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '_'))
            return 0;
    for (i = 0; words[i]; i++)
        if (strcmp(s, words[i]) == 0) return 0;
    return 1;
}

/* The NUL-terminated string at OFF in the string table section STR. */
static const char *str(const unsigned char *str, unsigned long off)
{
    unsigned long o = get32(str + 16), z = get32(str + 20);
    unsigned long i;

    if (off >= z || o + z > n) return "";
    for (i = off; i < z; i++)
        if (b[o + i] == 0) return (const char *)b + o + off;
    return "";
}

int main(int argc, char **argv)
{
    FILE *f;
    const unsigned char *sh, *ds = 0, *dy = 0, *dstr, *s;
    const char *soname = 0, *nm;
    unsigned long shoff, i, cnt, size, fn = 0, obj = 0;
    unsigned shnum, type, bind;
    long got;

    if (argc != 3) {
        fprintf(stderr, "usage: dsostub LIB OUT.c\n");
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f) return fail("cannot open", argv[1]);
    if (fseek(f, 0L, SEEK_END) != 0 || (got = ftell(f)) < 52) {
        fclose(f);
        return fail("not an ELF file", argv[1]);
    }
    n = (unsigned long)got;
    rewind(f);
    b = (unsigned char *)malloc(n);
    if (!b) { fclose(f); return fail("out of memory", argv[1]); }
    if (fread(b, 1, n, f) != n) { fclose(f); return fail("short read", argv[1]); }
    fclose(f);

    /* ELF32 (class 1), big-endian (data 2), a shared object (type 3). */
    if (memcmp(b, "\177ELF", 4) != 0 || b[4] != 1 || b[5] != 2 || get16(b + 16) != 3)
        return fail("not a big-endian ELF32 shared library", argv[1]);
    shoff = get32(b + 32);
    shnum = get16(b + 48);
    if (get16(b + 46) != SHDR || shoff + (unsigned long)shnum * SHDR > n)
        return fail("bad section header table", argv[1]);
    sh = b + shoff;
    for (i = 0; i < shnum; i++) {
        type = (unsigned)get32(sh + i * SHDR + 4);
        if (type == SHT_DYNSYM) ds = sh + i * SHDR;
        if (type == SHT_DYNAMIC) dy = sh + i * SHDR;
    }
    if (!ds || !dy) return fail("no dynamic symbols or no dynamic section", argv[1]);
    if (get32(ds + 24) >= shnum || get32(dy + 24) >= shnum ||
        get32(ds + 16) + get32(ds + 20) > n || get32(dy + 16) + get32(dy + 20) > n)
        return fail("bad dynamic sections", argv[1]);

    /* The soname, from the dynamic section's DT_SONAME. */
    for (i = 0; i + 8 <= get32(dy + 20); i += 8) {
        s = b + get32(dy + 16) + i;
        if (get32(s) == DT_SONAME) soname = str(sh + get32(dy + 24) * SHDR, get32(s + 4));
    }
    if (!soname || !*soname) return fail("has no soname", argv[1]);

    f = fopen(argv[2], "w");
    if (!f) return fail("cannot create", argv[2]);
    fprintf(f, "/* A link stub for %s, made by dsostub: never run. */\n", soname);
    dstr = sh + get32(ds + 24) * SHDR;
    cnt = get32(ds + 20) / SYM;
    for (i = 1; i < cnt; i++) {
        s = b + get32(ds + 16) + i * SYM;
        type = s[12] & 15;
        bind = s[12] >> 4;
        size = get32(s + 8);
        nm = str(dstr, get32(s));
        /* Defined (st_shndx not 0), global or weak, and a name C can say. */
        if (get16(s + 14) == 0 || (bind != 1 && bind != 2) || !usable(nm))
            continue;
        if (type == 2) {                                /* STT_FUNC */
            fprintf(f, "void %s(){}\n", nm);
            fn++;
        } else if (type == 1) {                         /* STT_OBJECT */
            fprintf(f, "char %s[%lu] = {0};\n", nm, size ? size : 1UL);
            obj++;
        }
    }
    if (fclose(f) != 0) return fail("write failed", argv[2]);
    if (fn + obj == 0) return fail("exports nothing a stub can name", argv[1]);
    printf("%s\n", soname);
    free(b);
    b = 0;
    return 0;
}
