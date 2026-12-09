PREFIX ?= /usr/local
LUAJIT ?= luajit

.PHONY: check install
check:
	bash -n tam-capture-region
	$(LUAJIT) ../../../tests/vendor/tam_test/run.lua tests/test_capture.lua
install:
	install -Dm755 tam-capture-region $(DESTDIR)$(PREFIX)/bin/tam-capture-region
	install -Dm644 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/tam-capture-region/LICENSE
