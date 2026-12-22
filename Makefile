CC      ?= cc
# Vendored copy of huruverb's glue_shared (src/glue/): speechfit used to need a
# sibling checkout of huruverb to build at all, which made a standalone clone
# (or an RPM build) fail on a missing header. src/glue is a verbatim copy --
# if the glue changes upstream, re-copy it, don't edit it here.
GLUEDIR ?= src/glue
CFLAGS  ?= -O2 -g -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -fno-math-errno
CFLAGS  += -I$(GLUEDIR)
LDFLAGS ?=
LDLIBS  ?= -lm

PREFIX  ?= $(HOME)/.local
LADSPADIR ?= $(PREFIX)/lib/ladspa
BINDIR    ?= $(PREFIX)/bin
DATADIR   ?= $(PREFIX)/share
APPDIR    ?= $(DATADIR)/applications
ICONDIR   ?= $(DATADIR)/icons/hicolor/scalable/apps

SRC_COMMON = src/speechfit_dsp.c src/speechfit_shared.c $(GLUEDIR)/glue_shared.c
HDRS       = src/speechfit_dsp.h src/speechfit_presets.h src/speechfit_emit.h \
             src/speechfit_user.h src/speechfit_shared.h $(GLUEDIR)/glue_shared.h

all: speechfit.so speechfit

speechfit.so: src/speechfit_ladspa.c $(SRC_COMMON) $(HDRS) src/ladspa_min.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ src/speechfit_ladspa.c $(SRC_COMMON) $(LDFLAGS) $(LDLIBS)

speechfit: src/speechfit_cli.c src/speechfit_emit.c src/speechfit_user.c $(SRC_COMMON) $(HDRS)
	$(CC) $(CFLAGS) -o $@ src/speechfit_cli.c src/speechfit_emit.c src/speechfit_user.c $(SRC_COMMON) $(LDFLAGS) $(LDLIBS)

# The user preset file: save, reload, ignore bad lines (tools/user_check.c).
tools/user_check: tools/user_check.c src/speechfit_user.c $(SRC_COMMON) $(HDRS)
	$(CC) $(CFLAGS) -o $@ tools/user_check.c src/speechfit_user.c $(SRC_COMMON) $(LDFLAGS) $(LDLIBS)

# The values in the generated config, against the preset table (tools/emit_check.c).
tools/emit_check: tools/emit_check.c src/speechfit_emit.c $(SRC_COMMON) $(HDRS)
	$(CC) $(CFLAGS) -o $@ tools/emit_check.c src/speechfit_emit.c $(LDFLAGS) $(LDLIBS)

# The harness that proves the plugin's meters: it loads speechfit.so the way
# PipeWire does and drives real audio through it (see tools/meter_check.c).
tools/meter_check: tools/meter_check.c $(SRC_COMMON) $(HDRS) src/ladspa_min.h
	$(CC) $(CFLAGS) -o $@ tools/meter_check.c -ldl $(LDFLAGS) $(LDLIBS)

# The generic LADSPA host the window's meter render drives (bin/gui-meters-shot).
tools/ladspa_check: tools/ladspa_check.c $(SRC_COMMON) $(HDRS) src/ladspa_min.h
	$(CC) $(CFLAGS) -o $@ tools/ladspa_check.c -ldl $(LDFLAGS) $(LDLIBS)

# Measures the detector time constants the DSP declares -- see the README note
# about ms_coef(); this is what makes that number checkable.
tools/sample_trace: tools/sample_trace.c $(SRC_COMMON) $(HDRS)
	$(CC) $(CFLAGS) -o $@ tools/sample_trace.c $(SRC_COMMON) $(LDFLAGS) $(LDLIBS)

# Reads a running chain's meter file from a terminal (bin/chain-check uses it).
tools/meter_read: tools/meter_read.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ tools/meter_read.c $(LDFLAGS) $(LDLIBS)

# Proves a running instance takes live parameters without a restart, and that a
# block written before activate is ignored in favour of the control ports.
tools/live_check: tools/live_check.c src/speechfit_shared.c $(HDRS) src/ladspa_min.h
	$(CC) $(CFLAGS) -o $@ tools/live_check.c src/speechfit_shared.c $(GLUEDIR)/glue_shared.c -ldl $(LDFLAGS) $(LDLIBS)

# The six shared-file states a schema'd mmap file must survive.
tools/shared_lifecycle_check: tools/shared_lifecycle_check.c src/speechfit_shared.c $(HDRS)
	$(CC) $(CFLAGS) -o $@ tools/shared_lifecycle_check.c src/speechfit_shared.c $(GLUEDIR)/glue_shared.c $(LDFLAGS) $(LDLIBS)
# Everything that does not need Qt. The window has its own scripts (bin/gui-test).
# The shell checks run the real things -- the ctl script in its dry run, the emitted
# config in a private PipeWire, a tone through the chain -- because those are the
# places where a unit test would have to repeat the assumption it is checking.
test: all tools/meter_check tools/emit_check tools/user_check
	./tools/emit_check
	./tools/user_check
	./tools/meter_check ./speechfit.so
	./bin/tone-check
	./bin/ctl-check
	./bin/chain-check
	./bin/bypass-check

check: test tools/sample_trace tools/ladspa_check tools/live_check tools/shared_lifecycle_check
	./tools/sample_trace
	./tools/ladspa_check -p ./speechfit.so
	./tools/shared_lifecycle_check
	./tools/live_check ./speechfit.so

install: all
	install -d $(DESTDIR)$(LADSPADIR) $(DESTDIR)$(BINDIR)
	install -m 755 speechfit.so $(DESTDIR)$(LADSPADIR)/speechfit.so
	install -m 755 speechfit    $(DESTDIR)$(BINDIR)/speechfit
	install -m 755 bin/speechfit-ctl $(DESTDIR)$(BINDIR)/speechfit-ctl

# The window is a separate CMake project (Qt6). Its own scripts do the work, so a
# machine without Qt6 development files builds it in the image container instead.
gui:
	./bin/gui-build

gui-test:
	./bin/gui-test

install-gui: gui
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(APPDIR) $(DESTDIR)$(ICONDIR)
	install -m 755 build/speechfit-gui $(DESTDIR)$(BINDIR)/speechfit-gui
	install -m 644 pkgbuild/speechfit-gui.desktop $(DESTDIR)$(APPDIR)/speechfit-gui.desktop
	install -m 644 pkgbuild/speechfit-gui.svg \
	    $(DESTDIR)$(ICONDIR)/speechfit-gui.svg

clean:
	rm -f speechfit speechfit.so tools/meter_check tools/sample_trace \
	      tools/live_check tools/shared_lifecycle_check tools/emit_check \
	      tools/user_check tools/ladspa_check tools/meter_read

clean-gui:
	rm -rf build

.PHONY: all install gui gui-test install-gui test clean clean-gui