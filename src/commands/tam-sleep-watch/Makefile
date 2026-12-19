PREFIX ?= $(HOME)/.local
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -Wall -Wextra

.PHONY: all check clean install
all: build/tam-sleep-watch

build/tam-sleep-watch: main.c
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(shell $(PKG_CONFIG) --cflags --libs libsystemd)

build/fake-login: tests/fake-login.c
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(shell $(PKG_CONFIG) --cflags --libs libsystemd)

check: all build/fake-login
	sh tests/run.sh "$(CURDIR)/build/fake-login" "$(CURDIR)/build/tam-sleep-watch"
	! build/tam-sleep-watch
	! build/tam-sleep-watch relative-lock-command

install: all
	install -Dm755 build/tam-sleep-watch "$(DESTDIR)$(PREFIX)/bin/tam-sleep-watch"

clean:
	rm -rf build
