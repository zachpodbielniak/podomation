/*
 * pod-journal-module.c - Systemd journal watcher event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <gio/gio.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-journal-module.h"

/**
 * SECTION:pod-journal-module
 * @title: PodJournalModule
 * @short_description: Systemd journal watcher event source
 *
 * #PodJournalModule watches the systemd journal by spawning
 * `journalctl --follow --output=json` and parsing each JSON line.
 * When a matching entry is found, it fires an "on_entry" event
 * with the journal fields as event data.
 */

struct _PodJournalModule
{
    PodModule parent_instance;

    gchar            *match_filter;
    gchar            *match_unit;
    gchar            *match_pattern;

    GSubprocess      *subprocess;
    GDataInputStream *data_stream;
    GRegex           *regex;
    GCancellable     *cancellable;
};

static void pod_journal_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodJournalModule, pod_journal_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_journal_module_event_source_init))

enum
{
    PROP_0,
    PROP_MATCH_FILTER,
    N_PROPERTIES
};

static GParamSpec *journal_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_entry", NULL };

/* --- Forward declarations --- */

static void pod_journal_module_read_line_async(PodJournalModule *self);

/* --- JSON line parser --- */

static void
pod_journal_module_process_line(PodJournalModule *self,
                                const gchar      *line)
{
    JsonParser *parser;
    JsonNode *root;
    JsonObject *obj;
    GVariantBuilder builder;
    GVariant *event_data;
    const gchar *message     = "";
    const gchar *unit        = "";
    const gchar *identifier  = "";
    const gchar *priority    = "";
    const gchar *pid         = "";

    if (line == NULL || line[0] == '\0')
        return;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, line, -1, NULL))
    {
        g_object_unref(parser);
        return;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        return;
    }

    obj = json_node_get_object(root);

    if (json_object_has_member(obj, "MESSAGE"))
        message = json_object_get_string_member(obj, "MESSAGE");
    if (json_object_has_member(obj, "_SYSTEMD_UNIT"))
        unit = json_object_get_string_member(obj, "_SYSTEMD_UNIT");
    if (json_object_has_member(obj, "SYSLOG_IDENTIFIER"))
        identifier = json_object_get_string_member(obj, "SYSLOG_IDENTIFIER");
    if (json_object_has_member(obj, "PRIORITY"))
        priority = json_object_get_string_member(obj, "PRIORITY");
    if (json_object_has_member(obj, "_PID"))
        pid = json_object_get_string_member(obj, "_PID");

    /* Apply regex filter if configured */
    if (self->regex != NULL && message != NULL)
    {
        if (!g_regex_match(self->regex, message, 0, NULL))
        {
            g_object_unref(parser);
            return;
        }
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "message",
        pod_variant_new_string_lossy(message != NULL ? message : ""));
    g_variant_builder_add(&builder, "{sv}", "unit",
        pod_variant_new_string_lossy(unit != NULL ? unit : ""));
    g_variant_builder_add(&builder, "{sv}", "priority",
        pod_variant_new_string_lossy(priority != NULL ? priority : ""));
    g_variant_builder_add(&builder, "{sv}", "identifier",
        pod_variant_new_string_lossy(identifier != NULL ? identifier : ""));
    g_variant_builder_add(&builder, "{sv}", "pid",
        pod_variant_new_string_lossy(pid != NULL ? pid : ""));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_entry", event_data);

    g_variant_unref(event_data);
    g_object_unref(parser);
}

/* --- Async line reader callback --- */

static void
pod_journal_module_line_ready(GObject      *source,
                              GAsyncResult *result,
                              gpointer      user_data)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(user_data);
    GError *error = NULL;
    gchar *line;
    gsize length;

    line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source),
                                                result, &length, &error);
    if (error != NULL)
    {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_warning("JournalModule: read error: %s", error->message);
        g_error_free(error);
        return;
    }

    if (line == NULL)
    {
        /* EOF — subprocess exited */
        return;
    }

    pod_journal_module_process_line(self, line);
    g_free(line);

    /* Read next line */
    pod_journal_module_read_line_async(self);
}

static void
pod_journal_module_read_line_async(PodJournalModule *self)
{
    if (self->data_stream == NULL)
        return;

    g_data_input_stream_read_line_async(self->data_stream,
                                        G_PRIORITY_DEFAULT,
                                        self->cancellable,
                                        pod_journal_module_line_ready,
                                        self);
}

/* --- PodEventSource interface --- */

static gboolean
pod_journal_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(source);
    GError *local_error = NULL;
    GInputStream *stdout_stream;
    GPtrArray *argv;

    (void)context;

    if (self->subprocess != NULL)
        return TRUE;

    /* Build command line */
    argv = g_ptr_array_new();
    g_ptr_array_add(argv, (gchar *)"journalctl");
    g_ptr_array_add(argv, (gchar *)"--follow");
    g_ptr_array_add(argv, (gchar *)"--output=json");
    g_ptr_array_add(argv, (gchar *)"--no-pager");

    if (self->match_unit != NULL && self->match_unit[0] != '\0')
    {
        g_ptr_array_add(argv, (gchar *)"--unit");
        g_ptr_array_add(argv, self->match_unit);
    }

    g_ptr_array_add(argv, NULL);

    self->subprocess = g_subprocess_newv(
        (const gchar *const *)argv->pdata,
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
        &local_error);

    g_ptr_array_free(argv, TRUE);

    if (self->subprocess == NULL)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    /* Compile match pattern regex if configured */
    if (self->match_pattern != NULL && self->match_pattern[0] != '\0')
    {
        self->regex = g_regex_new(self->match_pattern, 0, 0, &local_error);
        if (self->regex == NULL)
        {
            g_warning("JournalModule: invalid match_pattern regex: %s",
                      local_error->message);
            g_error_free(local_error);
            /* Continue without filter rather than failing */
        }
    }

    /* Set up async line reader on stdout */
    stdout_stream = g_subprocess_get_stdout_pipe(self->subprocess);
    self->cancellable = g_cancellable_new();
    self->data_stream = g_data_input_stream_new(stdout_stream);

    pod_journal_module_read_line_async(self);

    return TRUE;
}

static void
pod_journal_module_stop(PodEventSource *source)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(source);

    if (self->cancellable != NULL)
    {
        g_cancellable_cancel(self->cancellable);
        g_clear_object(&self->cancellable);
    }

    g_clear_object(&self->data_stream);

    if (self->subprocess != NULL)
    {
        g_subprocess_force_exit(self->subprocess);
        g_clear_object(&self->subprocess);
    }

    g_clear_pointer(&self->regex, g_regex_unref);
}

static PodEventKind
pod_journal_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_JOURNAL;
}

static const gchar *const *
pod_journal_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_journal_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_journal_module_start;
    iface->stop                 = pod_journal_module_stop;
    iface->get_event_kind       = pod_journal_module_get_event_kind;
    iface->get_supported_events = pod_journal_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_journal_module_get_name(PodModule *module)
{
    (void)module;
    return "journal";
}

static const gchar *
pod_journal_module_get_description(PodModule *module)
{
    (void)module;
    return "Systemd journal watcher event source";
}

static const gchar *
pod_journal_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  journal:\n"
        "    enabled: true\n"
        "    match_unit: \"\"\n"
        "    match_pattern: \"\"\n"
        "    poll_interval_ms: 500\n";
}

static const gchar *
pod_journal_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  journal:\n"
        "    enabled: true\n"
        "    match_unit: \"\"        # Filter by systemd unit (e.g. \"sshd.service\")\n"
        "    match_pattern: \"\"     # Regex filter applied to MESSAGE field\n"
        "    poll_interval_ms: 500  # (reserved for future use)\n"
        "\n"
        "  DSL:\n"
        "    journal->config(match_filter: \"sshd.service\");\n"
        "    journal->config_from_file(\"/etc/podomation/journal.yaml\");\n"
        "\n"
        "  Spawns 'journalctl --follow --output=json' and reads lines async.\n"
        "  Requires journalctl available in PATH.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([match])   Watch the systemd journal for log entries\n"
        "    match (string, optional): Systemd unit name filter (e.g. \"sshd\" matches \"sshd.service\")\n"
        "\n"
        "EVENTS (source)\n"
        "  on_entry           New journal entry matching filters\n"
        "    Data: message (string), unit (string), priority (string),\n"
        "          identifier (string), pid (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Watch sshd for authentication events\n"
        "  pod ssh_log = journal_event->new(\"sshd\");\n"
        "  ssh_log->on_entry => log->write_info(\"sshd: {message}\");\n"
        "\n"
        "  # Watch nginx and forward errors to a webhook\n"
        "  pod nginx_log = journal_event->new(\"nginx\");\n"
        "  nginx_log->on_entry => log->write_warn(\"nginx: {message}\");\n"
        "  nginx_log->on_entry => webhook->post(\"https://hooks.example.com/nginx-errors\");\n"
        "\n"
        "NOTES\n"
        "  - Constructor arg sets match-filter (passed to journalctl --unit).\n"
        "  - match_pattern (config) is a GRegex applied to the MESSAGE field;\n"
        "    entries that don't match are silently dropped.\n"
        "  - Both match_unit and match_pattern can be used together for\n"
        "    precise filtering.\n"
        "  - The subprocess is force-killed on stop/deactivate.\n";
}

static gboolean
pod_journal_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_journal_module_deactivate(PodModule *module)
{
    pod_journal_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_journal_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodConfig        *cfg;
    PodJournalConfig *jc;
    PodJournalModule *self;

    if (config == NULL)
        return;

    cfg  = POD_CONFIG(config);
    jc   = &cfg->modules.journal;
    self = POD_JOURNAL_MODULE(module);

    g_free(self->match_unit);
    self->match_unit = g_strdup(jc->match_unit);

    g_free(self->match_pattern);
    self->match_pattern = g_strdup(jc->match_pattern);
}

static PodModule *
pod_journal_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    const gchar *match = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        match = g_ptr_array_index(constructor_args, 0);

    return POD_MODULE(pod_journal_module_new(match));
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo journal_constructor_params[] = {
    {
        "match",
        "string",
        "Systemd unit name filter (e.g. \"sshd\" matches \"sshd.service\"). Optional.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_journal_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(journal_constructor_params);
    return journal_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_journal_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_MATCH_FILTER:
        g_value_set_string(value, self->match_filter);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_journal_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(object);

    switch (prop_id)
    {
    case PROP_MATCH_FILTER:
        g_free(self->match_filter);
        self->match_filter = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_journal_module_dispose(GObject *object)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(object);

    pod_journal_module_stop(POD_EVENT_SOURCE(self));

    G_OBJECT_CLASS(pod_journal_module_parent_class)->dispose(object);
}

static void
pod_journal_module_finalize(GObject *object)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(object);

    g_free(self->match_filter);
    g_free(self->match_unit);
    g_free(self->match_pattern);

    G_OBJECT_CLASS(pod_journal_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_journal_module_class_init(PodJournalModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_journal_module_get_property;
    object_class->set_property = pod_journal_module_set_property;
    object_class->dispose      = pod_journal_module_dispose;
    object_class->finalize     = pod_journal_module_finalize;

    module_class->get_name           = pod_journal_module_get_name;
    module_class->get_description    = pod_journal_module_get_description;
    module_class->get_config_example = pod_journal_module_get_config_example;
    module_class->get_help           = pod_journal_module_get_help;
    module_class->activate           = pod_journal_module_activate;
    module_class->deactivate      = pod_journal_module_deactivate;
    module_class->configure       = pod_journal_module_configure_impl;
    module_class->create_instance        = pod_journal_module_create_instance;
    module_class->get_constructor_params = pod_journal_module_get_constructor_params;

    /**
     * PodJournalModule:match-filter:
     *
     * A match filter string (e.g. "UNIT=sshd.service" or a regex pattern).
     */
    journal_properties[PROP_MATCH_FILTER] =
        g_param_spec_string("match-filter",
                            "Match Filter",
                            "Journal entry match filter string",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      journal_properties);
}

static void
pod_journal_module_init(PodJournalModule *self)
{
    self->match_filter  = NULL;
    self->match_unit    = NULL;
    self->match_pattern = NULL;
    self->subprocess    = NULL;
    self->data_stream   = NULL;
    self->regex         = NULL;
    self->cancellable   = NULL;
}

/* --- Public API --- */

PodJournalModule *
pod_journal_module_new(const gchar *match)
{
    return g_object_new(POD_TYPE_JOURNAL_MODULE,
                        "match-filter", match,
                        NULL);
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
    return POD_TYPE_JOURNAL_MODULE;
}
