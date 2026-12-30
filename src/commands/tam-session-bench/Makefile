PREFIX ?= /usr/local
LUA ?= lua5.5

.PHONY: check install

check:
	$(LUA) -e 'assert(loadfile("tam-session-bench"))'
	$(LUA) ../../../tests/vendor/tam_test/run.lua tests/test_session_bench.lua

install:
	install -Dm755 tam-session-bench $(DESTDIR)$(PREFIX)/bin/tam-session-bench
	install -Dm644 README $(DESTDIR)$(PREFIX)/share/doc/tam-session-bench/README
