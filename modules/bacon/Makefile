MODULE_NAME = bacon
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

# Bacon headers are needed for compilation.
# Bacon symbols are resolved at runtime from the host process
# (podomation binary links libbacon.a and uses -Wl,--export-dynamic).

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) $(BACON_CFLAGS) $(CRISPY_CFLAGS) -I$(SRCDIR) \
		-shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
