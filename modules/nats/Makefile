# Module Makefile for nats
MODULE_NAME = nats
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

NATS_PKG_CFLAGS = $(shell pkg-config --cflags json-glib-1.0 2>/dev/null)
NATS_PKG_LDFLAGS = $(shell pkg-config --libs json-glib-1.0 2>/dev/null)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) $(NATS_PKG_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(NATS_PKG_LDFLAGS)
