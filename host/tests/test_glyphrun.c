/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "test.h"
#include "glyphrun.h"

/* retroplat's Greek glyphs (glyphrun.h): spaced by cell beside a
   monospaced face, by ink beside a proportional one. */

static u8 glyph_of(u32 cp)
{
    const rp_gk_char *e = rp_gk_find(cp);
    return (u8)(e != NULL && e->glyph != 0 ? e->glyph - 1 : 0);
}

/* Beside a proportional face an iota took a whole 8-column cell and
   left a gap in the word on paper (NB15, 2026-11-28); by ink it is its
   five inked columns and one blank. An alpha, inked across seven
   columns, is as wide either way. */
void test_glyphrun_prop_advance_is_ink(void)
{
    rp_gk_geom gm;
    u8 iota = glyph_of(0x03B9), alpha = glyph_of(0x03B1);

    rp_gk_screen_geometry(16, &gm);
    ASSERT_EQ_U32((u32)gm.w8, 8);
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 8);
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, alpha), 8);
    gm.prop = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 6);
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, alpha), 8);
    gm.thin = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 6);
    /* Twice the scale, twice the width. */
    rp_gk_screen_geometry(32, &gm);
    gm.prop = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_gk_advance_px(&gm, iota), 12);
}

static i32 fixed_text(void *ctx, const char *bytes, u32 n, i32 x, i32 y, wp_bool draw)
{
    (void)ctx; (void)bytes; (void)x; (void)y; (void)draw;
    return (i32)n * 5;
}

static u8 ascii_native(void *ctx, u32 cp)
{
    (void)ctx;
    return (u8)(cp < 0x80 ? cp : 0);
}

/* A measured run: "aιι" is the face's 5 and two glyphs. */
void test_glyphrun_prop_run_width(void)
{
    static const u8 text[] = { 'a', 0xCE, 0xB9, 0xCE, 0xB9 };
    rp_glyphrun_face face;

    face.text = fixed_text;
    face.native = ascii_native;
    face.ctx = NULL;
    face.cellh = 16;
    face.cap = 0;
    face.glyph_dy = 0;
    face.thin = WP_FALSE;
    face.prop = WP_FALSE;
    face.style = 0;
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 21);
    face.prop = WP_TRUE;
    ASSERT_EQ_U32((u32)rp_glyphrun_text(NULL, &face, 0, 0, text, sizeof(text), 0, 0, 0), 17);
}
