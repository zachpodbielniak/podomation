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

#include "core/pod-line-reader-private.h"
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
 *
 * Whoever can log can write the text that match_pattern is tried on. So it
 * is tried under a deadline, on a worker thread, and an entry it is not
 * decided on is passed on and says so: dropped, it would be a way to keep
 * an entry from being seen, while one that is let through is no more than
 * anybody had who simply logs a text that matches.
 *
 * They also choose how long an entry is. The worker reads the JSON too, and
 * of a line past JOURNAL_LINE_MAX only the beginning is kept in memory: it is passed
 * on as an entry that nothing is known of.
 */

/*
 * How much of a line is read. journalctl has null for a field of 4 KiB or
 * more and writes a byte in six characters at most, so the fields asked for
 * are far from this unless one of them was logged many times over.
 */
#define JOURNAL_LINE_MAX (1024 * 1024)

/*
 * How many entries may be given up on in a window before the rest of the
 * window is passed on without being tried. Entries are read one after the
 * other, so each costs the ones behind it POD_REGEX_BUDGET_MS: this many
 * hold them up for half a second in ten.
 */
#define UNDECIDED_MAX    (10)
#define UNDECIDED_WINDOW (10 * G_TIME_SPAN_SECOND)

struct _PodJournalModule
{
    PodModule parent_instance;

    gchar            *match_filter;
    gchar            *match_unit;
    gchar            *match_pattern;

    GSubprocess      *subprocess;
    PodLineReader    *reader;
    GRegex           *regex;
    GCancellable     *cancellable;

    gint64            undecided_since;  /* monotonic: the window's begin */
    guint             undecided;        /* entries given up on in it */
};

/* A line that a worker reads and tries the pattern on. */
typedef struct
{
    gchar    *line;
    gboolean  cut;        /* whether that is only its beginning */
    gchar    *pattern;    /* or NULL */
    GRegex   *regex;      /* or NULL */
    gboolean  give_up;    /* whether to pass it on without trying them */
    GVariant *entry;      /* (out): what to pass on, or NULL */
    gchar    *why;        /* (out): why the pattern is undecided, or NULL */
} JournalLine;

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

/*
 * journal_field:
 *
 * Returns: (nullable): the text of a field, empty if the entry has none;
 *   %NULL if it is not text. Whoever logs can make it a list of bytes, or,
 *   by logging it twice, a list of texts.
 */
static const gchar *
journal_field(JsonObject  *obj,
              const gchar *name)
{
    JsonNode *node = json_object_get_member(obj, name);

    if (node == NULL)
        return "";
    if (!JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_STRING)
        return NULL;
    return json_node_get_string(node);
}

/*
 * journal_entry_new:
 *
 * Returns: (transfer full): the event data of an entry; a field that is
 *   %NULL is empty
 */
static GVariant *
journal_entry_new(const gchar *message,
                  const gchar *unit,
                  const gchar *priority,
                  const gchar *identifier,
                  const gchar *pid)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "message",
        pod_variant_new_string_lossy(message));
    g_variant_builder_add(&builder, "{sv}", "unit",
        pod_variant_new_string_lossy(unit));
    g_variant_builder_add(&builder, "{sv}", "priority",
        pod_variant_new_string_lossy(priority));
    g_variant_builder_add(&builder, "{sv}", "identifier",
        pod_variant_new_string_lossy(identifier));
    g_variant_builder_add(&builder, "{sv}", "pid",
        pod_variant_new_string_lossy(pid));
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * journal_parse_line:
 * @line: a line of journalctl's JSON
 * @has_text: (out): whether the message is there as text. journalctl has
 *   null for a long one and a list of bytes for one that is not text.
 *
 * Returns: (transfer full) (nullable): the event data, or %NULL for a line
 *   that is no entry
 */
static GVariant *
journal_parse_line(const gchar *line,
                   gboolean    *has_text)
{
    JsonParser *parser;
    JsonNode *root;
    JsonObject *obj;
    GVariant *event_data;
    const gchar *message;
    const gchar *unit;
    const gchar *identifier;
    const gchar *priority;
    const gchar *pid;

    if (line == NULL || line[0] == '\0')
        return NULL;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, line, -1, NULL))
    {
        g_object_unref(parser);
        return NULL;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        return NULL;
    }

    obj = json_node_get_object(root);

    message    = journal_field(obj, "MESSAGE");
    unit       = journal_field(obj, "_SYSTEMD_UNIT");
    identifier = journal_field(obj, "SYSLOG_IDENTIFIER");
    priority   = journal_field(obj, "PRIORITY");
    pid        = journal_field(obj, "_PID");

    *has_text = message != NULL;

    event_data = journal_entry_new(message, unit, priority, identifier, pid);

    g_object_unref(parser);
    return event_data;
}

/* --- A line, from the pipe to the event --- */

static void
journal_line_free(gpointer data)
{
    JournalLine *line = data;

    g_free(line->line);
    g_free(line->pattern);
    g_free(line->why);
    g_clear_pointer(&line->regex, g_regex_unref);
    g_clear_pointer(&line->entry, g_variant_unref);
    g_free(line);
}

/*
 * journal_line_wanted:
 * @message: (nullable): the entry's text, or %NULL if it is missing
 * @undecided: (out): whether it is not known if match_pattern matches it, or
 *   its text is missing
 *
 * Returns: whether the entry is known to be wanted, or cannot be known not
 *   to be
 */
static gboolean
journal_line_wanted(JournalLine *line,
                    const gchar *message,
                    gboolean    *undecided)
{
    g_autoptr(GError) error = NULL;
    gboolean          matched = FALSE;

    *undecided = message == NULL;
    if (line->regex == NULL || message == NULL)
        return TRUE;

    if (line->give_up)
    {
        *undecided = TRUE;
        return TRUE;
    }

    if (pod_regex_check(line->pattern, message, FALSE, &error))
        matched = g_regex_match_full(line->regex, message, -1, 0, 0, NULL,
                                     &error);
    if (error != NULL)
    {
        line->why  = g_strdup(error->message);
        *undecided = TRUE;
        return TRUE;
    }
    return matched;
}

/* On a worker: what the line says, and whether it is wanted. */
static void
journal_line_thread(GTask        *task,
                    gpointer      source,
                    gpointer      data,
                    GCancellable *cancellable)
{
    JournalLine  *line = data;
    GVariant     *entry;
    const gchar  *message = NULL;
    gboolean      has_text = FALSE;
    gboolean      undecided;

    (void)source;
    (void)cancellable;

    entry = line->cut ? journal_entry_new(NULL, NULL, NULL, NULL, NULL)
                      : journal_parse_line(line->line, &has_text);
    if (entry != NULL && has_text)
        g_variant_lookup(entry, "message", "&s", &message);

    if (entry != NULL && journal_line_wanted(line, message, &undecided))
    {
        GVariantDict dict;

        g_variant_dict_init(&dict, entry);
        g_variant_dict_insert(&dict, "undecided", "b", undecided);
        line->entry = g_variant_ref_sink(g_variant_dict_end(&dict));
    }
    g_clear_pointer(&entry, g_variant_unref);
    g_task_return_boolean(task, TRUE);
}

static void
journal_line_done(GObject      *source,
                  GAsyncResult *result,
                  gpointer      user_data)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(source);
    JournalLine      *line = g_task_get_task_data(G_TASK(result));

    (void)user_data;

    /* Stopped meanwhile: nobody waits for this entry or the next. */
    if (!g_task_propagate_boolean(G_TASK(result), NULL))
        return;

    if (line->why != NULL)
    {
        self->undecided++;
        g_warning("JournalModule: an entry is passed on though match_pattern "
                  "is undecided: %s%s", line->why,
                  self->undecided == UNDECIDED_MAX
                      ? "; so are those of the next seconds, untried" : "");
    }
    if (line->entry != NULL)
        g_signal_emit_by_name(self, "event-fired", "on_entry", line->entry);

    pod_journal_module_read_line_async(self);
}

static void
pod_journal_module_line_ready(GObject      *source,
                              GAsyncResult *result,
                              gpointer      user_data)
{
    PodJournalModule *self = POD_JOURNAL_MODULE(source);
    g_autoptr(GError) error = NULL;
    JournalLine      *line;
    GTask            *task;
    gchar            *text;
    gboolean          cut;
    gint64            now;

    (void)user_data;

    text = pod_line_reader_read_finish(result, &cut, &error);
    if (error != NULL)
    {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_warning("JournalModule: read error: %s", error->message);
        return;
    }
    if (text == NULL)
    {
        g_message("JournalModule: journalctl has ended");
        return;
    }

    now = g_get_monotonic_time();
    if (now - self->undecided_since >= UNDECIDED_WINDOW)
    {
        self->undecided_since = now;
        self->undecided       = 0;
    }

    line          = g_new0(JournalLine, 1);
    line->line    = text;
    line->cut     = cut;
    line->give_up = self->undecided >= UNDECIDED_MAX;
    if (self->regex != NULL)
    {
        line->pattern = g_strdup(self->match_pattern);
        line->regex   = g_regex_ref(self->regex);
    }

    /* One at a time, so that they stay in order and a flood waits in the
     * pipe and not in here. */
    task = g_task_new(self, self->cancellable, journal_line_done, NULL);
    g_task_set_task_data(task, line, journal_line_free);
    g_task_run_in_thread(task, journal_line_thread);
    g_object_unref(task);
}

static void
pod_journal_module_read_line_async(PodJournalModule *self)
{
    if (self->reader != NULL)
        pod_line_reader_read_async(self->reader, self, self->cancellable,
                                   pod_journal_module_line_ready, NULL);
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
    /* Whoever logs can add fields, and these are all that are used. */
    g_ptr_array_add(argv, (gchar *)"--output-fields=MESSAGE,PRIORITY,"
                                   "SYSLOG_IDENTIFIER,_PID,_SYSTEMD_UNIT");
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
    self->reader = pod_line_reader_new(stdout_stream, JOURNAL_LINE_MAX);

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

    g_clear_pointer(&self->reader, pod_line_reader_unref);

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
        "    match_pattern: \"\"\n";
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
        "\n"
        "  DSL:\n"
        "    journal->config(match_filter: \"sshd.service\");\n"
        "    journal->config_from_file(\"/etc/podomation/journal.yaml\");\n"
        "\n"
        "  Spawns 'journalctl --follow --output=json --output-fields=...' and\n"
        "  reads lines async.\n"
        "  Requires journalctl of systemd 236 or later in PATH.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([match])   Watch the systemd journal for log entries\n"
        "    match (string, optional): Systemd unit name filter (e.g. \"sshd\" matches \"sshd.service\")\n"
        "\n"
        "EVENTS (source)\n"
        "  on_entry           New journal entry matching filters\n"
        "    Data: message (string), unit (string), priority (string),\n"
        "          identifier (string), pid (string),\n"
        "          undecided (boolean): its message is missing, being too long\n"
        "          or not text, or match_pattern is not decided on it. An entry\n"
        "          that takes journalctl more than 1 MiB has no field at all.\n"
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
        "  - An entry match_pattern is not decided on within 50 ms is passed on\n"
        "    with undecided = true, and a warning is logged. After 10 of them\n"
        "    in 10 seconds the rest of those seconds is passed on untried.\n"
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
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "match-filter",
                                     constructor_args, 0);

    return instance;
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
                            G_PARAM_CONSTRUCT |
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
    self->reader        = NULL;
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
