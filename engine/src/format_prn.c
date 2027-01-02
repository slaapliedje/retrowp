/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "format_prn.h"
#include "layout.h"
#include "codepage.h"
#include "ps_greek.h"
#include "ps_script.h"
#include "glyphrun.h"
#include "platform.h"
#include "utf8.h"
#include "drawing.h"
#include "appname.h"
#include "wideglyph.h"
#include "cjkbreak.h"
#include "ps_wide.h"
#include "marginline.h"

/* The widest line this lays out: 25.5 inches at 10 cpi, past any paper
   a character printer feeds. A wider page is printed this wide. */
#define PRN_MAX_COLS 255u
#define PRN_CAP_LINES 64u    /* a table row's lines, at most (one cell's longer is cut) */

typedef struct {
    const wp_document    *doc;
    const wp_prn_options *opt;
    wp_prn_write_fn       write;
    void                 *user;
    wp_status             st;

    u32 cpi, lpi;
    i32 line_twips;          /* 1440 / lpi */

    /* The current section, at the printer's pitch. */
    const wp_section *sec;
    u32 cols;                /* the text column's width */
    u32 left_pad;            /* the left margin, in spaces */
    u32 top, body, bottom;   /* lines in the top margin, text, bottom margin */

    wp_bool page_open;
    u32     row;             /* the next text line on the page, 0..body */
    u32     prow;            /* PostScript: the physical line on the page */
    u8      cur_attr;        /* the style the printer is in now (PRN_A_*) */
    wp_bool greek_assigned;  /* Epson: its table 3 has been made 8859-7 */
    wp_bool cyr_assigned;    /* Epson: its table 2 has been made PC866 */
    wp_ps_wide wide;         /* PostScript: Japanese glyphs written */
    i32     sent_w, sent_h;  /* the paper size last sent to the printer */
    u32     page_no;         /* pages begun so far, the document through */
    u32     printed;         /* of them, pages sent: those in the range */
    /* A page outside opt's range (wp_prn_options.from_page): nothing is
       sent, and the printer's state as this code knows it is put back
       after, as it was before the page. */
    wp_bool muted;
    u8      kept_attr;
    wp_bool kept_greek, kept_cyr;
    i32     kept_w, kept_h;
    u32     sec_pages;       /* pages begun so far in this section */
    wp_bool bare;            /* this page: a title page, no header or footer */
    u32     pending;         /* blank lines owed to spacing */
    i32     space_acc;       /* spacing in twips not yet a whole line */

    /* The paragraph being printed's border, in the grid: its rules'
       columns and the printer bytes they are drawn with. */
    /* A table row being laid out: each cell's lines go into its columns
       of cap_text/cap_attr (PRN_CAP_LINES lines of PRN_MAX_COLS + 1)
       instead of to the printer, from column cap_col. */
    wp_bool capturing;
    u32     cap_col, cap_line, cap_max;
    u8     *cap_text, *cap_attr;

    u8      bsides;          /* WP_BORDER_*; 0 = none */
    u32     bl, br;          /* the left and right rules' columns */
    u8      rv, rh, rtl, rtr, rbl, rbr;   /* vertical, horizontal, corners */

    /* Working lines, here rather than on the stack (the Amiga's is 4 KB).
       Each text byte has a style byte beside it (PRN_A_*). */
    u8 lb[PRN_MAX_COLS + 1], la[PRN_MAX_COLS + 1];  /* one laid-out line */
    u8 hb[PRN_MAX_COLS + 1];       /* a header or footer, laid out */
    u8 za[PRN_MAX_COLS + 1];       /* no style, for headers and footers */
    u8 jb[PRN_MAX_COLS + 1], ja[PRN_MAX_COLS + 1];  /* a line being justified */
    u8 part[3][PRN_MAX_COLS + 1];  /* a header or footer's '|' parts */
} prn_state;

/* A printer byte's style. */
#define PRN_A_BOLD   0x01u
#define PRN_A_ITALIC 0x02u
#define PRN_A_UNDER  0x04u
#define PRN_A_GREEK  0x08u   /* the Greek table's byte: ISO 8859-7's, or
                                PostScript's Symbol's (ps_greek.h) */
#define PRN_A_ACUTE  0x10u   /* PostScript: a tonos over the cell */
#define PRN_A_DIER   0x20u   /* PostScript: a dialytika over the cell */
#define PRN_A_CYR    0x40u   /* the Cyrillic table's byte: PC866's (Epson),
                                ISO 8859-5's (PCL), /WPCyr's (PostScript) */
#define PRN_A_OVER   0x80u   /* PostScript: a /WPCyr accent over the cell,
                                which one in bits 3-5 (the Greek bits, which
                                such a cell does not use) */
#define PRN_A_OVSHIFT 3
/* A wide character (Japanese), two cells: both tables' bits together,
   which nothing else has (a Greek bit beside PRN_A_OVER is its index),
   and which half the cell is. Its two bytes are wide_bytes' of the
   codepoint; PRN_A_WIDE_OF says whether a style is one. */
#define PRN_A_WIDE   (PRN_A_GREEK | PRN_A_CYR)
#define PRN_A_LEFT   PRN_A_ACUTE
#define PRN_A_RIGHT  PRN_A_DIER
#define PRN_A_WIDE_OF(a) (((a) & (PRN_A_WIDE | PRN_A_OVER)) == PRN_A_WIDE)
#define PRN_A_STYLE  (PRN_A_BOLD | PRN_A_ITALIC | PRN_A_UNDER)

/* A wide character's codepoint as two bytes, neither a space nor a tab,
   which the layout looks for: the BMP's are U+1100 to U+FFE6, fewer than
   254 squared. */
static u8 wide_byte(u32 v)
{
    if (v >= 9u) v++;
    if (v >= 32u) v++;
    return (u8)v;
}

static u32 wide_value(u8 b)
{
    u32 v = b;

    if (v > 32u) v--;
    if (v > 9u) v--;
    return v;
}

static void wide_bytes(u32 cp, u8 *out)
{
    out[0] = wide_byte((cp - 0x1100u) / 254u);
    out[1] = wide_byte((cp - 0x1100u) % 254u);
}

static u32 wide_cp(const u8 *b)
{
    return wide_value(b[0]) * 254u + wide_value(b[1]) + 0x1100u;
}

/* A Cyrillic letter's accent (ps_script.h's `over`, a /WPCyr code) as
   an index 0-7 for PRN_A_OVER's bits, and back: the distinct accents of
   the Cyrillic characters in glyphrun's table, in its order. 0xFF and 0
   when there is no such one. The bytes the grid prints are these codes
   plus 128 (/WPCyrG). Worked out, not kept: a page of Cyrillic
   is a few hundred letters, and the 1MB ST has no bytes to spare. */
static u8 cyr_over_at(u8 code, u8 index)
{
    u8 seen[8];
    u32 i, j, n = 0;

    for (i = 0; i < rp_gk_char_count && n < 8; i++) {
        const rp_gk_char *e = &rp_gk_chars[i];
        if (e->cp < 0x0400 || e->cp > 0x052F || e->over == 0) continue;
        for (j = 0; j < n && seen[j] != e->over; j++) { }
        if (j < n) continue;
        if (code != 0 && e->over == code) return (u8)n;
        if (code == 0 && n == index) return e->over;
        seen[n++] = e->over;
    }
    return (u8)(code != 0 ? 0xFFu : 0u);
}

static void put(prn_state *s, const u8 *bytes, u32 len)
{
    if (s->st != WP_OK || len == 0 || s->muted) return;
    s->st = s->write(s->user, bytes, len);
}

static void put_spaces(prn_state *s, u32 n)
{
    static const u8 sp[16] = { ' ',' ',' ',' ',' ',' ',' ',' ',
                               ' ',' ',' ',' ',' ',' ',' ',' ' };
    while (n > 0) {
        u32 k = n > 16u ? 16u : n;
        put(s, sp, k);
        n -= k;
    }
}

static void put_str(prn_state *s, const char *str)
{
    put(s, (const u8 *)str, (u32)strlen(str));
}

static void put_num(prn_state *s, long v)
{
    char d[12];
    u32 n = 0;
    unsigned long u = (unsigned long)(v < 0 ? -v : v);

    if (v < 0) put_str(s, "-");
    do { d[n++] = (char)('0' + u % 10u); u /= 10u; } while (u > 0 && n < 11);
    while (n > 0) put(s, (const u8 *)&d[--n], 1);
}

/* Tenths of a point as "123.4". */
static void put_tenths(prn_state *s, long t)
{
    if (t < 0) { put_str(s, "-"); t = -t; }
    put_num(s, t / 10);
    put_str(s, ".");
    put_num(s, t % 10);
}

/* ps_script.h's writer: its font into the document. */
/* Not static: its address is handed on, and on DOS this module is an
   overlay the overlay manager may move; a global function is reached
   through the linker's vector, a static one would not be (M31). */
void format_prn_put_cb(void *user, const char *str, u32 n);
void format_prn_put_cb(void *user, const char *str, u32 n)
{
    put((prn_state *)user, (const u8 *)str, n);
}

static void put_eol(prn_state *s)
{
    static const u8 crlf[2] = { '\r', '\n' };
    if (s->opt->crlf) put(s, crlf, 2);
    else put(s, crlf + 1, 1);
}

static u32 twips_to(i32 twips, u32 per_inch)
{
    if (twips <= 0) return 0;
    return (u32)(((u32)twips * per_inch + 720u) / 1440u);
}

/* ---- Drivers ---------------------------------------------------------
   Everything that reaches the printer goes through these: the start and
   end of the document and of each page, a line of text, a blank line.
   The text drivers write a character stream with their own escape codes
   for style; PostScript places each line on a page instead. */

static void style_codes(prn_state *s, u8 from, u8 to)
{
    u8 off = (u8)(from & (u8)~to), on = (u8)(to & (u8)~from);

    switch (s->opt->driver) {
    case WP_PRN_EPSON:
        if (off & PRN_A_BOLD)   put_str(s, "\033F");
        if (off & PRN_A_ITALIC) put_str(s, "\0335");
        if (off & PRN_A_UNDER)  put_str(s, "\033-0");
        if (on & PRN_A_BOLD)    put_str(s, "\033E");
        if (on & PRN_A_ITALIC)  put_str(s, "\0334");
        if (on & PRN_A_UNDER)   put_str(s, "\033-1");
        if (off & (PRN_A_GREEK | PRN_A_CYR)) put_str(s, "\033t\001");
        if (on & PRN_A_CYR) {
            /* ESC ( t: table 2 is PC866 (14, 0), once a document; Greek
               keeps table 3 (ESC/P 2 Reference, "Assign character
               tables": table 2 is free while no user-defined characters
               are used). */
            static const u8 assign[] = { 0x1B, '(', 't', 3, 0, 2, 14, 0 };
            if (!s->cyr_assigned) put(s, assign, sizeof(assign));
            s->cyr_assigned = WP_TRUE;
            put_str(s, "\033t\002");
        }
        if (on & PRN_A_GREEK) {
            /* ESC ( t: table 3 is ISO 8859-7 (29, 7), once a document;
               ESC t 3 selects it, ESC t 1 the PC437 table back. */
            static const u8 assign[] = { 0x1B, '(', 't', 3, 0, 3, 29, 7 };
            if (!s->greek_assigned) put(s, assign, sizeof(assign));
            s->greek_assigned = WP_TRUE;
            put_str(s, "\033t\003");
        }
        break;
    case WP_PRN_PCL:
        if (off & PRN_A_BOLD)   put_str(s, "\033(s0B");
        if (off & PRN_A_ITALIC) put_str(s, "\033(s0S");
        if (off & PRN_A_UNDER)  put_str(s, "\033&d@");
        if (on & PRN_A_BOLD)    put_str(s, "\033(s3B");
        if (on & PRN_A_ITALIC)  put_str(s, "\033(s1S");
        if (on & PRN_A_UNDER)   put_str(s, "\033&d0D");
        if (off & (PRN_A_GREEK | PRN_A_CYR)) put_str(s, "\033(10U");   /* PC-8 again */
        if (on & PRN_A_GREEK)   put_str(s, "\033(12N");       /* ISO 8859-7 */
        if (on & PRN_A_CYR)     put_str(s, "\033(10N");       /* ISO 8859-5 */
        break;
    case WP_PRN_AMIGA:
        if (off & PRN_A_BOLD)   put_str(s, "\033[22m");
        if (off & PRN_A_ITALIC) put_str(s, "\033[23m");
        if (off & PRN_A_UNDER)  put_str(s, "\033[24m");
        if (on & PRN_A_BOLD)    put_str(s, "\033[1m");
        if (on & PRN_A_ITALIC)  put_str(s, "\033[3m");
        if (on & PRN_A_UNDER)   put_str(s, "\033[4m");
        break;
    default:
        break;
    }
    s->cur_attr = to;
}

/* PCL's paper-size code for a page, else 0 (none sent). */
static int pcl_paper(i32 w, i32 h)
{
    i32 lo = w < h ? w : h, hi = w < h ? h : w;
    if (lo >= 12100 && lo <= 12380 && hi >= 15700 && hi <= 15980) return 2;   /* Letter */
    if (lo >= 12100 && lo <= 12380 && hi >= 20020 && hi <= 20300) return 3;   /* Legal */
    if (lo >= 11766 && lo <= 12046 && hi >= 16698 && hi <= 16978) return 26;  /* A4 */
    if (lo >= 8251 && lo <= 8531 && hi >= 11766 && hi <= 12046) return 25;    /* A5 */
    if (lo >= 10300 && lo <= 10580 && hi >= 14980 && hi <= 15260) return 1;   /* Executive */
    return 0;
}

/* /New /Old RO: an oblique of a font. */
static const char k_ps_ro[] =
    "/RO { findfont dup length dict begin { 1 index dup /FID ne exch /UniqueID ne and"
    " { def } { pop pop } ifelse } forall"
    " /FontMatrix [1 0 0.2 1 0 0] FontMatrix matrix concatmatrix def currentdict end"
    " definefont pop } bind def\n";

static void drv_begin_doc(prn_state *s)
{
    switch (s->opt->driver) {
    case WP_PRN_EPSON:
        put_str(s, "\033@");                                     /* reset */
        put_str(s, s->lpi == 8 ? "\0330" : "\0332");            /* 1/8" or 1/6" lines */
        put_str(s, s->cpi == 12 ? "\033M" : s->cpi >= 15 ? "\017" : "\033P");
        break;
    case WP_PRN_PCL:
        put_str(s, "\033E");                                     /* reset */
        put_str(s, "\033&l");                                    /* simplex/duplex */
        put_num(s, (long)s->opt->sides);
        put_str(s, "S\033&l0L\033&l");                          /* no perforation skip; lpi */
        put_num(s, (long)s->lpi);
        put_str(s, "D\033(10U\033(s0p");                        /* PC-8; fixed pitch */
        put_num(s, (long)s->cpi);
        put_str(s, "h0s0b3T");                                    /* upright, medium, Courier */
        break;
    case WP_PRN_AMIGA:
        put_str(s, "\033#1");                                    /* initialize */
        put_str(s, s->cpi == 12 ? "\033[2w" : s->cpi >= 15 ? "\033[4w" : "\033[0w");
        put_str(s, s->lpi == 8 ? "\033[0z" : "\033[1z");
        break;
    case WP_PRN_POSTSCRIPT: {
        long size = 1200L / (long)s->cpi;                        /* tenths of a point */
        put_str(s, "%!PS-Adobe-3.0\n%%Creator: " WP_APP_NAME "\n%%EndComments\n"
                   "/RE { findfont dup length dict begin "
                   "{ 1 index /FID ne { def } { pop pop } ifelse } forall "
                   "/Encoding ISOLatin1Encoding def currentdict end definefont pop } bind def\n"
                   "/F0n /Courier RE /F1n /Courier-Bold RE "
                   "/F2n /Courier-Oblique RE /F3n /Courier-BoldOblique RE\n");
        put_str(s, "/F0 { /F0n findfont "); put_tenths(s, size); put_str(s, " scalefont setfont } bind def\n");
        put_str(s, "/F1 { /F1n findfont "); put_tenths(s, size); put_str(s, " scalefont setfont } bind def\n");
        put_str(s, "/F2 { /F2n findfont "); put_tenths(s, size); put_str(s, " scalefont setfont } bind def\n");
        put_str(s, "/F3 { /F3n findfont "); put_tenths(s, size); put_str(s, " scalefont setfont } bind def\n");
        /* Greek: Symbol, and an oblique Symbol for italic (ps_greek.h) */
        put_str(s, "/FG { /Symbol findfont "); put_tenths(s, size); put_str(s, " scalefont setfont } bind def\n");
        put_str(s, "/FGI { /Symbol findfont ["); put_tenths(s, size); put_str(s, " 0 ");
        put_tenths(s, size / 5); put_str(s, " "); put_tenths(s, size); put_str(s, " 0 0] makefont setfont } bind def\n");
        /* (s) G: each letter centred in its cell, CW wide, as Courier's are */
        put_str(s, "/CW "); put_tenths(s, 720L / (long)s->cpi);
        put_str(s, " def /G { { currentpoint 3 -1 roll ( ) dup 0 4 -1 roll put dup stringwidth pop"
                   " CW exch sub 2 div 0 rmoveto show moveto CW 0 rmoveto } forall } bind def\n");
        /* Cyrillic: /WPCyr, RetroWP's own letters (ps_script.h), and an
           oblique of it, written only for a document that has some. Its
           capitals are 0.72 em and Courier's 0.56, so it is set at 0.78
           of Courier's size; each letter is centred in its cell (G). */
        if (wp_ps_script_in(s->doc->strings.bytes, s->doc->strings.length)) {
            long cs = size * 78L / 100L;
            put_str(s, k_ps_ro);
            wp_ps_script_font(format_prn_put_cb, s);
            /* /WPCyrG: the same font with every code 128 higher, so no
               Cyrillic byte in the grid is a space, a tab or a bracket. */
            put_str(s, "/WPCyr findfont dup length dict begin { 1 index /FID ne { def } { pop pop } ifelse } forall"
                       " /NE 256 array def 0 1 255 { NE exch /.notdef put } for"
                       " 0 1 127 { dup Encoding exch get NE 3 1 roll exch 128 add exch put } for"
                       " /Encoding NE def currentdict end /WPCyrG exch definefont pop /WPCyrGO /WPCyrG RO\n");
            put_str(s, "/FC { /WPCyrG findfont "); put_tenths(s, cs); put_str(s, " scalefont setfont } bind def\n");
            put_str(s, "/FCI { /WPCyrGO findfont "); put_tenths(s, cs); put_str(s, " scalefont setfont } bind def\n");
        }
        /* Japanese (ps_wide.h): the document's characters. /F size JF. */
        if (wp_ps_wide_in(s->doc->strings.bytes, s->doc->strings.length)) {
            if (!wp_ps_script_in(s->doc->strings.bytes, s->doc->strings.length)) put_str(s, k_ps_ro);
            wp_ps_wide_need(&s->wide, s->doc->strings.bytes, s->doc->strings.length, format_prn_put_cb, s);
            put_str(s, "/JF { exch findfont exch scalefont setfont } bind def\n");
        }
        put_str(s, "/M { moveto } bind def /S { show } bind def\n"
                   "/U { moveto 0 rlineto 0.6 setlinewidth stroke } bind def\n");
        if (s->opt->sides != WP_PRN_SIMPLEX) {
            put_str(s, s->opt->sides == WP_PRN_DUPLEX_SHORT
                       ? "<< /Duplex true /Tumble true >> setpagedevice\n"
                       : "<< /Duplex true /Tumble false >> setpagedevice\n");
        }
        break;
    }
    default:
        break;
    }
}

static void drv_end_doc(prn_state *s)
{
    if (s->opt->driver == WP_PRN_PCL) put_str(s, "\033E");
    if (s->opt->driver == WP_PRN_POSTSCRIPT) put_str(s, "%%EOF\n");
}

/* At a page's start: the paper, when it changed from the last page's. */
static void drv_begin_page(prn_state *s)
{
    const wp_section *sec = s->sec;
    wp_bool changed = (wp_bool)(sec->page_width != s->sent_w || sec->page_height != s->sent_h);

    s->prow = 0;
    switch (s->opt->driver) {
    case WP_PRN_EPSON:
        if (changed) {                                           /* page length, in lines */
            u32 lines = twips_to(sec->page_height, s->lpi);
            u8 seq[3];
            seq[0] = 0x1B; seq[1] = 'C'; seq[2] = (u8)(lines > 127u ? 127u : lines);
            put(s, seq, 3);
        }
        break;
    case WP_PRN_PCL:
        if (changed) {
            int code = pcl_paper(sec->page_width, sec->page_height);
            if (code != 0) { put_str(s, "\033&l"); put_num(s, (long)code); put_str(s, "A"); }
            put_str(s, sec->page_width > sec->page_height ? "\033&l1O" : "\033&l0O");
            put_str(s, "\033&l0E");                                /* no top margin: ours */
        }
        break;
    case WP_PRN_POSTSCRIPT:
        put_str(s, "%%Page: "); put_num(s, (long)s->page_no);
        put_str(s, " "); put_num(s, (long)s->page_no); put_str(s, "\n");
        if (changed) {
            put_str(s, "<< /PageSize [");
            put_tenths(s, (long)sec->page_width / 2); put_str(s, " ");
            put_tenths(s, (long)sec->page_height / 2); put_str(s, "] >> setpagedevice\n");
        }
        break;
    default:
        break;
    }
    s->sent_w = sec->page_width;
    s->sent_h = sec->page_height;
}

static void drv_end_page(prn_state *s)
{
    static const u8 ff = 0x0C;

    if (s->opt->driver == WP_PRN_POSTSCRIPT) put_str(s, "showpage\n");
    else put(s, &ff, 1);
}

static void drv_blank(prn_state *s)
{
    if (s->opt->driver == WP_PRN_POSTSCRIPT) s->prow++;
    else put_eol(s);
}

/* A PostScript string's bytes. */
static void put_ps_text(prn_state *s, const u8 *t, u32 n)
{
    u32 i;
    put_str(s, "(");
    for (i = 0; i < n; i++) {
        u8 c = t[i];
        if (c == '(' || c == ')' || c == '\\') {
            u8 e[2]; e[0] = '\\'; e[1] = c; put(s, e, 2);
        } else if (c < 0x20 || c >= 0x7F) {
            u8 e[4];
            e[0] = '\\'; e[1] = (u8)('0' + (c >> 6)); e[2] = (u8)('0' + ((c >> 3) & 7));
            e[3] = (u8)('0' + (c & 7));
            put(s, e, 4);
        } else {
            put(s, &c, 1);
        }
    }
    put_str(s, ")");
}

/* A wide character's 16 rows, WPCJK.FNT's or an empty box. */
static void wide_rows(u32 cp, u16 *rows)
{
    const u16 *g = rp_wide_rows(cp);
    u32 r;

    for (r = 0; r < 16; r++) {
        rows[r] = g != NULL ? g[r]
                : (u16)(r < 2 || r > 13 ? 0 : (r == 2 || r == 13) ? 0x3FFC : 0x2004);
    }
}

/* Epson, a 24-pin printer's (ESC/P 2, as its Greek and Cyrillic tables
   are): ESC * 39, 180 dots an inch both ways, 24 pins a column, as many
   columns as two cells are, so what follows stays in its place. The 16
   rows fill the 24 pins, 2 dots to 3. Bold is a dot wider, and an
   underline, which the printer does not draw under graphics, the last
   pin. A 9-pin printer has no such mode. */
static void epson_wide(prn_state *s, u32 cp, u8 at)
{
    u16 rows[16];
    u32 cols = 360u / s->cpi, wide = cols < 24u ? cols : 24u, pad = (cols - wide) / 2u, c, p;
    u8 head[5];

    wide_rows(cp, rows);
    head[0] = 0x1B; head[1] = '*'; head[2] = 39;
    head[3] = (u8)cols; head[4] = 0;
    put(s, head, 5);
    for (c = 0; c < cols; c++) {
        u8 b[3];
        b[0] = b[1] = b[2] = 0;
        for (p = 0; p < 24; p++) {
            u16 row = rows[p * 2u / 3u];
            wp_bool on = WP_FALSE;
            if (c >= pad && c < pad + wide) on = (wp_bool)((row & (0x8000u >> ((c - pad) * 16u / wide))) != 0);
            if ((at & PRN_A_BOLD) && c > pad && c <= pad + wide
                && (row & (0x8000u >> ((c - 1u - pad) * 16u / wide)))) on = WP_TRUE;
            if ((at & PRN_A_UNDER) && p == 23u) on = WP_TRUE;
            if (on) b[p >> 3] |= (u8)(0x80u >> (p & 7u));
        }
        put(s, b, 3);
    }
}

/* PCL: raster at 100 dpi (150 from 15 to the inch), placed from the
   baseline with the cursor pushed and popped round it, then two spaces,
   which carry the cursor, and an underline, over its two cells. */
static void pcl_wide(prn_state *s, u32 cp, u8 at)
{
    u16 rows[16];
    u32 dpi = s->cpi >= 15u ? 150u : 100u, dot = 300u / dpi;
    u32 cell2 = 600u / s->cpi, pad = cell2 > 16u * dot ? (cell2 - 16u * dot) / 2u : 0, r;

    wide_rows(cp, rows);
    put_str(s, "\033&f0S\033*p-");
    put_num(s, (long)(14u * dot));
    put_str(s, "y+");
    put_num(s, (long)pad);
    put_str(s, "X\033*t");
    put_num(s, (long)dpi);
    put_str(s, "R\033*r1A");
    for (r = 0; r < 16; r++) {
        u16 v = rows[r];
        u8 b[3];
        u32 vv = (u32)v << 8;
        if (at & PRN_A_BOLD) vv |= vv >> 1;
        b[0] = (u8)(vv >> 16); b[1] = (u8)(vv >> 8); b[2] = (u8)vv;
        put_str(s, "\033*b3W");
        put(s, b, 3);
    }
    put_str(s, "\033*rB\033&f1S  ");
}

/* One physical line: text with its style beside it, trailing spaces
   dropped. The text drivers write the left margin, the text with style
   codes where the style changes (back to none by the line's end), then
   the line end; PostScript moves to the line's place on the page and
   shows each run of one style in its Courier face. */
static void drv_line(prn_state *s, const u8 *text, const u8 *attr, u32 len)
{
    u32 i;

    while (len > 0 && text[len - 1] == ' ') len--;
    if (s->opt->driver == WP_PRN_POSTSCRIPT) {
        long cw = 720L / (long)s->cpi, lh = 720L / (long)s->lpi;
        long y = (long)s->sec->page_height / 2 - ((long)s->prow * lh + lh * 3 / 4);
        long x0 = (long)s->sec->margin_left / 2;
        u32 a = 0;
        while (a < len) {
            u32 b = a;
            if (PRN_A_WIDE_OF(attr[a])) {
                /* A character in two cells, as big as they and the line
                   allow, in the middle of them. */
                u8 at = (u8)(attr[a] & PRN_A_STYLE);
                long em = 2L * cw < lh ? 2L * cw : lh, t;
                u32 cp;
                u8 byte;
                char name[12];
                if (!(attr[a] & PRN_A_LEFT) || a + 1 >= len || !PRN_A_WIDE_OF(attr[a + 1])) { a++; continue; }
                cp = wide_cp(text + a);
                byte = (u8)cp;
                wp_ps_wide_font(cp, (wp_bool)((at & PRN_A_ITALIC) != 0), name);
                if (at & PRN_A_UNDER) {
                    put_tenths(s, 2L * cw); put_str(s, " ");
                    put_tenths(s, x0 + (long)a * cw); put_str(s, " ");
                    put_tenths(s, y - 15); put_str(s, " U ");
                }
                put_str(s, name); put_tenths(s, em); put_str(s, " JF ");
                for (t = 0; t < ((at & PRN_A_BOLD) ? 2 : 1); t++) {
                    put_tenths(s, x0 + (long)a * cw + (2L * cw - em) / 2L + t * 4); put_str(s, " ");
                    put_tenths(s, y); put_str(s, " M ");
                    put_ps_text(s, &byte, 1);
                    put_str(s, " S\n");
                }
                a += 2;
                continue;
            }
            while (b < len && attr[b] == attr[a]) b++;
            while (a < b && text[a] == ' ' && (attr[a] & PRN_A_UNDER) == 0) a++;
            if (a < b) {
                const char *face = attr[a] & PRN_A_BOLD ? (attr[a] & PRN_A_ITALIC ? "F3 " : "F1 ")
                                                        : (attr[a] & PRN_A_ITALIC ? "F2 " : "F0 ");
                u32 c;
                if (attr[a] & PRN_A_UNDER) {
                    put_tenths(s, (long)(b - a) * cw); put_str(s, " ");
                    put_tenths(s, x0 + (long)a * cw); put_str(s, " ");
                    put_tenths(s, y - 15); put_str(s, " U ");
                }
                if (attr[a] & (PRN_A_CYR | PRN_A_OVER)) {
                    /* /WPCyr, one weight: bold is shown twice, as Greek's.
                       A letter the shape of a Latin one is Courier's, the
                       accent over it /WPCyr's, centred in the cell. */
                    int twice = (attr[a] & PRN_A_BOLD) ? 2 : 1, t;
                    const char *cf = (attr[a] & PRN_A_ITALIC) ? "FCI " : "FC ";
                    for (t = 0; t < twice; t++) {
                        put_str(s, (attr[a] & PRN_A_CYR) ? cf : face);
                        put_tenths(s, x0 + (long)a * cw + t * 4); put_str(s, " ");
                        put_tenths(s, y); put_str(s, " M ");
                        put_ps_text(s, text + a, b - a);
                        put_str(s, " G\n");
                    }
                    if (attr[a] & PRN_A_OVER) {
                        u8 ov = (u8)(cyr_over_at(0, (u8)((attr[a] >> PRN_A_OVSHIFT) & 7u)) | 0x80u);
                        for (c = a; c < b && ov != 0x80u; c++) {
                            put_str(s, cf); put_tenths(s, x0 + (long)c * cw); put_str(s, " ");
                            put_tenths(s, y); put_str(s, " M "); put_ps_text(s, &ov, 1); put_str(s, " G\n");
                        }
                    }
                } else if (attr[a] & PRN_A_GREEK) {
                    /* Symbol, one weight: bold is shown twice, 0.4 pt apart */
                    int twice = (attr[a] & PRN_A_BOLD) ? 2 : 1, t;
                    for (t = 0; t < twice; t++) {
                        put_str(s, attr[a] & PRN_A_ITALIC ? "FGI " : "FG ");
                        put_tenths(s, x0 + (long)a * cw + t * 4); put_str(s, " ");
                        put_tenths(s, y); put_str(s, " M ");
                        put_ps_text(s, text + a, b - a);
                        put_str(s, " G\n");
                    }
                    /* an accent over each cell, the face's own; a tonos
                       over a dialytika higher */
                    for (c = a; c < b && (attr[a] & (PRN_A_ACUTE | PRN_A_DIER)); c++) {
                        static const u8 acute = 0xB4, dier = 0xA8;
                        if (attr[a] & PRN_A_DIER) {
                            put_str(s, face); put_tenths(s, x0 + (long)c * cw); put_str(s, " ");
                            put_tenths(s, y); put_str(s, " M "); put_ps_text(s, &dier, 1); put_str(s, " S\n");
                        }
                        if (attr[a] & PRN_A_ACUTE) {
                            put_str(s, face); put_tenths(s, x0 + (long)c * cw); put_str(s, " ");
                            put_tenths(s, (attr[a] & PRN_A_DIER) ? y + 25 : y + 8); put_str(s, " M ");
                            put_ps_text(s, &acute, 1); put_str(s, " S\n");
                        }
                    }
                } else {
                    put_str(s, face);
                    put_tenths(s, x0 + (long)a * cw); put_str(s, " ");
                    put_tenths(s, y); put_str(s, " M ");
                    put_ps_text(s, text + a, b - a);
                    put_str(s, " S\n");
                }
            }
            a = b;
        }
        s->prow++;
        return;
    }
    if (len > 0) {
        u32 pad = s->left_pad;
        /* PCL measures from its logical page, a quarter inch in. */
        if (s->opt->driver == WP_PRN_PCL) pad = pad > s->cpi / 4u ? pad - s->cpi / 4u : 0;
        put_spaces(s, pad);
        for (i = 0; i < len; i++) {
            u8 at = attr[i];
            if (PRN_A_WIDE_OF(at)) {
                /* A picture: the tables back to the plain one, and the
                   style the printer's own letters take. Half of one a
                   table's edge cut is a space. */
                at &= PRN_A_STYLE;
                if (at != s->cur_attr) style_codes(s, s->cur_attr, at);
                if ((attr[i] & PRN_A_LEFT) && i + 1 < len && PRN_A_WIDE_OF(attr[i + 1])) {
                    if (s->opt->driver == WP_PRN_EPSON) epson_wide(s, wide_cp(text + i), at);
                    else pcl_wide(s, wide_cp(text + i), at);
                    i++;
                } else put_str(s, " ");
                continue;
            }
            if (at != s->cur_attr) style_codes(s, s->cur_attr, at);
            put(s, text + i, 1);
        }
        if (s->cur_attr != 0) style_codes(s, s->cur_attr, 0);
    }
    put_eol(s);
}

/* ---- Characters ------------------------------------------------------ */

/* The printer bytes for one code point: 0..3 of them into out. With
   `greek` given, a Greek letter the code page lacks is ISO 8859-7's
   byte (Symbol's, in PostScript) and *greek gets the PRN_A_* bits that
   print it: the printer's Greek table, and in PostScript its accents. */
static u32 encode_cp(const prn_state *s, u32 cp, u8 *out, u8 *greek)
{
    u16 page = s->opt->codepage;
    u8 b;

    if (cp == '\t') { out[0] = '\t'; return 1; }
    if (cp < 0x20u || cp == 0x7Fu) { out[0] = ' '; return 1; }
    if (cp < 0x7Fu) { out[0] = (u8)cp; return 1; }
    if (page != 0 && wp_codepage_encode(page, cp, &b) && b >= 0x80u
        && !(page == 1252u && b < 0xA0u)) {
        out[0] = b;
        return 1;
    }
    /* Japanese: the ideographic space two spaces, so a line breaks at
       it; a character two cells where the driver can draw it, else two
       question marks, so a column holds. */
    if (cp == 0x3000u) { out[0] = out[1] = ' '; return 2; }
    if (utf8_east_asian_wide(cp)) {
        if (greek != NULL && cp <= 0xFFFFu
            && (s->opt->driver == WP_PRN_POSTSCRIPT || s->opt->driver == WP_PRN_EPSON
                || s->opt->driver == WP_PRN_PCL)) {
            wide_bytes(cp, out);
            *greek = PRN_A_WIDE;
            return 2;
        }
        out[0] = out[1] = '?';
        return 2;
    }
    if (greek != NULL && s->opt->driver == WP_PRN_POSTSCRIPT) {
        u8 acc;
        if (wp_ps_greek(cp, &b, &acc)) {
            out[0] = b;
            *greek = (u8)(PRN_A_GREEK | ((acc & WP_PSGK_ACUTE) ? PRN_A_ACUTE : 0u)
                          | ((acc & WP_PSGK_DIERESIS) ? PRN_A_DIER : 0u));
            return 1;
        }
    }
    /* Cyrillic. Ґ ґ, in neither PC866 nor ISO 8859-5, are Г г, as
       those sets' own users wrote them. PostScript: /WPCyr's letter, or
       Courier's for one the shape of a Latin letter, with /WPCyr's
       accent over it. Epson: PC866; PCL: ISO 8859-5, which is Unicode's
       block less 0x360 but for four places (A0 nbsp, AD soft hyphen, F0
       numero sign, FD section sign). A letter neither has is the Latin
       letter of its shape, or '?'. The numero sign goes the same way. */
    if ((cp >= 0x0400u && cp <= 0x052Fu) || cp == 0x2116u) {
        u32 c2 = cp == 0x0490u ? 0x0413u : cp == 0x0491u ? 0x0433u : cp;
        u8 code = 0, over = 0;
        u32 latin = 0;
        wp_bool drawn = wp_ps_script(c2, &code, &over, &latin);

        if (greek != NULL && s->opt->driver == WP_PRN_POSTSCRIPT && drawn) {
            u8 at = 0;
            if (over != 0 && over < 0x80u) {
                u8 ix = cyr_over_at(over, 0);
                if (ix != 0xFFu) at = (u8)(PRN_A_OVER | (ix << PRN_A_OVSHIFT));
            }
            if (latin != 0 && latin < 0x80u) { out[0] = (u8)latin; *greek = at; return 1; }
            if (latin == 0 && code < 0x80u) { out[0] = (u8)(code | 0x80u); *greek = (u8)(PRN_A_CYR | at); return 1; }
        }
        if (greek != NULL && s->opt->driver == WP_PRN_EPSON && wp_codepage_encode(866, c2, &b) && b >= 0x80u) {
            out[0] = b;
            *greek = PRN_A_CYR;
            return 1;
        }
        if (greek != NULL && s->opt->driver == WP_PRN_PCL && ((c2 >= 0x0401u && c2 <= 0x045Fu
            && c2 != 0x040Du && c2 != 0x0450u && c2 != 0x045Du) || c2 == 0x2116u)) {
            out[0] = (u8)(c2 == 0x2116u ? 0xF0u : c2 - 0x360u);
            *greek = PRN_A_CYR;
            return 1;
        }
        if (drawn && latin != 0 && latin < 0x80u && over == 0) { out[0] = (u8)latin; return 1; }
        out[0] = '?';
        return 1;
    }

    /* ISO 8859-7's Greek is Unicode's block moved down: U+0384..U+03CE
       is byte cp - 0x2D0, but for the four places it holds something
       else (B7 middle dot, BB and BD Latin-1's, D2 nothing), and
       U+037A is AA. Worked out rather than a 256-byte table, which put
       the 1MB Mega STE's smoke under its headroom. */
    if (greek != NULL && (s->opt->driver == WP_PRN_EPSON || s->opt->driver == WP_PRN_PCL)
        && ((cp >= 0x0384u && cp <= 0x03CEu && cp != 0x0387u && cp != 0x038Bu
             && cp != 0x038Du && cp != 0x03A2u) || cp == 0x037Au)) {
        out[0] = (u8)(cp == 0x037Au ? 0xAAu : cp - 0x2D0u);
        *greek = PRN_A_GREEK;
        return 1;
    }

    switch (cp) {
    case 0x00ADu:                                  /* soft hyphen */
        return 0;
    case 0x00A0u: case 0x2002u: case 0x2003u: case 0x2009u:
        out[0] = ' '; return 1;
    case 0x2018u: case 0x2019u: case 0x201Au: case 0x2032u:
        out[0] = '\''; return 1;
    case 0x201Cu: case 0x201Du: case 0x201Eu: case 0x2033u:
        out[0] = '"'; return 1;
    case 0x2010u: case 0x2011u: case 0x2012u: case 0x2013u:
    case 0x2014u: case 0x2015u: case 0x2212u:
        out[0] = '-'; return 1;
    case 0x2022u: case 0x2023u: case 0x25CFu:
        out[0] = '*'; return 1;
    case 0x2026u:
        out[0] = '.'; out[1] = '.'; out[2] = '.'; return 3;
    default:
        out[0] = '?'; return 1;
    }
}

/* text[0..len) as printer bytes into out, which holds 3 * len, each
   with the style `attr` beside it in out_attr. */
static u32 encode_text(const prn_state *s, const u8 *text, u32 len, u8 *out,
                       u8 *out_attr, u8 attr)
{
    u32 i = 0, n = 0, k0;

    while (i < len) {
        u32 cp;
        u32 k = utf8_decode(text + i, len - i, &cp);
        u8 greek = 0;
        k0 = n;
        if (k == 0) { out[n++] = '?'; i++; }
        else { n += encode_cp(s, cp, out + n, &greek); i += k; }
        if (greek == PRN_A_WIDE) {
            out_attr[k0] = (u8)(attr | PRN_A_WIDE | PRN_A_LEFT);
            out_attr[k0 + 1] = (u8)(attr | PRN_A_WIDE | PRN_A_RIGHT);
            k0 += 2;
        }
        while (k0 < n) out_attr[k0++] = (u8)(attr | greek);
    }
    return n;
}

/* ---- Pages ----------------------------------------------------------- */

static void set_section(prn_state *s, const wp_section *sec)
{
    i32 text_w = sec->page_width - sec->margin_left - sec->margin_right;
    u32 lines = twips_to(sec->page_height, s->lpi);

    s->sec = sec;
    s->sec_pages = 0;
    s->cols = twips_to(text_w, s->cpi);
    if (s->cols < 1) s->cols = 1;
    if (s->cols > PRN_MAX_COLS) s->cols = PRN_MAX_COLS;
    s->left_pad = twips_to(sec->margin_left, s->cpi);
    if (s->left_pad > PRN_MAX_COLS) s->left_pad = PRN_MAX_COLS;
    s->top = twips_to(sec->margin_top, s->lpi);
    s->bottom = twips_to(sec->margin_bottom, s->lpi);
    if (s->top + s->bottom + 1 > lines) {
        /* Margins that leave no room are kept to one text line. */
        s->body = 1;
    } else {
        s->body = lines - s->top - s->bottom;
    }
}

/* A character format as the printer's style bits. */
static u8 style_attr(const wp_char_style *cs)
{
    u8 a = 0;
    if (cs->flags & WP_STYLE_BOLD) a |= PRN_A_BOLD;
    if (cs->flags & WP_STYLE_ITALIC) a |= PRN_A_ITALIC;
    if (cs->flags & WP_STYLE_UNDERLINE) a |= PRN_A_UNDER;
    return a;
}

/* A header or footer for the current page, laid into s->hb across the
   column: '|' parts left, centre, right (one part centred, two left and
   right, a fourth and later joined to the third), each in its own
   style, '#' the page number and '#D' the date. */
static void put_margin_line(prn_state *s, wp_span span, const wp_cstyle style[3])
{
    const u8 *src = wp_strpool_get(&s->doc->strings, span);
    u8 (*part)[PRN_MAX_COLS + 1] = s->part;
    u32 plen[3], nparts = 1, i, w = 0;
    u8 enc[4];
    char num[12];
    u32 nlen = 0, v = s->page_no;

    do { num[nlen++] = (char)('0' + v % 10u); v /= 10u; } while (v > 0 && nlen < 11);

    plen[0] = plen[1] = plen[2] = 0;
    i = 0;
    while (i < span.length) {
        u32 cp, k = utf8_decode(src + i, span.length - i, &cp);
        u32 e, j;
        if (k == 0) { cp = '?'; k = 1; }
        i += k;
        if (cp == '|' && nparts < 3) { nparts++; continue; }
        w = nparts - 1;
        if (cp == '#' && wp_margin_date_at(src, span.length, i - k)) {
            char date[24];
            u32 dn = wp_margin_today(date, sizeof(date));
            for (j = 0; j < dn; j++) {
                if (plen[w] < PRN_MAX_COLS) part[w][plen[w]++] = (u8)date[j];
            }
            i++;   /* the D */
            continue;
        }
        if (cp == '#') {
            for (j = nlen; j > 0; j--) {
                if (plen[w] < PRN_MAX_COLS) part[w][plen[w]++] = (u8)num[j - 1];
            }
            continue;
        }
        e = encode_cp(s, cp == '\t' ? ' ' : cp, enc, NULL);
        for (j = 0; j < e; j++) {
            if (plen[w] < PRN_MAX_COLS) part[w][plen[w]++] = enc[j];
        }
    }

    memset(s->hb, ' ', s->cols);
    memset(s->ja, 0, s->cols);   /* the space between the parts stays plain */
    {
        /* Which slot each part fills: one part is the centre. */
        u32 slot_of[3];
        if (nparts == 1)      { slot_of[0] = 1; }
        else if (nparts == 2) { slot_of[0] = 0; slot_of[1] = 2; }
        else                  { slot_of[0] = 0; slot_of[1] = 1; slot_of[2] = 2; }
        for (i = 0; i < nparts; i++) {
            u32 n = plen[i] > s->cols ? s->cols : plen[i];
            u32 at = slot_of[i] == 0 ? 0
                   : slot_of[i] == 1 ? (s->cols - n) / 2u
                   : s->cols - n;
            const wp_char_style *cs = style[i] != 0 ? wp_document_cstyle_get(s->doc, style[i]) : NULL;
            u8 look = cs != NULL ? style_attr(cs) : 0;
            memcpy(s->hb + at, part[i], n);
            memset(s->ja + at, look, n);
        }
    }
    drv_line(s, s->hb, s->ja, s->cols);
}

static void blank_lines(prn_state *s, u32 n)
{
    while (n-- > 0) drv_blank(s);
}

static void begin_page(prn_state *s)
{
    u32 hrow = s->top / 2u;

    if (s->sec->header_dist > 0 && s->top > 0) {   /* so far from the paper's edge, in whole lines */
        hrow = twips_to(s->sec->header_dist, s->lpi);
        if (hrow > s->top - 1u) hrow = s->top - 1u;
    }

    if (s->page_no == 0) drv_begin_doc(s);   /* with the first page: no pages, no bytes */
    s->page_no++;
    s->muted = (wp_bool)(s->opt->driver != WP_PRN_POSTSCRIPT &&
                         ((s->opt->from_page != 0 && s->page_no < s->opt->from_page) ||
                          (s->opt->to_page != 0 && s->page_no > s->opt->to_page)));
    if (s->muted) {
        s->kept_attr = s->cur_attr;
        s->kept_greek = s->greek_assigned;
        s->kept_cyr = s->cyr_assigned;
        s->kept_w = s->sent_w;
        s->kept_h = s->sent_h;
    } else {
        s->printed++;
    }
    s->sec_pages++;
    s->bare = (wp_bool)(s->sec->title_page && s->sec_pages == 1);
    s->page_open = WP_TRUE;
    s->row = 0;
    s->pending = 0;
    drv_begin_page(s);
    if (s->sec->header.length > 0 && s->top > 0 && !s->bare) {
        blank_lines(s, hrow);
        put_margin_line(s, s->sec->header, s->sec->header_style);
        blank_lines(s, s->top - hrow - 1);
    } else {
        blank_lines(s, s->top);
    }
}

static void end_page(prn_state *s)
{
    if (!s->page_open) return;
    if (s->sec->footer.length > 0 && s->bottom > 0 && !s->bare) {
        u32 above = (s->bottom - 1u) / 2u;
        if (s->sec->footer_dist > 0) {
            u32 below = twips_to(s->sec->footer_dist, s->lpi);
            above = below >= s->bottom ? 0u : s->bottom - 1u - below;
        }
        blank_lines(s, s->body - s->row + above);
        put_margin_line(s, s->sec->footer, s->sec->footer_style);
    }
    drv_end_page(s);
    if (s->muted) {
        s->cur_attr = s->kept_attr;
        s->greek_assigned = s->kept_greek;
        s->cyr_assigned = s->kept_cyr;
        s->sent_w = s->kept_w;
        s->sent_h = s->kept_h;
        s->muted = WP_FALSE;
    }
    s->page_open = WP_FALSE;
    s->pending = 0;
    s->space_acc = 0;
}

/* Spacing owed before the next text line. At the top of a page it is
   dropped, as a word processor drops a paragraph's space before there. */
static void add_space(prn_state *s, i32 twips)
{
    if (twips <= 0) return;
    s->space_acc += twips;
    while (s->space_acc >= s->line_twips) {
        s->space_acc -= s->line_twips;
        s->pending++;
    }
}

static void emit_text_line(prn_state *s, const u8 *text, const u8 *attr, u32 len)
{
    if (s->capturing) {
        if (s->cap_line < PRN_CAP_LINES) {
            u32 at = s->cap_line * (PRN_MAX_COLS + 1u) + s->cap_col;
            if (s->cap_col + len > PRN_MAX_COLS) len = s->cap_col < PRN_MAX_COLS ? PRN_MAX_COLS - s->cap_col : 0;
            memcpy(s->cap_text + at, text, len);
            memcpy(s->cap_attr + at, attr, len);
            s->cap_line++;
            if (s->cap_line > s->cap_max) s->cap_max = s->cap_line;
        }
        s->pending = 0;   /* spacing inside a cell is not printed (a first cut) */
        return;
    }
    if (s->page_open && s->row >= s->body) end_page(s);
    if (!s->page_open) begin_page(s);
    if (s->row > 0) {
        while (s->pending > 0 && s->row < s->body) {
            drv_blank(s);
            s->row++;
            s->pending--;
        }
        if (s->row >= s->body) {
            end_page(s);
            begin_page(s);
        }
    }
    s->pending = 0;
    drv_line(s, text, attr, len);
    s->row++;
}

/* ---- Paragraphs ------------------------------------------------------ */

/* Justifies lb[start..start+len) to `width` by widening its word gaps,
   leading spaces left alone. Returns the new length. */
static u32 justify_line(prn_state *s, u32 start, u32 len, u32 width)
{
    u8 *tmp = s->jb, *tmpa = s->ja;
    u8 *t = s->lb + start, *ta = s->la + start;
    u32 i, gaps = 0, extra, lead = 0, n = 0, g = 0;

    while (len > 0 && t[len - 1] == ' ') len--;
    if (len >= width) return len;
    while (lead < len && t[lead] == ' ') lead++;
    for (i = lead; i < len; i++) {
        if (t[i] == ' ' && t[i - 1] != ' ') gaps++;
    }
    if (gaps == 0) return len;
    extra = width - len;

    for (i = 0; i < len; i++) {
        tmpa[n] = ta[i];
        tmp[n++] = t[i];
        if (i >= lead && t[i] == ' ' && t[i - 1] != ' ') {
            /* This gap's share: the extra spread evenly, earlier gaps
               taking the remainder, in the gap's own style (an underline
               stays unbroken). */
            u32 share = extra / gaps + (g < extra % gaps ? 1u : 0u);
            while (share-- > 0) { tmpa[n] = ta[i]; tmp[n++] = ' '; }
            g++;
        }
    }
    memcpy(t, tmp, n);
    memcpy(ta, tmpa, n);
    return n;
}

/* The column the next stop is at, and its leader (*leader). */
static u32 tab_col(const prn_state *s, const wp_para_style *ps, u32 col, u8 *leader)
{
    u32 i, step;

    *leader = (u8)WP_LEADER_NONE;
    if (ps != NULL) {
        for (i = 0; i < ps->tab_count; i++) {
            u32 at = twips_to(ps->tab_pos[i], s->cpi);
            if (at > col) { *leader = ps->tab_leader[i]; return at; }
        }
    }
    step = twips_to(WP_DEFAULT_TAB_TWIPS, s->cpi);
    if (step < 1) step = 1;
    return (col / step + 1u) * step;
}

/* ---- Borders ---------------------------------------------------------

   A paragraph's border drawn in the grid, as a word processor drew one
   on a dot-matrix printer: its left and right rules a column clear of
   the text on every line, the top and bottom rules lines of their own.
   Code page 437's box-drawing characters where the printer takes them
   (plain and Epson on the ST and DOS; PCL's PC-8 set is the same), else
   + - | (= for double, # for thick). Not printed: shading, and the side
   rules on blank lines of spacing inside a box of several paragraphs. */
static void border_begin(prn_state *s, const wp_para_style *ps)
{
    static const u8 box437[3][6] = {
        { 0xB3, 0xC4, 0xDA, 0xBF, 0xC0, 0xD9 },   /* single */
        { 0xBA, 0xCD, 0xC9, 0xBB, 0xC8, 0xBC },   /* double */
        { 0xDB, 0xDB, 0xDB, 0xDB, 0xDB, 0xDB }    /* thick: full blocks */
    };
    static const u8 boxascii[3][6] = {
        { '|', '-', '+', '+', '+', '+' },
        { '|', '=', '+', '+', '+', '+' },
        { '#', '#', '#', '#', '#', '#' }
    };
    const u8 *r;
    u32 left, right, limit, gap;
    u8 k;

    s->bsides = ps != NULL ? ps->border_sides : 0;
    if (s->bsides == 0) return;
    k = ps->border_kind < 3 ? ps->border_kind : 0;
    r = s->opt->codepage == 437 ? box437[k] : boxascii[k];
    s->rv = r[0]; s->rh = r[1]; s->rtl = r[2]; s->rtr = r[3]; s->rbl = r[4]; s->rbr = r[5];
    left = twips_to(ps->indent_left, s->cpi);
    right = twips_to(ps->indent_right, s->cpi);
    limit = s->cols > right ? s->cols - right : 1;
    gap = twips_to(ps->border_space, s->cpi);
    s->bl = left > gap ? left - gap - 1u : 0;
    s->br = limit + gap;
    if (s->br > PRN_MAX_COLS - 1u) s->br = PRN_MAX_COLS - 1u;
}

/* A line of its own across the box: the top rule or the bottom. */
static void border_rule_line(prn_state *s, wp_bool top)
{
    u32 c;

    memset(s->lb, ' ', s->bl);
    memset(s->la, 0, s->br + 1u);
    for (c = s->bl; c <= s->br; c++) s->lb[c] = s->rh;
    if (s->bsides & WP_BORDER_LEFT) s->lb[s->bl] = top ? s->rtl : s->rbl;
    if (s->bsides & WP_BORDER_RIGHT) s->lb[s->br] = top ? s->rtr : s->rbr;
    emit_text_line(s, s->lb, s->la, s->br + 1u);
}

/* The side rules on a text line in lb[0..*len), which grows to reach
   the right rule. */
static void border_sides_on(prn_state *s, u32 *len)
{
    if (s->bsides & WP_BORDER_LEFT) {
        if (s->bl < *len && s->lb[s->bl] != ' ') return;   /* no room left of the text */
        if (s->bl >= *len) { memset(s->lb + *len, ' ', s->bl + 1u - *len); memset(s->la + *len, 0, s->bl + 1u - *len); *len = s->bl + 1u; }
        s->lb[s->bl] = s->rv;
    }
    if (s->bsides & WP_BORDER_RIGHT) {
        if (s->br >= *len) {
            memset(s->lb + *len, ' ', s->br - *len);
            memset(s->la + *len, 0, s->br + 1u - *len);
            *len = s->br + 1u;
        }
        s->lb[s->br] = s->rv;
    }
}

/* One line ready in lb[0..len): aligned, then sent. */
static void finish_line(prn_state *s, const wp_para_style *ps, u32 start,
                        u32 len, u32 limit, wp_bool last, wp_bool has_tab)
{
    u32 align = ps != NULL ? ps->align : WP_ALIGN_LEFT;

    while (len > start && s->lb[len - 1] == ' ') len--;
    if (!has_tab && len > start && len < limit
        && (align == WP_ALIGN_CENTER || align == WP_ALIGN_RIGHT)) {
        u32 shift = align == WP_ALIGN_RIGHT ? limit - len : (limit - len) / 2u;
        memmove(s->lb + start + shift, s->lb + start, len - start);
        memmove(s->la + start + shift, s->la + start, len - start);
        memset(s->lb + start, ' ', shift);
        memset(s->la + start, 0, shift);
        len += shift;
    } else if (!has_tab && !last && align == WP_ALIGN_JUSTIFY && len > start) {
        len = start + justify_line(s, start, len - start, limit - start);
    }
    if (s->bsides & (WP_BORDER_LEFT | WP_BORDER_RIGHT)) border_sides_on(s, &len);
    emit_text_line(s, s->lb, s->la, len);
}

static i32 line_extra_twips(const prn_state *s, const wp_para_style *ps)
{
    if (ps == NULL || ps->line_spacing == 0) return 0;
    if (ps->line_spacing > 0) {
        return (i32)(((long)ps->line_spacing - 240L) * s->line_twips / 240L);
    }
    return -ps->line_spacing > s->line_twips ? -ps->line_spacing - s->line_twips : 0;
}

/* text[0..len) is the paragraph in printer bytes, attr[] their styles. */
static void print_text(prn_state *s, const wp_para_style *ps, const u8 *text,
                       const u8 *attr, u32 len)
{
    i32 il = ps != NULL ? ps->indent_left : 0;
    i32 ir = ps != NULL ? ps->indent_right : 0;
    i32 ifirst = ps != NULL ? ps->indent_first : 0;
    u32 left = twips_to(il, s->cpi);
    u32 first = twips_to(il + ifirst, s->cpi);
    u32 right = twips_to(ir, s->cpi);
    u32 limit = s->cols > right ? s->cols - right : 1;
    i32 extra = line_extra_twips(s, ps);
    u32 i = 0, start, col, brk_src = 0, brk_col = 0;
    wp_bool have_brk = WP_FALSE, has_tab = WP_FALSE;

    if (left >= limit) left = limit - 1;
    if (first >= limit) first = limit - 1;
    start = first;
    memset(s->lb, ' ', start);
    memset(s->la, 0, start);
    col = start;

    if (len == 0) {
        u32 n = 0;
        if (s->bsides & (WP_BORDER_LEFT | WP_BORDER_RIGHT)) border_sides_on(s, &n);
        emit_text_line(s, s->lb, s->la, n);
        return;
    }

    while (i < len) {
        u8 c = text[i];
        u32 unit = PRN_A_WIDE_OF(attr[i]) && i + 1 < len ? 2u : 1u;

        /* Japanese breaks between its characters (cjkbreak.h). */
        if (col > start && i > 0 && (unit == 2u || PRN_A_WIDE_OF(attr[i - 1]))) {
            u32 was = PRN_A_WIDE_OF(attr[i - 1]) && i > 1 ? wide_cp(text + i - 2) : text[i - 1];
            if (wp_cjk_break_between(was, unit == 2u ? wide_cp(text + i) : c)) {
                brk_src = i; brk_col = col; have_brk = WP_TRUE;
            }
        }
        if (c == ' ') {
            if (col < limit) { s->la[col] = attr[i]; s->lb[col++] = ' '; }
            i++;
            brk_src = i; brk_col = col; have_brk = WP_TRUE;
            continue;
        }
        if (c == '\t') {
            u8 leader;
            u32 to = tab_col(s, ps, col, &leader);
            if (to <= limit) {
                /* A leader (M30 T30.5) fills the gap a column clear of
                   the text each side. */
                u8 fill = wp_tab_leader_char(leader);
                u32 from = col;
                while (col < to) {
                    s->la[col] = 0;
                    s->lb[col] = (fill != 0 && col > from && col + 1 < to) ? fill : (u8)' ';
                    col++;
                }
                has_tab = WP_TRUE;
                i++;
                brk_src = i; brk_col = col; have_brk = WP_TRUE;
                continue;
            }
            /* A tab past the line's end breaks it. */
            finish_line(s, ps, start, col, limit, WP_FALSE, has_tab);
            add_space(s, extra);
            i++;
        } else if (col + unit <= limit || (unit == 2u && col == start && col < limit)) {
            while (unit-- > 0 && col < PRN_MAX_COLS) {
                s->la[col] = attr[i];
                s->lb[col++] = text[i++];
            }
            continue;
        } else if (have_brk && brk_col > start) {
            finish_line(s, ps, start, brk_col, limit, WP_FALSE, has_tab);
            add_space(s, extra);
            i = brk_src;
        } else {
            /* A word wider than the line is cut. */
            finish_line(s, ps, start, col, limit, WP_FALSE, has_tab);
            add_space(s, extra);
        }

        /* The next line, its leading spaces dropped. */
        while (i < len && text[i] == ' ') i++;
        start = left;
        memset(s->lb, ' ', start);
        memset(s->la, 0, start);
        col = start;
        have_brk = WP_FALSE;
        has_tab = WP_FALSE;
        if (i >= len) return;
    }
    finish_line(s, ps, start, col, limit, WP_TRUE, has_tab);
    add_space(s, extra);
}

/* ---- Drawings in PostScript ------------------------------------------

   A drawing (drawing.h) goes to a PostScript printer as paths, at its
   size, in whole lines of the grid on one page (the next, where this
   one has no room): the renderer flattens it in tenths of a point, y
   down from the box's top, and each polyline is stroked and each
   polygon filled in its colour. The other printers print "[Picture]". */

static void ps_rgb(prn_state *s, const u8 *rgb)
{
    u32 k;
    for (k = 0; k < 3; k++) { put_num(s, (long)rgb[k]); put_str(s, " 255 div "); }
    put_str(s, "setrgbcolor\n");
}

static void ps_path(prn_state *s, const i32 *xy, u16 n)
{
    u16 i;
    put_str(s, "newpath ");
    for (i = 0; i < n; i++) {
        put_num(s, (long)xy[i * 2]); put_str(s, " ");
        put_num(s, (long)xy[i * 2 + 1]); put_str(s, i == 0 ? " moveto\n" : " lineto\n");
    }
}

static void ps_line(void *user, const i32 *xy, u16 n, i32 width, const u8 *rgb)
{
    prn_state *s = (prn_state *)user;
    ps_rgb(s, rgb);
    put_num(s, (long)width); put_str(s, " setlinewidth 1 setlinecap 1 setlinejoin\n");
    ps_path(s, xy, n);
    put_str(s, "stroke\n");
}

static void ps_fill(void *user, const i32 *xy, u16 n, const u8 *rgb)
{
    prn_state *s = (prn_state *)user;
    ps_rgb(s, rgb);
    ps_path(s, xy, n);
    put_str(s, "closepath eofill\n");
}

static void ps_drawing(prn_state *s, const wp_para_style *ps, const wp_image_desc *d)
{
    long lh = 720L / (long)s->lpi;
    long w = (long)d->display_width_twips / 2, h = (long)d->display_height_twips / 2;
    long col = ((long)s->sec->page_width - s->sec->margin_left - s->sec->margin_right) / 2;
    long x0 = (long)s->sec->margin_left / 2, ytop;
    u32 lines = (u32)((d->display_height_twips + s->line_twips - 1) / s->line_twips), i;
    wp_drawing_sink sink;

    if (lines < 1) lines = 1;
    if (lines > s->body) lines = s->body;
    if (s->page_open && s->row > 0 && s->row + s->pending + lines > s->body) end_page(s);
    if (!s->page_open) begin_page(s);
    if (s->row > 0) {
        while (s->pending > 0 && s->row < s->body) { drv_blank(s); s->row++; s->pending--; }
    }
    s->pending = 0;
    if (ps != NULL) {
        x0 += (long)ps->indent_left / 2;
        if (ps->align == (u8)WP_ALIGN_CENTER) x0 += (col - w) / 2;
        else if (ps->align == (u8)WP_ALIGN_RIGHT) x0 += col - w;
    }
    ytop = (long)s->sec->page_height / 2 - (long)s->prow * lh;
    put_str(s, "gsave "); put_tenths(s, x0); put_str(s, " "); put_tenths(s, ytop);
    put_str(s, " translate 0.1 -0.1 scale\n");
    sink.user = s;
    sink.line = ps_line;
    sink.fill = ps_fill;
    sink.text = NULL;   /* the character grid prints no drawing text */
    sink.hatch_x = sink.hatch_y = 60;   /* tenths of a point: as drawpaint.c's */
    (void)wp_drawing_render_image(s->doc, d, 0, 0, (i32)w, (i32)h, &sink);
    put_str(s, "grestore\n");
    for (i = 0; i < lines; i++) { drv_blank(s); s->row++; }
}

static void print_paragraph(prn_state *s, const wp_paragraph *para, u8 *buf, u8 *abuf)
{
    const wp_para_style *ps = wp_document_pstyle_get(s->doc, para->style);
    u32 n = 0;
    u16 ri;

    if (ps != NULL && ps->page_break_before == WP_BREAK_PAGE && s->page_open && s->row > 0 && !s->capturing) {
        end_page(s);
    }
    if (ps != NULL && s->page_open && s->row > 0) add_space(s, ps->space_before);

    if (para->kind == WP_PARA_IMAGE && s->opt->driver == WP_PRN_POSTSCRIPT && !s->capturing) {
        const wp_image_desc *d = wp_document_image_get(s->doc, para->image);
        if (d != NULL && WP_IMAGE_IS_DRAWING(d)) {
            ps_drawing(s, ps, d);
            if (ps != NULL) add_space(s, ps->space_after);
            return;
        }
    }
    if (para->kind == WP_PARA_IMAGE) {
        static const u8 pic[] = "[Picture]";
        memcpy(buf, pic, sizeof(pic) - 1);
        n = sizeof(pic) - 1;
        memset(abuf, 0, n);
    } else {
        for (ri = 0; ri < para->run_count; ri++) {
            const wp_run *run = &para->runs[ri];
            const wp_char_style *cs = wp_document_cstyle_get(s->doc, run->style);
            u8 a = cs != NULL ? style_attr(cs) : 0;
            n += encode_text(s, wp_strpool_get(&s->doc->strings, run->text),
                             run->text.length, buf + n, abuf + n, a);
        }
    }
    border_begin(s, ps);
    if (s->bsides & WP_BORDER_TOP) border_rule_line(s, WP_TRUE);
    print_text(s, ps, buf, abuf, n);
    if (s->bsides & WP_BORDER_BOTTOM) border_rule_line(s, WP_FALSE);
    s->bsides = 0;
    if (ps != NULL) add_space(s, ps->space_after);
}

/* ---- Tables ------------------------------------------------------------

   A table row laid out in the grid (docs/formats/prn.md, "Tables"):
   each cell's paragraphs at the cell's width, into its own columns of
   the capture lines, then the row printed a line at a time with a rule
   at each cell edge -- code page 437's box drawing where the printer
   takes it, else + - | -- and rule lines above each row and below the
   table. A row that does not fit the page's rest starts the next page. */

/* A table rule line: top (┌┬┐), between rows (├┼┤) or bottom (└┴┘). */
static void table_rule_line(prn_state *s, const u32 *edge, u32 n, int which)
{
    static const u8 b437[3][4] = {
        { 0xDA, 0xC2, 0xBF, 0xC4 },   /* top: left, junction, right, horizontal */
        { 0xC3, 0xC5, 0xB4, 0xC4 },   /* middle */
        { 0xC0, 0xC1, 0xD9, 0xC4 }    /* bottom */
    };
    const u8 *g = b437[which];
    wp_bool ascii = (wp_bool)(s->opt->codepage != 437);
    u32 c, k, end = edge[n];

    memset(s->lb, ' ', end + 1u);
    memset(s->la, 0, end + 1u);
    for (c = edge[0]; c <= end; c++) s->lb[c] = ascii ? (u8)'-' : g[3];
    for (k = 0; k <= n; k++) {
        u8 ch = k == 0 ? g[0] : k == n ? g[2] : g[1];
        s->lb[edge[k]] = ascii ? (u8)'+' : ch;
    }
    emit_text_line(s, s->lb, s->la, end + 1u);
}

static void print_row(prn_state *s, const wp_section *sec, u32 first, u32 last,
                      wp_bool first_row, wp_bool last_row, u8 *buf, u8 *abuf)
{
    const wp_table_row *row = wp_document_trow_get(s->doc, sec->paras[first].trow);
    u32 edge[WP_MAX_CELLS + 1], n = 0, k, pi, i, lines, gap, saved_cols = s->cols;
    wp_bool ruled = WP_FALSE;
    u8 v = s->opt->codepage == 437 ? 0xB3 : (u8)'|';

    if (row == NULL) return;
    if (s->cap_text == NULL) {
        u32 size = PRN_CAP_LINES * (PRN_MAX_COLS + 1u);
        s->cap_text = (u8 *)mem_alloc(size);
        s->cap_attr = (u8 *)mem_alloc(size);
        if (s->cap_text == NULL || s->cap_attr == NULL) { s->st = WP_NOMEM; return; }
    }
    for (pi = first; pi <= last; pi++) if (sec->paras[pi].tflags & WP_TCELL_END) n++;
    if (n == 0) n = 1;
    if (n > WP_MAX_CELLS) n = WP_MAX_CELLS;
    for (k = 0; k <= n; k++) {
        i32 l, r;
        wp_table_cell_edges(row, k < n ? k : n - 1, &l, &r);
        edge[k] = twips_to(k < n ? l : r, s->cpi);
        if (edge[k] > PRN_MAX_COLS - 2u) edge[k] = PRN_MAX_COLS - 2u;
        if (k > 0 && edge[k] <= edge[k - 1] + 1u) edge[k] = edge[k - 1] + 2u;
    }
    for (k = 0; k < n && k < row->cell_count; k++) if (row->cell_borders[k]) ruled = WP_TRUE;
    gap = twips_to(row->gap, s->cpi);

    memset(s->cap_text, ' ', PRN_CAP_LINES * (PRN_MAX_COLS + 1u));
    memset(s->cap_attr, 0, PRN_CAP_LINES * (PRN_MAX_COLS + 1u));
    s->cap_max = 0;
    pi = first;
    for (k = 0; k < n && pi <= last; k++) {
        u32 tc = edge[k] + (ruled ? 1u : 0u) + gap;
        u32 w = edge[k + 1] > tc + gap ? edge[k + 1] - tc - gap : 1u;
        s->cap_col = tc;
        s->cap_line = 0;
        s->cols = w;
        s->capturing = WP_TRUE;
        for (; pi <= last; pi++) {
            print_paragraph(s, &sec->paras[pi], buf, abuf);
            if (sec->paras[pi].tflags & WP_TCELL_END) { pi++; break; }
        }
    }
    s->capturing = WP_FALSE;
    s->cols = saved_cols;
    s->pending = 0;
    s->space_acc = 0;

    lines = s->cap_max > 0 ? s->cap_max : 1u;
    if (s->page_open && s->row > 0 && s->row + lines + (ruled ? 1u : 0u) > s->body) end_page(s);
    if (ruled) table_rule_line(s, edge, n, first_row ? 0 : 1);
    for (i = 0; i < lines && s->st == WP_OK; i++) {
        u32 len = edge[n] + 1u;
        memcpy(s->lb, s->cap_text + i * (PRN_MAX_COLS + 1u), len);
        memcpy(s->la, s->cap_attr + i * (PRN_MAX_COLS + 1u), len);
        if (ruled) for (k = 0; k <= n; k++) { s->lb[edge[k]] = v; s->la[edge[k]] = 0; }
        emit_text_line(s, s->lb, s->la, len);
    }
    if (ruled && last_row) table_rule_line(s, edge, n, 2);
}

wp_status format_prn_export(const wp_document *doc, const wp_prn_options *opt_in,
                            wp_prn_write_fn write, void *user, u32 *out_pages)
{
    prn_state *s;
    u8 *buf = NULL, *abuf = NULL;
    wp_prn_options optc;
    const wp_prn_options *opt = &optc;
    u32 cap = 16, si, pi;
    wp_status st;

    if (out_pages != NULL) *out_pages = 0;
    if (doc == NULL || opt_in == NULL || write == NULL) return WP_ERR;
    optc = *opt_in;
    if (optc.driver == WP_PRN_POSTSCRIPT) {
        optc.codepage = 1252;   /* the prolog's ISO Latin-1 encoding */
        optc.crlf = WP_FALSE;
    }

    /* The paragraph buffer: 3 printer bytes a source byte at most. */
    for (si = 0; si < doc->section_count; si++) {
        const wp_section *sec = &doc->sections[si];
        for (pi = 0; pi < sec->para_count; pi++) {
            const wp_paragraph *para = &sec->paras[pi];
            u32 n = 0;
            u16 ri;
            for (ri = 0; ri < para->run_count; ri++) n += para->runs[ri].text.length;
            if (n * 3u + 16u > cap) cap = n * 3u + 16u;
        }
    }

    /* The state is a heap block: its line buffers are past what the
       Amiga's 4 KB stack can spare. */
    s = (prn_state *)mem_alloc((u32)sizeof(prn_state));
    if (s == NULL) return WP_NOMEM;
    buf = (u8 *)mem_alloc(cap);
    abuf = (u8 *)mem_alloc(cap);
    if (buf == NULL || abuf == NULL) {
        if (buf != NULL) mem_free(buf);
        if (abuf != NULL) mem_free(abuf);
        mem_free(s);
        return WP_NOMEM;
    }

    memset(s, 0, sizeof(*s));
    s->doc = doc;
    s->opt = opt;
    s->write = write;
    s->user = user;
    s->st = WP_OK;
    s->cpi = opt->cpi != 0 ? opt->cpi : 10u;
    s->lpi = opt->lpi != 0 ? opt->lpi : 6u;
    s->line_twips = (i32)(1440u / s->lpi);
    s->sent_w = s->sent_h = -1;

    for (si = 0; si < doc->section_count && s->st == WP_OK; si++) {
        const wp_section *sec = &doc->sections[si];
        if (sec->para_count == 0) continue;
        end_page(s);                /* a section begins a page */
        set_section(s, sec);
        for (pi = 0; pi < sec->para_count && s->st == WP_OK; pi++) {
            if (sec->paras[pi].trow != 0) {
                /* A table row: up to its end, or the table's. */
                u32 last = pi;
                while (last + 1 < sec->para_count && !(sec->paras[last].tflags & WP_TROW_END) &&
                       sec->paras[last + 1].trow != 0) last++;
                print_row(s, sec, pi, last, (wp_bool)(pi == 0 || sec->paras[pi - 1].trow == 0),
                          (wp_bool)(last + 1 >= sec->para_count || sec->paras[last + 1].trow == 0),
                          buf, abuf);
                pi = last;
                continue;
            }
            print_paragraph(s, &sec->paras[pi], buf, abuf);
        }
    }
    end_page(s);
    if (s->page_no > 0) drv_end_doc(s);

    st = s->st;
    if (out_pages != NULL && st == WP_OK) *out_pages = s->printed;
    if (s->cap_text != NULL) mem_free(s->cap_text);
    if (s->cap_attr != NULL) mem_free(s->cap_attr);
    wp_ps_wide_free(&s->wide);
    mem_free(abuf);
    mem_free(buf);
    mem_free(s);
    return st;
}
