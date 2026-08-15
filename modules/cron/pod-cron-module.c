/*
 * pod-cron-module.c - Cron scheduler event source module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

#include <time.h>
#include <stdlib.h>
#include <string.h>

#include "pod-cron-module.h"

/**
 * SECTION:pod-cron-module
 * @title: PodCronModule
 * @short_description: Cron-scheduled event source
 *
 * #PodCronModule parses a simple cron expression (minute, hour,
 * day_of_month, month, day_of_week) and checks every second whether
 * the current time matches. On match, it emits the "on_schedule" event.
 *
 * Supported syntax per field: '*' (wildcard) or a single integer.
 */

/* Sentinel value meaning "match any" */
#define CRON_WILDCARD (-1)

typedef struct _CronFields
{
    gint minute;        /* 0-59 or CRON_WILDCARD */
    gint hour;          /* 0-23 or CRON_WILDCARD */
    gint day_of_month;  /* 1-31 or CRON_WILDCARD */
    gint month;         /* 1-12 or CRON_WILDCARD */
    gint day_of_week;   /* 0-6 (Sun=0) or CRON_WILDCARD */
} CronFields;

struct _PodCronModule
{
    PodModule parent_instance;

    gchar      *cron_expression;
    CronFields  fields;
    guint        source_id;
    gint         last_fired_minute; /* prevent double-fire within same minute */
};

static void pod_cron_module_event_source_init(PodEventSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodCronModule, pod_cron_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_cron_module_event_source_init))

enum
{
    PROP_0,
    PROP_CRON_EXPRESSION,
    N_PROPERTIES
};

static GParamSpec *cron_properties[N_PROPERTIES] = { NULL };

static const gchar *supported_events[] = { "on_schedule", NULL };

/* --- Cron parsing --- */

static gint
parse_cron_field(const gchar *field)
{
    if (field == NULL || field[0] == '\0')
        return CRON_WILDCARD;

    if (g_strcmp0(field, "*") == 0)
        return CRON_WILDCARD;

    return (gint)strtol(field, NULL, 10);
}

static gboolean
parse_cron_expression(const gchar *expr, CronFields *out)
{
    gchar **parts;
    gboolean ok = FALSE;

    if (expr == NULL || expr[0] == '\0')
        return FALSE;

    parts = g_strsplit(expr, " ", -1);
    if (g_strv_length(parts) < 5)
    {
        g_strfreev(parts);
        return FALSE;
    }

    out->minute       = parse_cron_field(parts[0]);
    out->hour         = parse_cron_field(parts[1]);
    out->day_of_month = parse_cron_field(parts[2]);
    out->month        = parse_cron_field(parts[3]);
    out->day_of_week  = parse_cron_field(parts[4]);
    ok = TRUE;

    g_strfreev(parts);
    return ok;
}

static gboolean
cron_field_matches(gint field_value, gint current_value)
{
    if (field_value == CRON_WILDCARD)
        return TRUE;
    return field_value == current_value;
}

static gboolean
cron_matches_now(const CronFields *fields, const struct tm *now)
{
    return cron_field_matches(fields->minute,       now->tm_min)  &&
           cron_field_matches(fields->hour,         now->tm_hour) &&
           cron_field_matches(fields->day_of_month, now->tm_mday) &&
           cron_field_matches(fields->month,        now->tm_mon + 1) &&
           cron_field_matches(fields->day_of_week,  now->tm_wday);
}

/* --- Timer callback (runs every second) --- */

static gboolean
pod_cron_module_check(gpointer user_data)
{
    PodCronModule *self = POD_CRON_MODULE(user_data);
    time_t now_t;
    struct tm now_tm;

    now_t = time(NULL);
    localtime_r(&now_t, &now_tm);

    if (cron_matches_now(&self->fields, &now_tm))
    {
        /* Only fire once per minute */
        if (self->last_fired_minute != now_tm.tm_min)
        {
            self->last_fired_minute = now_tm.tm_min;
            g_signal_emit_by_name(self, "event-fired", "on_schedule", NULL);
        }
    }
    else
    {
        /* Reset so we can fire again next time we match */
        self->last_fired_minute = -1;
    }

    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_cron_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodCronModule *self = POD_CRON_MODULE(source);
    GSource *gsource;

    (void)error;

    if (self->source_id != 0)
        return TRUE;

    gsource = g_timeout_source_new_seconds(1);
    g_source_set_callback(gsource, pod_cron_module_check, self, NULL);
    self->source_id = g_source_attach(gsource,
                                      context != NULL ? context
                                                      : g_main_context_default());
    g_source_unref(gsource);

    return TRUE;
}

static void
pod_cron_module_stop(PodEventSource *source)
{
    PodCronModule *self = POD_CRON_MODULE(source);

    if (self->source_id != 0)
    {
        g_source_remove(self->source_id);
        self->source_id = 0;
    }
}

static PodEventKind
pod_cron_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CRON;
}

static const gchar *const *
pod_cron_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static void
pod_cron_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_cron_module_start;
    iface->stop                 = pod_cron_module_stop;
    iface->get_event_kind       = pod_cron_module_get_event_kind;
    iface->get_supported_events = pod_cron_module_get_supported_events;
}

/* --- PodModule overrides --- */

static const gchar *
pod_cron_module_get_name(PodModule *module)
{
    (void)module;
    return "cron";
}

static const gchar *
pod_cron_module_get_description(PodModule *module)
{
    (void)module;
    return "Cron-scheduled event source";
}

static const gchar *
pod_cron_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  cron:\n"
        "    enabled: true\n";
}

static const gchar *
pod_cron_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  cron:\n"
        "    enabled: true\n"
        "\n"
        "  DSL:\n"
        "    cron->config(cron_expression: \"0 * * * *\");\n"
        "    cron->config_from_file(\"/etc/podomation/cron.yaml\");\n"
        "\n"
        "  No module-level configuration. The cron expression is set per-pod\n"
        "  via the GObject construct property (cron-expression).\n"
        "  Requires a running GLib main loop (polls every second).\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(cron_expression)\n"
        "    cron_expression (string, required): five-field schedule\n"
        "\n"
        "  One pod per schedule -- each keeps its own:\n"
        "    pod hourly  = cron->new(\"0 * * * *\");\n"
        "    pod nightly = cron->new(\"0 3 * * *\");\n"
        "\n"
        "EVENTS (source)\n"
        "  on_schedule       Fired when the current time matches the cron expression\n"
        "    Data: (none)\n"
        "\n"
        "  Cron syntax: \"minute hour day_of_month month day_of_week\"\n"
        "    - Each field: '*' (wildcard) or a single integer\n"
        "    - minute (0-59), hour (0-23), day_of_month (1-31),\n"
        "      month (1-12), day_of_week (0-6, Sun=0)\n"
        "\n"
        "EXAMPLES\n"
        "  # Hourly report with result capture\n"
        "  pod hourly = cron_event->new(\"0 * * * *\");\n"
        "  res report := hourly->on_schedule => process->execute_and_capture(\"/usr/local/bin/gen-report.sh\");\n"
        "  hourly->on_schedule => log->write_info(\"hourly report exit={report->exit_code}\");\n"
        "\n"
        "  # Daily midnight cleanup\n"
        "  pod nightly = cron_event->new(\"0 0 * * *\");\n"
        "  nightly->on_schedule => log->write_info(\"nightly cleanup\");\n"
        "\n"
        "  # Weekly Sunday 03:00 backup\n"
        "  pod weekly_backup = cron_event->new(\"0 3 * * 0\");\n"
        "  weekly_backup->on_schedule => log->write_info(\"weekly backup started\");\n"
        "\n"
        "NOTES\n"
        "  - Only fires once per matched minute (dedup guard).\n"
        "  - Checks every second, so there is up to 1s of jitter.\n"
        "  - Does not support ranges, lists, or step values\n"
        "    (e.g. '*/5' or '1,15' are NOT supported).\n";
}

static gboolean
pod_cron_module_activate(PodModule *module)
{
    PodCronModule *self = POD_CRON_MODULE(module);

    if (!parse_cron_expression(self->cron_expression, &self->fields))
    {
        g_warning("CronModule: invalid cron expression: %s",
                  self->cron_expression ? self->cron_expression : "(null)");
        return FALSE;
    }

    return TRUE;
}

static void
pod_cron_module_deactivate(PodModule *module)
{
    pod_cron_module_stop(POD_EVENT_SOURCE(module));
}

static void
pod_cron_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodConfig     *cfg;
    PodCronConfig *cc;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    cc  = &cfg->modules.cron;
    (void)cc;
    (void)module;
}

/* --- GObject overrides --- */

static void
pod_cron_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodCronModule *self = POD_CRON_MODULE(object);

    switch (prop_id)
    {
    case PROP_CRON_EXPRESSION:
        g_value_set_string(value, self->cron_expression);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_cron_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodCronModule *self = POD_CRON_MODULE(object);

    switch (prop_id)
    {
    case PROP_CRON_EXPRESSION:
        g_free(self->cron_expression);
        self->cron_expression = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_cron_module_finalize(GObject *object)
{
    PodCronModule *self = POD_CRON_MODULE(object);

    g_free(self->cron_expression);

    G_OBJECT_CLASS(pod_cron_module_parent_class)->finalize(object);
}

static void
pod_cron_module_dispose(GObject *object)
{
    PodCronModule *self = POD_CRON_MODULE(object);

    if (self->source_id != 0)
    {
        g_source_remove(self->source_id);
        self->source_id = 0;
    }

    G_OBJECT_CLASS(pod_cron_module_parent_class)->dispose(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

static const PodConstructorParamInfo cron_constructor_params[] = {
    {
        "cron_expression",
        "string",
        "Five-field cron expression for THIS pod (e.g. \"0 3 * * *\"). "
        "Each cron pod keeps its own schedule.",
        TRUE
    }
};

static const PodConstructorParamInfo *
pod_cron_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(cron_constructor_params);
    return cron_constructor_params;
}

/*
 * Without this the base class default would discard the constructor
 * argument, leaving every cron pod on whatever single expression the
 * module-level config supplied -- one schedule for the whole engine.
 */
static PodModule *
pod_cron_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    const gchar *expression = NULL;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);

        if (arg != NULL && arg[0] != '\0')
            expression = arg;
    }

    if (expression == NULL)
        g_warning("cron: pod created with no cron expression; "
                  "use cron->new(\"0 3 * * *\")");

    return POD_MODULE(pod_cron_module_new(expression));
}

static void
pod_cron_module_class_init(PodCronModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_cron_module_get_property;
    object_class->set_property = pod_cron_module_set_property;
    object_class->dispose      = pod_cron_module_dispose;
    object_class->finalize     = pod_cron_module_finalize;

    module_class->get_name           = pod_cron_module_get_name;
    module_class->get_description    = pod_cron_module_get_description;
    module_class->get_config_example = pod_cron_module_get_config_example;
    module_class->get_help           = pod_cron_module_get_help;
    module_class->activate           = pod_cron_module_activate;
    module_class->deactivate      = pod_cron_module_deactivate;
    module_class->configure       = pod_cron_module_configure_impl;
    module_class->create_instance = pod_cron_module_create_instance;
    module_class->get_constructor_params =
        pod_cron_module_get_constructor_params;

    /**
     * PodCronModule:cron-expression:
     *
     * The cron expression string (e.g. "0 * * * *" for every hour).
     */
    cron_properties[PROP_CRON_EXPRESSION] =
        g_param_spec_string("cron-expression",
                            "Cron Expression",
                            "Cron schedule expression (min hour dom month dow)",
                            "* * * * *",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      cron_properties);
}

static void
pod_cron_module_init(PodCronModule *self)
{
    self->cron_expression    = NULL;
    self->source_id          = 0;
    self->last_fired_minute  = -1;
    memset(&self->fields, 0, sizeof(CronFields));
}

/* --- Public API --- */

PodCronModule *
pod_cron_module_new(const gchar *cron_expression)
{
    return g_object_new(POD_TYPE_CRON_MODULE,
                        "cron-expression", cron_expression,
                        NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CRON_MODULE;
}
