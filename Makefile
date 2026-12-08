# OtterNews - lector de grupos de noticias (Usenet/NNTP) en GTK2
# Licencia: GPLv3 o posterior
# Compila igual en Slackware 15 de 32 (i586/i686) y 64 bits.

PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
DESTDIR ?=

CC      ?= gcc
PKGS     = gtk+-2.0 gio-2.0 libxml-2.0
CFLAGS  ?= -O2 -g
# flags propias aparte, para que CFLAGS="..." desde un SlackBuild no las pise.
# GLIB_VERSION_*: no usar nada más nuevo que la GLib 2.70 de Slackware 15.
ALL_CFLAGS = $(CFLAGS) -std=gnu99 -Wall -Wextra -Wno-unused-parameter \
           -Wno-deprecated-declarations \
           -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_58 \
           -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_70 \
           -DDATADIR=\"$(DATADIR)\" \
           $(shell pkg-config --cflags $(PKGS))
ALL_LIBS = $(shell pkg-config --libs $(PKGS)) -lm $(LDLIBS)

# Si falta alguna dependencia, avisar claro antes de compilar
ifeq ($(filter clean dist icons,$(MAKECMDGOALS)),)
MISSING := $(shell for p in $(PKGS); do pkg-config --exists $$p || printf '%s ' $$p; done)
ifneq ($(strip $(MISSING)),)
$(error Falta: $(MISSING)-- en Slackware 15 viene en la serie l (gtk+2, glib2, libxml2); en Debian/Ubuntu: libgtk2.0-dev libxml2-dev)
endif
# glib-networking no trae .pc: se busca el módulo TLS de GIO. Sin él, solo
# funcionan los servidores sin cifrar.
GIOMODDIR := $(shell pkg-config --variable=giomoduledir gio-2.0)
ifeq ($(wildcard $(GIOMODDIR)/libgiognutls.so $(GIOMODDIR)/libgioopenssl.so),)
$(warning Aviso: no se encontró glib-networking en $(GIOMODDIR): sin él no hay TLS ni STARTTLS (en Slackware 15 es glib-networking, serie l))
endif
endif

SRC = src/main.c src/mainwin.c src/threadview.c src/compose.c src/serverdlg.c \
      src/groupsdlg.c src/icons.c src/prefs.c src/server.c src/newsrc.c src/backup.c \
      src/store.c src/sync.c src/nntp.c src/mime.c src/threader.c \
      src/http.c src/feed.c src/feeds.c src/feeddlg.c
OBJ = $(SRC:.c=.o)
HDR = $(wildcard src/*.h)
BIN = otternews
ICON_SIZES = 16 22 24 32 48 64 128 256

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(ALL_LIBS)

src/%.o: src/%.c $(HDR)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

# ---- pruebas ----

CORE = src/mime.c src/threader.c src/newsrc.c src/server.c src/prefs.c src/backup.c \
       src/feed.c src/feeds.c src/http.c src/store.c

tests/test-core: tests/test-core.c $(CORE) $(HDR)
	$(CC) $(ALL_CFLAGS) -o $@ tests/test-core.c $(CORE) $(ALL_LIBS)

# Pruebas del núcleo: MIME, fechas, hilos, .newsrc y respaldo
check: tests/test-core
	tests/test-core

tests/fake-nntpd: tests/fake-nntpd.c src/mime.c $(HDR)
	$(CC) $(ALL_CFLAGS) -o $@ tests/fake-nntpd.c src/mime.c $(ALL_LIBS)

# Servidor NNTP de juguete en 127.0.0.1:11119 (sin cifrar), con grupos de ejemplo
test-server: tests/fake-nntpd
	tests/fake-nntpd

# Igual, con STARTTLS en 11119 y TLS directo en 11563. El certificado es
# autofirmado (lo hace openssl la primera vez): OtterNews pide aceptarlo.
tests/fake-cert.pem:
	openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj /CN=127.0.0.1 \
		-keyout tests/fake-key.tmp -out tests/fake-crt.tmp 2>/dev/null
	cat tests/fake-key.tmp tests/fake-crt.tmp > $@
	rm -f tests/fake-key.tmp tests/fake-crt.tmp

test-server-tls: tests/fake-nntpd tests/fake-cert.pem
	tests/fake-nntpd -t tests/fake-cert.pem

# ---- ícono ----

# Regenera el logo (estilo GNUstep, igual en toda la familia) desde
# data/icons/make_icons.py; necesita rsvg-convert
icons:
	python3 data/icons/make_icons.py

# ---- instalar ----

install: $(BIN)
	install -Dm755 $(BIN) $(DESTDIR)$(BINDIR)/$(BIN)
	install -Dm644 data/otternews.desktop $(DESTDIR)$(DATADIR)/applications/otternews.desktop
	for s in $(ICON_SIZES); do \
		install -Dm644 data/icons/hicolor/$${s}x$${s}/apps/otternews.png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/otternews.png; \
	done
	install -Dm644 data/icons/hicolor/scalable/apps/otternews.svg \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/otternews.svg
	if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -t $(DATADIR)/icons/hicolor 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(BIN) \
		$(DESTDIR)$(DATADIR)/applications/otternews.desktop \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/otternews.svg
	for s in $(ICON_SIZES); do \
		rm -f $(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/otternews.png; \
	done

clean:
	rm -f $(OBJ) $(BIN) tests/test-core tests/fake-nntpd tests/fake-cert.pem

VERSION = 0.3.0
dist: clean
	mkdir -p /tmp/otternews-$(VERSION)
	cp -r Makefile README.md COPYING src data slackbuild tests /tmp/otternews-$(VERSION)/
	tar -C /tmp -czf otternews-$(VERSION).tar.gz otternews-$(VERSION)
	rm -rf /tmp/otternews-$(VERSION)

.PHONY: all check test-server test-server-tls icons install uninstall clean dist
