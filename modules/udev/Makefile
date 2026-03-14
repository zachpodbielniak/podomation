# Module Makefile for udev
MODULE_NAME = udev
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(shell pkg-config --cflags --libs libudev)
