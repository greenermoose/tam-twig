PREFIX ?= /usr/local
LUAJIT ?= luajit

.PHONY: check install

check:
	bash -n tam-shell
	$(LUAJIT) ../../../tests/vendor/tam_test/run.lua tests/test_desktop_helpers.lua tests/test_control_helpers.lua tests/test_display_power_helpers.lua

install:
	install -Dm755 tam-shell $(DESTDIR)$(PREFIX)/bin/tam-shell
	install -Dm644 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/tam-shell/LICENSE
