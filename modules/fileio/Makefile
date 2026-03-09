MODULE_NAME = fileio
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)

all: $(MODULE_SO)
clean:
	rm -f $(MODULE_SO)
.PHONY: all clean
