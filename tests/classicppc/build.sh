#!/bin/bash
# build.sh - build the classicppc tests.
# Links against translator/build/lib/libppx.a (ppcx without main) and src/classicppc + src/classic68k.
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
  -I$TRANS/src -I$ROOT/src/classicppc -I$ROOT/src/classic68k"

mkdir -p tests/classicppc/build

# ClassicPPC objects.
clang $CFLAGS -c $ROOT/src/classicppc/classicppc.c \
    -o tests/classicppc/build/classicppc.o
clang $CFLAGS -c $ROOT/src/classicppc/classicppc_run.c \
    -o tests/classicppc/build/classicppc_run.o
clang $CFLAGS -c $ROOT/src/classicppc/classic_ppc.c \
    -o tests/classicppc/build/classic_ppc.o
clang $CFLAGS -c $ROOT/src/classicppc/a5world.c \
    -o tests/classicppc/build/a5world.o
clang $CFLAGS -c $ROOT/src/classicppc/trap_dispatch.c \
    -o tests/classicppc/build/trap_dispatch.o
clang $CFLAGS -c $ROOT/src/classicppc/trap_registry.c \
    -o tests/classicppc/build/trap_registry.o
clang $CFLAGS -c $ROOT/src/classicppc/classicppc_bridge.c \
    -o tests/classicppc/build/classicppc_bridge.o
clang $CFLAGS -c $ROOT/src/classicppc/classicppc_mem.c \
    -o tests/classicppc/build/classicppc_mem.o

# Reuse classic68k object files (CPU-agnostic code).
clang $CFLAGS -c $ROOT/src/classic68k/classic_mem.c \
    -o tests/classicppc/build/classic_mem.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_res.c \
    -o tests/classicppc/build/classic_res.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_qd.c \
    -o tests/classicppc/build/classic_qd.o
clang $CFLAGS -x objective-c -c $ROOT/src/classic68k/classic_carbon.m \
    -o tests/classicppc/build/classic_carbon.o
clang $CFLAGS -c $ROOT/src/classic68k/classic_pef.c \
    -o tests/classicppc/build/classic_pef.o
clang $CFLAGS -c $ROOT/src/classic68k/resource_fork.c \
    -o tests/classicppc/build/resource_fork.o
clang $CFLAGS -c $ROOT/src/classic68k/lowmem.c \
    -o tests/classicppc/build/lowmem.o

# classic68k trap dispatch support (needed by PPC->68k bridge).
# Compile with classic68k include path first so "trap_dispatch.h" resolves
# to classic68k's version (not classicppc's).
CLASSIC68K_CFLAGS="-arch arm64 -mmacosx-version-min=11.0 -O2 -g -std=gnu11 -ffp-model=strict \
  -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
  -I$ROOT/src/classic68k -I$ROOT/src/classicppc -I$TRANS/src"
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/trap_dispatch.c \
    -o tests/classicppc/build/classic68k_trap_dispatch.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_run.c \
    -o tests/classicppc/build/classic68k_classic_run.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic.c \
    -o tests/classicppc/build/classic68k_classic.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/trap_registry.c \
    -o tests/classicppc/build/classic68k_trap_registry.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/m68k.c \
    -o tests/classicppc/build/classic68k_m68k.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/a5world.c \
    -o tests/classicppc/build/classic68k_a5world.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_sound.c \
    -o tests/classicppc/build/classic68k_classic_sound.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_time.c \
    -o tests/classicppc/build/classic68k_classic_time.o
clang $CLASSIC68K_CFLAGS -x objective-c -c $ROOT/src/classic68k/classic_scrap.m \
    -o tests/classicppc/build/classic68k_classic_scrap.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_network.c \
    -o tests/classicppc/build/classic68k_classic_network.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_lists.c \
    -o tests/classicppc/build/classic68k_classic_lists.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_sane.c \
    -o tests/classicppc/build/classic68k_classic_sane.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_printing.c \
    -o tests/classicppc/build/classic68k_classic_printing.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_textedit.c \
    -o tests/classicppc/build/classic68k_classic_textedit.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_script.c \
    -o tests/classicppc/build/classic68k_classic_script.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_alias.c \
    -o tests/classicppc/build/classic68k_classic_alias.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_help.c \
    -o tests/classicppc/build/classic68k_classic_help.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_edition.c \
    -o tests/classicppc/build/classic68k_classic_edition.o
clang $CLASSIC68K_CFLAGS -c $ROOT/src/classic68k/classic_appleevents.c \
    -o tests/classicppc/build/classic68k_classic_appleevents.o

# Copy trap registry so it can be found at runtime.
cp $ROOT/src/classicppc/traps.tsv tests/classicppc/build/traps.tsv

# Phase 1 proof of concept: basic launch of a PPC app.
clang $CFLAGS -c tests/classicppc/test_classicppc.c \
    -o tests/classicppc/build/test_classicppc.o
clang -arch arm64 -o tests/classicppc/build/test_classicppc \
  tests/classicppc/build/test_classicppc.o \
  tests/classicppc/build/classicppc.o \
  tests/classicppc/build/classicppc_run.o \
  tests/classicppc/build/classic_ppc.o \
  tests/classicppc/build/a5world.o \
  tests/classicppc/build/trap_dispatch.o \
  tests/classicppc/build/trap_registry.o \
  tests/classicppc/build/classicppc_mem.o \
  tests/classicppc/build/classicppc_bridge.o \
  tests/classicppc/build/classic_mem.o \
  tests/classicppc/build/classic_res.o \
  tests/classicppc/build/classic_qd.o \
  tests/classicppc/build/classic_carbon.o \
  tests/classicppc/build/classic_pef.o \
  tests/classicppc/build/resource_fork.o \
  tests/classicppc/build/lowmem.o \
  tests/classicppc/build/classic68k_trap_dispatch.o \
  tests/classicppc/build/classic68k_classic_run.o \
  tests/classicppc/build/classic68k_classic.o \
  tests/classicppc/build/classic68k_trap_registry.o \
  tests/classicppc/build/classic68k_m68k.o \
  tests/classicppc/build/classic68k_a5world.o \
  tests/classicppc/build/classic68k_classic_sound.o \
  tests/classicppc/build/classic68k_classic_time.o \
  tests/classicppc/build/classic68k_classic_scrap.o \
  tests/classicppc/build/classic68k_classic_network.o \
  tests/classicppc/build/classic68k_classic_lists.o \
  tests/classicppc/build/classic68k_classic_sane.o \
  tests/classicppc/build/classic68k_classic_printing.o \
  tests/classicppc/build/classic68k_classic_textedit.o \
  tests/classicppc/build/classic68k_classic_script.o \
  tests/classicppc/build/classic68k_classic_alias.o \
  tests/classicppc/build/classic68k_classic_help.o \
  tests/classicppc/build/classic68k_classic_edition.o \
  tests/classicppc/build/classic68k_classic_appleevents.o \
  $TRANS/build/lib/libppx.a \
  $SDK $FRAMEWORKS

echo "built tests/classicppc/build/test_classicppc"
