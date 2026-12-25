/*
 * pod-event-store-module.c - Event recording and replay module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Records events to a JSONL file and replays them on demand.
 * As a source it emits "on_replay" for each replayed event.
 * As a handler it supports record, start_recording, stop_recording,
 * replay, count, and clear.
 */

#include <podomation.h>

#include <json-glib/json-glib.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "pod-event-store-module.h"

/* ------------------------------------------------------------------ */
/* Default store path                                                  */
/* ------------------------------------------------------------------ */

#define DEFAULT_STORE_PATH "/var/lib/podomation/events.jsonl"

/* ------------------------------------------------------------------ */
/* PodEventStoreModule instance                                        */
/* ------------------------------------------------------------------ */

struct _PodEventStoreModule
{
    PodModule parent_instance;

    gchar    *store_path;     /* JSONL file path for event recording */
    gboolean  recording;      /* is recording enabled */
};

/* Forward declarations for interface inits */
static void pod_event_store_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_event_store_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodEventStoreModule, pod_event_store_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_event_store_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_event_store_module_event_handler_init))

/* Supported source events */
static const gchar *source_events[] = {
    "on_replay", NULL
};

/* Supported handler events */
static const gchar *handler_events[] = {
    "record", "start_recording", "stop_recording", "replay", "count", "clear", NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/*
 * get_iso_timestamp:
 *
 * Returns a newly-allocated ISO 8601 timestamp string with
 * microsecond precision in UTC.
 */
static gchar *
get_iso_timestamp(void)
{
    GDateTime *now;
    gchar     *ts;

    now = g_date_time_new_now_utc();
    ts  = g_date_time_format(now, "%Y-%m-%dT%H:%M:%S");

    if (ts != NULL)
    {
        gchar *full;
        gint   usec;

        usec = g_date_time_get_microsecond(now);
        full = g_strdup_printf("%s.%06dZ", ts, usec);
        g_free(ts);
        ts = full;
    }

    g_date_time_unref(now);
    return ts;
}

/*
 * append_record:
 * @self: the event store module
 * @event_name: name of the event being recorded
 * @source_name: name of the source that produced the event
 * @event_data_json: JSON string of the event payload
 *
 * Appends a single JSONL record to the store file.
 *
 * Returns: %TRUE on success
 */
static gboolean
append_record(PodEventStoreModule *self,
              const gchar         *event_name,
              const gchar         *source_name,
              const gchar         *event_data_json)
{
    FILE        *fp;
    JsonBuilder *builder;
    JsonGenerator *gen;
    JsonNode    *root;
    gchar       *line;
    gchar       *ts;

    if (self->store_path == NULL)
        return FALSE;

    fp = fopen(self->store_path, "a");
    if (fp == NULL)
    {
        g_warning("EventStoreModule: cannot open '%s' for appending: %s",
                  self->store_path, g_strerror(errno));
        return FALSE;
    }

    ts = get_iso_timestamp();

    builder = json_builder_new();
    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "timestamp");
    json_builder_add_string_value(builder, ts != NULL ? ts : "");

    json_builder_set_member_name(builder, "event_name");
    json_builder_add_string_value(builder, event_name != NULL ? event_name : "");

    json_builder_set_member_name(builder, "source_name");
    json_builder_add_string_value(builder, source_name != NULL ? source_name : "");

    json_builder_set_member_name(builder, "event_data");
    json_builder_add_string_value(builder, event_data_json != NULL ? event_data_json : "{}");

    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    gen  = json_generator_new();
    json_generator_set_root(gen, root);
    line = json_generator_to_data(gen, NULL);

    if (line != NULL)
    {
        fprintf(fp, "%s\n", line);
        g_free(line);
    }

    json_node_unref(root);
    g_object_unref(gen);
    g_object_unref(builder);
    g_free(ts);
    fclose(fp);

    return TRUE;
}

/*
 * count_lines:
 * @path: file path to the JSONL store
 *
 * Counts the number of lines (events) in the store file.
 *
 * Returns: the line count, or 0 if the file cannot be opened
 */
static gint
count_lines(const gchar *path)
{
    FILE *fp;
    gint  count = 0;
    gchar *line = NULL;
    size_t len  = 0;

    if (path == NULL)
        return 0;

    fp = fopen(path, "r");
    if (fp == NULL)
        return 0;

    while (getline(&line, &len, fp) != -1)
        count++;

    free(line);
    fclose(fp);

    return count;
}

/*
 * timestamp_in_range:
 * @ts: the timestamp string from a stored record
 * @from_iso: lower bound (empty string means no lower bound)
 * @to_iso: upper bound (empty string means no upper bound)
 *
 * Performs a lexicographic comparison on ISO 8601 timestamps to
 * determine whether @ts falls within [from_iso, to_iso].
 *
 * Returns: %TRUE if the timestamp is within range
 */
static gboolean
timestamp_in_range(const gchar *ts,
                   const gchar *from_iso,
                   const gchar *to_iso)
{
    if (ts == NULL)
        return FALSE;

    if (from_iso != NULL && from_iso[0] != '\0')
    {
        if (g_strcmp0(ts, from_iso) < 0)
            return FALSE;
    }

    if (to_iso != NULL && to_iso[0] != '\0')
    {
        if (g_strcmp0(ts, to_iso) > 0)
            return FALSE;
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: record                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_record(PodEventStoreModule *self,
              GVariant            *params,
              GVariant           **result)
{
    const gchar *event_name      = NULL;
    const gchar *source_name     = NULL;
    const gchar *event_data_json = NULL;
    gboolean     ok;

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n = g_variant_n_children(params);

        if (n >= 1)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                event_name = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
        if (n >= 2)
        {
            GVariant *v1 = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                source_name = g_variant_get_string(v1, NULL);
            g_variant_unref(v1);
        }
        if (n >= 3)
        {
            GVariant *v2 = g_variant_get_child_value(params, 2);
            if (g_variant_is_of_type(v2, G_VARIANT_TYPE_STRING))
                event_data_json = g_variant_get_string(v2, NULL);
            g_variant_unref(v2);
        }
    }

    if (!self->recording)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "recorded",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    ok = append_record(self, event_name, source_name, event_data_json);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "recorded",
                              g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    return ok;
}

/* ------------------------------------------------------------------ */
/* Handler: start_recording / stop_recording                           */
/* ------------------------------------------------------------------ */

static gboolean
handle_start_recording(PodEventStoreModule *self,
                       GVariant           **result)
{
    self->recording = TRUE;

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "recording",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static gboolean
handle_stop_recording(PodEventStoreModule *self,
                      GVariant           **result)
{
    self->recording = FALSE;

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "recording",
                              g_variant_new_boolean(FALSE));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: replay                                                     */
/* ------------------------------------------------------------------ */

static gboolean
handle_replay(PodEventStoreModule *self,
              GVariant            *params,
              GVariant           **result)
{
    const gchar *from_iso = "";
    const gchar *to_iso   = "";
    FILE        *fp;
    gchar       *line     = NULL;
    size_t       len      = 0;
    gint         total    = 0;
    gint         replayed = 0;

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n = g_variant_n_children(params);

        if (n >= 1)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                from_iso = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
        if (n >= 2)
        {
            GVariant *v1 = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                to_iso = g_variant_get_string(v1, NULL);
            g_variant_unref(v1);
        }
    }

    if (self->store_path == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "replayed",
                                  g_variant_new_int32(0));
            g_variant_builder_add(&rb, "{sv}", "total",
                                  g_variant_new_int32(0));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    fp = fopen(self->store_path, "r");
    if (fp == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "replayed",
                                  g_variant_new_int32(0));
            g_variant_builder_add(&rb, "{sv}", "total",
                                  g_variant_new_int32(0));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    while (getline(&line, &len, fp) != -1)
    {
        JsonParser  *parser;
        JsonNode    *root;
        JsonObject  *obj;
        const gchar *ts;
        const gchar *ev_name;
        const gchar *src_name;
        const gchar *ev_data;

        total++;

        parser = json_parser_new();
        if (!json_parser_load_from_data(parser, line, -1, NULL))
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

        ts       = json_object_has_member(obj, "timestamp")
                     ? json_object_get_string_member(obj, "timestamp")
                     : "";
        ev_name  = json_object_has_member(obj, "event_name")
                     ? json_object_get_string_member(obj, "event_name")
                     : "";
        src_name = json_object_has_member(obj, "source_name")
                     ? json_object_get_string_member(obj, "source_name")
                     : "";
        ev_data  = json_object_has_member(obj, "event_data")
                     ? json_object_get_string_member(obj, "event_data")
                     : "{}";

        if (timestamp_in_range(ts, from_iso, to_iso))
        {
            GVariantBuilder builder;
            GVariant       *event_data;

            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "original_event_name",
                                  pod_variant_new_string_lossy(ev_name));
            g_variant_builder_add(&builder, "{sv}", "original_source",
                                  pod_variant_new_string_lossy(src_name));
            g_variant_builder_add(&builder, "{sv}", "timestamp",
                                  pod_variant_new_string_lossy(ts));
            g_variant_builder_add(&builder, "{sv}", "event_data",
                                  pod_variant_new_string_lossy(ev_data));
            event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

            g_signal_emit_by_name(self, "event-fired", "on_replay", event_data);

            g_variant_unref(event_data);
            replayed++;
        }

        g_object_unref(parser);
    }

    free(line);
    fclose(fp);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "replayed",
                              g_variant_new_int32(replayed));
        g_variant_builder_add(&rb, "{sv}", "total",
                              g_variant_new_int32(total));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: count                                                      */
/* ------------------------------------------------------------------ */

static gboolean
handle_count(PodEventStoreModule *self,
             GVariant           **result)
{
    gint n;

    n = count_lines(self->store_path);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(n));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: clear                                                      */
/* ------------------------------------------------------------------ */

static gboolean
handle_clear(PodEventStoreModule *self,
             GVariant           **result)
{
    FILE     *fp;
    gboolean  ok = FALSE;

    if (self->store_path != NULL)
    {
        fp = fopen(self->store_path, "w");
        if (fp != NULL)
        {
            fclose(fp);
            ok = TRUE;
        }
        else
        {
            g_warning("EventStoreModule: cannot truncate '%s': %s",
                      self->store_path, g_strerror(errno));
        }
    }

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
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
pod_event_store_module_start(PodEventSource  *source,
                             GMainContext    *context,
                             GError         **error)
{
    (void)source;
    (void)context;
    (void)error;

    /* No polling needed; on_replay is emitted synchronously by the
     * replay handler.  Nothing to attach to the main context. */
    return TRUE;
}

static void
pod_event_store_module_stop(PodEventSource *source)
{
    (void)source;
}

static PodEventKind
pod_event_store_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_event_store_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_event_store_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_event_store_module_start;
    iface->stop                 = pod_event_store_module_stop;
    iface->get_event_kind       = pod_event_store_module_get_event_kind;
    iface->get_supported_events = pod_event_store_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_event_store_module_handle_event(PodEventHandler  *handler,
                                    const gchar      *event_name,
                                    GVariant         *event_data,
                                    GVariant         *params,
                                    GVariant        **result)
{
    PodEventStoreModule *self = POD_EVENT_STORE_MODULE(handler);

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "record") == 0)
        return handle_record(self, params, result);

    if (g_strcmp0(event_name, "start_recording") == 0)
        return handle_start_recording(self, result);

    if (g_strcmp0(event_name, "stop_recording") == 0)
        return handle_stop_recording(self, result);

    if (g_strcmp0(event_name, "replay") == 0)
        return handle_replay(self, params, result);

    if (g_strcmp0(event_name, "count") == 0)
        return handle_count(self, result);

    if (g_strcmp0(event_name, "clear") == 0)
        return handle_clear(self, result);

    g_warning("EventStoreModule: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;

    return FALSE;
}

static const gchar *const *
pod_event_store_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_event_store_module_get_handler_params(PodEventHandler *self,
                                          const gchar     *handler_name,
                                          guint           *n_params)
{
	static const PodHandlerParamInfo record_params[] = {
		{ "event_name",      "string", "Name of the event to record",         TRUE  },
		{ "source_name",     "string", "Name of the source that fired it",    TRUE  },
		{ "event_data_json", "string", "JSON string of the event payload",    FALSE }
	};
	static const PodHandlerParamInfo replay_params[] = {
		{ "from_iso", "string", "ISO 8601 lower-bound timestamp for replay", FALSE },
		{ "to_iso",   "string", "ISO 8601 upper-bound timestamp for replay", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "record") == 0)
	{
		*n_params = G_N_ELEMENTS(record_params);
		return record_params;
	}
	else if (g_strcmp0(handler_name, "replay") == 0)
	{
		*n_params = G_N_ELEMENTS(replay_params);
		return replay_params;
	}

	/* start_recording, stop_recording, count, clear: no params */
	*n_params = 0;
	return NULL;
}

static void
pod_event_store_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_event_store_module_handle_event;
    iface->get_supported_handlers = pod_event_store_module_get_supported_handlers;
    iface->get_handler_params     = pod_event_store_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                  */
/* ------------------------------------------------------------------ */

static const gchar *
pod_event_store_module_get_name(PodModule *module)
{
    (void)module;
    return "event_store";
}

static const gchar *
pod_event_store_module_get_description(PodModule *module)
{
    (void)module;
    return "Event recording and replay store (JSONL)";
}

static const gchar *
pod_event_store_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  event_store:\n"
        "    enabled: true\n"
        "    store_path: \"/var/lib/podomation/events.jsonl\"\n";
}

static const gchar *
pod_event_store_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  event_store:\n"
        "    enabled: true\n"
        "    store_path: \"/var/lib/podomation/events.jsonl\"   # Event log path\n"
        "    recording: false                                  # Start recording on activate\n"
        "\n"
        "EVENTS (source)\n"
        "  on_replay         Replayed event from the store\n"
        "    Data: original_event_name (string), original_source (string),\n"
        "          timestamp (string), event_data (dict)\n"
        "\n"
        "HANDLERS\n"
        "  record            Record an event to the store\n"
        "    Params: event_name (string, required), source_name (string, required),\n"
        "            event_data_json (string, optional)\n"
        "\n"
        "  start_recording   Start automatic event recording\n"
        "    Params: none\n"
        "\n"
        "  stop_recording    Stop automatic event recording\n"
        "    Params: none\n"
        "\n"
        "  replay            Replay stored events within a time range\n"
        "    Params: from_iso (string, optional), to_iso (string, optional)\n"
        "\n"
        "  count             Count stored events\n"
        "    Params: none\n"
        "\n"
        "  clear             Delete all stored events\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  # Record all Gotify messages for later replay\n"
        "  pod inbox = gotify->new();\n"
        "  pod store = event_store->new();\n"
        "  inbox->on_message => event_store->record(\"on_message\", \"gotify\");\n"
        "\n"
        "  # Replay events via HTTP trigger\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/replay\") => event_store->replay();\n"
        "\n"
        "  # Toggle recording on/off via HTTP\n"
        "  api->on_post(\"/record/start\") => event_store->start_recording();\n"
        "  api->on_post(\"/record/stop\") => event_store->stop_recording();\n"
        "\n"
        "NOTES\n"
        "  - Events are stored as newline-delimited JSON (JSONL).\n"
        "  - Replay re-emits events through the on_replay source event,\n"
        "    not through the original event pipeline.\n"
        "  - Time range parameters use ISO 8601 format.\n";
}

static gboolean
pod_event_store_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_event_store_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface;

    iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_event_store_module_configure_impl(PodModule *module,
                                      gpointer   config)
{
    PodEventStoreModule *self;
    PodConfig           *cfg;

    if (config == NULL)
        return;

    self = POD_EVENT_STORE_MODULE(module);

    if (POD_IS_CONFIG(config))
    {
        cfg = POD_CONFIG(config);

        if (cfg->modules.event_store.store_path != NULL)
        {
            g_free(self->store_path);
            self->store_path = g_strdup(cfg->modules.event_store.store_path);
        }

        self->recording = cfg->modules.event_store.recording;
    }
}

static PodModule *
pod_event_store_module_create_instance(PodModule   *self,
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
/* GObject overrides                                                   */
/* ------------------------------------------------------------------ */

static void
pod_event_store_module_dispose(GObject *object)
{
    (void)object;

    G_OBJECT_CLASS(pod_event_store_module_parent_class)->dispose(object);
}

static void
pod_event_store_module_finalize(GObject *object)
{
    PodEventStoreModule *self = POD_EVENT_STORE_MODULE(object);

    g_free(self->store_path);

    G_OBJECT_CLASS(pod_event_store_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                             */
/* ------------------------------------------------------------------ */

static void
pod_event_store_module_class_init(PodEventStoreModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_event_store_module_dispose;
    object_class->finalize = pod_event_store_module_finalize;

    module_class->get_name        = pod_event_store_module_get_name;
    module_class->get_description    = pod_event_store_module_get_description;
    module_class->get_config_example = pod_event_store_module_get_config_example;
    module_class->get_help           = pod_event_store_module_get_help;
    module_class->activate           = pod_event_store_module_activate;
    module_class->deactivate      = pod_event_store_module_deactivate;
    module_class->configure       = pod_event_store_module_configure_impl;
    module_class->create_instance = pod_event_store_module_create_instance;
}

static void
pod_event_store_module_init(PodEventStoreModule *self)
{
    self->store_path = g_strdup(DEFAULT_STORE_PATH);
    self->recording  = FALSE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

PodEventStoreModule *
pod_event_store_module_new(void)
{
    return g_object_new(POD_TYPE_EVENT_STORE_MODULE, NULL);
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
    return POD_TYPE_EVENT_STORE_MODULE;
}
