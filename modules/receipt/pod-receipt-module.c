/*
 * pod-receipt-module.c - ESC/POS receipt printer module
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Speaks plain ESC/POS over a raw TCP socket (JetDirect, port 9100), so it
 * works with any network thermal printer; developed against an Epson
 * TM-T20IV-SP.
 *
 * Every pod is its own printer. `receipt->new("host", port)` builds an
 * isolated instance, so a config with three printers addresses three
 * printers:
 *
 *   pod kitchen = receipt->new("receipt.example.com");
 *   pod office  = receipt->new("10.0.1.42", 9100);
 *
 * Bind through the POD name to reach a specific one.
 */

#include <podomation.h>

#include <string.h>

#include "pod-receipt-private.h"

/* Printer status bits from the `DLE EOT n` real-time replies. */
#define STATUS_OFFLINE       0x08
#define STATUS_PAPER_OUT     0x60
#define STATUS_PAPER_NEAR    0x0c

#define DEFAULT_PORT         9100
#define DEFAULT_TIMEOUT_MS   10000
#define DEFAULT_POLL_MS      30000
#define DEFAULT_FEED         4
#define DEFAULT_TABS         4
#define DEFAULT_QR_SIZE      6

enum
{
    PROP_0,
    PROP_HOST,
    PROP_PORT,
    PROP_TIMEOUT_MS,
    PROP_CODEPAGE,
    PROP_FONT,
    PROP_ALIGN,
    PROP_WIDTH,
    PROP_TABS,
    PROP_FEED,
    PROP_QR_SIZE,
    PROP_BARCODE_TYPE,
    PROP_BOLD,
    PROP_DOUBLE_HEIGHT,
    PROP_CUT,
    PROP_WRAP,
    PROP_REFLOW,
    PROP_POLL_INTERVAL_MS,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE_WITH_CODE(PodReceiptModule, pod_receipt_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,  pod_receipt_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_receipt_module_event_handler_init))

/* --- shared helpers --- */

const gchar *
pod_receipt_paper_string(PodReceiptPaper paper)
{
    switch (paper)
    {
    case POD_RECEIPT_PAPER_OK:       return "ok";
    case POD_RECEIPT_PAPER_NEAR_END: return "near_end";
    case POD_RECEIPT_PAPER_OUT:      return "out";
    case POD_RECEIPT_PAPER_UNKNOWN:  break;
    default:                         break;
    }

    return "unknown";
}

static PodReceiptReflow
reflow_from_string(const gchar *text)
{
    if (g_strcmp0(text, "on") == 0 || g_strcmp0(text, "true") == 0)
        return POD_RECEIPT_REFLOW_ON;
    if (g_strcmp0(text, "off") == 0 || g_strcmp0(text, "false") == 0)
        return POD_RECEIPT_REFLOW_OFF;
    return POD_RECEIPT_REFLOW_AUTO;
}

void
pod_receipt_layout_defaults(PodReceiptModule *self, PodReceiptLayout *layout)
{
    g_return_if_fail(POD_IS_RECEIPT_MODULE(self));
    g_return_if_fail(layout != NULL);

    layout->codepage      = self->codepage;
    layout->font          = self->font;
    layout->align         = self->align;
    layout->width         = self->width;
    layout->tabs          = self->tabs;
    layout->feed          = self->feed;
    layout->bold          = self->bold;
    layout->double_height = self->double_height;
    layout->cut           = self->cut;
    layout->reflow        = reflow_from_string(self->reflow);
    layout->wrap          = self->wrap;
    layout->title         = NULL;
    layout->timestamp     = FALSE;
    layout->qr            = NULL;
    layout->qr_size       = self->qr_size;
    layout->barcode       = NULL;
    layout->barcode_type  = self->barcode_type;
}

/* --- transport --- */

/*
 * Open a socket to this pod's printer. The timeout covers connect, read and
 * write alike, so a printer that accepts a connection and then goes quiet
 * cannot wedge the engine's main loop.
 */
static GSocketConnection *
receipt_connect(PodReceiptModule *self, GError **error)
{
    GSocketClient     *client;
    GSocketConnection *conn;
    guint              timeout_s;

    if (self->host == NULL || self->host[0] == '\0')
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "no printer host configured for this pod; pass one "
                            "to the constructor, e.g. receipt->new(\"printer.local\")");
        return NULL;
    }

    timeout_s = self->timeout_ms / 1000;
    if (timeout_s < 1)
        timeout_s = 1;

    client = g_socket_client_new();
    g_socket_client_set_timeout(client, timeout_s);

    conn = g_socket_client_connect_to_host(client, self->host,
                                           (guint16)self->port, NULL, error);
    g_object_unref(client);

    if (conn != NULL)
    {
        GSocket *sock = g_socket_connection_get_socket(conn);

        if (sock != NULL)
            g_socket_set_timeout(sock, timeout_s);
    }

    return conn;
}

gboolean
pod_receipt_send(PodReceiptModule  *self,
                 GBytes            *payload,
                 GError           **error)
{
    GSocketConnection *conn;
    GOutputStream     *ostream;
    const guint8      *data;
    gsize              size = 0;
    gboolean           ok;

    g_return_val_if_fail(POD_IS_RECEIPT_MODULE(self), FALSE);
    g_return_val_if_fail(payload != NULL, FALSE);

    conn = receipt_connect(self, error);
    if (conn == NULL)
        return FALSE;

    data    = g_bytes_get_data(payload, &size);
    ostream = g_io_stream_get_output_stream(G_IO_STREAM(conn));

    ok = g_output_stream_write_all(ostream, data, size, NULL, NULL, error);
    if (ok)
        ok = g_output_stream_flush(ostream, NULL, error);

    g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
    g_object_unref(conn);

    return ok;
}

/*
 * Ask the printer one real-time query and read its single-byte answer.
 * A printer that connects but never replies is not an error -- some models
 * simply do not implement the query -- so a timed-out read yields FALSE with
 * no @error set and the caller reports the field as unknown.
 */
static gboolean
receipt_query_byte(GSocketConnection *conn,
                   guint8             which,
                   guint8            *out)
{
    GOutputStream *ostream;
    GInputStream  *istream;
    guint8         request[3];
    gssize         got;

    request[0] = 0x10;  /* DLE */
    request[1] = 0x04;  /* EOT */
    request[2] = which;

    ostream = g_io_stream_get_output_stream(G_IO_STREAM(conn));
    istream = g_io_stream_get_input_stream(G_IO_STREAM(conn));

    if (!g_output_stream_write_all(ostream, request, sizeof(request), NULL, NULL, NULL))
        return FALSE;

    if (!g_output_stream_flush(ostream, NULL, NULL))
        return FALSE;

    got = g_input_stream_read(istream, out, 1, NULL, NULL);

    return (got == 1);
}

gboolean
pod_receipt_query_status(PodReceiptModule  *self,
                         gboolean          *online,
                         PodReceiptPaper   *paper,
                         GError           **error)
{
    GSocketConnection *conn;
    guint8             s1 = 0;
    guint8             s2 = 0;
    gboolean           have_s1;
    gboolean           have_s2;

    g_return_val_if_fail(POD_IS_RECEIPT_MODULE(self), FALSE);

    conn = receipt_connect(self, error);
    if (conn == NULL)
        return FALSE;

    have_s1 = receipt_query_byte(conn, 1, &s1);
    have_s2 = receipt_query_byte(conn, 4, &s2);

    g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
    g_object_unref(conn);

    /*
     * Reaching this point means the TCP connection succeeded, which is the
     * meaningful half of "is the printer there". A model that ignores the
     * status queries still counts as online.
     */
    if (online != NULL)
        *online = have_s1 ? ((s1 & STATUS_OFFLINE) == 0) : TRUE;

    if (paper != NULL)
    {
        if (!have_s2)
            *paper = POD_RECEIPT_PAPER_UNKNOWN;
        else if ((s2 & STATUS_PAPER_OUT) == STATUS_PAPER_OUT)
            *paper = POD_RECEIPT_PAPER_OUT;
        else if ((s2 & STATUS_PAPER_NEAR) == STATUS_PAPER_NEAR)
            *paper = POD_RECEIPT_PAPER_NEAR_END;
        else
            *paper = POD_RECEIPT_PAPER_OK;
    }

    return TRUE;
}

/* --- PodModule vtable --- */

static const gchar *
pod_receipt_module_get_name(PodModule *self)
{
    (void)self;
    return "receipt";
}

static const gchar *
pod_receipt_module_get_description(PodModule *self)
{
    (void)self;
    return "Print to ESC/POS thermal receipt printers over raw TCP";
}

static gboolean
pod_receipt_module_activate(PodModule *self)
{
    (void)self;
    return TRUE;
}

static void
pod_receipt_module_deactivate(PodModule *self)
{
    pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static const gchar *
pod_receipt_module_get_config_example(PodModule *self)
{
    (void)self;
    return
        "receipt:\n"
        "  enabled: true\n"
        "  # Connection and layout are per pod, not global -- each printer is\n"
        "  # a separate pod:\n"
        "  #   pod kitchen = receipt->new(\"receipt.example.com\");\n"
        "  #   pod office  = receipt->new(\"10.0.1.42\", 9100);\n";
}

static const gchar *
pod_receipt_module_get_help(PodModule *self)
{
    (void)self;
    return
"receipt - ESC/POS thermal receipt printer\n"
"\n"
"Sends text, QR codes and barcodes to a network receipt printer over raw TCP\n"
"(JetDirect, port 9100). Speaks plain ESC/POS, so it works with any raw-socket\n"
"thermal printer; developed against an Epson TM-T20IV-SP.\n"
"\n"
"Input is sanitised on the way through: ANSI escape sequences are stripped and\n"
"stray control bytes are removed, so piping colourised or even binary output at\n"
"the printer cannot leave it in a strange state.\n"
"\n"
"CONFIG\n"
"  receipt:\n"
"    enabled: true\n"
"\n"
"  Connection and layout settings are per pod rather than global, so one engine\n"
"  can drive several printers. Set them in the constructor.\n"
"\n"
"CONSTRUCTOR\n"
"  receipt->new(host)\n"
"  receipt->new(host, port)\n"
"  receipt->new(host: \"printer.local\", port: 9100, font: \"a\")\n"
"\n"
"    host           Printer hostname or IP. Each pod may target a different\n"
"                   printer. Required.\n"
"    port           Raw ESC/POS port (default 9100).\n"
"    font           a (48 col), b (64 col) or auto (default b).\n"
"    codepage       cp1252, cp437 or cp858 (default cp1252).\n"
"    width          Override the column width; 0 derives it from the font.\n"
"    cut            Cut the paper after each job (default true).\n"
"    feed           Blank lines fed before the cut (default 4).\n"
"    poll_interval  Status poll interval in ms (default 30000, 0 disables).\n"
"\n"
"EVENTS (source)\n"
"  on_reachable        The printer accepted a TCP connection.\n"
"  on_unreachable      The printer could not be reached.\n"
"  on_online           Printer reports itself online.\n"
"  on_offline          Printer reports itself offline (cover open, error).\n"
"  on_paper_ok         Paper sensor reports a healthy roll.\n"
"  on_paper_near_end   Roll is running low.\n"
"  on_paper_out        Out of paper.\n"
"\n"
"  Events are edge-triggered: they fire on a change, not on every poll. The\n"
"  current state is also emitted once at startup with initial=\"true\" so that\n"
"  no priming logic is needed in the DSL. Filter it out per binding with\n"
"  `where event->initial != \"true\"`.\n"
"\n"
"  Payload fields: host, port, reachable, online, paper, initial.\n"
"\n"
"HANDLERS\n"
"  print_text(text, ...)      Print text. Optional keyword arguments:\n"
"                             title, timestamp, font, align, bold, double,\n"
"                             width, feed, cut, reflow, wrap, codepage, tabs,\n"
"                             qr, barcode.\n"
"  print_qr(data, size)       Print a QR code on its own receipt.\n"
"  print_barcode(data, type)  Print a barcode with human-readable text.\n"
"  print_raw(data)            Send bytes verbatim, no encoding or framing.\n"
"  cut()                      Feed and cut without printing anything.\n"
"  get_status()               Query printer and paper status.\n"
"\n"
"  All actions return: sent, bytes, host, port. get_status() additionally\n"
"  returns reachable, online and paper.\n"
"\n"
"  Text is transliterated to the printer's code page, wrapped to the column\n"
"  width of the selected font, and reflowed. Reflow rejoins lines the source\n"
"  hard-wrapped for a screen back into paragraphs before wrapping them once to\n"
"  the printer's real width; it is skipped automatically for anything that\n"
"  looks like source code. Force it with reflow: \"on\" or \"off\".\n"
"\n"
"EXAMPLES\n"
"  pod kitchen = receipt->new(\"receipt.example.com\");\n"
"  pod office  = receipt->new(\"10.0.1.42\", 9100);\n"
"  pod t       = timer->new(60000);\n"
"\n"
"  t->on_tick => kitchen->print_text(\"hello from podomation\");\n"
"\n"
"  # An argument list is either all positional or all keyword -- never both.\n"
"  # Once any option is named, name the body too.\n"
"  t->on_tick => office->print_text(text: \"$(git log --oneline -20)\",\n"
"                                   title: \"Recent commits\",\n"
"                                   timestamp: true);\n"
"\n"
"  t->on_tick => kitchen->print_qr(\"https://example.com\");\n"
"\n"
"  # Alert when the roll runs out, ignoring the startup state emit.\n"
"  kitchen->on_paper_out where event->initial != \"true\"\n"
"      => ntfy->publish(\"alerts\", \"kitchen printer is out of paper\");\n"
"\n"
"  res s := t->on_tick => office->get_status();\n"
"  if s->paper == \"near_end\" {\n"
"      t->on_tick => log->write_warning(\"office roll is low\");\n"
"  }\n"
"\n"
"NOTES\n"
"  - Each pod is an independent printer. Bind through the pod name, not the\n"
"    module name, when more than one receipt pod exists.\n"
"  - print_text takes many optional settings, and a DSL argument list is\n"
"    either all positional or all keyword. Passing any option therefore means\n"
"    naming every argument, including text:.\n"
"  - Column widths assume the full 576 dot print area: font A is 48 columns\n"
"    and font B is 64. Models that default to a 512 dot area give 42/56 --\n"
"    set width explicitly if your output is wrapping short.\n"
"  - print_raw bypasses the whole pipeline. Nothing is escaped or sanitised,\n"
"    so a malformed sequence can leave the printer in a strange state.\n"
"  - Status polling is skipped entirely when poll_interval is 0, which is the\n"
"    right setting for a printer that is usually powered off.\n";
}

/* --- constructor --- */

static const PodConstructorParamInfo receipt_constructor_params[] = {
    {
        "host",
        "string",
        "Printer hostname or IP address for this pod. Each pod may target a "
        "different printer.",
        TRUE
    },
    {
        "port",
        "integer",
        "Raw ESC/POS TCP port. Defaults to 9100.",
        FALSE
    },
    {
        "font",
        "string",
        "Default font: a (48 columns), b (64 columns) or auto. Defaults to b.",
        FALSE
    },
    {
        "codepage",
        "string",
        "Default code page: cp1252, cp437 or cp858. Defaults to cp1252.",
        FALSE
    },
    {
        "width",
        "integer",
        "Override the column width. 0 derives it from the font.",
        FALSE
    },
    {
        "cut",
        "boolean",
        "Cut the paper after each job. Defaults to true.",
        FALSE
    },
    {
        "feed",
        "integer",
        "Blank lines fed before the cut. Defaults to 4.",
        FALSE
    },
    {
        "poll_interval",
        "integer",
        "Status poll interval in milliseconds. Defaults to 30000; 0 disables "
        "status polling and the events that depend on it.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_receipt_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(receipt_constructor_params);
    return receipt_constructor_params;
}

/*
 * Unset optional constructor arguments arrive as empty strings (the engine
 * pads the positional list when mapping keyword arguments), so treat "" as
 * absent rather than as a deliberate override.
 */
static const gchar *
receipt_ctor_arg(GPtrArray *args, guint index)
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
 * pod_receipt_module_create_instance:
 *
 * Builds the per-pod instance behind `pod name = receipt->new(...)`.
 *
 * Without this the base class default would return a bare instance and
 * silently discard the constructor arguments, so every pod would share one
 * printer no matter how many receipt pods were declared.
 */
static PodModule *
pod_receipt_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    PodReceiptModule *instance;
    const gchar      *value;

    (void)constructor_name;

    instance = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);

    /* Module-level defaults first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    value = receipt_ctor_arg(constructor_args, 0);
    if (value != NULL)
    {
        g_free(instance->host);
        instance->host = g_strdup(value);
    }

    value = receipt_ctor_arg(constructor_args, 1);
    if (value != NULL)
    {
        gint64 port = g_ascii_strtoll(value, NULL, 10);

        if (port > 0 && port <= 65535)
            instance->port = (guint)port;
        else
            g_warning("receipt: ignoring out-of-range port '%s'", value);
    }

    value = receipt_ctor_arg(constructor_args, 2);
    if (value != NULL)
    {
        if (g_strcmp0(value, "a") == 0 || g_strcmp0(value, "b") == 0 ||
            g_strcmp0(value, "auto") == 0)
        {
            g_free(instance->font);
            instance->font = g_strdup(value);
        }
        else
        {
            g_warning("receipt: ignoring unknown font '%s' (want a, b or auto)", value);
        }
    }

    value = receipt_ctor_arg(constructor_args, 3);
    if (value != NULL)
    {
        if (pod_receipt_codepage_id(value, NULL, NULL))
        {
            g_free(instance->codepage);
            instance->codepage = g_strdup(value);
        }
        else
        {
            g_warning("receipt: ignoring unknown code page '%s'", value);
        }
    }

    value = receipt_ctor_arg(constructor_args, 4);
    if (value != NULL)
        instance->width = (guint)MAX(0, g_ascii_strtoll(value, NULL, 10));

    value = receipt_ctor_arg(constructor_args, 5);
    if (value != NULL)
    {
        instance->cut = (g_ascii_strcasecmp(value, "true") == 0 ||
                         g_ascii_strcasecmp(value, "yes") == 0 ||
                         g_strcmp0(value, "1") == 0);
    }

    value = receipt_ctor_arg(constructor_args, 6);
    if (value != NULL)
        instance->feed = (guint)CLAMP(g_ascii_strtoll(value, NULL, 10), 0, 255);

    value = receipt_ctor_arg(constructor_args, 7);
    if (value != NULL)
        instance->poll_interval_ms = (guint)MAX(0, g_ascii_strtoll(value, NULL, 10));

    return POD_MODULE(instance);
}

/* --- GObject --- */

static void
pod_receipt_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:             g_value_set_string(value, self->host); break;
    case PROP_PORT:             g_value_set_uint(value, self->port); break;
    case PROP_TIMEOUT_MS:       g_value_set_uint(value, self->timeout_ms); break;
    case PROP_CODEPAGE:         g_value_set_string(value, self->codepage); break;
    case PROP_FONT:             g_value_set_string(value, self->font); break;
    case PROP_ALIGN:            g_value_set_string(value, self->align); break;
    case PROP_WIDTH:            g_value_set_uint(value, self->width); break;
    case PROP_TABS:             g_value_set_uint(value, self->tabs); break;
    case PROP_FEED:             g_value_set_uint(value, self->feed); break;
    case PROP_QR_SIZE:          g_value_set_uint(value, self->qr_size); break;
    case PROP_BARCODE_TYPE:     g_value_set_string(value, self->barcode_type); break;
    case PROP_BOLD:             g_value_set_boolean(value, self->bold); break;
    case PROP_DOUBLE_HEIGHT:    g_value_set_boolean(value, self->double_height); break;
    case PROP_CUT:              g_value_set_boolean(value, self->cut); break;
    case PROP_WRAP:             g_value_set_boolean(value, self->wrap); break;
    case PROP_REFLOW:           g_value_set_string(value, self->reflow); break;
    case PROP_POLL_INTERVAL_MS: g_value_set_uint(value, self->poll_interval_ms); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_receipt_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_free(self->host);
        self->host = g_value_dup_string(value);
        break;
    case PROP_PORT:             self->port = g_value_get_uint(value); break;
    case PROP_TIMEOUT_MS:       self->timeout_ms = g_value_get_uint(value); break;
    case PROP_CODEPAGE:
        g_free(self->codepage);
        self->codepage = g_value_dup_string(value);
        break;
    case PROP_FONT:
        g_free(self->font);
        self->font = g_value_dup_string(value);
        break;
    case PROP_ALIGN:
        g_free(self->align);
        self->align = g_value_dup_string(value);
        break;
    case PROP_WIDTH:            self->width = g_value_get_uint(value); break;
    case PROP_TABS:             self->tabs = g_value_get_uint(value); break;
    case PROP_FEED:             self->feed = g_value_get_uint(value); break;
    case PROP_QR_SIZE:          self->qr_size = g_value_get_uint(value); break;
    case PROP_BARCODE_TYPE:
        g_free(self->barcode_type);
        self->barcode_type = g_value_dup_string(value);
        break;
    case PROP_BOLD:             self->bold = g_value_get_boolean(value); break;
    case PROP_DOUBLE_HEIGHT:    self->double_height = g_value_get_boolean(value); break;
    case PROP_CUT:              self->cut = g_value_get_boolean(value); break;
    case PROP_WRAP:             self->wrap = g_value_get_boolean(value); break;
    case PROP_REFLOW:
        g_free(self->reflow);
        self->reflow = g_value_dup_string(value);
        break;
    case PROP_POLL_INTERVAL_MS: self->poll_interval_ms = g_value_get_uint(value); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_receipt_module_dispose(GObject *object)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(object);

    pod_event_source_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_receipt_module_parent_class)->dispose(object);
}

static void
pod_receipt_module_finalize(GObject *object)
{
    PodReceiptModule *self = POD_RECEIPT_MODULE(object);

    g_clear_pointer(&self->host, g_free);
    g_clear_pointer(&self->codepage, g_free);
    g_clear_pointer(&self->font, g_free);
    g_clear_pointer(&self->align, g_free);
    g_clear_pointer(&self->barcode_type, g_free);
    g_clear_pointer(&self->reflow, g_free);
    g_clear_pointer(&self->context, g_main_context_unref);

    G_OBJECT_CLASS(pod_receipt_module_parent_class)->finalize(object);
}

static void
pod_receipt_module_class_init(PodReceiptModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_receipt_module_get_property;
    object_class->set_property = pod_receipt_module_set_property;
    object_class->dispose      = pod_receipt_module_dispose;
    object_class->finalize     = pod_receipt_module_finalize;

    module_class->get_name               = pod_receipt_module_get_name;
    module_class->get_description        = pod_receipt_module_get_description;
    module_class->activate               = pod_receipt_module_activate;
    module_class->deactivate             = pod_receipt_module_deactivate;
    module_class->get_config_example     = pod_receipt_module_get_config_example;
    module_class->get_help               = pod_receipt_module_get_help;
    module_class->create_instance        = pod_receipt_module_create_instance;
    module_class->get_constructor_params = pod_receipt_module_get_constructor_params;

    /*
     * These are plain readwrite properties rather than construct-only ones so
     * that pod_module_inherit_config() can copy them from the registered
     * template onto each pod's instance.
     */
    properties[PROP_HOST] =
        g_param_spec_string("host", "Host", "Printer hostname or IP",
                            NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_PORT] =
        g_param_spec_uint("port", "Port", "Raw ESC/POS TCP port",
                          1, 65535, DEFAULT_PORT,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_TIMEOUT_MS] =
        g_param_spec_uint("timeout-ms", "Timeout", "Connect and I/O timeout in ms",
                          100, 3600000, DEFAULT_TIMEOUT_MS,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_CODEPAGE] =
        g_param_spec_string("codepage", "Code page", "cp1252, cp437 or cp858",
                            "cp1252", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_FONT] =
        g_param_spec_string("font", "Font", "a, b or auto",
                            "b", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_ALIGN] =
        g_param_spec_string("align", "Align", "left, center or right",
                            "left", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_WIDTH] =
        g_param_spec_uint("width", "Width", "Column width; 0 derives it from the font",
                          0, 255, 0,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_TABS] =
        g_param_spec_uint("tabs", "Tabs", "Tab expansion width",
                          1, 16, DEFAULT_TABS,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_FEED] =
        g_param_spec_uint("feed", "Feed", "Blank lines fed before the cut",
                          0, 255, DEFAULT_FEED,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_QR_SIZE] =
        g_param_spec_uint("qr-size", "QR size", "QR module size",
                          1, 16, DEFAULT_QR_SIZE,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_BARCODE_TYPE] =
        g_param_spec_string("barcode-type", "Barcode type", "Default barcode symbology",
                            "code128", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_BOLD] =
        g_param_spec_boolean("bold", "Bold", "Print the body bold",
                             FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_DOUBLE_HEIGHT] =
        g_param_spec_boolean("double-height", "Double height", "Double height body",
                             FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_CUT] =
        g_param_spec_boolean("cut", "Cut", "Cut the paper after each job",
                             TRUE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_WRAP] =
        g_param_spec_boolean("wrap", "Wrap", "Wrap lines to the column width",
                             TRUE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_REFLOW] =
        g_param_spec_string("reflow", "Reflow", "auto, on or off",
                            "auto", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    properties[PROP_POLL_INTERVAL_MS] =
        g_param_spec_uint("poll-interval-ms", "Poll interval",
                          "Status poll interval in ms; 0 disables polling",
                          0, 86400000, DEFAULT_POLL_MS,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPS, properties);
}

static void
pod_receipt_module_init(PodReceiptModule *self)
{
    self->host             = NULL;
    self->port             = DEFAULT_PORT;
    self->timeout_ms       = DEFAULT_TIMEOUT_MS;
    self->codepage         = g_strdup("cp1252");
    self->font             = g_strdup("b");
    self->align            = g_strdup("left");
    self->barcode_type     = g_strdup("code128");
    self->reflow           = g_strdup("auto");
    self->width            = 0;
    self->tabs             = DEFAULT_TABS;
    self->feed             = DEFAULT_FEED;
    self->qr_size          = DEFAULT_QR_SIZE;
    self->bold             = FALSE;
    self->double_height    = FALSE;
    self->cut              = TRUE;
    self->wrap             = TRUE;
    self->poll_interval_ms = DEFAULT_POLL_MS;

    self->monitoring     = FALSE;
    self->context        = NULL;
    self->poll_source    = NULL;
    self->initial_source = NULL;
    self->have_state     = FALSE;
    self->reachable      = FALSE;
    self->online         = FALSE;
    self->paper          = POD_RECEIPT_PAPER_UNKNOWN;
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_RECEIPT_MODULE;
}
