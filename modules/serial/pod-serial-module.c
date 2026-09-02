/*
 * pod-serial-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-serial-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_DEVICE,
    PROP_BAUD_RATE,
    PROP_DATA_BITS,
    PROP_STOP_BITS,
    PROP_PARITY,
    PROP_LINE_MODE,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodSerialModule, pod_serial_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_serial_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_serial_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_serial_module_get_name(PodModule *module)
{
    (void)module;
    return "serial";
}

static const gchar *
pod_serial_module_get_description(PodModule *module)
{
    (void)module;
    return "Serial port event source and write handler via POSIX termios";
}

static const gchar *
pod_serial_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  serial:\n"
        "    enabled: true\n"
        "    device: \"/dev/ttyUSB0\"\n"
        "    baud_rate: 9600\n"
        "    data_bits: 8\n"
        "    stop_bits: 1\n"
        "    parity: \"none\"       # none, even, odd\n"
        "    line_mode: true      # emit on_line per complete line\n"
        "    read_timeout_ms: 100\n";
}

static const gchar *
pod_serial_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  serial:\n"
        "    enabled: true\n"
        "    device: \"/dev/ttyUSB0\"    # Serial device path\n"
        "    baud_rate: 9600             # 9600, 19200, 38400, 57600, 115200,\n"
        "                               #   230400, 460800, 921600\n"
        "    data_bits: 8               # 5, 6, 7, or 8\n"
        "    stop_bits: 1               # 1 or 2\n"
        "    parity: \"none\"             # none, even, odd\n"
        "    line_mode: true            # true = emit on_line per \\n-terminated line\n"
        "                               # false = emit on_data per read() call\n"
        "    read_timeout_ms: 100       # poll() timeout in milliseconds\n"
        "\n"
        "  DSL:\n"
        "    serial->config(device: \"/dev/ttyUSB0\", baud_rate: 115200);\n"
        "    serial->config_from_file(\"/etc/podomation/serial.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([device[, baud_rate]])\n"
        "    device (string): serial device THIS pod opens\n"
        "    baud_rate (integer): baud rate\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod gps    = serial->new(\"/dev/ttyUSB0\", 9600);\n"
        "    pod sensor = serial->new(\"/dev/ttyUSB1\", 115200);\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  serial: config, so an existing setup that configures everything\n"
        "  in YAML and writes serial->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_data          Raw data received from serial port (non-line_mode)\n"
        "    Data: data (string), bytes (int64)\n"
        "\n"
        "  on_line          Complete line received (line_mode only)\n"
        "    Data: line (string, stripped of \\r\\n), bytes (int64)\n"
        "\n"
        "  on_device_error  Read error or device disconnect\n"
        "    Data: error (string), device (string)\n"
        "\n"
        "  on_device_opened Serial port successfully opened\n"
        "    Data: device (string), baud_rate (int64)\n"
        "\n"
        "  on_device_closed Serial port closed\n"
        "    Data: device (string)\n"
        "\n"
        "HANDLERS\n"
        "  write            Write data to serial port\n"
        "    Params: data (string, required)\n"
        "    Returns: {success, bytes_written (int64)}\n"
        "\n"
        "  write_line       Write data with newline appended\n"
        "    Params: data (string, required)\n"
        "    Returns: {success, bytes_written (int64)}\n"
        "\n"
        "  flush            Flush serial output buffer (tcdrain)\n"
        "    Params: none\n"
        "\n"
        "  close            Close the serial port\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # Log all lines from an Arduino\n"
        "  pod arduino = serial->new();\n"
        "  arduino->on_line => log->write_info(\"{event->line}\");\n"
        "\n"
        "  # Send a command when an HTTP request arrives\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/cmd\") => serial->write_line(\"{event->body}\");\n"
        "\n"
        "NOTES\n"
        "  - Writes are thread-safe via an internal mutex.\n"
        "  - The device is opened when the event source starts.\n"
        "  - In line_mode, partial lines are buffered until \\n is received.\n"
        "  - Supported baud rates: 9600, 19200, 38400, 57600, 115200,\n"
        "    230400, 460800, 921600. Others default to 9600.\n";
}

static gboolean
pod_serial_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_serial_module_deactivate(PodModule *module)
{
    PodSerialModule *self = POD_SERIAL_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_serial_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodSerialModule *self;
    PodConfig       *cfg;

    if (config == NULL)
        return;

    self = POD_SERIAL_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.serial.device != NULL)
    {
        g_free(self->device);
        self->device = g_strdup(cfg->modules.serial.device);
    }

    self->baud_rate       = cfg->modules.serial.baud_rate;
    self->data_bits       = cfg->modules.serial.data_bits;
    self->stop_bits       = cfg->modules.serial.stop_bits;
    self->line_mode       = cfg->modules.serial.line_mode;
    self->read_timeout_ms = cfg->modules.serial.read_timeout_ms;

    if (cfg->modules.serial.parity != NULL)
    {
        g_free(self->parity);
        self->parity = g_strdup(cfg->modules.serial.parity);
    }
}

/* --- GObject lifecycle --- */

static void
pod_serial_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodSerialModule *self = POD_SERIAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_DEVICE:
        g_value_set_string(value, self->device);
        break;
    case PROP_BAUD_RATE:
        g_value_set_uint(value, self->baud_rate);
        break;
    case PROP_DATA_BITS:
        g_value_set_uint(value, self->data_bits);
        break;
    case PROP_STOP_BITS:
        g_value_set_uint(value, self->stop_bits);
        break;
    case PROP_PARITY:
        g_value_set_string(value, self->parity);
        break;
    case PROP_LINE_MODE:
        g_value_set_boolean(value, self->line_mode);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_serial_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodSerialModule *self = POD_SERIAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_DEVICE:
        g_free(self->device);
        self->device = g_value_dup_string(value);
        break;
    case PROP_BAUD_RATE:
        self->baud_rate = g_value_get_uint(value);
        break;
    case PROP_DATA_BITS:
        self->data_bits = g_value_get_uint(value);
        break;
    case PROP_STOP_BITS:
        self->stop_bits = g_value_get_uint(value);
        break;
    case PROP_PARITY:
        g_free(self->parity);
        self->parity = g_value_dup_string(value);
        break;
    case PROP_LINE_MODE:
        self->line_mode = g_value_get_boolean(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_serial_module_dispose(GObject *object)
{
    PodSerialModule *self = POD_SERIAL_MODULE(object);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_serial_module_parent_class)->dispose(object);
}

static void
pod_serial_module_finalize(GObject *object)
{
    PodSerialModule *self = POD_SERIAL_MODULE(object);

    g_free(self->device);
    g_free(self->parity);

    g_mutex_clear(&self->fd_mutex);

    if (self->line_buffer != NULL)
        g_string_free(self->line_buffer, TRUE);

    G_OBJECT_CLASS(pod_serial_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `serial:` config, so an existing configuration that sets everything in
 * YAML and writes serial->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo serial_constructor_params[] = {
    {
        "device",
        "string",
        "Serial device THIS pod opens (e.g. /dev/ttyUSB0). Defaults to the module-level serial: config.",
        FALSE
    },
    {
        "baud_rate",
        "integer",
        "Baud rate. Defaults to the module-level serial: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_serial_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(serial_constructor_params);
    return serial_constructor_params;
}

/* Unset optional arguments arrive as empty strings when the engine pads
 * a kwargs call, so treat "" as absent. */
static const gchar *
ctor_arg(GPtrArray *args, guint index)
{
    const gchar *value;

    if (args == NULL || index >= args->len)
        return NULL;

    value = g_ptr_array_index(args, index);
    if (value == NULL || value[0] == '\0')
        return NULL;

    return value;
}

/*
 * Without this the base class default discarded the constructor
 * arguments, so every pod shared the single target named in the
 * module-level config -- one server for the whole runtime.
 */
static PodModule *
pod_serial_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodSerialModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_serial_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "device", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
    {
        guint64 parsed = g_ascii_strtoull(arg, NULL, 10);

        if (parsed > 0 && parsed <= G_MAXUINT)
            g_object_set(instance, "baud-rate", (guint)parsed, NULL);
        else
            g_warning("serial: ignoring invalid baud_rate '%s'", arg);
    }
    return POD_MODULE(instance);
}

static void
pod_serial_module_class_init(PodSerialModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_serial_module_get_property;
    obj_class->set_property = pod_serial_module_set_property;
    obj_class->dispose      = pod_serial_module_dispose;
    obj_class->finalize     = pod_serial_module_finalize;

    mod_class->get_name           = pod_serial_module_get_name;
    mod_class->get_description    = pod_serial_module_get_description;
    mod_class->get_config_example = pod_serial_module_get_config_example;
    mod_class->get_help           = pod_serial_module_get_help;
    mod_class->activate           = pod_serial_module_activate;
    mod_class->deactivate         = pod_serial_module_deactivate;
    mod_class->configure          = pod_serial_module_configure_impl;
    mod_class->create_instance = pod_serial_module_create_instance;
    mod_class->get_constructor_params =
        pod_serial_module_get_constructor_params;

    props[PROP_DEVICE] =
        g_param_spec_string("device", "Device",
                            "Serial device path",
                            "/dev/ttyUSB0",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_BAUD_RATE] =
        g_param_spec_uint("baud-rate", "Baud Rate",
                          "Serial baud rate",
                          0, G_MAXUINT, 9600,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_DATA_BITS] =
        g_param_spec_uint("data-bits", "Data Bits",
                          "Number of data bits (5, 6, 7, or 8)",
                          5, 8, 8,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_STOP_BITS] =
        g_param_spec_uint("stop-bits", "Stop Bits",
                          "Number of stop bits (1 or 2)",
                          1, 2, 1,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PARITY] =
        g_param_spec_string("parity", "Parity",
                            "Parity mode: none, even, odd",
                            "none",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LINE_MODE] =
        g_param_spec_boolean("line-mode", "Line Mode",
                             "Emit events per complete line instead of per read()",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_serial_module_init(PodSerialModule *self)
{
    self->device          = g_strdup("/dev/ttyUSB0");
    self->baud_rate       = 9600;
    self->data_bits       = 8;
    self->stop_bits       = 1;
    self->parity          = g_strdup("none");
    self->line_mode       = TRUE;
    self->read_timeout_ms = 100;
    self->fd              = -1;
    self->read_thread     = NULL;
    self->running         = FALSE;
    self->main_context    = NULL;
    self->line_buffer     = NULL;

    g_mutex_init(&self->fd_mutex);
}

/* --- Public API --- */

PodSerialModule *
pod_serial_module_new(void)
{
    return g_object_new(POD_TYPE_SERIAL_MODULE, NULL);
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_SERIAL_MODULE;
}
