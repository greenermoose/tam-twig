# Shared recipe for standalone Bash commands.
PREFIX ?= /usr/local
SCRIPT_LICENSE ?= LICENSE
SCRIPT := $(notdir $(CURDIR))

.PHONY: check install

check:
	bash -n $(SCRIPT)

install:
	install -Dm755 $(SCRIPT) $(DESTDIR)$(PREFIX)/bin/$(SCRIPT)
	install -Dm644 $(SCRIPT_LICENSE) $(DESTDIR)$(PREFIX)/share/licenses/$(SCRIPT)/LICENSE
