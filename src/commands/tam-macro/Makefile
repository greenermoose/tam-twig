PREFIX ?= /usr/local
LUA ?= lua

.PHONY: check install

check:
	$(LUA) -e 'assert(loadfile("tam-macro"))'
	$(LUA) ../../../tests/vendor/tam_test/run.lua tests/test_tam_macro.lua

install:
	install -Dm755 tam-macro $(DESTDIR)$(PREFIX)/bin/tam-macro
