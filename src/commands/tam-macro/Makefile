PREFIX ?= $(HOME)/.local
LUA ?= lua
LIBTAM_DIR ?= ../../../../libtam
LIBTAM_PREFIX ?= $(HOME)/.local
LIBTAM_ACTIONS_LIB ?= $(or $(wildcard $(LIBTAM_DIR)/build/libtam-actions.a),$(LIBTAM_PREFIX)/lib/libtam-actions.a)
LIBTAM_KEYMAP_LIB ?= $(dir $(LIBTAM_ACTIONS_LIB))libtam-keymap.a
LIBTAM_LIB ?= $(dir $(LIBTAM_ACTIONS_LIB))libtam.a
LIBTAM_INCLUDE ?= $(if $(filter $(LIBTAM_DIR)/build/%,$(LIBTAM_ACTIONS_LIB)),$(LIBTAM_DIR)/include,$(LIBTAM_PREFIX)/include)
CFLAGS ?= -O2 -g

.PHONY: all check install clean

all: build/tam-macro

build/tam-macro-test: CPPFLAGS += -DINSERT_TIMEOUT_MS=500
build/tam-macro build/tam-macro-test: main.c $(LIBTAM_ACTIONS_LIB) $(LIBTAM_KEYMAP_LIB) $(LIBTAM_LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -D_GNU_SOURCE -std=c17 -Wall -Wextra -Wpedantic -Werror \
	  -I$(LIBTAM_INCLUDE) -o $@ main.c $(LDFLAGS) \
	  $(LIBTAM_ACTIONS_LIB) $(LIBTAM_KEYMAP_LIB) $(LIBTAM_LIB)

check: all build/tam-macro-test
	$(LUA) ../../../tests/vendor/tam_test/run.lua tests/test_tam_macro.lua

install: all
	install -Dm755 build/tam-macro "$(DESTDIR)$(PREFIX)/bin/tam-macro"

clean:
	rm -rf build
