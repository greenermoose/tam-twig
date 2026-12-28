PREFIX ?= /usr/local
LUA ?= lua
SCRIPT := tam-workshop-showcase

.PHONY: check install

check:
	$(LUA) -e 'assert(loadfile("$(SCRIPT)"))'

install:
	install -Dm755 $(SCRIPT) $(DESTDIR)$(PREFIX)/bin/$(SCRIPT)
