MODULE_NAME = varfile
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

# yaml-glib is a bundled static library; derive its paths from SRCDIR
YAML_GLIB_DIR    = $(SRCDIR)/../deps/yaml-glib
YAML_GLIB_INC    = -I$(YAML_GLIB_DIR)/src
YAML_GLIB_STATIC = $(YAML_GLIB_DIR)/build/release/libyaml-glib-1.0.a

.PHONY: all
all: $(MODULE_SO)

# Linked in, so a new archive means a new module.
$(MODULE_SO): $(SOURCES) $(YAML_GLIB_STATIC)
	$(CC) $(MODULE_CFLAGS) $(YAML_GLIB_INC) -I$(SRCDIR) -shared -fPIC $(SOURCES) -o $@ $(MODULE_LDFLAGS) $(YAML_GLIB_STATIC)
