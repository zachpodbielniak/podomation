# Module Makefile for container
MODULE_NAME = container
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

CONTAINER_PKG_CFLAGS = $(shell pkg-config --cflags json-glib-1.0 gio-unix-2.0 2>/dev/null)
CONTAINER_PKG_LDFLAGS = $(shell pkg-config --libs json-glib-1.0 gio-unix-2.0 2>/dev/null)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) $(CONTAINER_PKG_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(CONTAINER_PKG_LDFLAGS)
