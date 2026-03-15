MODULE_NAME = crispy
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

# Crispy headers are needed for compilation.
# Crispy symbols are resolved at runtime from the host process
# (podomation binary links libcrispy.a and uses -Wl,--export-dynamic).

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) $(CRISPY_CFLAGS) -I$(SRCDIR) \
		-shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
