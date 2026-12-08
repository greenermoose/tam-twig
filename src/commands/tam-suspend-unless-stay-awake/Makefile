LUAJIT ?= luajit

PREFIX ?= /usr/local

.PHONY: check install
check:
	bash -n tam-suspend-unless-stay-awake
	$(LUAJIT) ../../../tests/vendor/tam_test/run.lua tests/test_sleep_choice.lua
install:
	install -Dm755 tam-suspend-unless-stay-awake $(DESTDIR)$(PREFIX)/bin/tam-suspend-unless-stay-awake
	install -Dm644 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/tam-suspend-unless-stay-awake/LICENSE
