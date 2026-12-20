PREFIX ?= $(HOME)/.local
LIBTAM_PREFIX ?= $(HOME)/.local
ATOM_PREFIX ?= $(HOME)/.local
PROTOCOLS = input-method-unstable-v2 virtual-keyboard-unstable-v1
HEADERS = $(PROTOCOLS:%=build/%.h)
SOURCES = $(PROTOCOLS:%=build/%.c)
LIBS = $(ATOM_PREFIX)/lib/libatom.a $(LIBTAM_PREFIX)/lib/libtam-keymap.a $(LIBTAM_PREFIX)/lib/libtam.a
.PHONY: all check install
all: build/tam-input
build/%.h: %.xml
	mkdir -p build
	wayland-scanner client-header $< $@
build/%.c: %.xml
	mkdir -p build
	wayland-scanner private-code $< $@
build/tam-input: input.c $(SOURCES) $(HEADERS) $(LIBS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Werror -Wno-unused-parameter \
	  -Ibuild -I$(ATOM_PREFIX)/include -I$(LIBTAM_PREFIX)/include $$(pkg-config --cflags wayland-client) \
	  input.c $(SOURCES) $(LDFLAGS) $(LIBS) $$(pkg-config --libs wayland-client) -lm -o $@
check: build/tam-input
	$< --self-test
install: build/tam-input
	install -Dm755 $< $(DESTDIR)$(PREFIX)/bin/tam-input
