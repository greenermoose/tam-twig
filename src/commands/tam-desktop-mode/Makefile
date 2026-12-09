PREFIX ?= /usr/local
LUAJIT ?= luajit
.PHONY: check install
check:
	bash -n tam-desktop-mode
	$(LUAJIT) -e 'assert(loadfile("tam-desktop-mode-helper"))'
	$(LUAJIT) ../../../tests/vendor/tam_test/run.lua tests/test_desktop_mode_headless.lua
install:
	install -Dm755 tam-desktop-mode $(DESTDIR)$(PREFIX)/bin/tam-desktop-mode
	install -Dm755 tam-desktop-mode-helper $(DESTDIR)$(PREFIX)/share/tamlinux/workspaces/tam-desktop-mode
	install -Dm644 ../../desktop/shell/host/compositor_backend.lua $(DESTDIR)$(PREFIX)/share/tamlinux/workspaces/compositor_backend.lua
	install -Dm644 ../../desktop/shell/host/compositor_commands.lua $(DESTDIR)$(PREFIX)/share/tamlinux/workspaces/compositor_commands.lua
	install -Dm644 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/tam-desktop-mode/LICENSE
