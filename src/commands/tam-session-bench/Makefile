PREFIX ?= /usr/local
LUAJIT ?= luajit

.PHONY: check install

check:
	$(LUAJIT) -e 'assert(loadfile("tam-session-bench"))'
	$(LUAJIT) ../../../tests/vendor/tam_test/run.lua tests/test_session_bench.lua

install:
	install -Dm755 tam-session-bench $(DESTDIR)$(PREFIX)/bin/tam-session-bench
	install -Dm644 README $(DESTDIR)$(PREFIX)/share/doc/tam-session-bench/README
