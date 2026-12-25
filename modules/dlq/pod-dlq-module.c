/*
 * pod-dlq-module.c - Dead letter queue event source and handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Stores failed events to a JSONL file and provides replay, list,
 * and clear operations.  Emits "on_failed_event" when a new item
 * is added to the dead letter queue.
 */

#include <podomation.h>

#include <json-glib/json-glib.h>
#include <string.h>
#include <stdio.h>

#include "pod-dlq-module.h"

/* ------------------------------------------------------------------ */
/* PodDlqModule instance                                              */
/* ------------------------------------------------------------------ */

struct _PodDlqModule
{
    PodModule parent_instance;

    gchar    *store_path;       /* JSONL file path for failed events */
    /*
     * There is no periodic scan. The DLQ source emits reactively, from
     * store, so nothing ever attached a poll timer -- and the field that
     * used to be here was removed twice, from stop() and from dispose(),
     * against a value that could only ever be 0. Two g_source_remove()
     * calls describing a feature that does not exist.
     */
};

/* Forward declarations for interface inits */
static void pod_dlq_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_dlq_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodDlqModule, pod_dlq_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_dlq_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_dlq_module_event_handler_init))

/* Supported source events */
static const gchar *source_events[] = {
    "on_failed_event", NULL
};

/* Supported handler events */
static const gchar *handler_events[] = {
    "store", "replay", "list", "clear", NULL
};

/* Default store path */
#define POD_DLQ_DEFAULT_PATH "/var/lib/podomation/dlq.jsonl"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * get_iso_timestamp:
 *
 * Returns a newly allocated ISO 8601 timestamp string.
 * Caller must free with g_free().
 */
static gchar *
get_iso_timestamp(void)
{
    GDateTime *now;
    gchar     *stamp;

    now = g_date_time_new_now_utc();
    stamp = g_date_time_format(now, "%Y-%m-%dT%H:%M:%SZ");
    g_date_time_unref(now);

    return stamp;
}

/*
 * build_jsonl_line:
 *
 * Builds a single JSONL line for the DLQ store.
 * Returns a newly allocated string (with trailing newline).
 * Caller must free with g_free().
 */
static gchar *
build_jsonl_line(const gchar *event_name,
                 const gchar *handler_name,
                 const gchar *error_msg,
                 const gchar *params_str,
                 gint         attempt_count)
{
    JsonGenerator *gen;
    JsonNode      *root;
    JsonObject    *obj;
    gchar         *timestamp;
    gchar         *json_str;
    gchar         *line;

    timestamp = get_iso_timestamp();

    obj = json_object_new();
    json_object_set_string_member(obj, "timestamp", timestamp);
    json_object_set_string_member(obj, "event_name",
                                  event_name != NULL ? event_name : "");
    json_object_set_string_member(obj, "handler_name",
                                  handler_name != NULL ? handler_name : "");
    json_object_set_string_member(obj, "error",
                                  error_msg != NULL ? error_msg : "");
    json_object_set_string_member(obj, "params",
                                  params_str != NULL ? params_str : "");
    json_object_set_int_member(obj, "attempt_count", attempt_count);

    root = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(root, obj);

    gen = json_generator_new();
    json_generator_set_root(gen, root);
    json_str = json_generator_to_data(gen, NULL);

    line = g_strdup_printf("%s\n", json_str);

    g_free(json_str);
    g_object_unref(gen);
    json_node_unref(root);
    json_object_unref(obj);
    g_free(timestamp);

    return line;
}

/*
 * emit_failed_event:
 *
 * Emits the "on_failed_event" source event with the given DLQ entry
 * fields packed into a GVariant dict.
 */
static void
emit_failed_event(PodDlqModule *self,
                  const gchar  *event_name,
                  const gchar  *handler_name,
                  const gchar  *error_msg,
                  const gchar  *timestamp,
                  const gchar  *params_str,
                  const gchar  *attempt_count_str)
{
    GVariantBuilder builder;
    GVariant       *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "event_name",
                          pod_variant_new_string_lossy(event_name != NULL ? event_name : ""));
    g_variant_builder_add(&builder, "{sv}", "handler_name",
                          pod_variant_new_string_lossy(handler_name != NULL ? handler_name : ""));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(error_msg != NULL ? error_msg : ""));
    g_variant_builder_add(&builder, "{sv}", "timestamp",
                          pod_variant_new_string_lossy(timestamp != NULL ? timestamp : ""));
    g_variant_builder_add(&builder, "{sv}", "params",
                          pod_variant_new_string_lossy(params_str != NULL ? params_str : ""));
    g_variant_builder_add(&builder, "{sv}", "attempt_count",
                          pod_variant_new_string_lossy(attempt_count_str != NULL ? attempt_count_str : "0"));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_failed_event", event_data);

    g_variant_unref(event_data);
}

/*
 * append_to_file:
 *
 * Appends the given text to the file at @path.
 * Creates the file if it does not exist.
 * Returns TRUE on success.
 */
static gboolean
append_to_file(const gchar *path,
               const gchar *text)
{
    FILE *fp;

    fp = fopen(path, "a");
    if (fp == NULL)
    {
        g_warning("DlqModule: failed to open '%s' for appending: %s",
                  path, g_strerror(errno));
        return FALSE;
    }

    if (fputs(text, fp) == EOF)
    {
        g_warning("DlqModule: failed to write to '%s': %s",
                  path, g_strerror(errno));
        fclose(fp);
        return FALSE;
    }

    fclose(fp);
    return TRUE;
}

/*
 * read_dlq_entries:
 *
 * Reads the DLQ file and returns a GPtrArray of JsonObject pointers.
 * Each JsonObject is owned by its JsonParser (stored in @parsers_out).
 * Caller must free the GPtrArray and unref each parser in @parsers_out.
 */
static GPtrArray *
read_dlq_entries(const gchar *path,
                 GPtrArray  **parsers_out)
{
    GPtrArray *entries;
    GPtrArray *parsers;
    gchar     *contents = NULL;
    gchar    **lines;
    guint      i;

    entries = g_ptr_array_new();
    parsers = g_ptr_array_new_with_free_func(g_object_unref);

    if (!g_file_get_contents(path, &contents, NULL, NULL))
    {
        /* File doesn't exist or can't be read — return empty */
        *parsers_out = parsers;
        return entries;
    }

    lines = g_strsplit(contents, "\n", -1);
    g_free(contents);

    for (i = 0; lines[i] != NULL; i++)
    {
        JsonParser *parser;
        JsonNode   *root;
        JsonObject *obj;

        if (lines[i][0] == '\0')
            continue;

        parser = json_parser_new();
        if (!json_parser_load_from_data(parser, lines[i], -1, NULL))
        {
            g_object_unref(parser);
            continue;
        }

        root = json_parser_get_root(parser);
        if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        {
            g_object_unref(parser);
            continue;
        }

        obj = json_node_get_object(root);
        g_ptr_array_add(entries, obj);
        g_ptr_array_add(parsers, parser);
    }

    g_strfreev(lines);
    *parsers_out = parsers;
    return entries;
}

/* ------------------------------------------------------------------ */
/* Handler: store                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_store(PodDlqModule  *self,
             GVariant      *params,
             GVariant     **result)
{
    const gchar *event_name   = NULL;
    const gchar *handler_name = NULL;
    const gchar *error_msg    = NULL;
    const gchar *params_str   = NULL;
    gchar       *line;
    gboolean     ok;

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n = g_variant_n_children(params);

        if (n >= 1)
        {
            GVariant *v = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                event_name = g_variant_get_string(v, NULL);
            g_variant_unref(v);
        }
        if (n >= 2)
        {
            GVariant *v = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                handler_name = g_variant_get_string(v, NULL);
            g_variant_unref(v);
        }
        if (n >= 3)
        {
            GVariant *v = g_variant_get_child_value(params, 2);
            if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                error_msg = g_variant_get_string(v, NULL);
            g_variant_unref(v);
        }
        if (n >= 4)
        {
            GVariant *v = g_variant_get_child_value(params, 3);
            if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                params_str = g_variant_get_string(v, NULL);
            g_variant_unref(v);
        }
    }

    line = build_jsonl_line(event_name, handler_name, error_msg, params_str, 1);
    ok = append_to_file(self->store_path, line);
    g_free(line);

    if (ok)
    {
        gchar *ts = get_iso_timestamp();
        emit_failed_event(self, event_name, handler_name, error_msg, ts, params_str, "1");
        g_free(ts);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "stored",
                              g_variant_new_boolean(ok));
        g_variant_builder_add(&rb, "{sv}", "path",
                              pod_variant_new_string_lossy(self->store_path));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: replay                                                    */
/* ------------------------------------------------------------------ */

static gboolean
handle_replay(PodDlqModule  *self,
              GVariant     **result)
{
    GPtrArray *entries;
    GPtrArray *parsers = NULL;
    guint      i;

    entries = read_dlq_entries(self->store_path, &parsers);

    for (i = 0; i < entries->len; i++)
    {
        JsonObject  *obj = g_ptr_array_index(entries, i);
        const gchar *ev  = "";
        const gchar *hnd = "";
        const gchar *err = "";
        const gchar *ts  = "";
        const gchar *par = "";
        gchar       *ac_str;
        gint64       ac;

        if (json_object_has_member(obj, "event_name"))
            ev = json_object_get_string_member(obj, "event_name");
        if (json_object_has_member(obj, "handler_name"))
            hnd = json_object_get_string_member(obj, "handler_name");
        if (json_object_has_member(obj, "error"))
            err = json_object_get_string_member(obj, "error");
        if (json_object_has_member(obj, "timestamp"))
            ts = json_object_get_string_member(obj, "timestamp");
        if (json_object_has_member(obj, "params"))
            par = json_object_get_string_member(obj, "params");

        ac = 0;
        if (json_object_has_member(obj, "attempt_count"))
            ac = json_object_get_int_member(obj, "attempt_count");

        ac_str = g_strdup_printf("%" G_GINT64_FORMAT, ac);
        emit_failed_event(self, ev, hnd, err, ts, par, ac_str);
        g_free(ac_str);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "replayed",
                              g_variant_new_int32((gint32)entries->len));
        g_variant_builder_add(&rb, "{sv}", "path",
                              pod_variant_new_string_lossy(self->store_path));
        *result = g_variant_builder_end(&rb);
    }

    g_ptr_array_unref(entries);
    g_ptr_array_unref(parsers);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: list                                                      */
/* ------------------------------------------------------------------ */

static gboolean
handle_list(PodDlqModule  *self,
            GVariant     **result)
{
    GPtrArray *entries;
    GPtrArray *parsers = NULL;

    entries = read_dlq_entries(self->store_path, &parsers);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32((gint32)entries->len));
        g_variant_builder_add(&rb, "{sv}", "path",
                              pod_variant_new_string_lossy(self->store_path));
        *result = g_variant_builder_end(&rb);
    }

    g_ptr_array_unref(entries);
    g_ptr_array_unref(parsers);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: clear                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_clear(PodDlqModule  *self,
             GVariant     **result)
{
    gboolean ok;

    ok = g_file_set_contents(self->store_path, "", 0, NULL);

    if (!ok)
        g_warning("DlqModule: failed to truncate '%s'", self->store_path);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "cleared",
                              g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_dlq_module_start(PodEventSource  *source,
                     GMainContext    *context,
                     GError         **error)
{
    (void)source;
    (void)context;
    (void)error;

    /*
     * The DLQ source emits events reactively (when store is called),
     * so there is no periodic polling needed at startup.
     */

    return TRUE;
}

static void
pod_dlq_module_stop(PodEventSource *source)
{
    (void)source;
}

static PodEventKind
pod_dlq_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_dlq_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_dlq_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_dlq_module_start;
    iface->stop                 = pod_dlq_module_stop;
    iface->get_event_kind       = pod_dlq_module_get_event_kind;
    iface->get_supported_events = pod_dlq_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_dlq_module_handle_event(PodEventHandler  *handler,
                            const gchar      *event_name,
                            GVariant         *event_data,
                            GVariant         *params,
                            GVariant        **result)
{
    PodDlqModule *self = POD_DLQ_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "store") == 0)
    {
        return handle_store(self, params, result);
    }
    else if (g_strcmp0(event_name, "replay") == 0)
    {
        return handle_replay(self, result);
    }
    else if (g_strcmp0(event_name, "list") == 0)
    {
        return handle_list(self, result);
    }
    else if (g_strcmp0(event_name, "clear") == 0)
    {
        return handle_clear(self, result);
    }

    g_warning("DlqModule: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;

    return FALSE;
}

static const gchar *const *
pod_dlq_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_dlq_module_get_handler_params(PodEventHandler *self,
                                  const gchar     *handler_name,
                                  guint           *n_params)
{
    static const PodHandlerParamInfo store_params[] = {
        { "event_name",  "string", "Name of the failed event",        TRUE  },
        { "handler_name","string", "Name of the handler that failed", TRUE  },
        { "error_msg",   "string", "Error message",                   TRUE  },
        { "params_str",  "string", "Stringified original parameters", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "store") == 0)
    {
        *n_params = G_N_ELEMENTS(store_params);
        return store_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_dlq_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_dlq_module_handle_event;
    iface->get_supported_handlers = pod_dlq_module_get_supported_handlers;
    iface->get_handler_params     = pod_dlq_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_dlq_module_get_name(PodModule *module)
{
    (void)module;
    return "dlq";
}

static const gchar *
pod_dlq_module_get_description(PodModule *module)
{
    (void)module;
    return "Dead letter queue event source and handler";
}

static const gchar *
pod_dlq_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  dlq:\n"
        "    enabled: true\n"
        "    store_path: \"\"\n";
}

static const gchar *
pod_dlq_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  dlq:\n"
        "    enabled: true\n"
        "    store_path: \"/var/lib/podomation/dlq.jsonl\"   # Path to DLQ file\n"
        "\n"
        "EVENTS (source)\n"
        "  on_failed_event   An event handler failed and was dead-lettered\n"
        "    Data: event_name (string), handler_name (string), error (string),\n"
        "          timestamp (string), params (string), attempt_count (int)\n"
        "\n"
        "HANDLERS\n"
        "  store             Store a failed event in the dead letter queue\n"
        "    Params: event_name (string, required), handler_name (string, required),\n"
        "            error_msg (string, required), params_str (string, optional)\n"
        "\n"
        "  replay            Replay all stored dead-lettered events\n"
        "    Params: none\n"
        "\n"
        "  list              List all entries in the dead letter queue\n"
        "    Params: none\n"
        "\n"
        "  clear             Clear all entries from the dead letter queue\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # Store a failed event in the dead letter queue\n"
        "  pod errors = dlq->new();\n"
        "  errors->on_failed_event\n"
        "    => log->write_error(\"DLQ: {event_name} failed: {error}\");\n"
        "\n"
        "  # Replay dead-lettered events on demand via HTTP\n"
        "  pod replay_ep = http_event->new(8080);\n"
        "  replay_ep->on_post(\"/dlq/replay\") => dlq->replay();\n"
        "\n"
        "  # Notify when events are dead-lettered\n"
        "  errors->on_failed_event\n"
        "    => gotify->send_message(\"{error}\", \"title: DLQ Alert\", \"priority: 9\");\n"
        "\n"
        "NOTES\n"
        "  - Events are stored as newline-delimited JSON (JSONL) for easy\n"
        "    inspection and processing.\n"
        "  - Replay re-emits stored events through the normal event pipeline.\n"
        "  - The DLQ file is append-only; use clear to truncate it.\n";
}

static gboolean
pod_dlq_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_dlq_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_dlq_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodDlqModule *self;
    PodConfig    *cfg;

    self = POD_DLQ_MODULE(module);

    if (config != NULL && POD_IS_CONFIG(config))
    {
        cfg = POD_CONFIG(config);

        if (cfg->modules.dlq.store_path != NULL)
        {
            g_free(self->store_path);
            self->store_path = g_strdup(cfg->modules.dlq.store_path);
            return;
        }
    }

    if (self->store_path == NULL)
        self->store_path = g_strdup(POD_DLQ_DEFAULT_PATH);
}

static PodModule *
pod_dlq_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;
    (void)constructor_args;

    instance = pod_module_new_instance(self);

    return instance;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_dlq_module_finalize(GObject *object)
{
    PodDlqModule *self = POD_DLQ_MODULE(object);

    g_free(self->store_path);

    G_OBJECT_CLASS(pod_dlq_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_dlq_module_class_init(PodDlqModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_dlq_module_finalize;

    module_class->get_name        = pod_dlq_module_get_name;
    module_class->get_description    = pod_dlq_module_get_description;
    module_class->get_config_example = pod_dlq_module_get_config_example;
    module_class->get_help           = pod_dlq_module_get_help;
    module_class->activate           = pod_dlq_module_activate;
    module_class->deactivate      = pod_dlq_module_deactivate;
    module_class->configure       = pod_dlq_module_configure_impl;
    module_class->create_instance = pod_dlq_module_create_instance;
}

static void
pod_dlq_module_init(PodDlqModule *self)
{
    self->store_path     = NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodDlqModule *
pod_dlq_module_new(void)
{
    return g_object_new(POD_TYPE_DLQ_MODULE, NULL);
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
    return POD_TYPE_DLQ_MODULE;
}
