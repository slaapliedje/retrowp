# Host build. engine/, offload/transport/, and services/ are portable C89
# and build under strict flags; platform/*, offload/gateway/, and host/*
# are host-only tooling and may use POSIX freely, under relaxed flags.
# See CLAUDE.md for the rules this enforces.

CC ?= cc

# Header-dependency tracking. Without this, `make` rebuilds an object only
# when its own .c changes -- never when a header it includes changes -- so
# editing a shared header silently leaves a mix of objects compiled against
# the old and new versions of it. That is not a theoretical tidiness point:
# it produced two CONFUSING FALSE FAILURES in a single session, each of
# which looked like a real defect in correct code.
#
#   - Adding two enum values to platform/common/actions.h left
#     menucheck.o holding the old WP_ACT_COUNT while actions.o had the
#     new one, so a bounds check compiled to a comparison against 17
#     while the table had 19 rows -- a host test failed on correct code.
#   - Renumbering WP_MENU_OBJ_* left atari_smoke.o sending the old index
#     for FILE_QUIT while app_shell.o's dispatch table held the new one.
#     ALL SIX TOS IMAGES plus the AFROS gate went red against a
#     completely correct menu tree.
#
# A gate that reds on correct code is worse than a slow build: it teaches
# you to distrust the one thing that catches real regressions.
#
# -MMD writes a .d beside each .o listing the headers that object really
# read (-MMD not -MD: system headers are excluded, they don't change here).
# -MP adds a phony target for each of those headers, so DELETING a header
# doesn't wedge make with "No rule to make target" -- it just rebuilds.
DEPFLAGS = -MMD -MP

# retroplat: the platform seam (platform.h, types.h, endian.h, utf8.h)
# and one backend per machine, extracted per docs/platform-extraction.md
# so other vintage-targeting apps consume the same copy instead of
# forking it. Override to build against a checkout elsewhere:
#     make RETROPLAT=/path/to/retroplat
# Header FILENAMES are unchanged by the move, so every #include "types.h"
# in engine/ still resolves -- to the shared copy, because the old file
# is gone and this directory is on the path.
RETROPLAT ?= ../retroplat


STRICT_CFLAGS  = -std=c89 -pedantic -Wall -Wextra -Werror $(DEPFLAGS)
RELAXED_CFLAGS = -Wall -Wextra $(DEPFLAGS)

INCLUDES = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/host -Iplatform/common -Ioffload/transport -Iservices/spell -Iservices/grammar -Ihost/tests -I$(GENERATED)

BUILD = build
BIN   = bin
GENERATED = build/generated

ENGINE_SRC    = $(wildcard engine/src/*.c) $(wildcard $(RETROPLAT)/src/*.c)
PLATFORM_SRC  = $(wildcard $(RETROPLAT)/backends/host/*.c)
# platform/common/ (M8.5): the action registry + app context shared by
# every backend -- see CLAUDE.md's platform/common/ layer rule. May call
# platform.h but must never #include a native header; built here under
# STRICT_CFLAGS (like ENGINE_OBJ) rather than PLATFORM_OBJ's RELAXED_CFLAGS,
# so a stray native #include breaks the host build immediately.
PLATFORM_COMMON_SRC = $(wildcard platform/common/*.c)
TRANSPORT_SRC = $(wildcard offload/transport/*.c)
SERVICES_SRC  = $(wildcard services/spell/*.c) $(wildcard services/grammar/*.c)
TEST_SRC      = $(wildcard host/tests/*.c)
GATEWAY_SRC   = $(wildcard offload/gateway/*.c)

ENGINE_OBJ    = $(patsubst engine/src/%.c,$(BUILD)/engine/%.o,$(patsubst $(RETROPLAT)/src/%.c,$(BUILD)/engine/%.o,$(ENGINE_SRC)))
PLATFORM_OBJ  = $(patsubst $(RETROPLAT)/backends/host/%.c,$(BUILD)/platform/%.o,$(PLATFORM_SRC))
PLATFORM_COMMON_OBJ = $(patsubst platform/common/%.c,$(BUILD)/platform_common/%.o,$(PLATFORM_COMMON_SRC))
TRANSPORT_OBJ = $(patsubst offload/transport/%.c,$(BUILD)/transport/%.o,$(TRANSPORT_SRC))
SERVICES_OBJ  = $(patsubst services/spell/%.c,$(BUILD)/services/%.o,$(patsubst services/grammar/%.c,$(BUILD)/services/%.o,$(SERVICES_SRC)))
TEST_OBJ      = $(patsubst host/tests/%.c,$(BUILD)/tests/%.o,$(TEST_SRC))

# offload/gateway has TWO standalone executables (each with its own
# main()), sharing gw_common.c's wire-protocol plumbing -- so unlike
# every other *_OBJ above, this can't just be "every .c in the
# directory" linked as one unit; each binary below lists its own files
# explicitly.
MOCK_GATEWAY_OBJ   = $(BUILD)/gateway/mock_gateway.o $(BUILD)/gateway/fixtures.o $(BUILD)/gateway/gw_common.o
OLLAMA_GATEWAY_OBJ = $(BUILD)/gateway/ollama_gateway.o $(BUILD)/gateway/gw_common.o $(BUILD)/gateway/http_client.o

# offload/transport (wire.c, caps_codec.c) uses endian.c's be_read*/
# be_write* helpers. endian.c has no other dependency (no mem_alloc, no
# platform.h) -- which is exactly why it moved to retroplat/src/ with the
# seam. It stays the one file the standalone gateway build links directly,
# without pulling in the rest of ENGINE_OBJ (which needs the host
# backend's mem_alloc -- unavailable here). The object path is unchanged
# by the move, so this variable is not.
ENDIAN_OBJ    = $(BUILD)/engine/endian.o

.PHONY: all test clean

all: $(BIN)/host_tests $(BIN)/mock_gateway $(BIN)/ollama_gateway

$(BIN)/host_tests: $(ENGINE_OBJ) $(PLATFORM_OBJ) $(PLATFORM_COMMON_OBJ) $(TRANSPORT_OBJ) $(SERVICES_OBJ) $(TEST_OBJ) | $(BIN)
	$(CC) $^ -o $@

$(BIN)/mock_gateway: $(MOCK_GATEWAY_OBJ) $(TRANSPORT_OBJ) $(ENDIAN_OBJ) | $(BIN)
	$(CC) $^ -o $@

# ollama_gateway (post-M6): answers OFFLOAD_THESAURUS with a real Ollama
# HTTP call (offload/gateway/http_client.c is a hand-rolled raw-socket
# HTTP/1.1 client -- no libcurl dependency) instead of mock_gateway's
# fixture table. See docs/formats/offload-protocol.md. Never part of
# `test`/`ci.sh`: LLM output isn't deterministic, and a contributor
# without Ollama installed must still be able to run the automated suite.
$(BIN)/ollama_gateway: $(OLLAMA_GATEWAY_OBJ) $(TRANSPORT_OBJ) $(ENDIAN_OBJ) | $(BIN)
	$(CC) $^ -o $@

$(BUILD)/engine/%.o: engine/src/%.c | $(BUILD)/engine
	$(CC) $(STRICT_CFLAGS) $(INCLUDES) -c $< -o $@

# The same object directory, sourced from retroplat's tree. GNU Make
# picks whichever rule's prerequisite actually exists, so the two rules
# above and below coexist without ambiguity.
$(BUILD)/engine/%.o: $(RETROPLAT)/src/%.c | $(BUILD)/engine
	$(CC) $(STRICT_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/platform/%.o: $(RETROPLAT)/backends/host/%.c | $(BUILD)/platform
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/platform_common/%.o: platform/common/%.c | $(BUILD)/platform_common
	$(CC) $(STRICT_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/transport/%.o: offload/transport/%.c | $(BUILD)/transport
	$(CC) $(STRICT_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/services/%.o: services/spell/%.c | $(BUILD)/services
	$(CC) $(STRICT_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/services/%.o: services/grammar/%.c | $(BUILD)/services
	$(CC) $(STRICT_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/tests/%.o: host/tests/%.c | $(BUILD)/tests
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) -c $< -o $@

# test_help_content.c #includes the generated help header (M8.5 Phase
# 10) -- an explicit extra prerequisite, same reasoning as app_shell.o's
# own below.
$(BUILD)/tests/test_help_content.o: $(GENERATED)/help_retrowp.h

$(BUILD)/gateway/%.o: offload/gateway/%.c | $(BUILD)/gateway
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/tools/%.o: host/tools/%.c | $(BUILD)/tools
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/engine $(BUILD)/platform $(BUILD)/platform_common $(BUILD)/transport $(BUILD)/services $(BUILD)/tests $(BUILD)/gateway $(BUILD)/tools $(GENERATED) $(BIN):
	mkdir -p $@

# gen_help_header (M8.5 Phase 10) is a standalone host executable, not a
# .o linked into another binary (unlike everything else host/tools/%.o
# above) -- it runs AT BUILD TIME to turn docs/help/*.help source files
# into generated C headers (see the tool's own comment), so both the
# host test build and the Atari cross-compile can #include the result
# as ordinary source rather than hand-duplicating help content as an
# escaped C string someone has to remember to keep in sync.
$(BUILD)/gen_help_header: host/tools/gen_help_header.c | $(BUILD)
	$(CC) $(RELAXED_CFLAGS) $< -o $@

$(GENERATED)/help_retrowp.h: docs/help/retrowp.help $(BUILD)/gen_help_header | $(GENERATED)
	$(BUILD)/gen_help_header docs/help/retrowp.help $@ g_help_source_retrowp

# gen_help_guide (M9 Phase 6): a real AmigaGuide (.guide) exporter, a
# genuine deliverable (not a spike-and-defer the way ST Guide's .HYP
# stayed, docs/help.md) since AmigaGuide needs no external compiler --
# unlike gen_help_header above, this links against the real portable
# parser (help_doc.o + strpool.o + the host stub's mem_host.o for
# mem_alloc/mem_free) instead of just copying bytes, so it walks the
# same node/line graph app_shell.c's own pager does rather than
# re-deriving the format by hand. See the tool's own file comment.
# Atari Works: RetroWP's importer scored against the specimen corpus
# (docs/formats/atariworks.md); skips where the corpus is absent.
$(BUILD)/stw2txt: host/tools/stw/stw2txt.c $(ENGINE_OBJ) $(TRANSPORT_OBJ) $(PLATFORM_OBJ) $(PLATFORM_COMMON_OBJ) $(SERVICES_OBJ) | $(BUILD)
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) $^ -o $@

$(BUILD)/stw_vs_rtf: host/tools/stw/stw_vs_rtf.c $(ENGINE_OBJ) $(TRANSPORT_OBJ) $(PLATFORM_OBJ) | $(BUILD)
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) $^ -o $@

.PHONY: stw-score
stw-score: $(BUILD)/stw2txt $(BUILD)/stw_vs_rtf
	python3 host/tools/stw/stw_score.py $(BUILD)/stw2txt $(BUILD)/stw_vs_rtf

$(BUILD)/gen_help_guide: host/tools/gen_help_guide.c $(BUILD)/platform_common/help_doc.o $(BUILD)/engine/strpool.o $(BUILD)/platform/mem_host.o | $(BUILD)
	$(CC) $(RELAXED_CFLAGS) $(INCLUDES) $^ -o $@

$(GENERATED)/retrowp.guide: docs/help/retrowp.help $(BUILD)/gen_help_guide | $(GENERATED)
	$(BUILD)/gen_help_guide docs/help/retrowp.help $@ "RetroWP Help"

# Printable keyboard reference cards, one per keybinding scheme -- the
# strip that used to sit above the function keys. Generated, never hand
# written, from the two files the app itself is built from: docs/
# keymaps.md's own reference tables and platform/common/actions.c's
# g_wp_actions[]. A hand-typed card is wrong the first time somebody
# adds a binding, and a card you cannot trust is worse than none.
#
# Python, unlike gen_help_header/gen_help_guide above. Those are C so
# they can link the real engine parsers; there is no engine parser for
# Markdown, so that reason does not apply here.
.PHONY: keycards
keycards: $(GENERATED)/keycards/index.html

$(GENERATED)/keycards/index.html: host/tools/gen_keycard.py docs/keymaps.md platform/common/actions.c | $(GENERATED)
	python3 host/tools/gen_keycard.py . $(GENERATED)/keycards

.PHONY: help-guide
# The bundled clipart (T16.5): clipart/*.WMF and CLIPART.TXT, drawn by
# clipart/tools/make_clipart.py. The results are committed; run this
# after changing a design.
.PHONY: clipart
clipart:
	python3 clipart/tools/make_clipart.py

help-guide: $(GENERATED)/retrowp.guide

# The Japanese characters' drawings (retroplat include/wideglyph.h), from
# retroplat's public-domain Shinonome 16; the tests read it from here.
# Kana to Kanji (engine/include/kanadict.h), from SKK-JISYO.M in tools/dict/.
$(BUILD)/WPSKK.DIC: tools/make_kana_dict.py tools/dict/SKK-JISYO.M
	python3 tools/make_kana_dict.py tools/dict/SKK-JISYO.M $@ >/dev/null

# Japanese's old sets to Unicode (engine/include/jis.h).
$(BUILD)/WPJIS.TBL: tools/make_jis_table.py
	python3 tools/make_jis_table.py $@ >/dev/null

$(BUILD)/WPCJK.FNT: $(RETROPLAT)/tools/make_wide_font.py $(RETROPLAT)/tools/fonts/shnmk16.bdf.gz
	python3 $(RETROPLAT)/tools/make_wide_font.py $@ >/dev/null

test: $(BIN)/host_tests $(BIN)/mock_gateway $(BUILD)/WPCJK.FNT $(BUILD)/WPSKK.DIC $(BUILD)/WPJIS.TBL
	./$(BIN)/host_tests

# T20.8: the same suite where `long` is 32 bits, as on every target
# (m68k GCC, Watcom's 16-bit DOS, SAS/C, Retro68, Calypsi): a modern
# host's 64-bit long hides overflow and size assumptions that only the
# machines would show. Its own object and binary trees, so the normal
# build is untouched. The gateways stay the 64-bit ones the harness
# starts from bin/ -- the wire is explicit big-endian, so a 32-bit
# client against a 64-bit gateway is a fair test of it too.
M32_CC ?= $(CC) -m32
.PHONY: test-m32 test-sanitize
test-m32: $(BIN)/mock_gateway $(BUILD)/WPCJK.FNT $(BUILD)/WPSKK.DIC $(BUILD)/WPJIS.TBL
	$(MAKE) BUILD=$(BUILD)/m32 BIN=$(BIN)/m32 CC="$(M32_CC)" $(BIN)/m32/host_tests
	./$(BIN)/m32/host_tests

# The 32-bit suite under AddressSanitizer and UndefinedBehaviorSanitizer,
# leaks included: any memory error, undefined operation or leak fails it
# (first found: two tests leaking a document they initialised twice).
test-sanitize: $(BIN)/mock_gateway $(BUILD)/WPCJK.FNT $(BUILD)/WPSKK.DIC $(BUILD)/WPJIS.TBL
	$(MAKE) BUILD=$(BUILD)/m32san BIN=$(BIN)/m32san \
	    CC="$(M32_CC) -fsanitize=address,undefined -fno-sanitize-recover=undefined -g" \
	    $(BIN)/m32san/host_tests
	ASAN_OPTIONS=detect_leaks=1 ./$(BIN)/m32san/host_tests

# T20.8: every reader of file bytes fed mutated inputs, under ASan and
# UBSan (host/tools/fuzz_formats.c). Deterministic: FUZZ_SEED fixes the
# inputs, FUZZ_ITERS sets how many per reader, FUZZ_TARGET runs one
# (txt md rtf stw ws bitmap gem wmf merge config help). A fault saves the
# input to build/fuzz/crash-*.bin and says how to replay it. It links the
# test objects (less main.o) for their seed builders.
FUZZ_ITERS ?= 20000
FUZZ_SEED  ?= 1
FUZZ_CC    ?= $(CC) -fsanitize=address,undefined -fno-sanitize-recover=undefined -g -O1
.PHONY: fuzz
fuzz:
	$(MAKE) BUILD=$(BUILD)/fuzz BIN=$(BIN)/fuzz CC="$(FUZZ_CC)" $(BIN)/fuzz/fuzz_formats
	FUZZ_ITERS=$(FUZZ_ITERS) FUZZ_SEED=$(FUZZ_SEED) \
	    ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=abort_on_error=1:print_stacktrace=1 \
	    ./$(BIN)/fuzz/fuzz_formats

$(BIN)/fuzz_formats: $(ENGINE_OBJ) $(PLATFORM_OBJ) $(PLATFORM_COMMON_OBJ) $(TRANSPORT_OBJ) $(SERVICES_OBJ) $(filter-out $(BUILD)/tests/main.o,$(TEST_OBJ)) $(BUILD)/tools/fuzz_formats.o | $(BIN)
	$(CC) $^ -o $@

# Manual verification only (see ollama_gateway_smoke.c's own comment) --
# never a dependency of `all`/`test`.
$(BIN)/ollama_gateway_smoke: $(ENGINE_OBJ) $(PLATFORM_OBJ) $(TRANSPORT_OBJ) $(BUILD)/tools/ollama_gateway_smoke.o | $(BIN)
	$(CC) $^ -o $@

.PHONY: ollama-smoke
ollama-smoke: $(BIN)/ollama_gateway_smoke

# ---------------------------------------------------------------------
# Atari ST cross build (M4). Real target toolchain, not a host stub:
# m68k-atari-mint-gcc defaults to -mcpu=68000 with no -mshort (32-bit
# int, matching types.h's u32/i32 == long -- see docs/atari-platform.md
# for why -mshort was deliberately rejected). platform/atari is UI-owning
# app code (CLAUDE.md: "platform/ owns UI + rendering"), so it links
# directly against libgem (AES+VDI). Since the extraction, platform/atari
# is ONLY that app code -- app_shell.c and main.c -- while the backend it
# calls through platform.h lives in $(RETROPLAT)/backends/atari.
# ---------------------------------------------------------------------

ATARICC ?= m68k-atari-mint-gcc
ATARISTRIP ?= m68k-atari-mint-strip

# Some optimisation is required, not just a size/speed nicety: at -O0 the
# smoke test's NF_STDERR/NF_EXIT Native Features trap (illegal-opcode
# inline asm, host/tools/atari_smoke.c) silently returns a null feature ID
# instead of trapping into Hatari, so pass/fail never reaches the
# emulator's own exit code -- reproduced and root-caused during T4.1
# development, see docs/atari-platform.md. -O2 and -Os both trap.
# ATARI_OPT is every object's optimisation; the objects in ATARI_FAST_OBJ
# (the keystroke's path: layout, measuring and drawing) take
# ATARI_FAST_OPT instead, which is ATARI_OPT unless it is given.
# -Os since 2026-11-29: against -O2 it cuts the program's text from 586 KB
# to 444 KB, leaving a 1 MB Mega STE 144 KB free after load instead of
# about 2 KB, for 5-10% of speed (BENCH.PRG, `make atari-bench`, under
# Hatari on the Mega STE and the TT). The keystroke's time goes to VDI
# font selection and text conversion, not to the compiler's choices.
ATARI_OPT           ?= -Os
ATARI_FAST_OPT      ?= $(ATARI_OPT)
ATARI_OBJ_OPT        = $(ATARI_OPT)
ATARI_STRICT_CFLAGS  = -std=c89 -pedantic -Wall -Wextra -Werror $(ATARI_OBJ_OPT) $(DEPFLAGS)
ATARI_RELAXED_CFLAGS = -Wall -Wextra $(ATARI_OBJ_OPT) $(DEPFLAGS)
ATARI_INCLUDES       = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Iplatform/common -Ioffload/transport -I$(GENERATED) -Iservices/spell -Iservices/grammar

ATARI_BUILD = build/atari
ATARI_BIN   = bin/atari

ATARI_ENGINE_OBJ    = $(patsubst engine/src/%.c,$(ATARI_BUILD)/engine/%.o,$(patsubst $(RETROPLAT)/src/%.c,$(ATARI_BUILD)/engine/%.o,$(ENGINE_SRC)))
ATARI_TRANSPORT_OBJ = $(patsubst offload/transport/%.c,$(ATARI_BUILD)/transport/%.o,$(TRANSPORT_SRC))
ATARI_SERVICES_OBJ  = $(patsubst services/spell/%.c,$(ATARI_BUILD)/services/%.o,$(patsubst services/grammar/%.c,$(ATARI_BUILD)/services/%.o,$(SERVICES_SRC)))
ATARI_COMMON_OBJ    = $(patsubst platform/common/%.c,$(ATARI_BUILD)/common/%.o,$(PLATFORM_COMMON_SRC))
ATARI_FAST_OBJ      = $(addprefix $(ATARI_BUILD)/engine/,linebreak.o justify.o paginate.o notes.o edit.o docmodel.o strpool.o utf8.o glyphrun.o monobits.o fontpick.o) \
                      $(addprefix $(ATARI_BUILD)/app/,draw_atari.o metrics_atari.o) \
                      $(addprefix $(ATARI_BUILD)/common/,pageview.o viewport.o keymap.o screenline.o)
$(ATARI_FAST_OBJ): ATARI_OBJ_OPT = $(ATARI_FAST_OPT)

$(ATARI_BUILD)/common/%.o: platform/common/%.c | $(ATARI_BUILD)/common
	$(ATARICC) $(ATARI_STRICT_CFLAGS) $(ATARI_INCLUDES) -c $< -o $@

# atari-engine-check is a separate, free portability check: it proves
# the SAME portable engine/ + offload/transport + services/ sources this
# project already tests on host also compile clean under strict C89 for
# a real 16/32-bit target -- catches host-only assumptions (pointer
# size, struct packing, etc.) independent of whether anything actually
# links against them yet.
.PHONY: atari-engine-check
atari-engine-check: $(ATARI_ENGINE_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ)
	@echo "engine + offload/transport + services cross-compile clean for m68k-atari-mint"

$(ATARI_BUILD)/engine/%.o: engine/src/%.c | $(ATARI_BUILD)/engine
	$(ATARICC) $(ATARI_STRICT_CFLAGS) $(ATARI_INCLUDES) -c $< -o $@

# The same object directory, sourced from retroplat's tree. GNU Make
# picks whichever rule's prerequisite actually exists, so the two rules
# above and below coexist without ambiguity.
$(ATARI_BUILD)/engine/%.o: $(RETROPLAT)/src/%.c | $(ATARI_BUILD)/engine
	$(ATARICC) $(ATARI_STRICT_CFLAGS) $(ATARI_INCLUDES) -c $< -o $@

$(ATARI_BUILD)/transport/%.o: offload/transport/%.c | $(ATARI_BUILD)/transport
	$(ATARICC) $(ATARI_STRICT_CFLAGS) $(ATARI_INCLUDES) -c $< -o $@

$(ATARI_BUILD)/services/%.o: services/spell/%.c | $(ATARI_BUILD)/services
	$(ATARICC) $(ATARI_STRICT_CFLAGS) $(ATARI_INCLUDES) -c $< -o $@

$(ATARI_BUILD)/services/%.o: services/grammar/%.c | $(ATARI_BUILD)/services
	$(ATARICC) $(ATARI_STRICT_CFLAGS) $(ATARI_INCLUDES) -c $< -o $@

# platform/atari's own sources, excluding the two files with their own
# main() (main.c for RETROWP.PRG, and host/tools/atari_smoke.c for
# SMOKE.PRG) -- everything else (app shell, mem/metrics/draw/transport)
# is shared by both binaries.
# Two roots now: the app shell stays here (it IS the word processor), the
# backend comes from retroplat. Both map into the same object directory,
# so the link lines below are unchanged.
# The backend directory serves two GEMs (see GEM4XE below), so the ST
# build takes its own half.  The gem4xe-only files are self-guarding and
# would compile to nothing here anyway -- filtering them keeps the link
# line honest about what is in the binary rather than relying on that.
ATARI_GEM4XE_ONLY  = $(RETROPLAT)/backends/atari/file_gem4xe.c \
                     $(RETROPLAT)/backends/atari/mem_gem4xe.c \
                     $(RETROPLAT)/backends/atari/clipboard_gem4xe.c \
                     $(RETROPLAT)/backends/atari/transport_gem4xe.c \
                     $(RETROPLAT)/backends/atari/timer_gem4xe.c

ATARI_PLATFORM_SRC = $(filter-out platform/atari/main.c,$(wildcard platform/atari/*.c)) \
                     $(filter-out $(ATARI_GEM4XE_ONLY),\
                                  $(wildcard $(RETROPLAT)/backends/atari/*.c))
ATARI_PLATFORM_OBJ = $(patsubst platform/atari/%.c,$(ATARI_BUILD)/app/%.o,\
                     $(patsubst $(RETROPLAT)/backends/atari/%.c,$(ATARI_BUILD)/app/%.o,$(ATARI_PLATFORM_SRC)))

$(ATARI_BUILD)/app/%.o: platform/atari/%.c | $(ATARI_BUILD)/app
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Iplatform/common -Iservices/spell -Iservices/grammar -I$(GENERATED) -c $< -o $@

$(ATARI_BUILD)/app/%.o: $(RETROPLAT)/backends/atari/%.c | $(ATARI_BUILD)/app
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Iplatform/common -Iservices/spell -Iservices/grammar -I$(GENERATED) -c $< -o $@

# app_shell.c #includes the generated help header (M8.5 Phase 10) --
# an explicit extra prerequisite since Make can't see into #include
# lines on its own the way it tracks the rule graph above.
$(ATARI_BUILD)/app/app_shell.o: $(GENERATED)/help_retrowp.h

# The program ships stripped: with its symbol table it is 730 KB and no
# longer fits a 720K floppy, which is all a floppy-only ST has; without,
# 529 KB. The symbols are only for our debugging, so the unstripped link
# stays in the build tree as RETROWP.SYM (load it in Hatari's debugger
# or read it with m68k-atari-mint-nm).
$(ATARI_BUILD)/RETROWP.SYM: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/app/main.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ)
	$(ATARICC) $^ -o $@ -lgem

$(ATARI_BIN)/RETROWP.PRG: $(ATARI_BUILD)/RETROWP.SYM | $(ATARI_BIN)
	$(ATARISTRIP) -o $@ $<

$(ATARI_BUILD)/smoke/%.o: host/tools/%.c | $(ATARI_BUILD)/smoke
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -I$(RETROPLAT)/tests -c $< -o $@

# retroplat's seam conformance test (T20.8), run on the target by
# SMOKE.PRG: the same file `make check` runs on the host, compiled here.
$(ATARI_BUILD)/smoke/conformance.o: $(RETROPLAT)/tests/conformance.c | $(ATARI_BUILD)/smoke
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -I$(RETROPLAT)/include -I$(RETROPLAT)/tests -c $< -o $@

$(ATARI_BIN)/SMOKE.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/smoke/atari_smoke.o $(ATARI_BUILD)/smoke/conformance.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

# BENCH.PRG (host/tools/atari_bench.c): the hot paths timed, for comparing
# builds -- `make atari-bench ATARI_OPT=-O2 ATARI_BUILD=build/atari-o2
# ATARI_BIN=bin/atari-o2`, say. Its app_shell.o is its own, built with
# WP_ATARI_BENCH, so RETROWP.PRG carries none of it.
$(ATARI_BUILD)/bench/app_shell.o: platform/atari/app_shell.c $(GENERATED)/help_retrowp.h | $(ATARI_BUILD)/bench
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -DWP_ATARI_BENCH -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Iplatform/common -Iservices/spell -Iservices/grammar -I$(GENERATED) -c $< -o $@

$(ATARI_BUILD)/bench/atari_bench.o: host/tools/atari_bench.c | $(ATARI_BUILD)/bench
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -DWP_ATARI_BENCH -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -c $< -o $@

$(ATARI_BUILD)/bench:
	mkdir -p $@

$(ATARI_BIN)/BENCH.PRG: $(filter-out $(ATARI_BUILD)/app/app_shell.o,$(ATARI_PLATFORM_OBJ)) $(ATARI_BUILD)/bench/app_shell.o $(ATARI_BUILD)/bench/atari_bench.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

# T6.3's serial offload smoke test doesn't touch any AES/window API
# itself, but ATARI_ENGINE_OBJ pulls in the whole engine (docmodel.c's
# cleanup path reaches linebreak.c regardless of whether this test ever
# lays out text), which needs metrics_atari.c/draw_atari.c's VDI calls
# -- so this still needs the full platform/atari object set and -lgem,
# same as RETROWP.PRG/SMOKE.PRG. Only the source file differs.
#
# ATARI_COMMON_OBJ is required for the same reason, and its absence here
# was a real, silent rot: ATARI_PLATFORM_OBJ contains app_shell.o, which
# has referenced platform/common symbols (help viewer, keymap, config,
# app context) since M8.5 added them -- so this rule and CONVERTST.PRG's
# below stopped linking then and stayed broken, taking ci_atari_serial.sh
# and ci_atari_convert_serial.sh down with them (both `make` these
# targets first, under `set -e`). RETROWP.PRG and SMOKE.PRG list it and
# were never affected. Any future .PRG linking ATARI_PLATFORM_OBJ needs
# ATARI_COMMON_OBJ too.
$(ATARI_BUILD)/serialsmoke/%.o: host/tools/%.c | $(ATARI_BUILD)/serialsmoke
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Ioffload/transport -c $< -o $@

$(ATARI_BIN)/SERIALTST.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/serialsmoke/atari_serial_smoke.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

# M7 T7.4c: same shape as SERIALTST.PRG, proving CONVERT_IMPORT/EXPORT
# (not just THESAURUS) survive real RS-232 -- see atari_convert_smoke.c.
$(ATARI_BUILD)/convertsmoke/%.o: host/tools/%.c | $(ATARI_BUILD)/convertsmoke
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Ioffload/transport -c $< -o $@

$(ATARI_BIN)/CONVERTST.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/convertsmoke/atari_convert_smoke.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

# CONVHW.PRG: the same test for real hardware or a MiSTer core -- no
# NatFeats (an illegal instruction there); it logs to CONVERT.LOG.
$(ATARI_BUILD)/convhw/atari_convert_smoke.o: host/tools/atari_convert_smoke.c | $(ATARI_BUILD)/convhw
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -DWP_CONVERT_HW -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Ioffload/transport -c $< -o $@

$(ATARI_BIN)/CONVHW.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/convhw/atari_convert_smoke.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

# The multitasking-AES redraw prober (host/tools/atari_wmredraw_probe.c).
# Unlike every other .PRG here it links NOTHING but gemlib -- it is a
# second AES process that covers and uncovers RetroWP's window, and has
# no business knowing what a document is. Keeping it engine-free also
# keeps it buildable and startable in a fraction of RETROWP.PRG's time.
$(ATARI_BUILD)/redrawprobe/%.o: host/tools/%.c | $(ATARI_BUILD)/redrawprobe
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -c $< -o $@

$(ATARI_BIN)/WMREDRAW.PRG: $(ATARI_BUILD)/redrawprobe/atari_wmredraw_probe.o | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

$(ATARI_BUILD)/engine $(ATARI_BUILD)/transport $(ATARI_BUILD)/services $(ATARI_BUILD)/common $(ATARI_BUILD)/app $(ATARI_BUILD)/smoke $(ATARI_BUILD)/serialsmoke $(ATARI_BUILD)/serialhw $(ATARI_BUILD)/convertsmoke $(ATARI_BUILD)/convhw $(ATARI_BUILD)/redrawprobe $(ATARI_BIN):
	mkdir -p $@

.PHONY: atari atari-smoke atari-bench atari-serial-smoke atari-serial-hw atari-serial-raw atari-serial-mint atari-convert-smoke atari-convert-hw atari-wmredraw-probe
atari: $(ATARI_BIN)/RETROWP.PRG

atari-smoke: $(ATARI_BIN)/SMOKE.PRG
atari-bench: $(ATARI_BIN)/BENCH.PRG

# The picture gate: host/tools/ci_charsheet.sh run on a small file with a
# 16-colour bitmap in it, on the Atari, Amiga, DOS and Mac. The sheet has
# drawings but no bitmap, so until this no machine's gate opened a picture
# (docs/gap-analysis.md). pictures=1 is the picture read and cached.
.PHONY: picture-ci
picture-ci:
	CHARSHEET_FILE=host/tests/fixtures/PICTURE.RTF \
	CHARSHEET_EXPECT="doc paras=3 pictures=1 drawings=0 rows=0 frames=0" \
	CHARSHEET_PRINT_WORD=paragraphs \
	CHARSHEET_OUT=build/picture bash host/tools/ci_charsheet.sh

# LAUNCH.PRG: starts RETROWP.PRG on C:\TEST.RTF, for a gate that opens a
# document (host/tools/ci_charsheet.sh) -- Hatari's --auto takes no
# arguments. Plain TOS calls only.
.PHONY: atari-launch
atari-launch: $(ATARI_BIN)/LAUNCH.PRG
$(ATARI_BIN)/LAUNCH.PRG: host/tools/atari_launch.c | $(ATARI_BIN)
	$(ATARICC) -O2 -o $@ $<

# SERHW.PRG: the REAL-HARDWARE serial diagnostic. Same object set as
# SERIALTST.PRG, but its source uses no Native Features at all -- see
# host/tools/atari_serial_hw.c for why that distinction is load-bearing
# (0x7300 is an illegal instruction on a real 68030, so every other
# smoke binary in this project would crash the machine on launch).
# Not part of any CI gate: it needs a real cable and a real gateway,
# which is exactly the thing CI cannot supply.
$(ATARI_BUILD)/serialhw/%.o: host/tools/%.c | $(ATARI_BUILD)/serialhw
	$(ATARICC) $(ATARI_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/atari -Iplatform/atari -Ioffload/transport -c $< -o $@

$(ATARI_BIN)/SERHW.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/serialhw/atari_serial_hw.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

atari-serial-hw: $(ATARI_BIN)/SERHW.PRG

# SERRAW.PRG: protocol-free bytes-only test, for when SERHW says nothing
# handshook and the question becomes WHICH direction is dead.
$(ATARI_BIN)/SERRAW.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/serialhw/atari_serial_raw.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

atari-serial-raw: $(ATARI_BIN)/SERRAW.PRG

# SERMINT.PRG: reads the handshake lines from the ATARI's own side via
# MiNT's TIOCMGET, for when SERRAW has narrowed the fault to "transmit
# is gated" but cannot say whether CTS is actually arriving. Answers
# with software what would otherwise need a multimeter inside an open
# machine. MiNT-only by construction -- it says so and exits cleanly
# when the ioctl is unavailable.
$(ATARI_BIN)/SERMINT.PRG: $(ATARI_PLATFORM_OBJ) $(ATARI_BUILD)/serialhw/atari_serial_mint.o $(ATARI_ENGINE_OBJ) $(ATARI_COMMON_OBJ) $(ATARI_TRANSPORT_OBJ) $(ATARI_SERVICES_OBJ) | $(ATARI_BIN)
	$(ATARICC) $^ -o $@ -lgem

atari-serial-mint: $(ATARI_BIN)/SERMINT.PRG

atari-serial-smoke: $(ATARI_BIN)/SERIALTST.PRG

atari-convert-smoke: $(ATARI_BIN)/CONVERTST.PRG

atari-convert-hw: $(ATARI_BIN)/CONVHW.PRG

atari-wmredraw-probe: $(ATARI_BIN)/WMREDRAW.PRG

# ---------------------------------------------------------------------
# Amiga cross build (M9). Real target toolchain, not a host stub: Bebbo's
# m68k-amigaos-gcc (github.com/amiga-mui/muidev-adjacent NDK/SDK tooling
# lives under the same toolchain; see docs/amiga-platform.md), built from
# source into ~/opt/amiga (not a stock package -- see
# docs/toolchain-amiga-notes.md if present, or the upstream project's own
# docs/toolchain-amiga.md this recipe was adapted from).
#
# CPU tier is a deliberate baseline choice, not a codegen accident: this
# project's Amiga floor is a stock machine (512KB-1MB chip RAM, no
# accelerator), matching the Atari ST backend's own "widest real-hardware
# floor" baseline -- so -m68000 -msoft-float, not -m68020, is the default
# here (a different, unrelated project on this machine that also uses
# this exact toolchain targets AGA/68020 as ITS baseline; that choice
# doesn't apply to RetroWP).
#
# -fbbb=abcefilmnprsz0 (default minus "h") works around a real GCC 6.5
# miscompiler bug in Bebbo's toolchain: the "optimize shift instructions"
# pass can narrow a (long)short*1024-shaped shift to HImode across an
# intervening call and silently drop the carry-out (confirmed via a
# reproducer on this same toolchain by a different project before this
# backend existed) -- included defensively from the start rather than
# waiting to rediscover it.
# ---------------------------------------------------------------------

AMIGA_TOOLROOT ?= $(HOME)/opt/amiga
AMIGACC        ?= $(AMIGA_TOOLROOT)/bin/m68k-amigaos-gcc

AMIGA_CPU = -m68000 -msoft-float -fbbb=abcefilmnprsz0

AMIGA_STRICT_CFLAGS  = -std=c89 -pedantic -Wall -Wextra -Werror $(AMIGA_CPU) $(DEPFLAGS)
AMIGA_RELAXED_CFLAGS = -Wall -Wextra $(AMIGA_CPU) $(DEPFLAGS)
AMIGA_INCLUDES       = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/amiga -Iplatform/amiga -Iplatform/common -Ioffload/transport -I$(GENERATED) -Iservices/spell -Iservices/grammar

# The toolkit (M29): MUI is build/amiga and bin/amiga as it always was;
# another builds beside it, so switching AMIGA_UI never relinks one
# toolkit's program from the other's objects.
AMIGA_UI ?= mui
ifeq ($(AMIGA_UI),mui)
AMIGA_BUILD = build/amiga
AMIGA_BIN   = bin/amiga
else
AMIGA_BUILD = build/amiga-$(AMIGA_UI)
AMIGA_BIN   = bin/amiga-$(AMIGA_UI)
endif

AMIGA_ENGINE_OBJ    = $(patsubst engine/src/%.c,$(AMIGA_BUILD)/engine/%.o,$(patsubst $(RETROPLAT)/src/%.c,$(AMIGA_BUILD)/engine/%.o,$(ENGINE_SRC)))
AMIGA_TRANSPORT_OBJ = $(patsubst offload/transport/%.c,$(AMIGA_BUILD)/transport/%.o,$(TRANSPORT_SRC))
AMIGA_SERVICES_OBJ  = $(patsubst services/spell/%.c,$(AMIGA_BUILD)/services/%.o,$(patsubst services/grammar/%.c,$(AMIGA_BUILD)/services/%.o,$(SERVICES_SRC)))
AMIGA_COMMON_OBJ    = $(patsubst platform/common/%.c,$(AMIGA_BUILD)/common/%.o,$(PLATFORM_COMMON_SRC))

$(AMIGA_BUILD)/common/%.o: platform/common/%.c | $(AMIGA_BUILD)/common
	$(AMIGACC) $(AMIGA_STRICT_CFLAGS) $(AMIGA_INCLUDES) -c $< -o $@

# amiga-engine-check mirrors atari-engine-check exactly: a link-free
# portability gate proving the same portable engine/ + offload/transport
# + services/ sources already tested on host also compile clean under
# strict C89 for this second real target -- independent of whether
# platform/amiga/ has any real platform.h implementation yet.
.PHONY: amiga-engine-check
amiga-engine-check: $(AMIGA_ENGINE_OBJ) $(AMIGA_TRANSPORT_OBJ) $(AMIGA_SERVICES_OBJ)
	@echo "engine + offload/transport + services cross-compile clean for m68k-amigaos"

$(AMIGA_BUILD)/engine/%.o: engine/src/%.c | $(AMIGA_BUILD)/engine
	$(AMIGACC) $(AMIGA_STRICT_CFLAGS) $(AMIGA_INCLUDES) -c $< -o $@

# The same object directory, sourced from retroplat's tree. GNU Make
# picks whichever rule's prerequisite actually exists, so the two rules
# above and below coexist without ambiguity.
$(AMIGA_BUILD)/engine/%.o: $(RETROPLAT)/src/%.c | $(AMIGA_BUILD)/engine
	$(AMIGACC) $(AMIGA_STRICT_CFLAGS) $(AMIGA_INCLUDES) -c $< -o $@

$(AMIGA_BUILD)/transport/%.o: offload/transport/%.c | $(AMIGA_BUILD)/transport
	$(AMIGACC) $(AMIGA_STRICT_CFLAGS) $(AMIGA_INCLUDES) -c $< -o $@

$(AMIGA_BUILD)/services/%.o: services/spell/%.c | $(AMIGA_BUILD)/services
	$(AMIGACC) $(AMIGA_STRICT_CFLAGS) $(AMIGA_INCLUDES) -c $< -o $@

$(AMIGA_BUILD)/services/%.o: services/grammar/%.c | $(AMIGA_BUILD)/services
	$(AMIGACC) $(AMIGA_STRICT_CFLAGS) $(AMIGA_INCLUDES) -c $< -o $@

# platform/amiga/'s own sources (app shell, mem/metrics/draw/transport)
# -- empty today (M9 Phase 0), populated starting Phase 1. Mirrors
# ATARI_PLATFORM_SRC/_OBJ's shape exactly, main.c excluded once it exists.
# Two roots now: the app shell stays here (it IS the word processor), the
# backend comes from retroplat. Both map into the same object directory,
# so the link lines below are unchanged.
# The shell's toolkit half (M29, platform/amiga/amiga_ui.h): ui_$(AMIGA_UI).c,
# MUI unless AMIGA_UI says otherwise. ReAction also takes retroplat's
# backends/reaction (its dialogs) and needs no muimaster.
# GadTools (Workbench 2.04 and later, nothing else) takes backends/gadtools.
# Both share ui_common.c: the menu strip made by GadTools, and the clip.
ifeq ($(AMIGA_UI),reaction)
AMIGA_UI_BACKEND = $(wildcard $(RETROPLAT)/backends/reaction/*.c)
AMIGA_UI_INC     = -I$(RETROPLAT)/backends/reaction
AMIGA_UI_SHARED  = platform/amiga/ui_common.c
AMIGA_UI_LIBS    =
else ifeq ($(AMIGA_UI),gadtools)
AMIGA_UI_BACKEND = $(wildcard $(RETROPLAT)/backends/gadtools/*.c)
AMIGA_UI_INC     = -I$(RETROPLAT)/backends/gadtools
AMIGA_UI_SHARED  = platform/amiga/ui_common.c
AMIGA_UI_LIBS    =
else
AMIGA_UI_BACKEND =
AMIGA_UI_INC     =
AMIGA_UI_SHARED  =
AMIGA_UI_LIBS    = -lmui
endif
AMIGA_PLATFORM_SRC = $(filter-out platform/amiga/main.c platform/amiga/ui_%.c,$(wildcard platform/amiga/*.c)) \
                     platform/amiga/ui_$(AMIGA_UI).c $(AMIGA_UI_SHARED) \
                     $(wildcard $(RETROPLAT)/backends/amiga/*.c) $(AMIGA_UI_BACKEND)
AMIGA_PLATFORM_OBJ = $(patsubst platform/amiga/%.c,$(AMIGA_BUILD)/app/%.o,\
                     $(patsubst $(RETROPLAT)/backends/amiga/%.c,$(AMIGA_BUILD)/app/%.o,\
                     $(patsubst $(RETROPLAT)/backends/reaction/%.c,$(AMIGA_BUILD)/app/%.o,\
                     $(patsubst $(RETROPLAT)/backends/gadtools/%.c,$(AMIGA_BUILD)/app/%.o,$(AMIGA_PLATFORM_SRC)))))

$(AMIGA_BUILD)/app/%.o: platform/amiga/%.c | $(AMIGA_BUILD)/app
	$(AMIGACC) $(AMIGA_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/amiga $(AMIGA_UI_INC) -Iplatform/amiga -Iplatform/common -Iservices/spell -Iservices/grammar -I$(GENERATED) -c $< -o $@

$(AMIGA_BUILD)/app/%.o: $(RETROPLAT)/backends/amiga/%.c | $(AMIGA_BUILD)/app
	$(AMIGACC) $(AMIGA_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/amiga -Iplatform/amiga -Iplatform/common -Iservices/spell -Iservices/grammar -I$(GENERATED) -c $< -o $@

$(AMIGA_BUILD)/app/%.o: $(RETROPLAT)/backends/reaction/%.c | $(AMIGA_BUILD)/app
	$(AMIGACC) $(AMIGA_RELAXED_CFLAGS) -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/amiga -I$(RETROPLAT)/backends/reaction -c $< -o $@

$(AMIGA_BUILD)/app/%.o: $(RETROPLAT)/backends/gadtools/%.c | $(AMIGA_BUILD)/app
	$(AMIGACC) $(AMIGA_RELAXED_CFLAGS) -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/amiga -I$(RETROPLAT)/backends/gadtools -c $< -o $@

# T9.1a smoke test (memory/file/clipboard/timer only -- no MUI/Intuition
# yet). -noixemul is a LINK-time-only flag (selects libnix's standalone
# crt0/libc instead of ixemul) -- passing it to a *compile* step instead
# flips newlib's reent header path and breaks <stdio.h> for anything that
# uses it (a real gotcha hit by the unrelated OpenUA project on this same
# toolchain; see docs/amiga-platform.md), so it appears only on the final
# link line below, never in AMIGA_STRICT_CFLAGS/AMIGA_RELAXED_CFLAGS.
$(AMIGA_BUILD)/smoke/%.o: host/tools/%.c | $(AMIGA_BUILD)/smoke
	$(AMIGACC) $(AMIGA_RELAXED_CFLAGS) -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/amiga -Iplatform/amiga -I$(RETROPLAT)/tests -c $< -o $@

# T9.1b's MUI shell and T9.1a's selfcheck live in the same app_shell.c
# (mirroring platform/atari/app_shell.c's own single-big-file precedent),
# so both AMISMOKE and RETROWP need the same broad link set below --
# splitting the smoke test's link line narrower stopped being possible
# once app_shell.c grew past the non-UI seams alone. linebreak.o IS
# linked: wp_document_free/edit.c call wp_paragraph_layout_free
# unconditionally (also defined in linebreak.c), so metrics_amiga.c
# supplies real-but-unreachable-today stubs for the plat_font_*
# functions linebreak.o's OWN wp_paragraph_relayout references, rather
# than excluding the whole object (see metrics_amiga.c's own comment).
# AMIGA_COMMON_OBJ now links unfiltered too (a prior revision excluded
# help_doc.o/help_view.o/statusline.o: they need plat_draw_text/
# plat_fill_rect/plat_gc_flush, which metrics_amiga.c didn't stub before
# T9.2 landed). Phase 6 wires the real help viewer into app_shell.c
# (do_help_contents/amiga_dispatch_key/editor_draw all reference it
# now), so that filter-out became a no-op and was dropped, the same way
# T9.3 dropped AMIGA_ENGINE_OBJ's own now-pointless one below --
# AMIGA_APP_COMMON_OBJ was this variable's name until this revision;
# removed as dead indirection once its filter had nothing left to do.
#
# T9.3: AMIGA_ENGINE_OBJ now links unfiltered -- offload_client.o
# (plat_transport_*/wire_*/caps_* -- previously excluded, since nothing
# called it) is genuinely used now (ensure_offload()/do_thesaurus()/
# do_chat()/do_grammar_check()), so the previous AMIGA_APP_ENGINE_OBJ
# filter-out became a no-op filter and was removed rather than kept as
# dead indirection. AMIGA_TRANSPORT_OBJ (offload_client.o's own
# wire.o/caps_codec.o dependencies) and AMIGA_SERVICES_OBJ (grammar.o,
# for do_grammar_check's local grammar_lite_check() fallback when no
# offload device is attached -- CLAUDE.md's Offload Rules; spell.o rides
# along unused, since AMIGA_SERVICES_OBJ bundles both -- see
# app_shell.c's own comment on why Spellcheck itself stays a no-op) are
# both added to the link for the same reason.

# Phase 6: app_shell.c #includes the generated help_retrowp.h (shared
# verbatim with platform/atari/app_shell.c's own dependency line below).
$(AMIGA_BUILD)/app/app_shell.o: $(GENERATED)/help_retrowp.h

$(AMIGA_BUILD)/smoke/conformance.o: $(RETROPLAT)/tests/conformance.c | $(AMIGA_BUILD)/smoke
	$(AMIGACC) $(AMIGA_RELAXED_CFLAGS) -I$(RETROPLAT)/include -I$(RETROPLAT)/tests -c $< -o $@

$(AMIGA_BIN)/AMISMOKE: $(AMIGA_PLATFORM_OBJ) $(AMIGA_BUILD)/smoke/amiga_smoke.o $(AMIGA_BUILD)/smoke/conformance.o $(AMIGA_COMMON_OBJ) $(AMIGA_ENGINE_OBJ) $(AMIGA_TRANSPORT_OBJ) $(AMIGA_SERVICES_OBJ) | $(AMIGA_BIN)
	$(AMIGACC) -noixemul $^ -o $@ -lmui

$(AMIGA_BIN)/RETROWP: $(AMIGA_PLATFORM_OBJ) $(AMIGA_BUILD)/app/main.o $(AMIGA_COMMON_OBJ) $(AMIGA_ENGINE_OBJ) $(AMIGA_TRANSPORT_OBJ) $(AMIGA_SERVICES_OBJ) | $(AMIGA_BIN)
	$(AMIGACC) -noixemul $^ -o $@ $(AMIGA_UI_LIBS)

.PHONY: amiga-app
amiga-app: $(AMIGA_BIN)/RETROWP

$(AMIGA_BUILD)/engine $(AMIGA_BUILD)/transport $(AMIGA_BUILD)/services $(AMIGA_BUILD)/common $(AMIGA_BUILD)/app $(AMIGA_BUILD)/smoke $(AMIGA_BIN):
	mkdir -p $@

.PHONY: amiga-smoke
amiga-smoke: $(AMIGA_BIN)/AMISMOKE

# ---------------------------------------------------------------------
# Mac Classic (M12) -- platform/mac uses Retro68 (m68k-apple-macos-gcc)
# via host/tools/mac/CMakeLists.txt for actual app/smoke-test builds:
# Mac resource-fork packaging needs Retro68's own Rez-based CMake macro
# (add_application()), not a plain compile+link recipe -- see
# docs/mac-platform.md. mac-engine-check mirrors atari-engine-check/
# amiga-engine-check exactly: a link-free portability check of the SAME
# portable engine/ + offload/transport + services/ sources, independent
# of CMake -- MAC_BUILD is deliberately its own directory, separate from
# build/mac (host/tools/ci_mac.sh's own CMake build tree).
# ---------------------------------------------------------------------

MAC_TOOLROOT ?= $(HOME)/opt/Retro68-build/toolchain
MACCC        ?= $(MAC_TOOLROOT)/bin/m68k-apple-macos-gcc

MAC_STRICT_CFLAGS = -std=c89 -pedantic -Wall -Wextra -Werror -O2 $(DEPFLAGS)
MAC_INCLUDES      = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/mac -Iplatform/mac -Iplatform/common -Ioffload/transport -I$(GENERATED)

MAC_BUILD = build/mac_engine_check

MAC_ENGINE_OBJ    = $(patsubst engine/src/%.c,$(MAC_BUILD)/engine/%.o,$(patsubst $(RETROPLAT)/src/%.c,$(MAC_BUILD)/engine/%.o,$(ENGINE_SRC)))
MAC_TRANSPORT_OBJ = $(patsubst offload/transport/%.c,$(MAC_BUILD)/transport/%.o,$(TRANSPORT_SRC))
MAC_SERVICES_OBJ  = $(patsubst services/spell/%.c,$(MAC_BUILD)/services/%.o,$(patsubst services/grammar/%.c,$(MAC_BUILD)/services/%.o,$(SERVICES_SRC)))

.PHONY: mac-engine-check
mac-engine-check: $(MAC_ENGINE_OBJ) $(MAC_TRANSPORT_OBJ) $(MAC_SERVICES_OBJ)
	@echo "engine + offload/transport + services cross-compile clean for m68k-apple-macos"

$(MAC_BUILD)/engine/%.o: engine/src/%.c | $(MAC_BUILD)/engine
	$(MACCC) $(MAC_STRICT_CFLAGS) $(MAC_INCLUDES) -c $< -o $@

# The same object directory, sourced from retroplat's tree. GNU Make
# picks whichever rule's prerequisite actually exists, so the two rules
# above and below coexist without ambiguity.
$(MAC_BUILD)/engine/%.o: $(RETROPLAT)/src/%.c | $(MAC_BUILD)/engine
	$(MACCC) $(MAC_STRICT_CFLAGS) $(MAC_INCLUDES) -c $< -o $@

$(MAC_BUILD)/transport/%.o: offload/transport/%.c | $(MAC_BUILD)/transport
	$(MACCC) $(MAC_STRICT_CFLAGS) $(MAC_INCLUDES) -c $< -o $@

$(MAC_BUILD)/services/%.o: services/spell/%.c | $(MAC_BUILD)/services
	$(MACCC) $(MAC_STRICT_CFLAGS) $(MAC_INCLUDES) -c $< -o $@

$(MAC_BUILD)/services/%.o: services/grammar/%.c | $(MAC_BUILD)/services
	$(MACCC) $(MAC_STRICT_CFLAGS) $(MAC_INCLUDES) -c $< -o $@

$(MAC_BUILD)/engine $(MAC_BUILD)/transport $(MAC_BUILD)/services:
	mkdir -p $@

# ---------------------------------------------------------------------
# DOS (M14) -- Open Watcom v2 (AUR: openwatcom-v2), a real, actively
# maintained cross-compiler producing genuine 16-bit real-mode DOS
# .EXE files from Linux (-bt=dos), the same "modern cross-compiler,
# real vintage target" shape m68k-amigaos-gcc/Retro68 already
# established, not a from-scratch build (unlike Retro68) -- installed
# here as a user-local prefix (DOS_TOOLROOT), matching AMIGA_TOOLROOT's
# own convention, rather than a system pacman package. Unlike
# gcc-family cross-compilers, Watcom's compile (wcc) and link (wcl)
# steps are separate tools with their own flag dialect (-bt=dos target
# OS, -za -zastd=c89 strict ISO C89, -we -wx warnings-as-errors at max
# level, -0 8086 baseline matching this project's widest-compatibility
# ethos); wcl additionally needs WATCOM set and wlink on PATH to locate
# its own runtime libraries at link time -- confirmed directly, not
# assumed (a clean-environment link fails with "cannot open clibs.lib"
# otherwise). DOS_BUILD is deliberately its own tree, mirroring every
# other cross-target's own *_BUILD separation.
#
# Memory model is -ml (large: far/multi-segment code AND far/multi-
# segment data). The progression here was forced, one step at a time,
# never chosen for headroom:
#   -ms (small) overflowed the one 64KB code segment by ~16KB at the
#       very first real link of the full engine (every format importer/
#       exporter, all five keybinding schemes).
#   -mm (medium) fixed that with far calls, and held until the DATA side
#       ran out too. Medium keeps all static data, the heap and the stack
#       inside a single 64KB DGROUP -- and once RETROWP.EXE also carried
#       the generated help document, only ~8KB of heap was left. That is
#       smaller than linebreak.c's 14KB token buffer (512 tokens), which
#       moved from stack to heap when the Amiga's 4KB stack forced it
#       there. Every wp_paragraph_relayout call then returned WP_NOMEM,
#       so every paragraph laid out to ZERO lines and the app painted a
#       blank page while looking perfectly healthy otherwise (T171).
#   -ml (large) puts data in far, multi-segment memory, so the heap draws
#       on conventional memory instead of the DGROUP leftovers.
# This is exactly the "unless something concrete forces it" escalation
# this comment used to reserve, and the token buffer is what forced it.
# The engine makes no pointer-size assumptions (a CLAUDE.md rule), which
# is what makes the switch a build-flag change rather than a port.
# ---------------------------------------------------------------------

DOS_TOOLROOT ?= $(HOME)/opt/watcom
DOSCC        ?= $(DOS_TOOLROOT)/binl64/wcc
DOSLINK      ?= $(DOS_TOOLROOT)/binl64/wcl
DOSWLINK     ?= $(DOS_TOOLROOT)/binl64/wlink
DOS_ENV       = WATCOM=$(DOS_TOOLROOT) PATH=$(DOS_TOOLROOT)/binl64:$$PATH

# Watcom's own make-dependency generation. Not $(DEPFLAGS): wcc names the
# dependency file explicitly rather than deriving it from the object, so
# these have to be expanded per-rule where $@ exists. -adfs forces '/'
# separators (wcc defaults to DOS-style '\', which GNU make would read as
# line continuations); -adt names the target, which would otherwise be
# written without the build/dos/... prefix and match nothing; -add names
# the FIRST dependency, which wcc otherwise writes as a bare basename
# ("app_shell.c", not "platform/dos/app_shell.c") that make cannot
# resolve -- found by running make twice, since the .d files are only
# consumed on the invocation AFTER the one that writes them.
#
# wcc has no -MP equivalent, so dos_depfix below synthesises the same
# phony header targets afterwards. That is not optional politeness: the
# -include at the bottom of this file globs EVERY .d under build/, so a
# .d without phony targets wedges the HOST build too, not just DOS --
# "No rule to make target 'platform/common/menucheck.h'" from `make
# test`, which would be a thoroughly baffling way to learn that a DOS
# object file remembered a header you deleted.
DOS_DEPFLAGS = -ad=$(@:.o=.d) -adfs -adt=$@ -add=$<

# Appends "<header>:" phony targets to a Watcom-generated .d, matching
# what GCC's -MP emits inline. Takes the .d path as $(1).
define dos_depfix
tr ' ' '\n' < $(1) | sed -n 's/^\(.*\.h\)$$/\1:/p' >> $(1)
endef

# -zt256: in the large model, a data object over 256 bytes gets a far
# segment of its own instead of a place in DGROUP, the one 64 KB group
# every near datum shares. Without it DGROUP filled up a feature at a
# time (the DOS choice box's save buffer, then the printer drivers' tables
# each overflowed it); with it only small data and the stack's statics
# compete for it.
#
# The stack is 16 KB (-k16384 on the links below), measured: 2.6 KB at
# most (docs/dos-platform.md, "The stack is 16 KB"). It was 32 KB while
# linebreak.c's token buffer lived on it; the 16 KB given back is heap.
#
# -os: optimise for size. RETROWP.EXE and its heap share the 640 KB of
# conventional memory, and every byte of code is a byte the document
# cannot have: the character sheet ran out of room for its layout when
# Final Writer's motions added 8 KB (2026-11-30); -os gives back 10.
DOS_STRICT_CFLAGS  = -0 -ml -bt=dos -zt256 -za -zastd=c89 -we -wx -os -of -dWP_NO_PAGE_CANVAS
DOS_RELAXED_CFLAGS = -0 -ml -bt=dos -zt256 -wx -os -of -dWP_NO_PAGE_CANVAS
# Project headers first, Watcom's h/ LAST, deliberately: Watcom ships a
# same-named endian.h (OS/2-oriented) that shadowed the real one when
# searched first, producing bizarre parse errors deep inside Watcom's
# header rather than this project's -- found directly during Phase 0
# bring-up, not assumed. The hazard survived the platform extraction and
# moved with the file: endian.h now lives in $(RETROPLAT)/include, which
# is still ahead of $(DOS_TOOLROOT)/h below, which is what matters. Never
# reorder $(DOS_TOOLROOT)/h earlier.
DOS_INCLUDES       = -i=engine/include -i=$(RETROPLAT)/include -i=$(RETROPLAT)/backends/textcell -i=$(RETROPLAT)/backends/dos -i=platform/text -i=platform/dos -i=platform/common -i=offload/transport -i=$(GENERATED) -i=$(DOS_TOOLROOT)/h -i=services/spell -i=services/grammar

DOS_BUILD = build/dos
DOS_BIN   = bin/dos

DOS_ENGINE_OBJ    = $(patsubst engine/src/%.c,$(DOS_BUILD)/engine/%.o,$(patsubst $(RETROPLAT)/src/%.c,$(DOS_BUILD)/engine/%.o,$(ENGINE_SRC)))
DOS_TRANSPORT_OBJ = $(patsubst offload/transport/%.c,$(DOS_BUILD)/transport/%.o,$(TRANSPORT_SRC))
DOS_SERVICES_OBJ  = $(patsubst services/spell/%.c,$(DOS_BUILD)/services/%.o,$(patsubst services/grammar/%.c,$(DOS_BUILD)/services/%.o,$(SERVICES_SRC)))
# platform/common/ (T14.5): the action registry/keymap dispatch/status
# line/help pager shared by every backend -- mirrors ATARI_COMMON_OBJ.
# Less pagecanvas.c: DOS has no page view, and the 11 KB it would carry
# unused was the difference between the character sheet opening and not
# (M30 T30.8). app_ctx.c skips its one call under WP_NO_PAGE_CANVAS.
DOS_COMMON_OBJ    = $(patsubst platform/common/%.c,$(DOS_BUILD)/common/%.o,$(filter-out platform/common/pagecanvas.c platform/common/picdrag.c platform/common/drawshape.c,$(PLATFORM_COMMON_SRC)))

# Overlays (M31; docs/dos-platform.md, "Overlays"). The code a document
# needs only on request is linked as overlays under Open Watcom's dynamic
# overlay manager: each module its own, loaded into one shared area when
# first called and kept while there is room. Everything else is resident.
# A module may be overlaid only if it never hands on the address of one
# of its STATIC functions -- the manager moves modules, and only a global
# function is reached through the linker's vector (wlink guide 4.3.3).
# Every DOS object is compiled -of for the manager's frames.
DOS_OVERLAID = format_rtf_import format_rtf_export format_prn format_md \
               format_stw format_std format_wmf format_txt format_ws_import \
               bitmapfile drawfile merge stylefile \
               vimode emacs wordstar msword wordperfect \
               tools chatlog editcase recovery docs spell grammar search \
               help_doc help_view jis kanadict romaji kanaconv \
               toc docindex annot labels dialog_tcell config settings translate \
               translate_ui prefs marginline
# The area the overlays share: what the working set needs (the RTF
# reader, the keymap in use, a dialog) without loading again.
DOS_OVERLAY_AREA = 48
# $(1) the program, $(2) its objects, $(3) the directive file to write.
define dos_overlay_link
	$(file >$(3),system dos)
	$(file >>$(3),name $(1))
	$(file >>$(3),option quiet, map=$(1:.EXE=.map), stack=16384, dynamic, area=$(DOS_OVERLAY_AREA)k)
	$(foreach o,$(filter-out $(addprefix %/,$(addsuffix .o,$(DOS_OVERLAID))),$(2)),$(file >>$(3),file $(o)))
	$(file >>$(3),begin)
	$(file >>$(3),autosection)
	$(foreach o,$(filter $(addprefix %/,$(addsuffix .o,$(DOS_OVERLAID))),$(2)),$(file >>$(3),file $(o)))
	$(file >>$(3),end)
	env $(DOS_ENV) $(DOSWLINK) @$(3)
endef

# platform/dos's own sources, excluding main.c (its own main() vs.
# dos_smoke.c's) -- mirrors ATARI_PLATFORM_SRC's identical filter-out.
# Defined here, BEFORE the SMOKE.EXE/RETROWP.EXE rules below that both
# reference it -- a real bug found directly, not a style choice: a
# rule's prerequisite list is expanded at the point the rule itself is
# PARSED, not lazily at build time, so a rule textually written before
# a recursively-expanded variable's definition silently sees it as
# empty forever, even though the variable gets a real value later in
# the same file. SMOKE.EXE's own link line was missing every platform/
# dos/*.o file this exact way on the first attempt (undefined mem_
# alloc_/plat_font_open_/etc. at link time) until this was moved up.
# Two roots now: the app shell stays here (it IS the word processor), the
# backend comes from retroplat. Both map into the same object directory,
# so the link lines below are unchanged.
# M28: the shell itself is platform/text, shared with Unix, and the
# backend's cell metrics and dialogs retroplat's backends/textcell.
DOS_PLATFORM_SRC = $(filter-out platform/dos/main.c,$(wildcard platform/dos/*.c)) \
                     $(wildcard platform/text/*.c) \
                     $(wildcard $(RETROPLAT)/backends/textcell/*.c) \
                     $(wildcard $(RETROPLAT)/backends/dos/*.c)
DOS_PLATFORM_OBJ = $(addprefix $(DOS_BUILD)/app/,$(notdir $(DOS_PLATFORM_SRC:.c=.o)))

# dos-engine-check mirrors atari-engine-check/amiga-engine-check/
# mac-engine-check exactly: a link-free portability check of the SAME
# portable engine/ + offload/transport + services/ sources this project
# already tests on host, now proven under a 16-bit real-mode target too.
.PHONY: dos-engine-check
dos-engine-check: $(DOS_ENGINE_OBJ) $(DOS_TRANSPORT_OBJ) $(DOS_SERVICES_OBJ)
	@echo "engine + offload/transport + services cross-compile clean for Open Watcom DOS"

$(DOS_BUILD)/engine/%.o: engine/src/%.c | $(DOS_BUILD)/engine
	env $(DOS_ENV) $(DOSCC) $(DOS_STRICT_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

# The same object directory, sourced from retroplat's tree. GNU Make
# picks whichever rule's prerequisite actually exists, so the two rules
# above and below coexist without ambiguity.
$(DOS_BUILD)/engine/%.o: $(RETROPLAT)/src/%.c | $(DOS_BUILD)/engine
	env $(DOS_ENV) $(DOSCC) $(DOS_STRICT_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/transport/%.o: offload/transport/%.c | $(DOS_BUILD)/transport
	env $(DOS_ENV) $(DOSCC) $(DOS_STRICT_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/services/%.o: services/spell/%.c | $(DOS_BUILD)/services
	env $(DOS_ENV) $(DOSCC) $(DOS_STRICT_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/services/%.o: services/grammar/%.c | $(DOS_BUILD)/services
	env $(DOS_ENV) $(DOSCC) $(DOS_STRICT_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/common/%.o: platform/common/%.c | $(DOS_BUILD)/common
	env $(DOS_ENV) $(DOSCC) $(DOS_STRICT_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

# Phase 0's own smoke test (M14 T14.6's go/no-go gate) was a
# freestanding program with no engine/platform-dos linkage -- platform/
# dos/ didn't exist yet. Phase 2 (T14.2) grew it into a real selfcheck
# runner (host/tools/dos_smoke.c's own wp_dos_layout_selfcheck call),
# so it now needs the full platform/dos + engine/transport/services
# object set, same as SMOKE.PRG/AMISMOKE each needed from very early on.
$(DOS_BUILD)/smoke/%.o: host/tools/%.c | $(DOS_BUILD)/smoke
	env $(DOS_ENV) $(DOSCC) $(DOS_RELAXED_CFLAGS) $(DOS_INCLUDES) -i=$(RETROPLAT)/tests $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/smoke/conformance.o: $(RETROPLAT)/tests/conformance.c | $(DOS_BUILD)/smoke
	env $(DOS_ENV) $(DOSCC) $(DOS_RELAXED_CFLAGS) $(DOS_INCLUDES) -i=$(RETROPLAT)/tests -fo=$@ $<

$(DOS_BIN)/SMOKE.EXE: $(DOS_PLATFORM_OBJ) $(DOS_BUILD)/smoke/dos_smoke.o $(DOS_BUILD)/smoke/conformance.o $(DOS_ENGINE_OBJ) $(DOS_COMMON_OBJ) $(DOS_TRANSPORT_OBJ) $(DOS_SERVICES_OBJ) | $(DOS_BIN)
	$(call dos_overlay_link,$@,$^,$(DOS_BUILD)/smoke.lnk)

.PHONY: dos-smoke
dos-smoke: $(DOS_BIN)/SMOKE.EXE $(DOS_BIN)/RETROWP.HLP

# Prints the character sheet from RETROWP.EXE in each printer language,
# LPT1 captured by DOSBox-X, and checks the bytes (host/tools/ci_dos_print.sh).
.PHONY: dos-print-ci
dos-print-ci: $(DOS_BIN)/RETROWP.EXE $(DOS_BIN)/RETROWP.HLP
	host/tools/ci_dos_print.sh

# T14.2 (Phase 2) is the first phase that needs the engine linked in --
# render_fixture_paragraph/wp_dos_layout_selfcheck call into docmodel/
# layout/format_txt -- and since every backend links its ENGINE_OBJ as
# one indivisible unit (not just the specific .c files a given feature
# happens to touch), engine/src/offload_client.c's own references to
# plat_transport_* must resolve too even though nothing calls
# offload_init() yet -- see platform/dos/transport_dos.c's own comment
# on why an honest "always fails to open" stub is correct here, not a
# placeholder.
# app_shell.c #includes the generated help_retrowp.h (see the Atari/
# Amiga rules above for the same dependency) -- missing here until
# M15 Phase 4 caught it via a clean `make dos`/`make dos-smoke` failing
# when build/generated/ didn't exist yet; a real, narrow, pre-existing
# Makefile gap, not new build logic.
$(DOS_BUILD)/app/app_shell.o: $(GENERATED)/help_retrowp.h

$(DOS_BUILD)/app/%.o: platform/dos/%.c | $(DOS_BUILD)/app
	env $(DOS_ENV) $(DOSCC) $(DOS_RELAXED_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/app/%.o: $(RETROPLAT)/backends/dos/%.c | $(DOS_BUILD)/app
	env $(DOS_ENV) $(DOSCC) $(DOS_RELAXED_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/app/%.o: platform/text/%.c | $(DOS_BUILD)/app
	env $(DOS_ENV) $(DOSCC) $(DOS_RELAXED_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BUILD)/app/%.o: $(RETROPLAT)/backends/textcell/%.c | $(DOS_BUILD)/app
	env $(DOS_ENV) $(DOSCC) $(DOS_RELAXED_CFLAGS) $(DOS_INCLUDES) $(DOS_DEPFLAGS) -fo=$@ $<
	@$(call dos_depfix,$(@:.o=.d))

$(DOS_BIN)/RETROWP.EXE: $(DOS_PLATFORM_OBJ) $(DOS_BUILD)/app/main.o $(DOS_ENGINE_OBJ) $(DOS_COMMON_OBJ) $(DOS_TRANSPORT_OBJ) $(DOS_SERVICES_OBJ) | $(DOS_BIN)
	$(call dos_overlay_link,$@,$^,$(DOS_BUILD)/retrowp.lnk)

$(DOS_BUILD)/engine $(DOS_BUILD)/transport $(DOS_BUILD)/services $(DOS_BUILD)/common $(DOS_BUILD)/smoke $(DOS_BUILD)/app $(DOS_BIN):
	mkdir -p $@

# The manual ships beside the program on DOS, read when Help opens
# (TEXT_SYS_HELP_FILE): 30 KB the 640 KB machine no longer carries.
$(DOS_BIN)/RETROWP.HLP: docs/help/retrowp.help | $(DOS_BIN)
	cp $< $@

.PHONY: dos
dos: $(DOS_BIN)/RETROWP.EXE $(DOS_BIN)/RETROWP.HLP

# ---------------------------------------------------------------------
# Seam check -- now delegated, because the seam is its own project.
#
# It used to synthesize an include directory holding only the shareable
# headers, so that a backend reaching back into the engine failed to
# compile. That directory is now retroplat's actual include/, and the
# check is retroplat's own `make check-all`. Kept under the old names so
# CI and habit keep working, and because "is the platform layer still
# application-independent?" is a question RetroWP wants answered even
# though the code no longer lives here.
#
# An absent cross-toolchain skips rather than fails, in retroplat's
# Makefile, exactly as before.

.PHONY: seam-check seam-check-atari seam-check-amiga seam-check-mac seam-check-dos seam-check-all

seam-check seam-check-atari seam-check-amiga seam-check-mac seam-check-dos:
	$(MAKE) -C $(RETROPLAT) $(patsubst seam-%,%,$@)

# --------------------------------------------------------------------
# GEM4XE -- RetroWP on an Atari 8-bit, through gem4xe's GEM
# --------------------------------------------------------------------
# gem4xe (~/dev/gem4xe) is a port of GEM -- the VDI, then the AES -- to an
# Atari XL/XE with a 65C816 accelerator, VBXE and Ultimate 1MB.  It serves
# the same AES this project's ST shell already talks to, so this target is
# NOT a new front end: it is platform/atari/app_shell.c, unchanged,
# compiled for a different CPU against a different binding of the same
# calls.  What genuinely differs between the two GEMs lives in
# $(RETROPLAT)/backends/atari/gemcompat.h and the *_gem4xe.c files beside
# it; the shell says nothing about which machine it is on.
#
# LICENCE.  An application links no part of gem4xe -- it reaches the VDI,
# the AES and GEMDOS through three COP gates -- but it DOES compile in the
# application kit (gemlib.c, gemabi.s, crt_gemapp.s, clib.c), and the kit
# is GPLv2.  RETROWP.G4A is therefore a GPLv2 binary, while the engine and
# retroplat sources it is built from remain under their own licences.  See
# LICENSE.
#
# The three links are the kit's relocation scheme, not a mistake: nothing
# emits relocations for a program placed at load time, so the program is
# linked at its placeholders, again a page higher and again a bank higher,
# and mkg4a.py takes the bytes that moved as the loader's fixup lists.
GEM4XE_SDK   ?= $(HOME)/dev/gem4xe/build/gem4xe-sdk
CALYPSI65816 ?= $(HOME)/dev/toolchains/calypsi-65816

# The kit is a build product of the gem4xe tree, not a checked-in
# directory, so it can simply be absent -- `make sdk` over there creates
# it and a `rm -rf build` removes it again.  Without this the first
# failure is "gem.h: file not found" from a backend source, which points
# at the wrong tree entirely.
GEM4XE_GUARD = \
  test -f $(GEM4XE_SDK)/include/gem.h || { \
    echo "gem4xe kit not found at $(GEM4XE_SDK)"; \
    echo "  it is a build product: run 'make sdk' in the gem4xe tree,"; \
    echo "  or point GEM4XE_SDK at an unpacked gem4xe-sdk.tar.gz"; \
    exit 1; }

G4X_CC = $(CALYPSI65816)/bin/cc65816
G4X_AS = $(CALYPSI65816)/bin/as65816
G4X_LD = $(CALYPSI65816)/bin/ln65816

# --code-model=large because the code is in far banks and every call to it
# is a jsl.  --data-model=LARGE is the part that matters and is not the
# kit's default: it puts every global in far memory, which is the only
# reason this fits at all.  An application's near memory -- where the
# 65816's stack must live, in bank $00 by hardware -- is a 2 KB pool, and
# RetroWP's statics are far larger than that.  gemapp.scm names the `far`
# and `zfar` sections for exactly this model (GACS is written to it too).
GEM4XE_CFLAGS   = --code-model=large --data-model=large -O2

# linebreak.c is built at -O1, and the port does not run without it.
#
# At -O2 Calypsi 5.18 leaves this file's code calling plat_measure_text
# with the accumulator eight bits wide.  That function is compiled, like
# all C here, to be entered with a sixteen-bit accumulator, and its
# prologue carries two sixteen-bit immediates (SBC #$0128, ADC #$0134).
# Decoded eight-bit they are two bytes each instead of three, so the
# instruction stream slides out of step and lands on the $00 $00 inside
# an LDX #$0000 -- a BRK, 0x33 into the function, which is exactly where
# gem4xe's fault handler parks the machine.  Proved rather than guessed:
# the BRK frame on the stack gives P with M set and the faulting address,
# and decoding the bytes from the .g4a under M=1 predicts that address
# byte for byte.
#
# It is not gem4xe's B16 (tools/ccbug): that is a loop whose width switch
# lands before its back edge, and none of this tree's 46 translation units
# shows its listing signature.  This one crosses a call.
#
# -O1 on this one file is the whole fix -- the image stayed 3 code banks
# and ~203 KB (4 since Markdown, below), where -O1 everywhere needs 5
# banks and ~220 KB.
GEM4XE_O1_CFLAGS = --code-model=large --data-model=large -O1
GEM4XE_INCLUDES = -I engine/include -I $(RETROPLAT)/include \
                  -I $(RETROPLAT)/backends/atari -I platform/atari \
                  -I platform/common -I offload/transport \
                  -I services/spell -I services/grammar \
                  -I $(GEM4XE_SDK)/include -I $(GENERATED)

# Nine code banks: the far code measured ~262 KB when four left 480
# fragments unplaced on 2026-11-05 (~169 KB at four banks' introduction,
# 2026-10-28; fonts, the ruler bar's drags, sections and Page Setup
# since), borders, tables and frames (M16) filled the fifth by
# 2026-11-10, and drawings, pictures and the PostScript page writer the
# sixth by 2026-11-11 (14 KB short), and Atari Works, mail merge,
# styles and footnotes the seventh by 2026-11-12 (8 KB short), the
# eighth by T19.12, and screenline (T19.13) a ninth by 343 bytes on
# 2026-11-15, and the Chat window's transcript (chatlog.c, with the help
# pager's streaming wrap) a tenth by 2.1 KB on 2026-11-29, and Japanese
# input (romaji, the kana-to-Kanji dictionary and its converter, M27) an
# eleventh by 5.9 KB on 2026-12-02, and M28-M36 (Motif's shared parts,
# Atari Works parity, translation) a twelfth by some 50 KB, found
# 2026-12-23 when the gate was next run, and Go to Page a thirteenth by
# 2 KB the same day (the twelfth had been left all but full), and reading
# Atari Works' databases a fourteenth on 2026-12-27.  A bank holds
# just under 64 KB.  app-layout-n is
# gemapp.scm's own mechanism for that, and gem4xe's loader has been
# exercised on a spilled link (its test-m6).  STACK is raised from the
# kit's 256: the shell's own frames are small, but the engine's call
# chains are not the kit's example programs'.
GEM4XE_CBANKS ?= 14
GEM4XE_FBANKS ?= 1
# Raised from the kit's 2048/256: WP_AES_NEAR puts the menu tree and its
# strings in bank $00 (they are handed to the AES, which reads only that
# bank), so `near` carries ~1.2 KB of tree and `inear` the same again as
# its initialiser image.  GEM.COM gives an application the pool from
# $4800 to $7FFF -- about 14 KB -- so 256 + 4096 + 3072 sits well inside
# it.  The kit's defaults suit the kit's example programs; a word
# processor's menu bar is simply bigger than a calculator's.
#
# STACK is 4096 by measurement, not by taste: at the kit's 256 and at
# 1536 the program does not reach its first draw, and at 4096 it does
# (the screen clears to the page's white).  6144 behaves exactly as 4096,
# so 4096 is where the curve flattens rather than merely where it stopped
# failing.  BSS was 8192 until 2026-12-23, when the stack no longer fitted
# beside the near data (the menu's strings, which the AES reads in bank
# $00, had grown); 256 + 8704 + 3072 = 12032, inside GEM.COM's 14,336.
# 9216 since the Style menu (gap analysis step 4: a title, a box and
# three items, with their strings, 73 bytes past 8704's room):
# 256 + 9216 + 3072 = 12544.
# BITS 3328 since Draw and Draw Pattern (M40 T40.3): the near data's
# initialiser image came to 3092. 256 + 9216 + 3328 = 12800.
GEM4XE_BSS    ?= 9216
GEM4XE_BITS   ?= 3328
GEM4XE_STACK  ?= 4096

GEM4XE_BUILD = build/gem4xe
GEM4XE_BIN   = bin/gem4xe

# The -O1 exception above; here, where GEM4XE_BUILD has a value.
$(GEM4XE_BUILD)/linebreak.o: GEM4XE_CFLAGS = $(GEM4XE_O1_CFLAGS)
# help_doc.c too, since 2026-11-05. At -O2 Calypsi inlines
# parse_node_directive into wp_help_doc_parse and gives the name's end
# and the node-address temporary (node_count * 4) one stack slot, 41,s --
# then still adds that slot into the source pointer of the name's
# wp_strpool_append. A copy from the wrong place followed, landing over
# the node table at the start of the first heap arena: line_capacity read
# back as code bytes, mem_realloc was asked for 2 GB, gem4xe's Malloc
# answered a negative size with a bank-$00 block (its bug, fixed in
# gem4xe 49aa443), and the arena's sentinel overwrote PORTB -- the
# start-up hang of b345046, which followed CODE PLACEMENT only because
# placement decided what the stray copy read. Traced with gem4xe's
# instruction history; help_doc at -O1 passes in two different layouts
# where the allocator at -O1 alone does not. gem4xe's tools/ccbug holds it
# as a B24 candidate (stack slots: one slot live as two values), with no
# scan for the form yet -- so this -O1 is the only defence; keep it until
# ccbug can see the bug.
$(GEM4XE_BUILD)/help_doc.o: GEM4XE_CFLAGS = $(GEM4XE_O1_CFLAGS)

# timer_atari.c is NOT here: its clock() links on gem4xe now, but it
# busy-waits, and a spin that never calls the AES starves the accessories
# for the whole span.  timer_gem4xe.c is the same seam on evnt_timer, and
# it comes in with ATARI_GEM4XE_ONLY below.
GEM4XE_BACKEND_SRC = $(RETROPLAT)/backends/atari/dialog_atari.c \
                     $(RETROPLAT)/backends/atari/draw_atari.c \
                     $(RETROPLAT)/backends/atari/metrics_atari.c \
                     $(ATARI_GEM4XE_ONLY)

GEM4XE_OBJ = \
  $(patsubst engine/src/%.c,$(GEM4XE_BUILD)/%.o,$(filter engine/src/%,$(ENGINE_SRC))) \
  $(patsubst $(RETROPLAT)/src/%.c,$(GEM4XE_BUILD)/%.o,$(filter $(RETROPLAT)/src/%,$(ENGINE_SRC))) \
  $(patsubst offload/transport/%.c,$(GEM4XE_BUILD)/%.o,$(TRANSPORT_SRC)) \
  $(patsubst services/spell/%.c,$(GEM4XE_BUILD)/%.o,$(patsubst services/grammar/%.c,$(GEM4XE_BUILD)/%.o,$(SERVICES_SRC))) \
  $(patsubst platform/common/%.c,$(GEM4XE_BUILD)/%.o,$(PLATFORM_COMMON_SRC)) \
  $(patsubst $(RETROPLAT)/backends/atari/%.c,$(GEM4XE_BUILD)/%.o,$(GEM4XE_BACKEND_SRC)) \
  $(GEM4XE_BUILD)/app_shell.o $(GEM4XE_BUILD)/main.o \
  $(GEM4XE_BUILD)/gemlib.o $(GEM4XE_BUILD)/clib.o \
  $(GEM4XE_BUILD)/crt_gemapp.o $(GEM4XE_BUILD)/gemabi.o

# Every gem4xe object depends on the kit's headers, coarsely and on
# purpose.  The ST and DOS builds get this from -MMD depfiles; Calypsi can
# emit dependencies too, but the kit is four headers and an ABI change
# should rebuild everything anyway, so the blunt rule is the honest one.
#
# Without it `make gem4xe` answers "up to date" after gem4xe changes a
# declaration out from under it, and links a stale object that was correct
# against the old header -- a passing build of a binary that no longer
# matches its system.  That is not hypothetical: it is how a second port
# on this machine met the OBSPEC change tonight, and this tree had the
# same gap (verified by touching gem.h and watching make do nothing).
$(GEM4XE_OBJ): $(GEM4XE_SDK)/include/gem.h $(GEM4XE_SDK)/include/portab.h

$(GEM4XE_BUILD) $(GEM4XE_BIN):
	mkdir -p $@

$(GEM4XE_BUILD)/%.o: engine/src/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: $(RETROPLAT)/src/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: offload/transport/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: services/spell/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: services/grammar/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: platform/common/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: $(RETROPLAT)/backends/atari/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: platform/atari/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: $(GEM4XE_SDK)/lib/%.c | $(GEM4XE_BUILD)
	$(G4X_CC) $(GEM4XE_CFLAGS) $(GEM4XE_INCLUDES) -o $@ $<
$(GEM4XE_BUILD)/%.o: $(GEM4XE_SDK)/lib/%.s | $(GEM4XE_BUILD)
	$(G4X_AS) -o $@ $<

# The kit's bindings, without interprocedural cross-jumping.  gem4xe's own
# Makefile carries this rule and says to keep it if you build the bindings
# with your own rules, which this does.  At -O2 the compiler shares one
# identical tail across the GEMDOS bindings and parks it inside a single
# function's section, so under --data-model=large a program that calls
# Fread drags in clock, Tgettimeofday and Psystem it never calls -- and one
# more with every binding gem4xe adds.  Without the sharing each binding is
# its own section: a few bytes more for the ones actually called, nothing
# for the rest.
$(GEM4XE_BUILD)/gemlib.o: GEM4XE_CFLAGS += --no-interprocedural-cross-jump

$(GEM4XE_BUILD)/app_shell.o: $(GENERATED)/help_retrowp.h

GEM4XE_LDOPT = $(GEM4XE_SDK)/lib/gemapp.scm $(GEM4XE_OBJ) clib-lc-ld.a \
               --rtattr exit=simplified --cstartup gemapp \
               --stack-size $(GEM4XE_STACK)
# near base, far base, bss, bits, code banks, far-variable banks
GEM4XE_LAYOUT = $(GEM4XE_BSS) $(GEM4XE_BITS) $(GEM4XE_CBANKS) $(GEM4XE_FBANKS)

$(GEM4XE_BUILD)/retrowp.elf: $(GEM4XE_OBJ)
	$(G4X_LD) $(GEM4XE_LDOPT) -o $@ --list-file $(GEM4XE_BUILD)/retrowp.map \
	    --memories-expression "(app-layout-n #x1000 #x020000 $(GEM4XE_LAYOUT))"
$(GEM4XE_BUILD)/retrowp-near.elf: $(GEM4XE_OBJ)
	$(G4X_LD) $(GEM4XE_LDOPT) -o $@ \
	    --memories-expression "(app-layout-n #x1100 #x020000 $(GEM4XE_LAYOUT))"
$(GEM4XE_BUILD)/retrowp-far.elf: $(GEM4XE_OBJ)
	$(G4X_LD) $(GEM4XE_LDOPT) -o $@ \
	    --memories-expression "(app-layout-n #x1000 #x030000 $(GEM4XE_LAYOUT))"

$(GEM4XE_BIN)/RETROWP.G4A: $(GEM4XE_BUILD)/retrowp.elf \
                           $(GEM4XE_BUILD)/retrowp-near.elf \
                           $(GEM4XE_BUILD)/retrowp-far.elf | $(GEM4XE_BIN)
	python3 $(GEM4XE_SDK)/tools/mkg4a.py $(GEM4XE_BUILD)/retrowp.elf \
	    $(GEM4XE_BUILD)/retrowp-near.elf $(GEM4XE_BUILD)/retrowp-far.elf \
	    $@ --syms $(GEM4XE_BUILD)/retrowp.sym

.PHONY: gem4xe gem4xe-engine-check gem4xe-sdk-check gem4xe-check
# First, not as an order-only prerequisite of the object directory: a run
# that failed after creating that directory leaves it behind, and the
# check would then never run again.
gem4xe-sdk-check:
	@$(GEM4XE_GUARD)

gem4xe: gem4xe-sdk-check $(GEM4XE_BIN)/RETROWP.G4A

# The same free portability check the other targets get: the portable
# layers compiled for a 65816, with no shell and no link.
gem4xe-engine-check: $(filter $(GEM4XE_BUILD)/%,$(GEM4XE_OBJ))

# BOOTING IT, which is the check this shell did not have.  RetroWP goes on
# a floppy as GEM>DESKTOP.PRG, in the layout gem4xe's own product disk has
# (GEM.COM, 816.COM, GEM4XE.CFG and the resources in a GEM directory the
# boot batch changes into -- the shell opens the desktop by a bare name in
# the current directory, so a root-level DESKTOP.PRG is APP_E_FILE; and
# .PRG since gem4xe e9213f3, 2026-09-20: "a program is .PRG, not .G4A").
# It comes up under SpartaDOS X -- the cartridge
# supplies the DOS, the disk carries none -- so gem4xe's shell loop reads
# it with far_read_file and hands it to app_load, running the whole loader
# path: a format 4 header, a chunked copy of a 202 KB image, and fixups
# across four banks.  Needs the gem4xe tree BUILT (its GEM.COM and its
# symbols) and two fixtures named in its fixtures.toml, neither of which
# is ours to ship.
GEM4XE_TREE  ?= $(HOME)/dev/gem4xe
GEM4XE_XEX   ?= $(GEM4XE_TREE)/build/gem.xex
# The symbols travel WITH the GEM.COM, always -- they are read by address,
# so a gem.sym from another build answers plausible nonsense instead of
# failing.  app_near moved eleven bytes between two kits, and the gate,
# pointed at a pinned gem.xex but still reading the live tree's gem.sym,
# reported a steady 0 and called it a load failure.  Defaulting beside the
# xex means pinning one pins both.
GEM4XE_SYM   ?= $(dir $(GEM4XE_XEX))gem.sym
GEM4XE_ATR    = $(GEM4XE_BUILD)/RETROWP.ATR
GEM4XE_FIX    = $(shell python3 -c "import tomllib;print(tomllib.load(open('$(GEM4XE_TREE)/fixtures.toml','rb'))['spartados']['disk_32'])" 2>/dev/null)
GEM4XE_CART   = $(shell python3 -c "import tomllib;print(tomllib.load(open('$(GEM4XE_TREE)/fixtures.toml','rb'))['spartados']['sdx_cart'])" 2>/dev/null)

$(GEM4XE_ATR): $(GEM4XE_BIN)/RETROWP.G4A $(GEM4XE_XEX)
	@test -n "$(GEM4XE_FIX)" || \
	    { echo "retrowp: no SpartaDOS fixture: set [spartados].disk_32 in $(GEM4XE_TREE)/fixtures.toml"; exit 1; }
	@rm -f $@
# 4096 sectors, not the 2560 (320 KB) this started at: GEM.COM and
# RETROWP.G4A together outgrew that disk -- it had 23 sectors free, and one
# kit revision plus one rebuild wanted 28 more.  A gate that fails with
# "disk full" when both sides are healthy is a gate measuring the disk, so
# there is room to grow now.  SDFS sector numbers are 16 bits, so 4096 x
# 128 is nowhere near any limit; the DOS is the same SpartaDOS 3.2 either
# way, and under SDX this disk is just D1:.
# 8192 since 2026-11-30: RETROWP.G4A (343 KB, with Atari Works' keys) and
# GEM.COM outgrew 4096 by 30 sectors, the same way.
	python3 $(GEM4XE_TREE)/tools/mkspdisk.py "$(GEM4XE_FIX)" $(GEM4XE_XEX) $@ \
	    --sectors 8192 --name "GEM>GEM.COM" --boot "CD >GEM|GEM" --mkdir GEM \
	    --add $(GEM4XE_BIN)/RETROWP.G4A "GEM>DESKTOP.PRG" \
	    --add $(GEM4XE_TREE)/build/deskicon.rsc "GEM>DESKICON.RSC" \
	    --add $(GEM4XE_TREE)/build/lang.rsc "GEM>LANG.RSC" \
	    --add $(GEM4XE_TREE)/build/816.com "GEM>816.COM" \
	    --add $(GEM4XE_TREE)/build/gem4xe.cfg "GEM>GEM4XE.CFG"

gem4xe-check: $(GEM4XE_ATR)
	@test -n "$(GEM4XE_CART)" || \
	    { echo "retrowp: no SpartaDOS X cartridge: set [spartados].sdx_cart in $(GEM4XE_TREE)/fixtures.toml"; exit 1; }
	@GEM4XE_SYM="$(GEM4XE_SYM)" python3 tools/ci_gem4xe.py "$(GEM4XE_CART)"


# The B17 scan (gem4xe tools/ccbug/mscan.py): a call the compiler reaches
# with an 8-bit accumulator, when the callee was compiled to be entered
# with sixteen.  RetroWP met one as a BRK inside plat_measure_text, which
# is why engine/src/linebreak.c is built at -O1.
#
# THE FIXTURE RUNS FIRST, which is the reason this is a target and not a
# note in a document.  mscan under-reports on purpose -- it never reports
# a state it cannot prove -- so its silence is evidence only once
# something has made it speak.  It answered zero twice during its own
# development, from two unrelated causes, and both zeroes looked exactly
# like a clean tree.
#
# The assembly is a pass of its own because --assembly-source replaces the
# object rather than accompanying it.  It uses the same GEM4XE_CFLAGS and
# the same -O1 exception as the real build, so what is scanned is what is
# shipped; if that ever drifts, this comment is the thing that was wrong.
GEM4XE_MSCAN     = $(GEM4XE_TREE)/tools/ccbug/mscan.py
GEM4XE_MSCAN_FIX = $(GEM4XE_TREE)/tools/ccbug/mscan_b17.s
GEM4XE_ASMDIR    = $(GEM4XE_BUILD)/asm
GEM4XE_C_SRC     = $(filter %.c,$(ENGINE_SRC)) $(TRANSPORT_SRC) $(SERVICES_SRC) \
                   $(PLATFORM_COMMON_SRC) $(GEM4XE_BACKEND_SRC) \
                   platform/atari/app_shell.c platform/atari/main.c \
                   $(GEM4XE_SDK)/lib/gemlib.c $(GEM4XE_SDK)/lib/clib.c

.PHONY: gem4xe-mscan
gem4xe-mscan: $(GENERATED)/help_retrowp.h
	@test -f $(GEM4XE_MSCAN) || { echo "no mscan at $(GEM4XE_MSCAN)"; exit 1; }
	@python3 $(GEM4XE_MSCAN) $(GEM4XE_MSCAN_FIX) >/dev/null 2>&1; \
	    test $$? -eq 1 || { echo "mscan is SILENT on its own fixture: the scan is broken, and a zero below would mean nothing"; exit 1; }
	@echo "  control   mscan reports its own fixture, so it can speak"
	@rm -rf $(GEM4XE_ASMDIR); mkdir -p $(GEM4XE_ASMDIR)
	@for f in $(GEM4XE_C_SRC); do \
	    b=`basename $$f .c`; \
	    case $$b in \
	      linebreak|help_doc) fl="$(GEM4XE_O1_CFLAGS)";; \
	      *)         fl="$(GEM4XE_CFLAGS)";; \
	    esac; \
	    $(G4X_CC) $$fl $(GEM4XE_INCLUDES) --assembly-source $(GEM4XE_ASMDIR)/$$b.s $$f \
	        || { echo "mscan: $$f would not compile alone"; exit 1; }; \
	done
	@echo "  scanned   `ls $(GEM4XE_ASMDIR)/*.s | wc -l` translation units, as the build compiles them"
	@python3 $(GEM4XE_MSCAN) $(GEM4XE_ASMDIR)/*.s; \
	    test $$? -eq 0 || { echo "FAIL: the call(s) above are reached with an 8-bit accumulator -- tell gem4xe (ccbug B17)"; exit 1; }

# ---------------------------------------------------------------------------
# Apple IIGS (T13.6): the engine under ORCA/C, via Golden Gate.
#
# Only a portability gate for now -- there is no IIGS backend or app yet.
# It compiles the same engine/ + offload/transport + services/ sources the
# other *-engine-check targets do, under ORCA/C's full lint, after first
# proving on a fixture that the pipeline reports an error at all.  ORCA/C
# has a 16-bit int and 32-bit pointers, the same int width as the DOS build.
# No iix installed is a SKIP.  tools/iigs_engine_check.sh says why the
# sources are staged flat (ORCA's own types.h would otherwise win).
IIX ?= $(HOME)/dev/gem4xe/ref/iix

.PHONY: iigs-engine-check
iigs-engine-check:
	@tools/iigs_engine_check.sh $(IIX) $(RETROPLAT) $(ENGINE_SRC) $(TRANSPORT_SRC) $(SERVICES_SRC)

seam-check-all:
	$(MAKE) -C $(RETROPLAT) check-all

clean:
	rm -rf $(BUILD) $(BIN)

# Every .d emitted above, if any. Deliberately last, and deliberately a
# wildcard rather than a derived list: on a clean tree there are no .d
# files and nothing is included, which is exactly right because a clean
# tree compiles everything regardless.
DEPFILES := $(shell find build -name '*.d' 2>/dev/null)
-include $(DEPFILES)

# ---- AMIX and Atari System V (M28) ------------------------------------
# One static AMIX program, which Atari System V runs through its service
# pack's amx module. The compiler is m68k-atari-mint-gcc given SVR4's
# headers and ABI by manx's sysv4-cc, which says how; -O1 because that GCC
# miscompiled NetHack at -O2. The sysroot is a copy of an AMIX system's
# headers and libraries and never enters this repository. Absent any of
# them, the targets say so and stop.
MANX         ?= $(HOME)/dev/manx
ASV_CROSS    ?= $(HOME)/dev/amix/ashnazag/toolchain/amix
AMIX_SYSROOT ?= $(HOME)/opt/amix-sysroot/sysroot
UNIX_ENV      = AMIX_SYSROOT=$(AMIX_SYSROOT) ASV_CROSS=$(ASV_CROSS) \
                SVR4_AS=$(ASV_CROSS)/bin/m68k-cbm-sysv4-as
UNIX_CC       = env $(UNIX_ENV) $(MANX)/toolchain/sysv4-cc
UNIX_LD       = env $(UNIX_ENV) $(MANX)/toolchain/sysv4-ld
UNIX_BUILD    = $(BUILD)/unix
UNIX_BIN      = $(BIN)/unix
UNIX_INC      = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/host \
                -Iplatform/common -Ioffload/transport -Ibuild/generated -Iservices/spell \
                -Iservices/grammar
# __MINT__ and its kin are what that GCC says it is for; here it is not.
UNIX_CFLAGS   = -m68030 -m68881 -O1 -std=c89 -pedantic -Wall -Wextra -Werror -MMD \
                -U__MINT__ -U__atarist__ -Uatarist -Uatari $(UNIX_INC)
UNIX_HOST     = $(filter-out %/timer_host.c %/transport_host.c,$(wildcard $(RETROPLAT)/backends/host/*.c))
UNIX_TEST_SRC = $(ENGINE_SRC) $(UNIX_HOST) \
                $(RETROPLAT)/backends/unix/timer_unix.c $(RETROPLAT)/backends/unix/transport_unix.c \
                $(wildcard platform/common/*.c) $(wildcard offload/transport/*.c) \
                $(wildcard services/*/*.c) \
                $(filter-out %/gateway_harness.c,$(wildcard host/tests/*.c)) $(wildcard host/unix/*.c)
UNIX_TEST_OBJ = $(addprefix $(UNIX_BUILD)/,$(addsuffix .o,$(basename $(notdir $(UNIX_TEST_SRC)))))
vpath %.c engine/src $(RETROPLAT)/src $(RETROPLAT)/backends/host $(RETROPLAT)/backends/unix \
          platform/common offload/transport services/spell services/grammar host/tests host/unix

.PHONY: unix-tests
unix-tests: $(UNIX_BIN)/wptests

# The tests are the PC's, with the PC's headers and no claim to strictness.
UNIX_TEST_OBJ_ONLY = $(addprefix $(UNIX_BUILD)/,$(addsuffix .o,$(basename $(notdir \
                     $(wildcard host/tests/*.c) $(wildcard host/unix/*.c)))))
$(UNIX_TEST_OBJ_ONLY): UNIX_CFLAGS = -m68030 -m68881 -O1 -std=gnu89 -w -MMD \
                     -U__MINT__ -U__atarist__ -Uatarist -Uatari -include host/unix/compat.h \
                     -Ihost/tests -Ihost/tools $(UNIX_INC)
$(UNIX_BUILD)/%.o: %.c | $(GENERATED)/help_retrowp.h
	@mkdir -p $(UNIX_BUILD)
	$(UNIX_CC) $(UNIX_CFLAGS) -c $< -o $@
$(UNIX_BUILD)/sysv_rt.o: platform/unix/sysv_rt.c
	@mkdir -p $(UNIX_BUILD)
	$(UNIX_CC) -m68030 -m68881 -O2 -std=gnu99 -c $< -o $@
$(UNIX_BIN)/wptests: $(UNIX_TEST_OBJ) $(UNIX_BUILD)/sysv_rt.o
	@mkdir -p $(UNIX_BIN)
	$(UNIX_LD) -o $@ $^ -lsocket
-include $(wildcard $(UNIX_BUILD)/*.d)

# ---- RetroWP itself on a Unix terminal (M28 T28.2) ---------------------
# The text-mode shell DOS runs (platform/text), on curses: retroplat's
# backends/unix with its text-cell screen, the shared cell metrics and
# dialogs (backends/textcell), and the host backend's memory and
# clipboard, which are plain C. Two builds of the same sources:
#   make unix       bin/unix/retrowp, static, for AMIX and Atari System V
#                   (SVR4.0's curses is libtermlib.a; -lsocket for the
#                   gateway's TCP)
#   make unix-host  bin/unixhost/retrowp, with this machine's cc and
#                   ncursesw, to try a change in a terminal at once
UNIXAPP_DIRS  = engine/src $(RETROPLAT)/src platform/common offload/transport \
                services/spell services/grammar platform/text platform/unix \
                $(RETROPLAT)/backends/textcell $(RETROPLAT)/backends/unix
UNIXAPP_SRC   = $(ENGINE_SRC) $(wildcard platform/common/*.c) $(wildcard offload/transport/*.c) \
                $(wildcard services/*/*.c) $(wildcard platform/text/*.c) $(filter-out %/sysv_rt.c,$(wildcard platform/unix/*.c)) \
                $(wildcard $(RETROPLAT)/backends/textcell/*.c) $(wildcard $(RETROPLAT)/backends/unix/*.c) \
                $(RETROPLAT)/backends/host/mem_host.c $(RETROPLAT)/backends/host/clipboard_host.c
UNIXAPP_INC   = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/textcell \
                -I$(RETROPLAT)/backends/unix -I$(RETROPLAT)/backends/host -Iplatform/text \
                -Iplatform/unix -Iplatform/common -Ioffload/transport -I$(GENERATED) \
                -Iservices/spell -Iservices/grammar
UNIXAPP_NAMES = $(addsuffix .o,$(basename $(notdir $(UNIXAPP_SRC))))

UNIXAPP_BUILD  = $(BUILD)/unixapp
UNIXAPP_OBJ    = $(addprefix $(UNIXAPP_BUILD)/,$(UNIXAPP_NAMES))
UNIXAPP_CFLAGS = -m68030 -m68881 -O1 -std=c89 -pedantic -Wall -Wextra -Werror -MMD \
                 -U__MINT__ -U__atarist__ -Uatarist -Uatari $(UNIXAPP_INC)

.PHONY: unix unix-host
unix: $(UNIX_BIN)/retrowp
$(UNIX_BIN)/retrowp: $(UNIXAPP_OBJ) $(UNIX_BUILD)/sysv_rt.o
	@mkdir -p $(UNIX_BIN)
	$(UNIX_LD) -o $@ $^ -ltermlib -lsocket
$(UNIXAPP_OBJ): | $(GENERATED)/help_retrowp.h
define unixapp_rule
$$(UNIXAPP_BUILD)/%.o: $(1)/%.c
	@mkdir -p $$(UNIXAPP_BUILD)
	$$(UNIX_CC) $$(UNIXAPP_CFLAGS) -c $$< -o $$@
endef
$(foreach d,$(UNIXAPP_DIRS),$(eval $(call unixapp_rule,$(d))))
$(UNIXAPP_BUILD)/mem_host.o $(UNIXAPP_BUILD)/clipboard_host.o: $(UNIXAPP_BUILD)/%.o: $(RETROPLAT)/backends/host/%.c
	@mkdir -p $(UNIXAPP_BUILD)
	$(UNIX_CC) $(UNIXAPP_CFLAGS) -c $< -o $@
-include $(wildcard $(UNIXAPP_BUILD)/*.d)

UNIXHOST_BUILD  = $(BUILD)/unixhost
UNIXHOST_OBJ    = $(addprefix $(UNIXHOST_BUILD)/,$(UNIXAPP_NAMES))
UNIXHOST_CFLAGS = -O1 -g -std=c89 -pedantic -Wall -Wextra -Werror -MMD -DRP_CURSES_WIDE \
                  $(UNIXAPP_INC)
unix-host: $(BIN)/unixhost/retrowp
$(BIN)/unixhost/retrowp: $(UNIXHOST_OBJ)
	@mkdir -p $(BIN)/unixhost
	$(CC) -o $@ $^ -lncursesw
$(UNIXHOST_OBJ): | $(GENERATED)/help_retrowp.h
define unixhost_rule
$$(UNIXHOST_BUILD)/%.o: $(1)/%.c
	@mkdir -p $$(UNIXHOST_BUILD)
	$$(CC) $$(UNIXHOST_CFLAGS) -c $$< -o $$@
endef
$(foreach d,$(UNIXAPP_DIRS),$(eval $(call unixhost_rule,$(d))))
$(UNIXHOST_BUILD)/mem_host.o $(UNIXHOST_BUILD)/clipboard_host.o: $(UNIXHOST_BUILD)/%.o: $(RETROPLAT)/backends/host/%.c
	@mkdir -p $(UNIXHOST_BUILD)
	$(CC) $(UNIXHOST_CFLAGS) -c $< -o $@
-include $(wildcard $(UNIXHOST_BUILD)/*.d)

# ---- RetroWP on the Sinclair QL (M36 T36.7) ----------------------------
# The text-mode shell on retroplat's backends/ql, built with C68 (xtc68's
# qcc; XTC68 names its install if qcc is not on PATH). qcc mangles a
# source path with ".." in it, and exits 0 when a header is missing and
# no object is written, so every path is absolute and every object is
# looked for. bin/ql/retrowp ends with xtc68's "XTcc" trailer, which
# sQLux reads; host/tools/ci_ql.sh strips it for a QDOS floppy.
XTC68    ?=
QL_PATH   = $(if $(XTC68),PATH=$(XTC68)/bin:$$PATH,)
QL_BUILD  = $(BUILD)/ql
QL_BIN    = $(BIN)/ql
QL_DIRS   = engine/src $(RETROPLAT)/src platform/common offload/transport \
            services/spell services/grammar platform/text platform/ql \
            $(RETROPLAT)/backends/textcell $(RETROPLAT)/backends/ql
# Less pagecanvas.c, as DOS: the text shells have no page view, and a 640K
# QL had no room for it (2026-12-23); app_ctx.c skips its one call under
# WP_NO_PAGE_CANVAS.
QL_SRC    = $(ENGINE_SRC) $(filter-out platform/common/pagecanvas.c platform/common/picdrag.c platform/common/drawshape.c,$(wildcard platform/common/*.c)) $(wildcard offload/transport/*.c) \
            $(wildcard services/*/*.c) $(wildcard platform/text/*.c) $(wildcard platform/ql/*.c) \
            $(wildcard $(RETROPLAT)/backends/textcell/*.c) $(wildcard $(RETROPLAT)/backends/ql/*.c)
QL_INC    = $(addprefix -I,$(abspath engine/include $(RETROPLAT)/include $(RETROPLAT)/backends/textcell \
            $(RETROPLAT)/backends/zx $(RETROPLAT)/backends/ql platform/text platform/ql \
            platform/common offload/transport $(GENERATED) services/spell services/grammar engine/src))
QL_OBJ    = $(addprefix $(QL_BUILD)/,$(addsuffix .o,$(basename $(notdir $(QL_SRC)))))

.PHONY: ql ql-ci
ql: $(QL_BIN)/retrowp $(QL_BIN)/retrowp_hlp
# The manual, read from the data directory when Help opens
# (TEXT_SYS_HELP_FILE), as DOS's RETROWP.HLP.
$(QL_BIN)/retrowp_hlp: docs/help/retrowp.help
	@mkdir -p $(QL_BIN)
	cp $< $@
$(QL_BIN)/retrowp: $(QL_OBJ)
	@mkdir -p $(QL_BIN)
	cd $(QL_BUILD) && $(QL_PATH) qcc -o $(abspath $@) $(notdir $(QL_OBJ))
	@test -s $@ || { echo "ql: qcc wrote no $@"; exit 1; }
# qcc writes no dependency files, so every object waits on every header: a
# struct changed in one and the objects not rebuilt opened an empty document.
QL_HDR    = $(wildcard $(patsubst -I%,%/*.h,$(QL_INC)))
$(QL_OBJ): | $(GENERATED)/help_retrowp.h
$(QL_OBJ): $(QL_HDR)
define ql_rule
$$(QL_BUILD)/%.o: $(1)/%.c
	@mkdir -p $$(QL_BUILD)
	@rm -f $$@
	cd $$(QL_BUILD) && $$(QL_PATH) qcc -O -DWP_NO_PAGE_CANVAS $$(QL_INC) -c $$(abspath $$<) -o $$(notdir $$@)
	@test -s $$@ || { echo "ql: qcc wrote no $$@"; exit 1; }
endef
$(foreach d,$(QL_DIRS),$(eval $(call ql_rule,$(d))))

# RetroWP in sQLux (a Gold Card's 2 MB) and MAME's QL (Trump Card 512K):
# see host/tools/ci_ql.sh for what it checks and what it needs.
ql-ci: $(QL_BIN)/retrowp
	@XTC68=$(XTC68) host/tools/ci_ql.sh

# ---- RetroWP under Motif (M28 T28.4) -----------------------------------
# platform/motif's shell on retroplat's X11 backend (drawing, core-font
# metrics) and Motif backend (dialogs, clipboard), with the Unix backend's
# files, timer and transport. Written to X11R4's and Motif 1.1's API, which
# Atari System V ships; AMIX has no Motif of its own and takes amigaux's.
#   make motif-host   bin/motifhost/retrowp, this machine's cc, Xm/Xt/X11
#                     (Open Motif 2.3), to try a change at once
#   make motif-objs   bin/unix/retrowp-x.o, one relocatable object (ld -r)
#                     compiled against ASV's own X11R4 and Motif 1.1 headers
#                     (ASV_X11_INC, taken from an ASV system and never in
#                     this repository); the machine's ld finishes it against
#                     its own libXm, libXt and libX11 (platform/unix/pkg)
ASV_X11_INC  ?= $(HOME)/opt/asv-motif/include
MOTIF_DIRS    = engine/src $(RETROPLAT)/src platform/common offload/transport \
                services/spell services/grammar platform/motif \
                $(RETROPLAT)/backends/x11 $(RETROPLAT)/backends/motif $(RETROPLAT)/backends/unix
MOTIF_SRC     = $(ENGINE_SRC) $(wildcard platform/common/*.c) $(wildcard offload/transport/*.c) \
                $(wildcard services/*/*.c) $(wildcard platform/motif/*.c) \
                $(wildcard $(RETROPLAT)/backends/x11/*.c) $(wildcard $(RETROPLAT)/backends/motif/*.c) \
                $(RETROPLAT)/backends/unix/file_unix.c $(RETROPLAT)/backends/unix/timer_unix.c \
                $(RETROPLAT)/backends/unix/transport_unix.c $(RETROPLAT)/backends/host/mem_host.c
MOTIF_INC     = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/x11 \
                -I$(RETROPLAT)/backends/motif -I$(RETROPLAT)/backends/host -Iplatform/motif \
                -Iplatform/common -Ioffload/transport -I$(GENERATED) -Iservices/spell -Iservices/grammar
MOTIF_NAMES   = $(addsuffix .o,$(basename $(notdir $(MOTIF_SRC))))

MOTIFHOST_BUILD  = $(BUILD)/motifhost
MOTIFHOST_OBJ    = $(addprefix $(MOTIFHOST_BUILD)/,$(MOTIF_NAMES))
MOTIFHOST_CFLAGS = -O1 -g -std=c89 -pedantic -Wall -Wextra -Werror -MMD $(MOTIF_INC)
.PHONY: motif-host motif-objs
motif-host: $(BIN)/motifhost/retrowp
$(BIN)/motifhost/retrowp: $(MOTIFHOST_OBJ)
	@mkdir -p $(BIN)/motifhost
	$(CC) -o $@ $^ -lXm -lXt -lX11
$(MOTIFHOST_OBJ): | $(GENERATED)/help_retrowp.h
define motifhost_rule
$$(MOTIFHOST_BUILD)/%.o: $(1)/%.c
	@mkdir -p $$(MOTIFHOST_BUILD)
	$$(CC) $$(MOTIFHOST_CFLAGS) -c $$< -o $$@
endef
$(foreach d,$(MOTIF_DIRS),$(eval $(call motifhost_rule,$(d))))
$(MOTIFHOST_BUILD)/mem_host.o: $(RETROPLAT)/backends/host/mem_host.c
	@mkdir -p $(MOTIFHOST_BUILD)
	$(CC) $(MOTIFHOST_CFLAGS) -c $< -o $@
-include $(wildcard $(MOTIFHOST_BUILD)/*.d)

# The X headers last, after AMIX's own, so libc's are never shadowed.
MOTIFAPP_BUILD  = $(BUILD)/motifapp
MOTIFAPP_OBJ    = $(addprefix $(MOTIFAPP_BUILD)/,$(MOTIF_NAMES))
MOTIFAPP_CFLAGS = -m68030 -m68881 -O1 -std=c89 -pedantic -Wall -Wextra -Werror -MMD \
                  -U__MINT__ -U__atarist__ -Uatarist -Uatari $(MOTIF_INC) -idirafter $(ASV_X11_INC)
motif-objs: $(UNIX_BIN)/retrowp-x.o
$(UNIX_BIN)/retrowp-x.o: $(MOTIFAPP_OBJ) $(UNIX_BUILD)/sysv_rt.o
	@mkdir -p $(UNIX_BIN)
	$(ASV_CROSS)/bin/m68k-cbm-sysv4-ld -r -o $@ $^ $(UNIX_LIBGCC)
$(MOTIFAPP_OBJ): | $(GENERATED)/help_retrowp.h
define motifapp_rule
$$(MOTIFAPP_BUILD)/%.o: $(1)/%.c
	@mkdir -p $$(MOTIFAPP_BUILD)
	$$(UNIX_CC) $$(MOTIFAPP_CFLAGS) -c $$< -o $$@
endef
$(foreach d,$(MOTIF_DIRS),$(eval $(call motifapp_rule,$(d))))
$(MOTIFAPP_BUILD)/mem_host.o: $(RETROPLAT)/backends/host/mem_host.c
	@mkdir -p $(MOTIFAPP_BUILD)
	$(UNIX_CC) $(MOTIFAPP_CFLAGS) -c $< -o $@
-include $(wildcard $(MOTIFAPP_BUILD)/*.d)

# ---- RetroWP on the Enlightenment libraries (M39) ------------------------
# platform/efl's shell on retroplat's FreeType backend (drawing and font
# metrics into a pixel buffer) and EFL backend (dialogs, file selector,
# clipboard), with the Unix backend's files, timer and transport. For a
# Linux desktop; needs elementary, freetype2 and fontconfig (pkg-config).
#   make efl          bin/efl/eretrowp
#   make efl-ci       build it and drive it, in a container (needs podman)
#                     (docs/efl-platform.md)
EFL_PKGS   = elementary freetype2 fontconfig
EFL_BUILD ?= $(BUILD)/efl
EFL_DIRS   = engine/src $(RETROPLAT)/src platform/common offload/transport \
             services/spell services/grammar platform/efl \
             $(RETROPLAT)/backends/ft $(RETROPLAT)/backends/efl $(RETROPLAT)/backends/unix
EFL_SRC    = $(ENGINE_SRC) $(wildcard platform/common/*.c) $(wildcard offload/transport/*.c) \
             $(wildcard services/*/*.c) $(wildcard platform/efl/*.c) \
             $(wildcard $(RETROPLAT)/backends/ft/*.c) $(wildcard $(RETROPLAT)/backends/efl/*.c) \
             $(RETROPLAT)/backends/unix/file_unix.c $(RETROPLAT)/backends/unix/timer_unix.c \
             $(RETROPLAT)/backends/unix/transport_unix.c $(RETROPLAT)/backends/host/mem_host.c
EFL_OBJ    = $(addprefix $(EFL_BUILD)/,$(addsuffix .o,$(basename $(notdir $(EFL_SRC)))))
EFL_INC    = -Iengine/include -I$(RETROPLAT)/include -I$(RETROPLAT)/backends/ft \
             -I$(RETROPLAT)/backends/efl -I$(RETROPLAT)/backends/host -Iplatform/efl \
             -Iplatform/common -Ioffload/transport -I$(GENERATED) -Iservices/spell -Iservices/grammar
EFL_CFLAGS = -O2 -g -std=gnu99 -Wall -Wextra -Werror -MMD $(EFL_INC) \
             $(patsubst -I%,-isystem %,$(shell pkg-config --cflags $(EFL_PKGS) 2>/dev/null))
.PHONY: efl efl-ci
efl-ci:
	host/tools/ci_efl.sh
efl: $(BIN)/efl/eretrowp
$(BIN)/efl/eretrowp: $(EFL_OBJ)
	@mkdir -p $(BIN)/efl
	$(CC) -o $@ $^ $(shell pkg-config --libs $(EFL_PKGS) 2>/dev/null)
$(EFL_OBJ): | $(GENERATED)/help_retrowp.h
define efl_rule
$$(EFL_BUILD)/%.o: $(1)/%.c
	@mkdir -p $$(EFL_BUILD)
	$$(CC) $$(EFL_CFLAGS) -c $$< -o $$@
endef
$(foreach d,$(EFL_DIRS),$(eval $(call efl_rule,$(d))))
$(EFL_BUILD)/mem_host.o: $(RETROPLAT)/backends/host/mem_host.c
	@mkdir -p $(EFL_BUILD)
	$(CC) $(EFL_CFLAGS) -c $< -o $@
-include $(wildcard $(EFL_BUILD)/*.d)

# The program and the tests as one relocatable object each (ld -r): ours,
# manx's run-time pieces and the gcc helpers they call, with nothing of
# the system's. The machine's own ld finishes them against its own start-
# up files and libraries (platform/unix/pkg/link.sh), so a package carries
# no AMIX or ASV code (dist/NOTICE.txt).
UNIX_LIBGCC = $(lastword $(wildcard $(ASV_CROSS)/lib/gcc-lib/m68k-cbm-sysv4/*/libgcc.a))
.PHONY: unix-objs
unix-objs: $(UNIX_BIN)/retrowp.o $(UNIX_BIN)/wptests.o
$(UNIX_BIN)/retrowp.o: $(UNIXAPP_OBJ) $(UNIX_BUILD)/sysv_rt.o
	@mkdir -p $(UNIX_BIN)
	$(ASV_CROSS)/bin/m68k-cbm-sysv4-ld -r -o $@ $^ $(UNIX_LIBGCC)
$(UNIX_BIN)/wptests.o: $(UNIX_TEST_OBJ) $(UNIX_BUILD)/sysv_rt.o
	@mkdir -p $(UNIX_BIN)
	$(ASV_CROSS)/bin/m68k-cbm-sysv4-ld -r -o $@ $^ $(UNIX_LIBGCC)

# The SVR4 package's files (M28 T28.3; platform/unix/pkg/mkpkg.sh says
# what goes where): pkginfo, prototype and the tree under build/unixpkg.
# The datastream, retrowp.pkg, is made on AMIX or ASV by their own pkgmk
# and pkgtrans, which host/tools/ci_unix_matrix.sh runs and checks.
UNIX_PKG_VERSION ?= $(shell git describe --tags 2>/dev/null | sed 's/^v//')
.PHONY: unix-pkg
# The window version goes in only where ASV's X headers are, to compile it
# against; without them the package is the terminal version alone.
UNIX_PKG_X := $(if $(wildcard $(ASV_X11_INC)/Xm/Xm.h),$(UNIX_BIN)/retrowp-x.o)
unix-pkg: $(UNIX_BIN)/retrowp.o $(UNIX_PKG_X) $(BUILD)/WPCJK.FNT $(BUILD)/WPSKK.DIC $(BUILD)/WPJIS.TBL
	sh platform/unix/pkg/mkpkg.sh $(BUILD)/unixpkg $(or $(UNIX_PKG_VERSION),0)
