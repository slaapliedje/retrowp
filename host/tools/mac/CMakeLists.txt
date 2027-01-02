# M12 CI/build fixtures -- Retro68/CMake-only, per docs/mac-platform.md's
# own explanation of why Mac resource-fork packaging can't be a plain
# Makefile recipe the way every other backend's build is. Build with:
#   mkdir -p build && cd build
#   cmake .. -DCMAKE_TOOLCHAIN_FILE=<retro68-build>/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake -G "Unix Makefiles"
#   make
cmake_minimum_required(VERSION 3.10)
project(retrowp_mac C CXX)

set(RETROWP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../..)

# retroplat: the platform seam and the Mac backend, extracted out of this
# repo per docs/platform-extraction.md. Overridable the same way the
# top-level Makefile's own RETROPLAT is:
#   cmake .. -DRETROPLAT_ROOT=/path/to/retroplat
if(NOT DEFINED RETROPLAT_ROOT)
    set(RETROPLAT_ROOT ${RETROWP_ROOT}/../retroplat)
endif()

# rwpci_launcher: injected exactly ONCE into the fixture template's own
# Startup Items (see host/tools/mac_hfs/), never rebuilt/reinjected per
# CI run -- only rebuild+reinject if launcher.c itself changes.
add_application(rwpci_launcher launcher.c)

# Two roots since the extraction: the app shell is still this project's
# (it IS the word processor), while mem/file/clipboard/timer/draw/metrics/
# dialog/transport come from retroplat's Mac backend. main.c is excluded
# because RETROWP supplies it and mac_smoke supplies smoke.c instead --
# mirroring ATARI_PLATFORM_SRC/AMIGA_PLATFORM_SRC's own filter-out
# convention in the top-level Makefile, which now spans two roots too.
file(GLOB RETROWP_MAC_PLATFORM_SRC ${RETROWP_ROOT}/platform/mac/*.c)
list(FILTER RETROWP_MAC_PLATFORM_SRC EXCLUDE REGEX ".*/main\\.c$")
file(GLOB RETROPLAT_MAC_SRC ${RETROPLAT_ROOT}/backends/mac/*.c)
list(APPEND RETROWP_MAC_PLATFORM_SRC ${RETROPLAT_MAC_SRC})

# The whole portable engine, including offload_client.c now that
# transport_mac.c (Phase 4) implements plat_transport_* -- excluded up
# through Phase 3, same reasoning amiga_smoke.c's own Phase 1 Makefile
# rule gives for the identical exclusion, re-included once Amiga's own
# T9.3 landed transport_amiga.c. offload_client.c itself needs
# offload/transport's wire.c/caps_codec.c (framing/CRC and capability
# encoding), matching ATARI_TRANSPORT_OBJ/AMIGA_TRANSPORT_OBJ in the
# top-level Makefile.
file(GLOB RETROWP_ENGINE_SRC ${RETROWP_ROOT}/engine/src/*.c)
# endian.c/utf8.c moved to retroplat with the seam they belong to.
file(GLOB RETROPLAT_PORTABLE_SRC ${RETROPLAT_ROOT}/src/*.c)
list(APPEND RETROWP_ENGINE_SRC ${RETROPLAT_PORTABLE_SRC})
file(GLOB RETROWP_TRANSPORT_SRC ${RETROWP_ROOT}/offload/transport/*.c)
# The spell and grammar services, which the portable Tools actions
# (platform/common/tools.c) call; matching MAC_SERVICES_OBJ in the
# top-level Makefile.
file(GLOB RETROWP_SERVICES_SRC ${RETROWP_ROOT}/services/spell/*.c ${RETROWP_ROOT}/services/grammar/*.c)

# config.c/help_doc.c/help_view.c/statusline.c (Phase 5): the retrofit
# that wires config-driven keymap selection, the help pager, and the
# status line into app_shell.c -- matching ATARI_COMMON_OBJ/
# AMIGA_COMMON_OBJ's own membership in the top-level Makefile.
set(RETROWP_COMMON_SRC
    ${RETROWP_ROOT}/platform/common/actions.c
    ${RETROWP_ROOT}/platform/common/app_ctx.c
    ${RETROWP_ROOT}/platform/common/keymap.c
    ${RETROWP_ROOT}/platform/common/viewport.c
    ${RETROWP_ROOT}/platform/common/pageview.c
    ${RETROWP_ROOT}/platform/common/paraborder.c
    ${RETROWP_ROOT}/platform/common/drawpaint.c
    ${RETROWP_ROOT}/platform/common/mergeview.c
    ${RETROWP_ROOT}/platform/common/imgcache.c
    ${RETROWP_ROOT}/platform/common/cisummary.c
    ${RETROWP_ROOT}/platform/common/devout.c
    ${RETROWP_ROOT}/platform/common/psdev.c
    ${RETROWP_ROOT}/platform/common/pageprint.c
    ${RETROWP_ROOT}/platform/common/pagecanvas.c
    ${RETROWP_ROOT}/platform/common/picdrag.c
    ${RETROWP_ROOT}/platform/common/drawshape.c
    ${RETROWP_ROOT}/platform/common/rulerbar.c
    ${RETROWP_ROOT}/platform/common/prompt.c
    ${RETROWP_ROOT}/platform/common/selspan.c
    ${RETROWP_ROOT}/platform/common/screenline.c
    ${RETROWP_ROOT}/platform/common/recovery.c
    ${RETROWP_ROOT}/platform/common/autosave.c
    ${RETROWP_ROOT}/platform/common/docs.c
    ${RETROWP_ROOT}/platform/common/settings.c
    ${RETROWP_ROOT}/platform/common/prefs.c
    ${RETROWP_ROOT}/platform/common/pistore.c
    ${RETROWP_ROOT}/platform/common/typemacro.c
    ${RETROWP_ROOT}/platform/common/translate_ui.c
    ${RETROWP_ROOT}/platform/common/tools.c
    ${RETROWP_ROOT}/platform/common/config.c
    ${RETROWP_ROOT}/platform/common/help_doc.c
    ${RETROWP_ROOT}/platform/common/help_view.c
    ${RETROWP_ROOT}/platform/common/statusline.c
    ${RETROWP_ROOT}/platform/common/menucheck.c
)

# build/generated/help_retrowp.h (Phase 5) is produced by the top-level
# Makefile's own gen_help_header rule from docs/help/retrowp.help --
# `make build/generated/help_retrowp.h` (run by host/tools/ci_mac.sh
# before invoking cmake) must have already generated it once; this
# CMake project only ever consumes it as an ordinary generated header,
# the same relationship ATARI_INCLUDES/AMIGA_INCLUDES's own -I$(GENERATED)
# has to it in the top-level Makefile.
set(RETROWP_INCLUDES
    ${RETROWP_ROOT}/engine/include
    ${RETROPLAT_ROOT}/include
    ${RETROPLAT_ROOT}/backends/mac
    ${RETROWP_ROOT}/platform/mac
    ${RETROWP_ROOT}/platform/common
    ${RETROWP_ROOT}/services/spell
    ${RETROWP_ROOT}/services/grammar
    ${RETROWP_ROOT}/offload/transport
    ${RETROWP_ROOT}/build/generated
)

# mac_smoke: rebuilt every CI run, copied fresh onto the ExtFS share as
# CI_TARGET.APPL by host/tools/mac_ci_lib.sh.
add_application(mac_smoke
    smoke.c
    ${RETROWP_MAC_PLATFORM_SRC}
    ${RETROWP_COMMON_SRC}
    ${RETROWP_ENGINE_SRC}
    ${RETROWP_TRANSPORT_SRC} ${RETROWP_SERVICES_SRC}
)
target_include_directories(mac_smoke PRIVATE ${RETROWP_INCLUDES})

# RETROWP: the real application shell (Phase 2 onward).
add_application(RETROWP
    ${RETROWP_ROOT}/platform/mac/main.c
    ${RETROWP_ROOT}/platform/mac/retrowp.r
    ${RETROWP_MAC_PLATFORM_SRC}
    ${RETROWP_COMMON_SRC}
    ${RETROWP_ENGINE_SRC}
    ${RETROWP_TRANSPORT_SRC} ${RETROWP_SERVICES_SRC}
    CREATOR RWP1
)
target_include_directories(RETROWP PRIVATE ${RETROWP_INCLUDES})
# The Finder reads the bundle (retrowp.r: its icons and the documents it
# owns) only with hasBundle set, which Rez cannot write.
add_custom_command(TARGET RETROWP_APPL POST_BUILD
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/set_bundle_bit.py RETROWP
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
