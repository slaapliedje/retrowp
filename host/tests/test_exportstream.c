/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The streaming exporters (exportsink.h) Save writes through: the bytes
   are the buffered exporters' to the byte, a failing write stops the
   export and is answered, and Save no longer needs a block the size of
   the file. */
#include "test.h"
#include "format_rtf.h"
#include "format_txt.h"
#include "format_md.h"
#include "exportsink.h"
#include "mem_host.h"

#include <stdio.h>
#include <string.h>

#define ES_SHEET "host/tests/fixtures/CHARSHT.RTF"

typedef struct { u8 buf[131072]; u32 n; u32 calls; u32 fail_at; u32 biggest; } es_out;
static es_out g_es;
static u8 g_es_in[65536];
static u8 g_es_whole[131072];

static wp_status es_put(void *user, const u8 *b, u32 n)
{
    es_out *o = (es_out *)user;
    o->calls++;
    if (o->fail_at != 0 && o->calls >= o->fail_at) return WP_ERR;
    if (n > o->biggest) o->biggest = n;
    if (o->n + n <= sizeof(o->buf)) memcpy(o->buf + o->n, b, n);
    o->n += n;
    return WP_OK;
}

static wp_bool es_sheet(wp_document *doc)
{
    FILE *f = fopen(ES_SHEET, "rb");
    u32 len;
    if (f == NULL) return WP_FALSE;
    len = (u32)fread(g_es_in, 1, sizeof(g_es_in), f);
    fclose(f);
    return (wp_bool)(format_rtf_import(g_es_in, len, doc) == WP_OK);
}

static void es_reset(void)
{
    memset(&g_es, 0, sizeof(g_es) - sizeof(g_es.buf));
    g_es.n = g_es.calls = g_es.fail_at = g_es.biggest = 0;
}

/* Each format, streamed, is the buffered export byte for byte, and comes
   in pieces no bigger than the 512-byte staging buffer. */
void test_exportstream_matches_the_buffered_export(void)
{
    wp_document doc;
    u32 n = 0, m = 0;

    ASSERT_TRUE(es_sheet(&doc));

    es_reset();
    ASSERT_TRUE(format_rtf_export(&doc, g_es_whole, sizeof(g_es_whole), &n) == WP_OK);
    ASSERT_TRUE(format_rtf_export_stream(&doc, NULL, es_put, &g_es, &m) == WP_OK);
    ASSERT_EQ_U32(m, n);
    ASSERT_EQ_U32(g_es.n, n);
    ASSERT_TRUE(memcmp(g_es.buf, g_es_whole, n) == 0);
    ASSERT_TRUE(g_es.calls > 1 && g_es.biggest <= 512u);

    es_reset();
    ASSERT_TRUE(format_txt_export(&doc, g_es_whole, sizeof(g_es_whole), &n) == WP_OK);
    ASSERT_TRUE(format_txt_export_stream(&doc, es_put, &g_es, &m) == WP_OK);
    ASSERT_EQ_U32(m, n);
    ASSERT_EQ_U32(g_es.n, n);
    ASSERT_TRUE(memcmp(g_es.buf, g_es_whole, n) == 0);

    es_reset();
    ASSERT_TRUE(format_md_export(&doc, g_es_whole, sizeof(g_es_whole), &n) == WP_OK);
    ASSERT_TRUE(format_md_export_stream(&doc, es_put, &g_es, &m) == WP_OK);
    ASSERT_EQ_U32(m, n);
    ASSERT_EQ_U32(g_es.n, n);
    ASSERT_TRUE(memcmp(g_es.buf, g_es_whole, n) == 0);

    wp_document_free(&doc);
}

/* A write that fails (a full disk) stops the export: nothing more is
   offered after it, and the export answers the failure. */
void test_exportstream_stops_at_a_failing_write(void)
{
    wp_document doc;

    ASSERT_TRUE(es_sheet(&doc));
    es_reset();
    g_es.fail_at = 3;
    ASSERT_TRUE(format_rtf_export_stream(&doc, NULL, es_put, &g_es, NULL) == WP_ERR);
    ASSERT_EQ_U32(g_es.calls, 3);
    ASSERT_EQ_U32(g_es.n, 2u * 512u);

    /* The buffer is free again for the next export. */
    es_reset();
    ASSERT_TRUE(format_txt_export_stream(&doc, es_put, &g_es, NULL) == WP_OK);
    wp_document_free(&doc);
}
