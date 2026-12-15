CC      ?= cc
CFLAGS  ?= -O2 -g -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -fno-math-errno
LDFLAGS ?=
LDLIBS  ?= -lm

PREFIX  ?= $(HOME)/.local
LADSPADIR ?= $(PREFIX)/lib/ladspa
BINDIR    ?= $(PREFIX)/bin
DATADIR   ?= $(PREFIX)/share
APPDIR    ?= $(DATADIR)/applications
ICONDIR   ?= $(DATADIR)/icons/hicolor/scalable/apps

SRC_COMMON = src/speechfit_dsp.c
HDRS       = src/speechfit_dsp.h src/speechfit_presets.h

all: speechfit.so speechfit

speechfit.so: src/speechfit_ladspa.c $(SRC_COMMON) $(HDRS) src/ladspa_min.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ src/speechfit_ladspa.c $(SRC_COMMON) $(LDFLAGS) $(LDLIBS)

speechfit: src/speechfit_cli.c $(SRC_COMMON) $(HDRS)
	$(CC) $(CFLAGS) -o $@ src/speechfit_cli.c $(SRC_COMMON) $(LDFLAGS) $(LDLIBS)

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
	rm -f speechfit speechfit.so

clean-gui:
	rm -rf build

.PHONY: all install gui gui-test install-gui clean clean-gui