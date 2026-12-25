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
 * #PodCronModule parses a cron expression (minute, hour, day_of_month,
 * month, day_of_week) and checks every second whether the current time
 * matches. On match, it emits the "on_schedule" event.
 *
 * Each field is one of '*', a number, a range "a-b", a comma-separated
 * list of either, or any of those with a step "/n". A field that is
 * none of those is a refusal naming the field, never a zero.
 */

typedef struct _CronFields
{
    /*
     * One bit per permitted value, so a field is a set rather than a
     * number.  The old spelling was a single gint per field parsed with
     * strtol(), which stops at the first character it cannot read: a
     * step turned into 0, "1-5" into 1 and "1,15" into 1.  An hourly
     * schedule written with a six-hour step therefore ran once a day at
     * midnight, and nothing anywhere said so.
     */
    guint64  minutes;   /* bit N set: minute N matches (0-59) */
    guint32  hours;     /* 0-23 */
    guint32  days;      /* 1-31 */
    guint16  months;    /* 1-12 */
    guint8   weekdays;  /* 0-6, Sunday first */

    /*
     * Whether each of the two day fields was anything other than '*'.
     *
     * Cron's oldest oddity: when *both* are restricted the match is
     * day-of-month OR day-of-week, not AND.  "0 0 13 * 5" is the
     * thirteenth and every Friday, not Friday the thirteenth.  With one
     * of them at '*' the other decides, which is the ordinary case and
     * the one that would otherwise never fire.
     */
    gboolean day_restricted;
    gboolean weekday_restricted;
} CronFields;

struct _PodCronModule
{
    PodModule parent_instance;

    gchar      *cron_expression;

    /* Whether anybody chose it. The property's default is every minute,
     * which a pod that was given no schedule must not run on. */
    gboolean    expression_given;
    gboolean    constructed;
    CronFields  fields;
    gboolean    fields_valid;
    gchar      *parse_error;        /* why the schedule was refused, or NULL */
    GSource *source;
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

/* The five fields, in the order a cron expression writes them. */
static const gchar *const cron_field_names[] = {
    "minute", "hour", "day-of-month", "month", "day-of-week"
};

/*
 * @value_max differs from @max only for the day-of-week field, where 7
 * is a second, equally common spelling of Sunday.
 */
static const struct
{
    gint min;
    gint max;
    gint value_max;
} cron_field_limits[] = {
    { 0, 59, 59 },  /* minute       */
    { 0, 23, 23 },  /* hour         */
    { 1, 31, 31 },  /* day-of-month */
    { 1, 12, 12 },  /* month        */
    { 0,  6,  7 }   /* day-of-week  */
};

#define CRON_BIT(n) (G_GUINT64_CONSTANT(1) << (n))

/*
 * A plain integer, and nothing else.
 *
 * strtol() stops at the first character it cannot read and reports
 * success, which is how "1-5" became 1.  The whole string has to be
 * consumed for the number to be the number.
 */
static gboolean
cron_parse_number(const gchar *text,
                  gint         min,
                  gint         max,
                  gint        *out_value)
{
    gchar  *end = NULL;
    gint64  value;

    if (text == NULL || text[0] == '\0')
        return FALSE;

    value = g_ascii_strtoll(text, &end, 10);

    if (end == text || *end != '\0')
        return FALSE;

    if (value < min || value > max)
        return FALSE;

    *out_value = (gint)value;
    return TRUE;
}

/*
 * One comma-separated entry: "*", "5", "1-5", a step on any of those,
 * or a bare "5/15".
 *
 * @value_max is what a written number may be; @max is what '*' expands
 * to and where a wrapped range turns around.  They differ only for the
 * day-of-week field, where 7 is a second spelling of Sunday: the bit is
 * set at 7 here and folded down to 0 by the caller, so "0-7" is every
 * day and "5-7" is Friday, Saturday and Sunday rather than one day or
 * none.
 */
static gboolean
cron_parse_item(const gchar  *item,
                gint          min,
                gint          max,
                gint          value_max,
                guint64      *mask,
                gchar       **out_reason)
{
    gchar   **step_parts;
    gchar   **range_parts = NULL;
    gboolean  ok = FALSE;
    gint      step = 1;
    gint      first = min;
    gint      last = max;
    gint      value;

    step_parts = g_strsplit(item, "/", -1);

    if (g_strv_length(step_parts) > 2)
    {
        *out_reason = g_strdup_printf("\"%s\" has more than one '/'", item);
        goto out;
    }

    if (step_parts[1] != NULL &&
        !cron_parse_number(step_parts[1], 1, value_max, &step))
    {
        *out_reason = g_strdup_printf("\"%s\" is not a step of 1 to %d",
                                      step_parts[1], value_max);
        goto out;
    }

    if (g_strcmp0(step_parts[0], "*") == 0)
    {
        first = min;
        last  = max;
    }
    else
    {
        range_parts = g_strsplit(step_parts[0], "-", -1);

        if (g_strv_length(range_parts) > 2)
        {
            *out_reason = g_strdup_printf("\"%s\" has more than one '-'",
                                          step_parts[0]);
            goto out;
        }

        if (!cron_parse_number(range_parts[0], min, value_max, &first))
        {
            *out_reason = g_strdup_printf(
                "\"%s\" is not '*', a number between %d and %d, a range, "
                "or a list", range_parts[0], min, value_max);
            goto out;
        }

        if (range_parts[1] == NULL)
        {
            /*
             * "5" is the one value; "5/15" is cron's spelling of
             * "5-max/15", and reading it as the single value 5 would be
             * the silent wrong answer this whole function exists to
             * stop.
             */
            last = (step_parts[1] != NULL) ? max : first;
        }
        else if (!cron_parse_number(range_parts[1], min, value_max, &last))
        {
            *out_reason = g_strdup_printf(
                "\"%s\" is not a number between %d and %d",
                range_parts[1], min, value_max);
            goto out;
        }
    }

    if (last < first)
    {
        /*
         * A range that wraps -- "22-2", "fri to mon" -- is accepted and
         * means what it looks like.  The step restarts at the bottom of
         * the field rather than carrying its phase over the turn, which
         * is the reading that keeps both halves easy to state.
         */
        for (value = first; value <= max; value += step)
            *mask |= CRON_BIT(value);

        for (value = min; value <= last; value += step)
            *mask |= CRON_BIT(value);
    }
    else
    {
        for (value = first; value <= last; value += step)
            *mask |= CRON_BIT(value);
    }

    ok = TRUE;

out:
    g_strfreev(step_parts);
    g_strfreev(range_parts);

    return ok;
}

/*
 * One field into a bitmask.  @out_restricted says whether it was
 * anything other than '*', which is the only thing the two day fields
 * need to know about each other.
 */
static gboolean
parse_cron_field(const gchar  *text,
                 gint          min,
                 gint          max,
                 gint          value_max,
                 guint64      *out_mask,
                 gboolean     *out_restricted,
                 gchar       **out_reason)
{
    gchar   **items;
    guint64   mask = 0;
    gboolean  ok = TRUE;
    guint     i;

    if (text == NULL || text[0] == '\0')
    {
        *out_reason = g_strdup("is empty");
        return FALSE;
    }

    if (out_restricted != NULL)
        *out_restricted = (g_strcmp0(text, "*") != 0);

    items = g_strsplit(text, ",", -1);

    for (i = 0; items[i] != NULL; i++)
    {
        g_strstrip(items[i]);

        if (items[i][0] == '\0')
        {
            *out_reason = g_strdup_printf("\"%s\" has an empty entry in it",
                                          text);
            ok = FALSE;
            break;
        }

        if (!cron_parse_item(items[i], min, max, value_max, &mask, out_reason))
        {
            ok = FALSE;
            break;
        }
    }

    g_strfreev(items);

    if (!ok)
        return FALSE;

    if (mask == 0)
    {
        *out_reason = g_strdup_printf("\"%s\" matches nothing", text);
        return FALSE;
    }

    *out_mask = mask;
    return TRUE;
}

/*
 * Splits on runs of whitespace and insists on exactly five fields.
 *
 * The old spelling split on a single space and accepted five *or more*,
 * so "0  * * * *" -- one stray space -- shifted every field one place
 * to the right and still ran.
 */
static gboolean
parse_cron_expression(const gchar  *expr,
                      CronFields   *out,
                      gchar       **out_reason)
{
    gchar    **parts;
    guint      read;
    guint      write = 0;
    guint      field;
    guint64    masks[G_N_ELEMENTS(cron_field_limits)];
    gchar     *reason = NULL;

    if (expr == NULL || expr[0] == '\0')
    {
        *out_reason = g_strdup("a cron expression is five fields: "
                               "minute hour day-of-month month day-of-week");
        return FALSE;
    }

    memset(out, 0, sizeof(CronFields));
    memset(masks, 0, sizeof(masks));

    parts = g_strsplit_set(expr, " \t", -1);

    for (read = 0; parts[read] != NULL; read++)
    {
        if (parts[read][0] == '\0')
        {
            g_free(parts[read]);
            continue;
        }

        parts[write++] = parts[read];
    }

    parts[write] = NULL;

    if (write != G_N_ELEMENTS(cron_field_limits))
    {
        *out_reason = g_strdup_printf(
            "\"%s\" has %u fields; a cron expression has five: "
            "minute hour day-of-month month day-of-week", expr, write);
        g_strfreev(parts);
        return FALSE;
    }

    for (field = 0; field < G_N_ELEMENTS(cron_field_limits); field++)
    {
        gboolean *restricted = NULL;

        /* Only the two day fields care whether they were restricted. */
        if (field == 2)
            restricted = &out->day_restricted;
        else if (field == 4)
            restricted = &out->weekday_restricted;

        if (parse_cron_field(parts[field],
                             cron_field_limits[field].min,
                             cron_field_limits[field].max,
                             cron_field_limits[field].value_max,
                             &masks[field], restricted, &reason))
            continue;

        *out_reason = g_strdup_printf("the %s field %s",
                                      cron_field_names[field],
                                      reason != NULL ? reason : "is invalid");
        g_free(reason);
        g_strfreev(parts);
        return FALSE;
    }

    /* 7 is Sunday's other spelling; fold it onto 0. */
    if ((masks[4] & CRON_BIT(7)) != 0)
        masks[4] = (masks[4] & ~CRON_BIT(7)) | CRON_BIT(0);

    out->minutes  = masks[0];
    out->hours    = (guint32)masks[1];
    out->days     = (guint32)masks[2];
    out->months   = (guint16)masks[3];
    out->weekdays = (guint8)masks[4];

    g_strfreev(parts);
    return TRUE;
}

static gboolean
cron_day_matches(const CronFields *fields, const struct tm *now)
{
    gboolean by_day;
    gboolean by_weekday;

    if ((fields->months & (guint16)(1u << (now->tm_mon + 1))) == 0)
        return FALSE;

    by_day     = (fields->days & (1u << now->tm_mday)) != 0;
    by_weekday = (fields->weekdays & (guint8)(1u << now->tm_wday)) != 0;

    /* The OR, and only when both fields were restricted. */
    if (fields->day_restricted && fields->weekday_restricted)
        return by_day || by_weekday;

    return by_day && by_weekday;
}

static gboolean
cron_matches_now(const CronFields *fields, const struct tm *now)
{
    return cron_day_matches(fields, now) &&
           (fields->hours & (1u << now->tm_hour)) != 0 &&
           (fields->minutes & CRON_BIT(now->tm_min)) != 0;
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

    /*
     * A schedule that did not parse is refused here rather than polled.
     * activate() only warns and the engine carries on, so without this
     * a mistyped field would leave a timer ticking once a second for
     * ever against a set of bits that can never match -- which from the
     * outside is indistinguishable from a schedule whose time has not
     * come round yet.
     */
    if (!self->fields_valid)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                    "cron: %s",
                    self->parse_error != NULL ? self->parse_error
                                              : "no cron expression");
        return FALSE;
    }

    if (self->source != NULL)
        return TRUE;

    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to the context it attached to, and g_source_remove()
     * searches the default one -- so under an embedded engine the stop
     * path found nothing, the timer kept firing into a stopped module,
     * and whatever held the same small integer in the default context
     * was destroyed instead.
     */
    self->source = pod_timeout_source_attach_seconds(
        context, 1,
        pod_cron_module_check, self);

    return TRUE;
}

static void
pod_cron_module_stop(PodEventSource *source)
{
    PodCronModule *self = POD_CRON_MODULE(source);

    pod_source_clear(&self->source);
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
        "    minute (0-59), hour (0-23), day_of_month (1-31),\n"
        "    month (1-12), day_of_week (0-6, Sun=0; 7 is Sunday too)\n"
        "\n"
        "  Each field is one of:\n"
        "    *          every value\n"
        "    5          one value\n"
        "    1-5        a range, inclusive\n"
        "    22-2       a range that wraps round the end of the field\n"
        "    1,15,30    a list of values or ranges\n"
        "    */6        a step: every sixth value from the bottom\n"
        "    1-5/2      a step within a range\n"
        "    5/15       a step from 5 to the top of the field\n"
        "\n"
        "  A field that is none of those is refused by name -- \"the hour\n"
        "  field ...\" -- and the pod does not start. It is never read as\n"
        "  a zero.\n"
        "\n"
        "EXAMPLES\n"
        "  # Hourly report with result capture\n"
        "  pod hourly = cron->new(\"0 * * * *\");\n"
        "  res report := hourly->on_schedule => process->execute_and_capture(\"/usr/local/bin/gen-report.sh\");\n"
        "  hourly->on_schedule => log->write_info(\"hourly report exit={report->exit_code}\");\n"
        "\n"
        "  # Every six hours\n"
        "  pod six_hourly = cron->new(\"0 */6 * * *\");\n"
        "  six_hourly->on_schedule => log->write_info(\"six-hourly sweep\");\n"
        "\n"
        "  # Weekdays at 09:00\n"
        "  pod workday = cron->new(\"0 9 * * 1-5\");\n"
        "  workday->on_schedule => log->write_info(\"good morning\");\n"
        "\n"
        "  # Weekly Sunday 03:00 backup\n"
        "  pod weekly_backup = cron->new(\"0 3 * * 0\");\n"
        "  weekly_backup->on_schedule => log->write_info(\"weekly backup started\");\n"
        "\n"
        "NOTES\n"
        "  - Only fires once per matched minute (dedup guard).\n"
        "  - Checks every second, so there is up to 1s of jitter.\n"
        "  - When BOTH day_of_month and day_of_week are restricted the\n"
        "    match is an OR, as in every other cron: \"0 0 13 * 5\" is the\n"
        "    thirteenth AND every Friday, not Friday the thirteenth. With\n"
        "    either at '*' the other one decides.\n"
        "  - Times are local time, so a schedule crosses a DST boundary\n"
        "    the way the system clock does.\n";
}

static gboolean
pod_cron_module_activate(PodModule *module)
{
    PodCronModule *self = POD_CRON_MODULE(module);
    gchar         *reason = NULL;

    g_clear_pointer(&self->parse_error, g_free);
    self->fields_valid = parse_cron_expression(self->cron_expression,
                                               &self->fields, &reason);

    if (!self->fields_valid)
    {
        /*
         * Naming the field is the whole point.  "invalid cron
         * expression" sends somebody to re-read all five of them; "the
         * hour field ..." sends them to the one that is wrong.
         */
        self->parse_error = g_strdup_printf(
            "refusing the schedule \"%s\": %s",
            self->cron_expression != NULL ? self->cron_expression : "(null)",
            reason != NULL ? reason : "it could not be parsed");
        g_free(reason);

        g_warning("cron: %s", self->parse_error);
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
        self->expression_given = self->constructed;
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
    g_free(self->parse_error);

    G_OBJECT_CLASS(pod_cron_module_parent_class)->finalize(object);
}

static void
pod_cron_module_dispose(GObject *object)
{
    PodCronModule *self = POD_CRON_MODULE(object);

    pod_source_clear(&self->source);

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
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "cron-expression",
                                     constructor_args, 0);

    if (pod_module_constructor_arg(constructor_args, 0) == NULL &&
        !POD_CRON_MODULE(self)->expression_given)
    {
        g_object_set(instance, "cron-expression", NULL, NULL);
        g_warning("cron: pod created with no cron expression; "
                  "use cron->new(\"0 3 * * *\")");
    }

    return instance;
}

static void
pod_cron_module_constructed(GObject *object)
{
    G_OBJECT_CLASS(pod_cron_module_parent_class)->constructed(object);

    /* What is set from here on is set by somebody. */
    POD_CRON_MODULE(object)->constructed = TRUE;
}

static void
pod_cron_module_class_init(PodCronModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_cron_module_get_property;
    object_class->set_property = pod_cron_module_set_property;
    object_class->constructed  = pod_cron_module_constructed;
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
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      cron_properties);
}

static void
pod_cron_module_init(PodCronModule *self)
{
    self->cron_expression    = NULL;
    self->parse_error        = NULL;
    self->fields_valid       = FALSE;
    self->source          = NULL;
    self->last_fired_minute  = -1;

    /*
     * All-zero is "matches nothing" now that a field is a bitmask, so
     * an unparsed schedule cannot fire by accident before activate()
     * has had a look at it.
     */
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

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CRON_MODULE;
}
