# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
# Pyramidic PC reference Makefile
# Rationale: build the CLI and shared library from the flat core under LTO.
# The static archive ships separate non-LTO objects so any compatible consumer
# toolchain can link it without LTO; -fPIC is required for the shared object.

CORE_DIR=../components/pyramidic

VERSION=1.0.0
SOVERSION=1

MARCH ?= -march=native

# Rationale: the shipped configuration is fixed by the product build recipe:
# the unified PYRAMID search and the search/fine kernel are unconditional in the
# core; no user-facing build choice. Applied to every object so the CLI and the
# core agree.

CC ?= gcc
CC_IS_CLANG := $(findstring clang,$(shell $(CC) --version 2>/dev/null))
ifeq ($(CC_IS_CLANG),)
LTO ?= -flto
ALIGN_FLAGS ?= -falign-functions=32 -falign-jumps=32 -falign-loops=32
else
LTO ?=
ALIGN_FLAGS ?= -falign-functions=32
endif

CFLAGS=-Wall -Wno-unused-function -O3 $(MARCH) -fPIC $(LTO) -ffast-math \
       $(ALIGN_FLAGS) \
       -fomit-frame-pointer \
       -I$(CORE_DIR)

# Rationale: overridable archiver tools. The static archive carries non-LTO
# objects, so the default binutils ar/ranlib are sufficient and portable;
# cross or alternate toolchains can override AR/RANLIB on the command line.
AR ?= ar
RANLIB ?= ranlib

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
LIBDIR ?= $(PREFIX)/lib
INCDIR ?= $(PREFIX)/include
DESTDIR ?=

# The flat core is split by job: entry, pitch engine, orchestrator, OLA
# kernels, state, input pages, output pages, cold stream lifecycle (alloc),
# the EOF flush family, and the Hanning LUT.
CORE_HEADERS = $(CORE_DIR)/pyramidic.h $(CORE_DIR)/pyramidic_internal.h \
               $(CORE_DIR)/pyramidic_shared.h $(CORE_DIR)/pyramidic_pitch_internal.h
PYRAMIDIC_OBJS = pyramidic_entry.o pyramidic_pitch.o pyramidic_pitch_pyramid.o pyramidic_pitch_refine.o pyramidic_pitch_generic.o pyramidic_decimate.o pyramidic_orchestrator.o pyramidic_ola.o pyramidic_state.o pyramidic_input_pages.o pyramidic_output_pages.o pyramidic_flush.o pyramidic_alloc.o pyramidic_hanning_lut.o
ARCHIVE_OBJS = $(PYRAMIDIC_OBJS:.o=.a.o)
ARCHIVE_CFLAGS = $(filter-out -flto,$(CFLAGS))
LINK_LTO_FLAGS = $(if $(strip $(LTO)),$(LTO),)

.PHONY: all check clean install uninstall

all: pyramidic libpyramidic.a libpyramidic.so

pyramidic: main.o wave.o $(PYRAMIDIC_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ main.o wave.o $(PYRAMIDIC_OBJS) -lm

libpyramidic.a: $(ARCHIVE_OBJS)
	$(AR) cqs $@ $(ARCHIVE_OBJS)
	$(RANLIB) $@

# Rationale: the archive is built from separate non-LTO compilation units
# (same sources, flags minus -flto) so a consumer link never needs the GCC LTO
# plugin. The CLI and shared library keep the LTO objects.
$(ARCHIVE_OBJS): %.a.o: $(CORE_DIR)/%.c $(CORE_HEADERS)
	$(CC) $(ARCHIVE_CFLAGS) -c $< -o $@

libpyramidic.so.$(VERSION): $(PYRAMIDIC_OBJS) libpyramidic.map
	$(CC) -shared $(LINK_LTO_FLAGS) -Wl,-soname,libpyramidic.so.$(SOVERSION) -Wl,--version-script=libpyramidic.map $(LDFLAGS) -o $@ $(PYRAMIDIC_OBJS) -lm

libpyramidic.so.$(SOVERSION): libpyramidic.so.$(VERSION)
	ln -sf libpyramidic.so.$(VERSION) $@

libpyramidic.so: libpyramidic.so.$(SOVERSION)
	ln -sf libpyramidic.so.$(SOVERSION) $@

install: pyramidic libpyramidic.a libpyramidic.so.$(VERSION)
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(LIBDIR) $(DESTDIR)$(INCDIR)
	install -m 755 pyramidic $(DESTDIR)$(BINDIR)/pyramidic
	install -m 644 $(CORE_DIR)/pyramidic.h $(CORE_DIR)/pyramidic_internal.h $(DESTDIR)$(INCDIR)
	install -m 644 libpyramidic.a $(DESTDIR)$(LIBDIR)/libpyramidic.a
	install -m 755 libpyramidic.so.$(VERSION) $(DESTDIR)$(LIBDIR)/libpyramidic.so.$(VERSION)
	ln -sf libpyramidic.so.$(VERSION) $(DESTDIR)$(LIBDIR)/libpyramidic.so.$(SOVERSION)
	ln -sf libpyramidic.so.$(SOVERSION) $(DESTDIR)$(LIBDIR)/libpyramidic.so

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/pyramidic
	rm -f $(DESTDIR)$(INCDIR)/pyramidic.h $(DESTDIR)$(INCDIR)/pyramidic_internal.h
	rm -f $(DESTDIR)$(LIBDIR)/libpyramidic.a
	rm -f $(DESTDIR)$(LIBDIR)/libpyramidic.so.$(VERSION)
	rm -f $(DESTDIR)$(LIBDIR)/libpyramidic.so.$(SOVERSION)
	rm -f $(DESTDIR)$(LIBDIR)/libpyramidic.so

pyramidic_entry.o: $(CORE_DIR)/pyramidic_entry.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_entry.c -o $@

pyramidic_pitch.o: $(CORE_DIR)/pyramidic_pitch.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_pitch.c -o $@

pyramidic_pitch_pyramid.o: $(CORE_DIR)/pyramidic_pitch_pyramid.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_pitch_pyramid.c -o $@

pyramidic_pitch_refine.o: $(CORE_DIR)/pyramidic_pitch_refine.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_pitch_refine.c -o $@

pyramidic_pitch_generic.o: $(CORE_DIR)/pyramidic_pitch_generic.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_pitch_generic.c -o $@

pyramidic_decimate.o: $(CORE_DIR)/pyramidic_decimate.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_decimate.c -o $@

pyramidic_orchestrator.o: $(CORE_DIR)/pyramidic_orchestrator.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_orchestrator.c -o $@

pyramidic_ola.o: $(CORE_DIR)/pyramidic_ola.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_ola.c -o $@

pyramidic_state.o: $(CORE_DIR)/pyramidic_state.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_state.c -o $@

pyramidic_input_pages.o: $(CORE_DIR)/pyramidic_input_pages.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_input_pages.c -o $@

pyramidic_output_pages.o: $(CORE_DIR)/pyramidic_output_pages.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_output_pages.c -o $@

pyramidic_flush.o: $(CORE_DIR)/pyramidic_flush.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_flush.c -o $@

pyramidic_alloc.o: $(CORE_DIR)/pyramidic_alloc.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_alloc.c -o $@

pyramidic_hanning_lut.o: $(CORE_DIR)/pyramidic_hanning_lut.c $(CORE_HEADERS)
	$(CC) $(CFLAGS) -c $(CORE_DIR)/pyramidic_hanning_lut.c -o $@

wave.o: wave.c wave.h
	$(CC) $(CFLAGS) -c wave.c

main.o: main.c $(CORE_DIR)/pyramidic.h wave.h
	$(CC) $(CFLAGS) -c main.c

clean:
	rm -f *.o pyramidic test.wav test-*.wav libpyramidic.a libpyramidic.so*

# Rationale: the golden MD5s are identical under -march=x86-64-v2 and
# -march=native, so these literals are portable within x86-64. Boundary runs
# are crash-only: they exercise the 32-bit overflow guard and the
# pitch-cancellation path; output quality is not checked. Single fixed
# configuration (unified PYRAMID, Q16 fractional copy ratios + flush credit);
# see assets/goldens.md.
GOLDEN_0_5 ?= 75f7dfd98ff7202431d0ffdb01ad2451
GOLDEN_1_5 ?= a056ee8b0fe9757f16cc49903e8847c9
GOLDEN_3_0 ?= d17df6cbb4c3eee034d262e8dc3c4479

check: pyramidic
	@set -e; \
	for spec in "0.5 $(GOLDEN_0_5)" "1.5 $(GOLDEN_1_5)" "3.0 $(GOLDEN_3_0)"; do \
	  set -- $$spec; speed=$$1; want=$$2; out=test-$$speed.wav; \
	  ./pyramidic -s $$speed ../assets/talking.wav $$out >/dev/null; \
	  got=$$(md5sum $$out | cut -d' ' -f1); \
	  if [ "$$got" != "$$want" ]; then \
	    echo "FAIL: speed $$speed expected $$want got $$got"; exit 1; \
	  fi; \
	  echo "ok: speed $$speed $$got"; \
	done; \
	./pyramidic -s 4.0 ../assets/talking.wav ./test-4.0.wav >/dev/null; \
	./pyramidic -s 1.5 -p 1.2 ../assets/talking.wav ./test-1.5p1.2.wav >/dev/null; \
	echo "ok: boundary runs (4.0, 1.5 with pitch 1.2) did not crash"
