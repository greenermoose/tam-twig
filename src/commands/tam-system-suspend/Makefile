LUA ?= lua5.5

PREFIX ?= /usr/local

.PHONY: check install
check:
	bash -n tam-system-suspend
	$(LUA) ../../../tests/vendor/tam_test/run.lua tests/test_suspend.lua
install:
	install -Dm755 tam-system-suspend $(DESTDIR)$(PREFIX)/bin/tam-system-suspend
	install -Dm644 ../../../LICENSE $(DESTDIR)$(PREFIX)/share/licenses/tam-system-suspend/LICENSE
