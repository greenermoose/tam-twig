PREFIX ?= /usr/local
LUA ?= lua5.5

.PHONY: check install

check:
	bash -n tam-timezone
	$(LUA) ../../../tests/vendor/tam_test/run.lua tests/test_timezone.lua

install:
	install -Dm755 tam-timezone $(DESTDIR)$(PREFIX)/bin/tam-timezone
	install -Dm644 ../../../LICENSE $(DESTDIR)$(PREFIX)/share/licenses/tam-timezone/LICENSE
