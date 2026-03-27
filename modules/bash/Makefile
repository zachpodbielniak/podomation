MODULE_NAME = bash
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

# Bash module has no external deps beyond glib/podomation.
# Symbols are resolved at runtime from the host process
# (podomation binary uses -Wl,--export-dynamic).

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) \
		-shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
