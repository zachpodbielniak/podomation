MODULE_NAME = bacon
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = $(wildcard *.c)

# Link libbacon into the module rather than relying on the host process to
# export it. The podomation binary does link libbacon.a with
# -Wl,--export-dynamic, but a static archive only contributes the objects
# that something actually references: podomation itself never calls
# bacon_shell_new(), so bacon-shell.o was never pulled in and loading this
# module aborted the engine with
#   symbol lookup error: ... undefined symbol: bacon_shell_new
#
# libbacon embeds a readline-based shell, so -lreadline is needed too.

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) $(BACON_CFLAGS) $(CRISPY_CFLAGS) -I$(SRCDIR) \
		-shared -fPIC $^ -o $@ $(BACON_STATIC) $(MODULE_LDFLAGS) -lreadline
