LUA ?= lua5.5
PROTO := ../../../protocols
SCANNER := $(shell pkg-config --variable=wayland_scanner wayland-scanner)
BUILD ?= build
NAMES := ext-image-copy-capture-v1 ext-image-capture-source-v1 ext-foreign-toplevel-list-v1 xdg-output-unstable-v1
HEADERS := $(NAMES:%=$(BUILD)/%-client.h)
GENERATED := $(NAMES:%=$(BUILD)/%-protocol.c)

.PHONY: all check
all: $(BUILD)/probe

define protocol
$(BUILD)/$(1)-client.h: $(PROTO)/$(1).xml
	mkdir -p $(BUILD)
	$(SCANNER) client-header $$< $$@

$(BUILD)/$(1)-protocol.c: $(PROTO)/$(1).xml
	mkdir -p $(BUILD)
	$(SCANNER) private-code $$< $$@
endef
$(eval $(call protocol,ext-image-copy-capture-v1))
$(eval $(call protocol,ext-image-capture-source-v1))
$(eval $(call protocol,ext-foreign-toplevel-list-v1))

$(BUILD)/probe: capture.c sources.c probe.c capture.h sources.h $(HEADERS) $(GENERATED)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror -I$(BUILD) \
		$$(pkg-config --cflags wayland-client) capture.c sources.c probe.c $(GENERATED) \
		$(LDFLAGS) $$(pkg-config --libs wayland-client) -o $@

check: $(BUILD)/probe
	$(LUA) ./check-headless "$(TAM_PANE)" "$(abspath $(BUILD)/probe)"

$(BUILD)/stream-probe: stream.c stream-probe.c stream.h
	mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror \
		$$(pkg-config --cflags libpipewire-0.3) stream.c stream-probe.c \
		$(LDFLAGS) $$(pkg-config --libs libpipewire-0.3) -o $@

.PHONY: check-pipewire
check-pipewire: $(BUILD)/stream-probe
	$(LUA) ./check-pipewire "$(abspath $(BUILD)/stream-probe)"

$(BUILD)/picker: picker.c
	mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror \
		-I$(ATOM_PREFIX)/include -I$(LIBTAM_PREFIX)/include picker.c $(LDFLAGS) \
		$(ATOM_PREFIX)/lib/libatom.a $(LIBTAM_PREFIX)/lib/libtam-keymap.a $(LIBTAM_PREFIX)/lib/libtam.a -lm -o $@

$(eval $(call protocol,xdg-output-unstable-v1))

SYSTEMD_PC := $(if $(shell pkg-config --exists libsystemd 2>/dev/null && echo yes),libsystemd,libelogind)
PORTAL_LIBS := wayland-client $(SYSTEMD_PC) libpipewire-0.3 libpng
PORTAL_SRC := portal.c stream.c capture.c sources.c image.c
$(BUILD)/xdg-desktop-portal-tamlinux: $(PORTAL_SRC) desktop.inc capture.h stream.h sources.h image.h $(HEADERS) $(GENERATED)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror -I$(BUILD) \
		$$(pkg-config --cflags $(PORTAL_LIBS)) $(PORTAL_SRC) $(GENERATED) \
		$(LDFLAGS) $$(pkg-config --libs $(PORTAL_LIBS)) -o $@

PREFIX ?= $(HOME)/.local
ATOM_PREFIX ?= $(HOME)/.local
LIBTAM_PREFIX ?= $(HOME)/.local
.PHONY: install
install: $(BUILD)/tam-shot $(BUILD)/tam-pick $(BUILD)/xdg-desktop-portal-tamlinux $(BUILD)/picker $(BUILD)/tam-file-portal-picker
	install -Dm755 $(BUILD)/xdg-desktop-portal-tamlinux $(DESTDIR)$(PREFIX)/bin/xdg-desktop-portal-tamlinux
	install -Dm755 $(BUILD)/tam-shot $(DESTDIR)$(PREFIX)/bin/tam-shot
	install -Dm755 $(BUILD)/tam-pick $(DESTDIR)$(PREFIX)/bin/tam-pick
	install -Dm755 $(BUILD)/picker $(DESTDIR)$(PREFIX)/bin/tam-capture-portal-picker
	install -Dm755 $(BUILD)/tam-file-portal-picker $(DESTDIR)$(PREFIX)/bin/tam-file-portal-picker
	install -Dm644 tamlinux.portal $(DESTDIR)$(PREFIX)/share/xdg-desktop-portal/portals/tamlinux.portal
	install -Dm644 tam-pane-portals.conf $(DESTDIR)$(PREFIX)/share/xdg-desktop-portal/tam-pane-portals.conf

$(BUILD)/backend-client: backend-client.c
	mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror \
		$$(pkg-config --cflags $(SYSTEMD_PC)) backend-client.c $(LDFLAGS) \
		$$(pkg-config --libs $(SYSTEMD_PC)) -o $@

.PHONY: check-backend
check-backend: $(BUILD)/xdg-desktop-portal-tamlinux $(BUILD)/backend-client
	dbus-run-session -- $(LUA) ./check-backend "$(TAM_PANE)" \
		"$(abspath $(BUILD)/xdg-desktop-portal-tamlinux)" "$(abspath $(BUILD)/backend-client)"

$(BUILD)/tam-file-portal-picker: files.c
	mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror \
		-I$(ATOM_PREFIX)/include -I$(LIBTAM_PREFIX)/include $$(pkg-config --cflags gio-2.0) $< $(LDFLAGS) \
		$(ATOM_PREFIX)/lib/libatom.a $(LIBTAM_PREFIX)/lib/libtam-keymap.a $(LIBTAM_PREFIX)/lib/libtam.a $$(pkg-config --libs gio-2.0) -lm -o $@

$(BUILD)/tam-shot: shot.c capture.c sources.c image.c capture.h sources.h image.h $(HEADERS) $(GENERATED)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror -I$(BUILD) \
		$$(pkg-config --cflags wayland-client libpng) shot.c capture.c sources.c image.c $(GENERATED) \
		$(LDFLAGS) $$(pkg-config --libs wayland-client libpng) -o $@

$(BUILD)/tam-pick: region.c $(BUILD)/xdg-output-unstable-v1-client.h $(BUILD)/xdg-output-unstable-v1-protocol.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror -I$(BUILD) \
		-I$(ATOM_PREFIX)/include -I$(LIBTAM_PREFIX)/include $$(pkg-config --cflags wayland-client) \
		region.c $(BUILD)/xdg-output-unstable-v1-protocol.c $(LDFLAGS) \
		$(ATOM_PREFIX)/lib/libatom.a $(LIBTAM_PREFIX)/lib/libtam-keymap.a $(LIBTAM_PREFIX)/lib/libtam.a \
		$$(pkg-config --libs wayland-client) -lm -o $@

.PHONY: check-tools
check-tools: $(BUILD)/tam-shot $(BUILD)/tam-pick
	$(LUA) ./check-tools "$(TAM_PANE)" "$(abspath $(BUILD)/tam-shot)" "$(abspath $(BUILD)/tam-pick)"
