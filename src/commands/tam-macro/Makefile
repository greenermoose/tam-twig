PREFIX ?= $(HOME)/.local
LUA ?= lua5.5
LIBTAM_DIR ?= ../../../../libtam
LIBTAM_PREFIX ?= $(HOME)/.local
LIBTAM_ACTIONS_LIB ?= $(or $(wildcard $(LIBTAM_DIR)/build/libtam-actions.a),$(LIBTAM_PREFIX)/lib/libtam-actions.a)
LIBTAM_KEYMAP_LIB ?= $(dir $(LIBTAM_ACTIONS_LIB))libtam-keymap.a
LIBTAM_LIB ?= $(dir $(LIBTAM_ACTIONS_LIB))libtam.a
LIBTAM_INCLUDE ?= $(if $(filter $(LIBTAM_DIR)/build/%,$(LIBTAM_ACTIONS_LIB)),$(LIBTAM_DIR)/include,$(LIBTAM_PREFIX)/include)
CFLAGS ?= -O2 -g

.PHONY: all check install clean

all: build/tam-macro

COMMON = build/main.o build/support.o build/storage.o
build/tam-macro: $(COMMON) build/inject.o
build/tam-macro-test: $(COMMON) build/inject-test.o
build/tam-macro build/tam-macro-test: $(LIBTAM_ACTIONS_LIB) $(LIBTAM_KEYMAP_LIB) $(LIBTAM_LIB)
	$(CC) $(CFLAGS) -o $@ $(filter %.o,$^) $(LDFLAGS) \
	  $(LIBTAM_ACTIONS_LIB) $(LIBTAM_KEYMAP_LIB) $(LIBTAM_LIB)

# All objects share the same toolchain. Only injection uses the test timeout.
MACRO_COMPILE = $(CC) $(CPPFLAGS) $(CFLAGS) -D_GNU_SOURCE -std=c17 -Wall -Wextra -Wpedantic -Werror -I$(LIBTAM_INCLUDE)
.PHONY: FORCE
build/.flags: FORCE
	@mkdir -p build
	@printf '%s\n' '$(subst ','"'"',$(MACRO_COMPILE))' | cmp -s - $@ || printf '%s\n' '$(subst ','"'"',$(MACRO_COMPILE))' > $@

build/inject-test.o: private TIMEOUT_FLAG = -DINSERT_TIMEOUT_MS=500
build/inject-test.o: inject.c
$(COMMON) build/inject.o: build/%.o: %.c
$(COMMON) build/inject.o build/inject-test.o: Makefile build/.flags
	$(MACRO_COMPILE) $(TIMEOUT_FLAG) -MMD -MP -c -o $@ $(filter %.c,$^)

-include $(COMMON:.o=.d) build/inject.d build/inject-test.d

check: all build/tam-macro-test
	$(LUA) ../../../tests/vendor/tam_test/run.lua tests/test_tam_macro.lua

install: all
	install -Dm755 build/tam-macro "$(DESTDIR)$(PREFIX)/bin/tam-macro"

clean:
	rm -rf build
