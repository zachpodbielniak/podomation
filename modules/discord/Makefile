# Module Makefile for discord
MODULE_NAME = discord
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

GNUTLS_CFLAGS := $(shell pkg-config --cflags gnutls 2>/dev/null)
GNUTLS_LIBS   := $(shell pkg-config --libs gnutls 2>/dev/null)
HAVE_GNUTLS   := $(if $(GNUTLS_LIBS),1,)

EXTRA_CFLAGS := $(if $(HAVE_GNUTLS),-DHAVE_GNUTLS=1 $(GNUTLS_CFLAGS),)
EXTRA_LIBS   := $(if $(HAVE_GNUTLS),$(GNUTLS_LIBS),)

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) $(EXTRA_CFLAGS) -I$(SRCDIR) -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $(EXTRA_LIBS)
