#!/bin/bash
# build.sh - build the Phase 2 and Phase 3 classic68k tests.
# Links against translator/build/lib/libppx.a (ppcx without main) and src/classic68k.
set -e
cd "$(dirname "$0")/../.."   # repository root
ROOT=$PWD
TRANS=$ROOT/translator
SDK="-F$(xcrun --show-sdk-path)/System/Library/Frameworks/OpenDirectory.framework/Frameworks"
FRAMEWORKS="-framework CoreFoundation -framework CoreGraphics -framework IOSurface \
  -framework Security -framework IOKit -framework SystemConfiguration -framework CoreText \
  -framework OpenGL -framework AudioUnit -framework CoreAudio -framework AudioToolbox \
  -framework CoreMIDI -framework OpenDirectory -framework CoreServices -framework ApplicationServices -framework Carbon -framework Cocoa \
  -lobjc -lffi"
CFLAGS="-arch arm64 -mmacosx-version-min=11.0 -O2 -g -std=gnu11 -ffp-model=strict \
  -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
  -I$TRANS/src -I$ROOT/src/classic68k"

mkdir -p tests/classic68k/build

# Common classic68k objects (Phase 2 + Phase 3).
clang $CFLAGS -c $ROOT/src/classic68k/m68k.c \
    -o tests/classic68k/build/m68k.o
clang $CFLAGS -c $ROOT/src/classic68k/classic68k_bridge.c \
    -o tests/classic68k/build/classic68k_bridge.o
clang $CFLAGS -c $ROOT/src/classic68k/classic.c \
    -o tests/classic68k/build/classic.o
clang $CFLAGS -c $ROOT/src/classic68k/resource_fork.c \
    -o tests/classic68k/build/resource_fork.o
clang $CFLAGS -c $ROOT/src/classic68k/trap_registry.c \
    -o tests/classic68k/build/trap_registry.o
clang $CFLAGS -c $ROOT/src/classic68k/trap_dispatch.c \
    -o tests/classic68k/build/trap_dispatch.o
clang $CFLAGS -c $ROOT/src/classic68k/a5world.c \
    -o tests/classic68k/build/a5world.o
clang $CFLAGS -c $ROOT/src/classic68k/lowmem.c \
    -o tests/classic68k/build/lowmem.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_run.c \
    -o tests/classic68k/build/classic_run.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_mem.c \
    -o tests/classic68k/build/classic_mem.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_res.c \
    -o tests/classic68k/build/classic_res.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_qd.c \
    -o tests/classic68k/build/classic_qd.o
clang $CFLAGS -x objective-c -c $ROOT/src/classic68k/classic_carbon.m \
    -o tests/classic68k/build/classic_carbon.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_pef.c \
    -o tests/classic68k/build/classic_pef.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_sound.c \
    -o tests/classic68k/build/classic_sound.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_time.c \
    -o tests/classic68k/build/classic_time.o
clang $CFLAGS -x objective-c -c $ROOT/src/classic68k/classic_scrap.m \
    -o tests/classic68k/build/classic_scrap.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_network.c \
    -o tests/classic68k/build/classic_network.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_lists.c \
    -o tests/classic68k/build/classic_lists.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_sane.c \
    -o tests/classic68k/build/classic_sane.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_printing.c \
    -o tests/classic68k/build/classic_printing.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_textedit.c \
    -o tests/classic68k/build/classic_textedit.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_script.c \
    -o tests/classic68k/build/classic_script.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_alias.c \
    -o tests/classic68k/build/classic_alias.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_help.c \
    -o tests/classic68k/build/classic_help.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_edition.c \
    -o tests/classic68k/build/classic_edition.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_appleevents.c \
    -o tests/classic68k/build/classic_appleevents.o

# Phase 2 proof of concept.
clang $CFLAGS -c tests/classic68k/test_po.c \
    -o tests/classic68k/build/test_po.o
clang -arch arm64 -o tests/classic68k/build/test_po \
  tests/classic68k/build/test_po.o \
  tests/classic68k/build/m68k.o \
  tests/classic68k/build/classic68k_bridge.o \
  $TRANS/build/lib/libppx.a \
  $SDK $FRAMEWORKS

# Phase 3 subsystem test.
clang $CFLAGS -c tests/classic68k/test_classic3.c \
    -o tests/classic68k/build/test_classic3.o
clang -arch arm64 -o tests/classic68k/build/test_classic3 \
  tests/classic68k/build/test_classic3.o \
  tests/classic68k/build/m68k.o \
  tests/classic68k/build/classic68k_bridge.o \
  tests/classic68k/build/classic.o \
  tests/classic68k/build/resource_fork.o \
  tests/classic68k/build/trap_registry.o \
  tests/classic68k/build/trap_dispatch.o \
  tests/classic68k/build/a5world.o \
  tests/classic68k/build/lowmem.o \
  tests/classic68k/build/classic_run.o \
  tests/classic68k/build/classic_mem.o \
  tests/classic68k/build/classic_res.o \
  tests/classic68k/build/classic_qd.o \
  tests/classic68k/build/classic_carbon.o \
  tests/classic68k/build/classic_pef.o \
  tests/classic68k/build/classic_sound.o \
  tests/classic68k/build/classic_time.o \
  tests/classic68k/build/classic_scrap.o \
  tests/classic68k/build/classic_network.o \
  tests/classic68k/build/classic_lists.o \
  tests/classic68k/build/classic_sane.o \
  tests/classic68k/build/classic_printing.o \
  tests/classic68k/build/classic_textedit.o \
  tests/classic68k/build/classic_script.o \
  tests/classic68k/build/classic_alias.o \
  tests/classic68k/build/classic_help.o \
  tests/classic68k/build/classic_edition.o \
  tests/classic68k/build/classic_appleevents.o \
  $TRANS/build/lib/libppx.a \
  $SDK $FRAMEWORKS

# End-to-end GUI test (AppKit/Carbon front end).
clang $CFLAGS -c tests/classic68k/test_gui.c \
    -o tests/classic68k/build/test_gui.o
clang -arch arm64 -o tests/classic68k/build/test_gui \
  tests/classic68k/build/test_gui.o \
  tests/classic68k/build/m68k.o \
  tests/classic68k/build/classic68k_bridge.o \
  tests/classic68k/build/classic.o \
  tests/classic68k/build/resource_fork.o \
  tests/classic68k/build/trap_registry.o \
  tests/classic68k/build/trap_dispatch.o \
  tests/classic68k/build/a5world.o \
  tests/classic68k/build/lowmem.o \
  tests/classic68k/build/classic_run.o \
  tests/classic68k/build/classic_mem.o \
  tests/classic68k/build/classic_res.o \
  tests/classic68k/build/classic_qd.o \
  tests/classic68k/build/classic_carbon.o \
  tests/classic68k/build/classic_pef.o \
  tests/classic68k/build/classic_sound.o \
  tests/classic68k/build/classic_time.o \
  tests/classic68k/build/classic_scrap.o \
  tests/classic68k/build/classic_network.o \
  tests/classic68k/build/classic_lists.o \
  tests/classic68k/build/classic_sane.o \
  tests/classic68k/build/classic_printing.o \
  tests/classic68k/build/classic_textedit.o \
  tests/classic68k/build/classic_script.o \
  tests/classic68k/build/classic_alias.o \
  tests/classic68k/build/classic_help.o \
  tests/classic68k/build/classic_edition.o \
  tests/classic68k/build/classic_appleevents.o \
  $TRANS/build/lib/libppx.a \
  $SDK $FRAMEWORKS

# Real-software runner: launch a classic 68k CODE/CFM app.
clang $CFLAGS -c tests/classic68k/test_real.c \
    -o tests/classic68k/build/test_real.o
clang -arch arm64 -o tests/classic68k/build/test_real \
  tests/classic68k/build/test_real.o \
  tests/classic68k/build/m68k.o \
  tests/classic68k/build/classic68k_bridge.o \
  tests/classic68k/build/classic.o \
  tests/classic68k/build/resource_fork.o \
  tests/classic68k/build/trap_registry.o \
  tests/classic68k/build/trap_dispatch.o \
  tests/classic68k/build/a5world.o \
  tests/classic68k/build/lowmem.o \
  tests/classic68k/build/classic_run.o \
  tests/classic68k/build/classic_mem.o \
  tests/classic68k/build/classic_res.o \
  tests/classic68k/build/classic_qd.o \
  tests/classic68k/build/classic_carbon.o \
  tests/classic68k/build/classic_pef.o \
  tests/classic68k/build/classic_sound.o \
  tests/classic68k/build/classic_time.o \
  tests/classic68k/build/classic_scrap.o \
  tests/classic68k/build/classic_network.o \
  tests/classic68k/build/classic_lists.o \
  tests/classic68k/build/classic_sane.o \
  tests/classic68k/build/classic_printing.o \
  tests/classic68k/build/classic_textedit.o \
  tests/classic68k/build/classic_script.o \
  tests/classic68k/build/classic_alias.o \
  tests/classic68k/build/classic_help.o \
  tests/classic68k/build/classic_edition.o \
  tests/classic68k/build/classic_appleevents.o \
  $TRANS/build/lib/libppx.a \
  $SDK $FRAMEWORKS

echo "built tests/classic68k/build/test_po, test_classic3, test_gui, and test_real"
