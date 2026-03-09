# Module Makefile for engine_event
MODULE_NAME = engine_event
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
