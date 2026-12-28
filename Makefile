LUA ?= lua
TIMING ?= 1
export TIMING

# The timer needs Lua 5.5 with the bit and ffi modules that tam-moon installs.
# Without them, or with "make MAKE_TIMER=", the same stages run without
# progress lines, times, stall checks or the block on sudo and pkexec in tests.
ifneq ($(origin MAKE_TIMER),command line)
MAKE_TIMER  := $(LUA) $(CURDIR)/tools/make-timer.lua
ifneq ($(shell TAM_MAKE_STAGE_WAIT_FILE= $(MAKE_TIMER) wait true >/dev/null 2>&1 && echo yes),yes)
MAKE_TIMER  :=
ifeq ($(MAKELEVEL),0)
$(warning no timing, stall checks or root block: $(LUA) cannot load bit and ffi; install tam-moon)
endif
endif
endif
RUN_SESSION  = $(if $(MAKE_TIMER),$(MAKE_TIMER) session,sh -c 'shift; exec "$$@"' _)
RUN_STAGE    = $(if $(MAKE_TIMER),$(MAKE_TIMER) run,sh -c 'shift; exec "$$@"' _)
RUN_EACH     = $(if $(MAKE_TIMER),$(MAKE_TIMER) each,sh -c 'shift; for c; do sh -c "$$c" || exit 1; done' _)
# Build stages use every CPU, or share the jobs of an outer "make -j".
JOBS        ?= $(shell nproc)
PAR          = $(if $(findstring jobserver,$(MAKEFLAGS)),,-j$(JOBS))

PREFIX ?= $(HOME)/.local
LIBTAM_DIR ?= ../libtam
ATOM_DIR ?= ../tam-atom
LIBTAM_PREFIX ?= $(HOME)/.local
ATOM_PREFIX ?= $(HOME)/.local
LIBTAM_LIB ?= $(if $(wildcard $(LIBTAM_PREFIX)/lib/libtam-dbus.a),$(LIBTAM_PREFIX)/lib/libtam.a,$(LIBTAM_DIR)/build/libtam.a)
ATOM_LIB ?= $(or $(wildcard $(ATOM_DIR)/build/libatom.a),$(ATOM_PREFIX)/lib/libatom.a)
LIBTAM_INCLUDE ?= $(if $(filter $(LIBTAM_DIR)/build/libtam.a,$(LIBTAM_LIB)),$(LIBTAM_DIR)/include,$(LIBTAM_PREFIX)/include)
ATOM_INCLUDE ?= $(if $(filter $(ATOM_DIR)/build/libatom.a,$(ATOM_LIB)),$(ATOM_DIR)/include,$(ATOM_PREFIX)/include)
PKG_CONFIG ?= pkg-config
LIBTAM_DBUS_LIB ?= $(if $(filter $(LIBTAM_DIR)/build/libtam.a,$(LIBTAM_LIB)),$(LIBTAM_DIR)/build/libtam-dbus.a,$(LIBTAM_PREFIX)/lib/libtam-dbus.a)
# Ta matches Compose sequences with libtam-keymap, beside libtam.a.
LIBTAM_KEYMAP_LIB ?= $(dir $(LIBTAM_LIB))libtam-keymap.a
ATOM_LIBS = $(ATOM_LIB) $(LIBTAM_KEYMAP_LIB)
PKGS = gio-unix-2.0 gdk-pixbuf-2.0 dbus-1 wayland-client
DOCK_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PKGS))
DOCK_VERSION := $(shell cat VERSION)
CPPFLAGS += -I$(ATOM_INCLUDE) -I$(ATOM_DIR)/build/include -I$(LIBTAM_INCLUDE) -Isrc -Ibuild/clipboard \
  $(DOCK_CFLAGS) -DDOCK_VERSION='"$(DOCK_VERSION)"'
CFLAGS ?= -O2 -g
CFLAGS += -std=c17 -Wall -Wextra -Wpedantic
LDLIBS += $(ATOM_LIBS) $(LIBTAM_DBUS_LIB) $(LIBTAM_LIB) $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

.PHONY: all _all test _test check-native _check-native _check-native-run install _install uninstall _uninstall _uninstall-run clean _clean
ifeq ($(LIBTAM_DBUS_LIB),$(LIBTAM_DIR)/build/libtam-dbus.a)
$(LIBTAM_LIB):
	$(MAKE) -C $(LIBTAM_DIR) core

$(LIBTAM_KEYMAP_LIB):
	$(MAKE) -C $(LIBTAM_DIR) keymap

$(LIBTAM_DBUS_LIB): $(LIBTAM_DIR)/src/tam_dbus.c $(LIBTAM_DIR)/include/tam_dbus.h
	$(MAKE) -C $(LIBTAM_DIR) dbus
endif
.DEFAULT_GOAL := all
all:
	+@$(RUN_SESSION) "tam-twig: all" $(MAKE) --no-print-directory _all

_all:
	@$(RUN_STAGE) "Build tam-dock" $(MAKE) $(PAR) --no-print-directory build/tam-dock
	@$(RUN_STAGE) "Build tam-dock-designs" $(MAKE) $(PAR) --no-print-directory build/tam-dock-designs
	@$(RUN_STAGE) "Build clipboard tools" $(MAKE) $(PAR) --no-print-directory clipboard
	@$(RUN_STAGE) "Build tam-macro" $(MAKE) $(PAR) --no-print-directory -C src/commands/tam-macro all LIBTAM_DIR="$(abspath $(LIBTAM_DIR))" LIBTAM_PREFIX="$(LIBTAM_PREFIX)"

WAYLAND_SCANNER ?= wayland-scanner
CLIP_XML = protocols/ext-data-control-v1.xml
CLIP_HEADER = build/clipboard/ext-data-control-v1-client.h
CLIP_PROTOCOL = build/clipboard/ext-data-control-v1.c
CLIP_PROGRAMS = tam-copy tam-paste wl-copy wl-paste

.PHONY: clipboard test-clipboard _test-clipboard
clipboard: $(addprefix build/,$(CLIP_PROGRAMS))

$(CLIP_HEADER): $(CLIP_XML)
	mkdir -p $(@D)
	$(WAYLAND_SCANNER) client-header $< $@

$(CLIP_PROTOCOL): $(CLIP_XML)
	mkdir -p $(@D)
	$(WAYLAND_SCANNER) private-code $< $@

build/tam-copy: src/clipboard.c $(CLIP_HEADER) $(CLIP_PROTOCOL) VERSION
	$(CC) $(CFLAGS) $(LDFLAGS) -Ibuild/clipboard \
	  -DDOCK_VERSION='"$(shell cat VERSION)"' \
	  $(shell $(PKG_CONFIG) --cflags wayland-client) \
	  -o $@ $(filter %.c,$^) $(shell $(PKG_CONFIG) --libs wayland-client)

build/tam-paste build/wl-copy build/wl-paste: build/tam-copy
	ln -sf tam-copy $@

test-clipboard:
	+@$(RUN_SESSION) "tam-twig: test-clipboard" $(MAKE) --no-print-directory _test-clipboard

_test-clipboard:
	@$(RUN_STAGE) "Build clipboard tools" $(MAKE) $(PAR) --no-print-directory clipboard
	@$(RUN_STAGE) "Clipboard tests" $(LUA) tests/clipboard.lua

SOURCES = src/app-launch.c src/forecast-io.c src/dock-data.c src/dock-bus.c src/network-bus.c src/power-profiles.c src/main.c src/dock-util.c src/bar-widgets.c src/menu-control.c src/menu-model.c src/menu-runtime.c src/menu-prompt.c src/version-widget.c src/clock-widget.c src/calendar-widget.c src/keyboard-widget.c src/keyboard-board.c src/weather-widget.c src/applet.c src/agents-widget.c src/sysinfo-widget.c src/network-widget.c src/bluetooth-widget.c src/audio-widget.c src/display-widget.c src/monitor-widget.c src/tray-widget.c src/power-widget.c src/disk-speedtest-panel.c src/clipboard-history.c src/clipboard-panel.c src/notify-server.c src/notify-toast.c src/notify-panel.c src/osd.c

# One object per source, so an edit recompiles only what it touches. The
# compiler records each object's headers in a .d file beside it. The libraries
# are link prerequisites. Replacing an archive alone only needs a relink.
DOCK_OBJECTS = $(SOURCES:src/%.c=build/dock/%.o) build/dock/ext-data-control-v1.o
DOCK_COMPILE = $(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c
DOCK_LIBS = $(ATOM_LIBS) $(LIBTAM_DBUS_LIB) $(LIBTAM_LIB)

build/tam-dock: $(DOCK_OBJECTS) $(DOCK_LIBS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(DOCK_OBJECTS) $(LDLIBS)

$(DOCK_OBJECTS): build/dock/.flags

build/dock/%.o: src/%.c | $(CLIP_HEADER)
	$(DOCK_COMPILE) -o $@ $<

build/dock/ext-data-control-v1.o: $(CLIP_PROTOCOL)
	$(DOCK_COMPILE) -o $@ $<

# Changed flags or a new VERSION recompile every object, so one dock never
# mixes two builds.
build/dock/.flags: FORCE
	@mkdir -p $(@D)
	@printf '%s\n' '$(subst ','\'',$(DOCK_COMPILE))' | cmp -s - $@ || printf '%s\n' '$(subst ','\'',$(DOCK_COMPILE))' > $@

# The same dock with a workshop's designs in main.c.
build/tam-dock-designs: src/dock-designs.h build/tam-dock
	$(DOCK_COMPILE) -DDOCK_DESIGNS -o build/dock/main-designs.o src/main.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ build/dock/main-designs.o $(filter-out build/dock/main.o,$(DOCK_OBJECTS)) $(JSON_OBJECT) $(LDLIBS)

.PHONY: FORCE
FORCE:

-include $(wildcard build/dock/*.d)

build/test-app-launch: tests/app-launch.c src/app-launch.c src/app-launch.h $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) -Isrc $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

build/test-menu: tests/menu-model.c src/menu-model.c src/menu-runtime.c src/menu-model.h src/menu-runtime.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) -DDEADLINE_MS=1000 $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

WIDGET_COMMON = build/dock/dock-util.o build/dock/dock-data.o

build/test-version: tests/version-widget.c src/version-widget.c src/version-widget.h $(WIDGET_COMMON) src/dock-util.h src/dock-data.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c %.o,$^) $(LDLIBS)

build/test-clock: tests/clock-widget.c src/clock-widget.c src/calendar-widget.c $(WIDGET_COMMON) src/dock-data.h src/clock-widget.h src/calendar-widget.h src/clock-private.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(filter %.c %.o,$^) $(LDLIBS)

build/test-weather: tests/weather-widget.c src/weather-widget.c src/weather-widget.h src/forecast-io.c src/forecast-io.h $(WIDGET_COMMON) src/dock-util.h src/dock-data.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< src/forecast-io.c $(WIDGET_COMMON) $(LDLIBS)

build/test-keyboard: tests/keyboard-widget.c src/keyboard-widget.c src/keyboard-widget.h $(WIDGET_COMMON) src/dock-util.h src/dock-data.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(WIDGET_COMMON) $(LDLIBS)

build/test-keyboard-board: tests/keyboard-board.c src/keyboard-board.c src/keyboard-board.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/keyboard-board.c $(WIDGET_COMMON) $(LDLIBS)

build/test-agents: tests/agents-widget.c src/agents-widget.c src/agents-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/agents-widget.c $(WIDGET_COMMON) $(LDLIBS)

build/test-sysinfo: tests/sysinfo-widget.c build/dock/dock-bus.o src/dock-bus.h build/dock/power-profiles.o src/power-profiles.h $(LIBTAM_DBUS_LIB) src/sysinfo-widget.c src/sysinfo-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/sysinfo-widget.c $(WIDGET_COMMON) build/dock/dock-bus.o build/dock/power-profiles.o $(LDLIBS)

build/test-network: tests/network-widget.c build/dock/dock-bus.o src/dock-bus.h build/dock/network-bus.o src/network-bus.h $(LIBTAM_DBUS_LIB) src/network-widget.c src/network-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/network-widget.c $(WIDGET_COMMON) build/dock/dock-bus.o build/dock/network-bus.o $(LDLIBS)

build/test-bluetooth: tests/bluetooth-widget.c build/dock/dock-bus.o src/dock-bus.h $(LIBTAM_DBUS_LIB) src/bluetooth-widget.c src/bluetooth-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/bluetooth-widget.c $(WIDGET_COMMON) build/dock/dock-bus.o $(LDLIBS)

build/test-audio: tests/audio-widget.c src/audio-widget.c src/audio-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/audio-widget.c $(WIDGET_COMMON) $(LDLIBS)

build/test-display: tests/display-widget.c src/display-widget.c src/display-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/display-widget.c $(WIDGET_COMMON) $(LDLIBS)

build/test-monitor: tests/monitor-widget.c src/monitor-widget.c src/monitor-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/monitor-widget.c $(WIDGET_COMMON) $(LDLIBS)

build/test-tray: tests/tray-widget.c build/dock/dock-bus.o src/dock-bus.h $(LIBTAM_DBUS_LIB) src/tray-widget.c src/tray-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/tray-widget.c $(WIDGET_COMMON) build/dock/dock-bus.o $(LDLIBS)

build/test-power: tests/power-widget.c build/dock/dock-bus.o src/dock-bus.h build/dock/power-profiles.o src/power-profiles.h $(LIBTAM_DBUS_LIB) src/power-widget.c src/power-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/power-widget.c $(WIDGET_COMMON) build/dock/dock-bus.o build/dock/power-profiles.o $(LDLIBS)

build/test-overflow: tests/overflow-widget.c $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/overflow-widget.c $(WIDGET_COMMON) $(LDLIBS)

build/test-bar-widgets: tests/bar-widgets.c src/bar-widgets.c src/bar-widgets.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/bar-widgets.c $(LDLIBS)

build/test-disk-speedtest: tests/disk-speedtest-panel.c src/disk-speedtest-panel.c src/disk-speedtest-panel.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/disk-speedtest-panel.c $(WIDGET_COMMON) $(LDLIBS)

build/test-clipboard-history: tests/clipboard-history.c src/clipboard-history.c src/clipboard-history.h $(CLIP_HEADER) $(CLIP_PROTOCOL) $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/clipboard-history.c src/clipboard-history.c $(CLIP_PROTOCOL) $(WIDGET_COMMON) $(LDLIBS)

build/test-notify: tests/notify.c src/notify-server.c src/notify-server.h src/notify-toast.c src/notify-toast.h build/dock/dock-bus.o src/dock-bus.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(LIBTAM_DBUS_LIB) $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/notify.c build/dock/dock-bus.o $(WIDGET_COMMON) $(LDLIBS)

build/test-osd: tests/osd.c src/osd.c src/osd.h src/audio-widget.h $(WIDGET_COMMON) src/dock-data.h src/dock-util.h $(ATOM_LIBS) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/osd.c $(WIDGET_COMMON) $(LDLIBS)

build/test-json: tests/dock-json.c $(LIBTAM_LIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ -lm

NATIVE_OBJECTS = $(addprefix build/native/,dock-bus.o dock-data.o dock-util.o \
  bluetooth-widget.o network-bus.o network-widget.o power-profiles.o \
  power-widget.o sysinfo-widget.o tray-widget.o)

build/native/%.o: src/%.c Makefile
	mkdir -p build/native
	$(CC) $(CFLAGS) -I$(ATOM_INCLUDE) -I$(ATOM_DIR)/build/include -I$(LIBTAM_INCLUDE) \
		$(shell $(PKG_CONFIG) --cflags dbus-1) -MMD -MP -c -o $@ $<

-include $(NATIVE_OBJECTS:.o=.d)

check-native:
	+@$(RUN_SESSION) "tam-twig: check-native" $(MAKE) --no-print-directory _check-native

_check-native:
	@$(RUN_STAGE) "Check native symbols" $(MAKE) --no-print-directory _check-native-run

_check-native-run: $(NATIVE_OBJECTS)
	@symbols=$$(nm -u $(NATIVE_OBJECTS)) && ! printf '%s\n' "$$symbols" | grep -E ' U g_(lib|io|dbus|[[:alnum:]_]+)$$'

build/test-native-device-bus: tests/native-device-bus.c $(NATIVE_OBJECTS) $(ATOM_LIBS) $(LIBTAM_DBUS_LIB) $(LIBTAM_LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(NATIVE_OBJECTS) \
		$(ATOM_LIBS) $(LIBTAM_DBUS_LIB) $(LIBTAM_LIB) $(shell $(PKG_CONFIG) --libs dbus-1) -lm

UNIT_TEST_BINS = build/test-app-launch build/test-json build/test-menu build/test-version build/test-clock build/test-weather build/test-keyboard build/test-keyboard-board build/test-agents build/test-sysinfo build/test-network build/test-bluetooth build/test-audio build/test-display build/test-monitor build/test-tray build/test-power build/test-overflow build/test-bar-widgets build/test-disk-speedtest build/test-clipboard-history build/test-notify build/test-osd

test:
	+@$(RUN_SESSION) "tam-twig: test" $(MAKE) --no-print-directory _test

_test: _all _check-native
	@$(RUN_STAGE) "Clipboard tests" $(LUA) tests/clipboard.lua
	@$(RUN_STAGE) "Build native unit tests" $(MAKE) $(PAR) --no-print-directory build/test-native-device-bus $(UNIT_TEST_BINS)
	@$(RUN_STAGE) "Native device bus tests" env TAM_NATIVE_TEST_SYSINFO=$(abspath tests/sysinfo-fixture) $(LUA) tests/run-native.lua --bus
	@$(RUN_EACH) "Native unit tests" $(UNIT_TEST_BINS)
	@$(RUN_EACH) "Dock headless and rehearsal tests" $(DOCK_TESTS)
	+@$(MAKE) --no-print-directory _test-session

# Each line runs beside the others.
DOCK_TESTS = \
	"$(LUA) tests/clipboard-panel.lua" \
	"$(LUA) tests/prog-rows.lua build/tam-dock" \
	$(foreach t,bar-widgets version-widget clock-widget weather-widget tides-widget applet keyboard-widget agents-widget sysinfo-widget notifications,"$(LUA) tests/$(t)-headless.lua build/tam-dock") \
	$(foreach p,base height prompt drag widgets version clock weather tides agents,"$(LUA) tests/smoke.lua build/tam-dock $(p)") \
	"$(LUA) tests/smoke.lua build/tam-dock" \
	"$(LUA) tests/applet-contract.lua build/tam-dock" \
	"$(LUA) tests/control-routing.lua build/tam-dock" \
	"$(LUA) tests/rehearse.lua session build/tam-dock" \
	"$(LUA) tests/workshop-headless.lua"

# The graphical session (D303): session launcher and owner, shell host,
# menus, fred.* plugin helpers, capture portal, session user units and the
# commands that need a running tam-pane session. Installed paths match the
# former tam-stem install, so one PREFIX holds both.
SESSION_COMMANDS := $(patsubst %/Makefile,%,$(wildcard src/commands/*/Makefile))
SESSION_TREES := session shell plugins
SESSION_UNITS := $(wildcard src/desktop/systemd/user/*)
TAR_COPY_EXCLUDES := --exclude=__pycache__ --exclude=*.pyc

.PHONY: install-dock _install-dock _install-dock-run install-session _install-session _install-session-run check-session test-session _test-session
install-dock:
	+@$(RUN_SESSION) "tam-twig: install-dock" $(MAKE) --no-print-directory _install-dock

_install-dock: _all
	@$(RUN_STAGE) "Install tam-dock" $(MAKE) --no-print-directory _install-dock-run

_install-dock-run:
	install -Dm644 data/dock-layout.json "$(DESTDIR)$(PREFIX)/share/tamlinux/shell/host/dock-layout.json"
	install -Dm755 build/tam-dock "$(DESTDIR)$(PREFIX)/bin/tam-dock"
	$(MAKE) --no-print-directory _install-workshops
	for name in $(CLIP_PROGRAMS); do \
	  install -Dm755 build/tam-copy "$(DESTDIR)$(PREFIX)/bin/$$name" || exit; \
	done

# Workshops (workshops/README-graphical): designs to try with tam-workshop.
WORKSHOP_DIR = $(DESTDIR)$(PREFIX)/share/tamlinux/workshops
WORKSHOP_SAMPLE = $(patsubst %,tests/%-fixture,weather tides agents sysinfo network bluetooth audio display tray power) \
	tests/fixture-data.lua tests/dock-test.lua

.PHONY: _install-workshops
_install-workshops:
	install -Dm644 workshops/README-graphical "$(WORKSHOP_DIR)/README-graphical"
	cd workshops && find dock support -type f -exec install -Dm644 {} "$(WORKSHOP_DIR)/{}" \;
	install -d "$(WORKSHOP_DIR)/support/sample/vendor/tam_test"
	install -m644 $(WORKSHOP_SAMPLE) "$(WORKSHOP_DIR)/support/sample/"
	install -m644 tests/vendor/tam_test/*.lua "$(WORKSHOP_DIR)/support/sample/vendor/tam_test/"
	install -Dm755 build/tam-dock-designs "$(WORKSHOP_DIR)/support/bin/tam-dock-designs"

install-session:
	+@$(RUN_SESSION) "tam-twig: install-session" $(MAKE) --no-print-directory _install-session

_install-session:
	@$(RUN_STAGE) "Install graphical session" $(MAKE) --no-print-directory _install-session-run

_install-session-run:
	@set -e; for dir in $(SESSION_COMMANDS); do \
	  $(MAKE) -C "$$dir" install PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)" LIBTAM_DIR="$(abspath $(LIBTAM_DIR))" LIBTAM_PREFIX="$(LIBTAM_PREFIX)"; \
	done
	set -e; for tree in $(SESSION_TREES); do \
	  mkdir -p "$(DESTDIR)$(PREFIX)/share/tamlinux/$$tree"; \
	  tar --hard-dereference $(TAR_COPY_EXCLUDES) -C "src/desktop/$$tree" -cf - . \
	    | tar --no-same-owner --same-permissions -C "$(DESTDIR)$(PREFIX)/share/tamlinux/$$tree" -xf -; \
	done
	install -Dm644 src/desktop/menu/default.jsonc "$(DESTDIR)$(PREFIX)/share/tamlinux/menu/default.jsonc"
	install -Dm755 src/desktop/session/tam-pane-session "$(DESTDIR)$(PREFIX)/bin/tam-pane-session"
	install -Dm755 src/desktop/session/tam-app "$(DESTDIR)$(PREFIX)/bin/tam-app"
	install -Dm755 src/desktop/menu/tam-menu "$(DESTDIR)$(PREFIX)/bin/tam-menu"
	install -Dm755 src/desktop/protocol-shadow "$(DESTDIR)$(PREFIX)/bin/tam-protocol-shadow"
	mkdir -p "$(DESTDIR)$(PREFIX)/share/systemd/user"
	set -e; for unit in $(SESSION_UNITS); do \
	  target="$(DESTDIR)$(PREFIX)/share/systemd/user/$${unit##*/}"; \
	  sed 's|@PREFIX@|$(PREFIX)|g' "$$unit" > "$$target"; \
	  chmod 644 "$$target"; \
	done
	$(MAKE) -C src/desktop/input install PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)" LIBTAM_PREFIX="$(LIBTAM_PREFIX)"
	$(MAKE) -C src/desktop/capture-portal install PREFIX="$(PREFIX)" DESTDIR="$(DESTDIR)" \
	  LIBTAM_PREFIX="$(LIBTAM_PREFIX)" ATOM_PREFIX="$(ATOM_PREFIX)"

install:
	+@$(RUN_SESSION) "tam-twig: install" $(MAKE) --no-print-directory _install

# In turn, not as prerequisites: both build tam-macro, and under -j they
# would write it at the same time.
_install:
	+@$(MAKE) --no-print-directory _install-dock
	+@$(MAKE) --no-print-directory _install-session

# Removes exactly the files install-session would place, then the dock's.
# The listing comes from a staged install in a fresh directory under build/,
# which make clean removes.
uninstall:
	+@$(RUN_SESSION) "tam-twig: uninstall" $(MAKE) --no-print-directory _uninstall

_uninstall:
	@$(RUN_STAGE) "Uninstall tam-twig" $(MAKE) --no-print-directory _uninstall-run

_uninstall-run:
	@set -e; mkdir -p build; stage=$$(mktemp -d "$(CURDIR)/build/uninstall.XXXXXX"); \
	$(MAKE) -s _install-session-run PREFIX="$(PREFIX)" DESTDIR="$$stage" >/dev/null; \
	(cd "$$stage$(PREFIX)" && find . -type f) | while IFS= read -r file; do \
	  rm -f "$(DESTDIR)$(PREFIX)/$${file#./}"; \
	done; \
	(cd "$$stage$(PREFIX)" && find . -mindepth 1 -type d | sort -r) | while IFS= read -r dir; do \
	  rmdir "$(DESTDIR)$(PREFIX)/$${dir#./}" 2>/dev/null || true; \
	done
	rm -f "$(DESTDIR)$(PREFIX)/share/tamlinux/shell/host/dock-layout.json"
	rm -rf "$(WORKSHOP_DIR)/support" "$(WORKSHOP_DIR)/dock" "$(WORKSHOP_DIR)/README-graphical"
	rm -f "$(DESTDIR)$(PREFIX)/bin/tam-dock" $(addprefix "$(DESTDIR)$(PREFIX)/bin/",$(CLIP_PROGRAMS))

# Each session command's own check, then the session Lua suites. Tests that
# exercise tam-stem commands find them in the sibling checkout (TAM_STEM_DIR).
# The commands with a check of their own; each runs beside the others.
SESSION_CHECKS = $(patsubst %/Makefile,%,$(shell grep -lE '^check:|script\.mk' $(SESSION_COMMANDS:%=%/Makefile)))
SESSION_CHECK = TAM_CHECK_ALL=1 $(MAKE) -s -C $(1) check LIBTAM_DIR='$(abspath $(LIBTAM_DIR))' LIBTAM_PREFIX='$(LIBTAM_PREFIX)'

check-session:
	@$(RUN_EACH) "Session command checks" $(foreach d,$(SESSION_CHECKS),"$(call SESSION_CHECK,$(d))")

test-session:
	+@$(RUN_SESSION) "tam-twig: test-session" $(MAKE) --no-print-directory _test-session

_test-session:
	@$(MAKE) --no-print-directory check-session
	@$(RUN_EACH) "Session Lua suites" $(foreach t,$(wildcard tests/test_*.lua),"$(LUA) tests/run.lua $(t)")

clean:
	+@$(RUN_SESSION) "tam-twig: clean" $(MAKE) --no-print-directory _clean

_clean:
	@$(RUN_STAGE) "Remove build output" rm -rf build src/commands/tam-macro/build
