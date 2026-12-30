LUA ?= lua5.5
PREFIX ?= /usr/local

.PHONY: check install

check:
	@if [ -z "$(TAM_CHECK_ALL)" ]; then \
		$(LUA) ../../../tests/run.lua ../../../tests/test_virtual_input.lua && \
		$(LUA) ../../../tests/run.lua ../../../tests/test_desktop_battery.lua; \
	fi

install:
	install -Dm755 tam-desktop-test $(DESTDIR)$(PREFIX)/bin/tam-desktop-test
	install -Dm755 ../../../tests/test-battery $(DESTDIR)$(PREFIX)/share/tamlinux/desktop/test-battery
