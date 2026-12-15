CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
CFLAGS ?= -O2

ALL_CFLAGS = -std=c11 -Wall -Wextra $(CFLAGS) $(shell $(PKG_CONFIG) --cflags gtk4)
ALL_LIBS = $(shell $(PKG_CONFIG) --libs gtk4) -lm

all: zent

zent: zent.c
	$(CC) $(ALL_CFLAGS) zent.c $(ALL_LIBS) -o $@

install: zent
	install -Dm755 zent $(DESTDIR)$(PREFIX)/bin/zent
	install -Dm644 zent.desktop $(DESTDIR)$(PREFIX)/share/applications/zent.desktop

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/zent
	rm -f $(DESTDIR)$(PREFIX)/share/applications/zent.desktop

clean:
	rm -f zent

.PHONY: all install uninstall clean
