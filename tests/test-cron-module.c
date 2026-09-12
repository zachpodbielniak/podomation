/*
 * test-cron-module.c - Unit tests for PodCronModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/cron/pod-cron-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_cron_module_type_registration(void)
{
	GType type;

	type = pod_cron_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodCronModule");
}

/* ------------------------------------------------------------------ */
/* Test: type macros resolve correctly                                 */
/* ------------------------------------------------------------------ */

static void
test_cron_module_type_macro(void)
{
	PodCronModule *m;

	g_assert_true(POD_TYPE_CRON_MODULE ==
	              pod_cron_module_get_type());

	m = pod_cron_module_new("* * * * *");
	g_assert_true(POD_IS_CRON_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_false(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_cron_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_CRON_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "cron"                                       */
/* ------------------------------------------------------------------ */

static void
test_cron_module_get_name(void)
{
	PodCronModule *m;
	const gchar *name;

	m = pod_cron_module_new("* * * * *");
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "cron");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_cron_module_get_description(void)
{
	PodCronModule *m;
	const gchar *desc;

	m = pod_cron_module_new("* * * * *");
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events includes on_schedule                     */
/* ------------------------------------------------------------------ */

static void
test_cron_module_supported_events(void)
{
	PodCronModule *m;
	const gchar *const *events;
	gboolean found_on_schedule = FALSE;
	gint i;

	m = pod_cron_module_new("* * * * *");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_schedule") == 0)
			found_on_schedule = TRUE;
	}

	g_assert_true(found_on_schedule);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events list has exactly 1 entry                     */
/* ------------------------------------------------------------------ */

static void
test_cron_module_supported_events_count(void)
{
	PodCronModule *m;
	const gchar *const *events;
	gint count = 0;

	m = pod_cron_module_new("* * * * *");
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 1);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CRON                    */
/* ------------------------------------------------------------------ */

static void
test_cron_module_event_kind(void)
{
	PodCronModule *m;
	PodEventKind kind;

	m = pod_cron_module_new("* * * * *");
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CRON);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: cron-expression property round-trip via g_object_get          */
/* ------------------------------------------------------------------ */

static void
test_cron_module_property_cron_expression(void)
{
	PodCronModule *m;
	gchar *val = NULL;

	m = pod_cron_module_new("*/5 * * * *");

	g_object_get(m, "cron-expression", &val, NULL);
	g_assert_cmpstr(val, ==, "*/5 * * * *");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL string with key sections            */
/* ------------------------------------------------------------------ */

static void
test_cron_module_help_text(void)
{
	PodCronModule *m;
	const gchar *help;

	m = pod_cron_module_new("* * * * *");
	help = pod_module_get_help(POD_MODULE(m));

	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);
	g_assert_true(strstr(help, "CONFIG") != NULL);
	g_assert_true(strstr(help, "EVENTS") != NULL);
	g_assert_true(strstr(help, "EXAMPLES") != NULL);
	g_assert_true(strstr(help, "NOTES") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL string with module name   */
/* ------------------------------------------------------------------ */

static void
test_cron_module_config_example(void)
{
	PodCronModule *m;
	const gchar *cfg;

	m = pod_cron_module_new("* * * * *");
	cfg = pod_module_get_config_example(POD_MODULE(m));

	g_assert_nonnull(cfg);
	g_assert_true(strstr(cfg, "cron:") != NULL);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate returns TRUE with a valid expression                 */
/* ------------------------------------------------------------------ */

static void
test_cron_module_activate(void)
{
	PodCronModule *m;
	gboolean result;

	m = pod_cron_module_new("0 * * * *");
	result = pod_module_activate(POD_MODULE(m));
	g_assert_true(result);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref does not crash                                          */
/* ------------------------------------------------------------------ */

static void
test_cron_module_unref(void)
{
	PodCronModule *m;

	m = pod_cron_module_new("* * * * *");
	g_assert_nonnull(m);

	/* Immediately unref -- should not crash */
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent                            */
/* ------------------------------------------------------------------ */

static void
test_cron_module_multiple_instances(void)
{
	PodCronModule *a;
	PodCronModule *b;

	a = pod_cron_module_new("0 * * * *");
	b = pod_cron_module_new("30 * * * *");

	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true((gpointer)a != (gpointer)b);
	g_assert_true(G_OBJECT_TYPE(a) == G_OBJECT_TYPE(b));

	g_object_unref(a);
	g_object_unref(b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_cron_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_cron_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: constructor_params — cron module does not override, returns   */
/*       NULL with n_params == 0                                       */
/* ------------------------------------------------------------------ */

static void
test_cron_module_constructor_params(void)
{
	PodCronModule *m;
	const PodConstructorParamInfo *params;
	guint n;

	m = pod_cron_module_new("* * * * *");
	params = pod_module_get_constructor_params(POD_MODULE(m), &n);

	/* The schedule is per pod, so it is declared as a constructor param. */
	g_assert_nonnull(params);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpstr(params[0].name, ==, "cron_expression");
	g_assert_true(params[0].required);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


/* ------------------------------------------------------------------ */
/* Per-pod instances                                                   */
/*                                                                     */
/* Each pod must carry its own configuration. The module did not        */
/* override create_instance, so the base class default discarded the    */
/* constructor argument and every pod shared one value for the whole    */
/* runtime.                                                             */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_arg(void)
{
    PodCronModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_cron_module_new("* * * * *");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("0 3 * * *"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "cron-expression", &val, NULL);
    g_assert_cmpstr(val, ==, "0 3 * * *");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_are_independent(void)
{
    PodCronModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_cron_module_new("* * * * *");

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("0 3 * * *"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("0 30 * * *"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "cron-expression", &va, NULL);
    g_object_get(b, "cron-expression", &vb, NULL);

    g_assert_cmpstr(va, ==, "0 3 * * *");
    g_assert_cmpstr(vb, ==, "0 30 * * *");
    g_assert_true(a != b);

    g_free(va);
    g_free(vb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* ------------------------------------------------------------------ */
/* Cron field vocabulary                                               */
/*                                                                     */
/* parse_cron_field() used strtol(), which stops at the first          */
/* character it cannot read and reports success. So "*" then "/6"      */
/* parsed as 0, "1-5" as 1 and "1,15" as 1 -- a six-hourly schedule    */
/* validated, simulated, and then ran once a day at midnight with      */
/* nothing anywhere saying so.                                         */
/* ------------------------------------------------------------------ */

/*
 * A bitmask of exactly the listed values, so a test can state the whole
 * set a field expands to rather than spot-checking one bit -- a check
 * for "bit 6 is set" passes just as happily on a field that set every
 * bit there is.
 */
static guint64
mask_of(const gint *values, gsize n)
{
    guint64 mask = 0;
    gsize   i;

    for (i = 0; i < n; i++)
        mask |= G_GUINT64_CONSTANT(1) << values[i];

    return mask;
}

static CronFields
parse_ok(const gchar *expr)
{
    CronFields  fields;
    gchar      *reason = NULL;

    g_assert_true(parse_cron_expression(expr, &fields, &reason));
    g_assert_null(reason);

    return fields;
}

/* Builds a struct tm with tm_wday filled in, which is what mktime is for. */
static struct tm
make_tm(gint year, gint month, gint day, gint hour, gint minute)
{
    struct tm t;

    memset(&t, 0, sizeof(t));
    t.tm_year  = year - 1900;
    t.tm_mon   = month - 1;
    t.tm_mday  = day;
    t.tm_hour  = hour;
    t.tm_min   = minute;
    t.tm_isdst = -1;

    mktime(&t);

    return t;
}

static void
test_cron_parse_step(void)
{
    static const gint expected[] = { 0, 6, 12, 18 };
    CronFields fields;

    fields = parse_ok("0 */6 * * *");

    g_assert_cmpuint((guint64)fields.hours, ==,
                     mask_of(expected, G_N_ELEMENTS(expected)));

    /* The old parser answered 0 here, which is a schedule of its own. */
    g_assert_cmpuint((guint64)fields.hours, !=, G_GUINT64_CONSTANT(1));
}

static void
test_cron_parse_range(void)
{
    static const gint expected[] = { 1, 2, 3, 4, 5 };
    CronFields fields;

    fields = parse_ok("0 9 * * 1-5");

    g_assert_cmpuint((guint64)fields.weekdays, ==,
                     mask_of(expected, G_N_ELEMENTS(expected)));

    /* The old parser answered 1: Monday, and no other weekday. */
    g_assert_cmpuint((guint64)fields.weekdays, !=, G_GUINT64_CONSTANT(1) << 1);
}

static void
test_cron_parse_list(void)
{
    static const gint expected[] = { 1, 15 };
    CronFields fields;

    fields = parse_ok("0 0 1,15 * *");

    g_assert_cmpuint((guint64)fields.days, ==,
                     mask_of(expected, G_N_ELEMENTS(expected)));

    /* The old parser answered 1: the first of the month only. */
    g_assert_cmpuint((guint64)fields.days, !=, G_GUINT64_CONSTANT(1) << 1);
}

static void
test_cron_parse_range_step(void)
{
    static const gint expected[] = { 1, 3, 5 };
    CronFields fields;

    fields = parse_ok("0 1-5/2 * * *");

    g_assert_cmpuint((guint64)fields.hours, ==,
                     mask_of(expected, G_N_ELEMENTS(expected)));
}

/*
 * A range that wraps round the end of the field, with a step. The step
 * restarts at the bottom rather than carrying its phase over the turn,
 * so 23-4/2 is 23, then 0, 2, 4.
 */
static void
test_cron_parse_wrapped_step(void)
{
    static const gint expected[] = { 23, 0, 2, 4 };
    CronFields fields;

    fields = parse_ok("0 23-4/2 * * *");

    g_assert_cmpuint((guint64)fields.hours, ==,
                     mask_of(expected, G_N_ELEMENTS(expected)));
}

/* "5/15" is cron's spelling of "5-59/15", not of the single value 5. */
static void
test_cron_parse_bare_step(void)
{
    static const gint expected[] = { 5, 20, 35, 50 };
    CronFields fields;

    fields = parse_ok("5/15 * * * *");

    g_assert_cmpuint(fields.minutes, ==,
                     mask_of(expected, G_N_ELEMENTS(expected)));
}

/* 7 is Sunday's other spelling, and 0-7 is every day rather than one. */
static void
test_cron_parse_sunday_is_also_seven(void)
{
    static const gint friday_to_sunday[] = { 5, 6, 0 };
    static const gint every_day[] = { 0, 1, 2, 3, 4, 5, 6 };
    CronFields fields;

    fields = parse_ok("0 0 * * 7");
    g_assert_cmpuint((guint64)fields.weekdays, ==, G_GUINT64_CONSTANT(1));

    fields = parse_ok("0 0 * * 5-7");
    g_assert_cmpuint((guint64)fields.weekdays, ==,
                     mask_of(friday_to_sunday, G_N_ELEMENTS(friday_to_sunday)));

    fields = parse_ok("0 0 * * 0-7");
    g_assert_cmpuint((guint64)fields.weekdays, ==,
                     mask_of(every_day, G_N_ELEMENTS(every_day)));
}

/*
 * A run of spaces is one separator. The old split was on a single
 * space and accepted five fields OR MORE, so one stray space shifted
 * every field one place to the right and the schedule still ran.
 */
static void
test_cron_parse_collapses_whitespace(void)
{
    CronFields spaced;
    CronFields plain;

    spaced = parse_ok("0   9 \t* * 1-5");
    plain  = parse_ok("0 9 * * 1-5");

    g_assert_cmpuint(spaced.minutes, ==, plain.minutes);
    g_assert_cmpuint((guint64)spaced.hours, ==, (guint64)plain.hours);
    g_assert_cmpuint((guint64)spaced.weekdays, ==, (guint64)plain.weekdays);
}

/*
 * Anything it cannot read is a refusal naming the field. "invalid cron
 * expression" sends somebody to re-read all five of them.
 */
static void
test_cron_parse_refuses_and_names_the_field(void)
{
    static const struct
    {
        const gchar *expression;
        const gchar *field;
    } cases[] = {
        { "x * * * *",      "minute"       },
        { "0 25 * * *",     "hour"         },
        { "0 * 0 * *",      "day-of-month" },
        { "0 * * 13 *",     "month"        },
        { "0 * * * mon",    "day-of-week"  },
        { "0 */0 * * *",    "hour"         },
        { "0 1-2-3 * * *",  "hour"         },
        { "0 1,,2 * * *",   "hour"         },
        { "0 1/2/3 * * *",  "hour"         }
    };
    gsize i;

    for (i = 0; i < G_N_ELEMENTS(cases); i++)
    {
        CronFields  fields;
        gchar      *reason = NULL;

        g_assert_false(parse_cron_expression(cases[i].expression, &fields,
                                             &reason));
        g_assert_nonnull(reason);
        g_assert_nonnull(strstr(reason, cases[i].field));
        g_free(reason);
    }
}

static void
test_cron_parse_refuses_wrong_field_count(void)
{
    CronFields  fields;
    gchar      *reason = NULL;

    g_assert_false(parse_cron_expression("0 * * *", &fields, &reason));
    g_assert_nonnull(reason);
    g_assert_nonnull(strstr(reason, "five"));
    g_free(reason);

    reason = NULL;
    g_assert_false(parse_cron_expression("0 * * * * *", &fields, &reason));
    g_assert_nonnull(reason);
    g_free(reason);
}

/* ------------------------------------------------------------------ */
/* The day fields are an OR, and only when both are restricted          */
/*                                                                     */
/* Cron's oldest oddity: "0 0 13 * 5" is the thirteenth AND every       */
/* Friday, not Friday the thirteenth. A scheduler that gets this        */
/* backwards is wrong in a way nobody notices until the month a         */
/* routine did not run.                                                 */
/* ------------------------------------------------------------------ */

static void
test_cron_day_fields_are_or(void)
{
    CronFields fields;
    struct tm  thirteenth;
    struct tm  friday;
    struct tm  neither;

    fields = parse_ok("0 0 13 * 5");

    /* August 2026: the 13th is a Thursday, the 7th a Friday. */
    thirteenth = make_tm(2026, 8, 13, 0, 0);
    friday     = make_tm(2026, 8, 7, 0, 0);
    neither    = make_tm(2026, 8, 6, 0, 0);

    g_assert_cmpint(thirteenth.tm_wday, ==, 4);
    g_assert_cmpint(friday.tm_wday, ==, 5);

    g_assert_true(cron_matches_now(&fields, &thirteenth));
    g_assert_true(cron_matches_now(&fields, &friday));
    g_assert_false(cron_matches_now(&fields, &neither));
}

/* With one of the two at '*', the other one decides. */
static void
test_cron_one_day_field_decides(void)
{
    CronFields by_day;
    CronFields by_weekday;
    struct tm  thirteenth;
    struct tm  friday;

    by_day     = parse_ok("0 0 13 * *");
    by_weekday = parse_ok("0 0 * * 5");

    thirteenth = make_tm(2026, 8, 13, 0, 0);
    friday     = make_tm(2026, 8, 7, 0, 0);

    g_assert_true(cron_matches_now(&by_day, &thirteenth));
    g_assert_false(cron_matches_now(&by_day, &friday));

    g_assert_true(cron_matches_now(&by_weekday, &friday));
    g_assert_false(cron_matches_now(&by_weekday, &thirteenth));
}

/* The headline case, stated as when it fires rather than as a bitmask. */
static void
test_cron_six_hourly_fires_four_times_a_day(void)
{
    CronFields fields;
    gint       hour;
    gint       fired = 0;

    fields = parse_ok("0 */6 * * *");

    for (hour = 0; hour < 24; hour++)
    {
        struct tm when = make_tm(2026, 8, 26, hour, 0);

        if (cron_matches_now(&fields, &when))
            fired++;
    }

    g_assert_cmpint(fired, ==, 4);
}

static void
test_cron_matches_only_the_named_minute(void)
{
    CronFields fields;
    struct tm  on_the_hour;
    struct tm  a_minute_later;

    fields = parse_ok("0 * * * *");

    on_the_hour    = make_tm(2026, 8, 26, 9, 0);
    a_minute_later = make_tm(2026, 8, 26, 9, 1);

    g_assert_true(cron_matches_now(&fields, &on_the_hour));
    g_assert_false(cron_matches_now(&fields, &a_minute_later));
}

/* ------------------------------------------------------------------ */
/* A refusal reaches the engine                                         */
/*                                                                     */
/* activate() only warns and the engine carries on, so a schedule that  */
/* did not parse must also stop the source starting -- otherwise it     */
/* polls once a second for ever against a set of bits that can never    */
/* match, which looks exactly like a schedule whose time has not come.  */
/* ------------------------------------------------------------------ */

static void
test_cron_activate_refuses_a_bad_field(void)
{
    PodCronModule *m;

    m = pod_cron_module_new("0 */6 * xyz *");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*month field*");
    g_assert_false(pod_module_activate(POD_MODULE(m)));
    g_test_assert_expected_messages();

    g_object_unref(m);
}

static void
test_cron_start_refuses_a_bad_schedule(void)
{
    PodCronModule *m;
    GError        *error = NULL;

    m = pod_cron_module_new("0 */6 * xyz *");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*month field*");
    g_assert_false(pod_module_activate(POD_MODULE(m)));
    g_test_assert_expected_messages();

    g_assert_false(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_nonnull(error);
    g_assert_nonnull(strstr(error->message, "month field"));

    g_error_free(error);
    g_object_unref(m);
}

static void
test_cron_start_accepts_a_step(void)
{
    PodCronModule *m;
    GError        *error = NULL;

    m = pod_cron_module_new("0 */6 * * *");

    g_assert_true(pod_module_activate(POD_MODULE(m)));
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m), NULL, &error));
    g_assert_no_error(error);

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_object_unref(m);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/cron-module/type-registration",
	                test_cron_module_type_registration);
	g_test_add_func("/cron-module/type-macro",
	                test_cron_module_type_macro);
	g_test_add_func("/cron-module/register",
	                test_cron_module_register);
	g_test_add_func("/cron-module/get-name",
	                test_cron_module_get_name);
	g_test_add_func("/cron-module/get-description",
	                test_cron_module_get_description);
	g_test_add_func("/cron-module/supported-events",
	                test_cron_module_supported_events);
	g_test_add_func("/cron-module/supported-events-count",
	                test_cron_module_supported_events_count);
	g_test_add_func("/cron-module/event-kind",
	                test_cron_module_event_kind);
	g_test_add_func("/cron-module/property-cron-expression",
	                test_cron_module_property_cron_expression);
	g_test_add_func("/cron-module/help-text",
	                test_cron_module_help_text);
	g_test_add_func("/cron-module/config-example",
	                test_cron_module_config_example);
	g_test_add_func("/cron-module/activate",
	                test_cron_module_activate);
	g_test_add_func("/cron-module/unref",
	                test_cron_module_unref);
	g_test_add_func("/cron-module/multiple-instances",
	                test_cron_module_multiple_instances);
	g_test_add_func("/cron-module/parent-type",
	                test_cron_module_parent_type);
	g_test_add_func("/cron-module/constructor-params",
	                test_cron_module_constructor_params);

	g_test_add_func("/cron-module/instance/keeps-ctor-arg",
	                test_instance_keeps_ctor_arg);
	g_test_add_func("/cron-module/instance/independent",
	                test_instances_are_independent);

	g_test_add_func("/cron-module/parse/step",
	                test_cron_parse_step);
	g_test_add_func("/cron-module/parse/range",
	                test_cron_parse_range);
	g_test_add_func("/cron-module/parse/list",
	                test_cron_parse_list);
	g_test_add_func("/cron-module/parse/range-step",
	                test_cron_parse_range_step);
	g_test_add_func("/cron-module/parse/wrapped-step",
	                test_cron_parse_wrapped_step);
	g_test_add_func("/cron-module/parse/bare-step",
	                test_cron_parse_bare_step);
	g_test_add_func("/cron-module/parse/sunday-is-also-seven",
	                test_cron_parse_sunday_is_also_seven);
	g_test_add_func("/cron-module/parse/collapses-whitespace",
	                test_cron_parse_collapses_whitespace);
	g_test_add_func("/cron-module/parse/refuses-and-names-the-field",
	                test_cron_parse_refuses_and_names_the_field);
	g_test_add_func("/cron-module/parse/refuses-wrong-field-count",
	                test_cron_parse_refuses_wrong_field_count);

	g_test_add_func("/cron-module/match/day-fields-are-or",
	                test_cron_day_fields_are_or);
	g_test_add_func("/cron-module/match/one-day-field-decides",
	                test_cron_one_day_field_decides);
	g_test_add_func("/cron-module/match/six-hourly",
	                test_cron_six_hourly_fires_four_times_a_day);
	g_test_add_func("/cron-module/match/only-the-named-minute",
	                test_cron_matches_only_the_named_minute);

	g_test_add_func("/cron-module/activate/refuses-a-bad-field",
	                test_cron_activate_refuses_a_bad_field);
	g_test_add_func("/cron-module/start/refuses-a-bad-schedule",
	                test_cron_start_refuses_a_bad_schedule);
	g_test_add_func("/cron-module/start/accepts-a-step",
	                test_cron_start_accepts_a_step);

	return g_test_run();
}
