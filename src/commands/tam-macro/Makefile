PREFIX ?= /usr/local
LUAJIT ?= luajit

.PHONY: check install

check:
	$(LUAJIT) -e 'assert(loadfile("tam-macro"))'
	$(LUAJIT) ../../../tests/vendor/tam_test/run.lua tests/test_tam_macro.lua

install:
	install -Dm755 tam-macro $(DESTDIR)$(PREFIX)/bin/tam-macro
