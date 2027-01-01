/*
 * test-engine-dsl-rules.c - What a DSL rule promises, checked by running it
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * The parser tests see that a construct becomes the right tree. These
 * run the tree: an event is fired, and what the handlers were called
 * with is the assertion. Each one covers a part of the grammar that was
 * parsed and then not acted on.
 */

#include <glib/gstdio.h>
#include <malloc.h>
#include <podomation.h>

#include "pod-test-quiet.h"

/* ------------------------------------------------------------------ */
/* A source that fires on demand                                       */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_SRC (test_src_get_type())
G_DECLARE_FINAL_TYPE(TestSrc, test_src, TEST, SRC, PodModule)

struct _TestSrc
{
    PodModule parent_instance;
};

static gboolean
test_src_start(PodEventSource  *self,
               GMainContext    *context,
               GError         **error)
{
    (void)self;
    (void)context;
    (void)error;
    return TRUE;
}

static void
test_src_stop(PodEventSource *self)
{
    (void)self;
}

static PodEventKind
test_src_get_event_kind(PodEventSource *self)
{
    (void)self;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
test_src_get_supported_events(PodEventSource *self)
{
    static const gchar *events[] = { "*", NULL };

    (void)self;
    return events;
}

static void
test_src_iface_init(PodEventSourceInterface *iface)
{
    iface->start                = test_src_start;
    iface->stop                 = test_src_stop;
    iface->get_event_kind       = test_src_get_event_kind;
    iface->get_supported_events = test_src_get_supported_events;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestSrc, test_src, POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                                                    test_src_iface_init))

static const gchar *
test_src_get_name(PodModule *module)
{
    (void)module;
    return "src";
}

static const gchar *
test_src_get_description(PodModule *module)
{
    (void)module;
    return "Fires an event on demand";
}

static gboolean
test_src_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
test_src_deactivate(PodModule *module)
{
    (void)module;
}

static PodModule *
test_src_create_instance(PodModule   *self,
                         const gchar *constructor_name,
                         GPtrArray   *constructor_args)
{
    (void)self;
    (void)constructor_name;
    (void)constructor_args;
    return POD_MODULE(g_object_new(TEST_TYPE_SRC, NULL));
}

static void
test_src_class_init(TestSrcClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = test_src_get_name;
    module_class->get_description = test_src_get_description;
    module_class->activate        = test_src_activate;
    module_class->deactivate      = test_src_deactivate;
    module_class->create_instance = test_src_create_instance;
}

static void
test_src_init(TestSrc *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* A handler that writes down every call                               */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_REC (test_rec_get_type())
G_DECLARE_FINAL_TYPE(TestRec, test_rec, TEST, REC, PodModule)

struct _TestRec
{
    PodModule  parent_instance;
    gchar     *name;
    GString   *log;          /* "handler(params) " for each call */
    GVariant  *last_params;  /* owned */
};

static const PodHandlerParamInfo rec_params[] = {
    { "first",  "string", "The first word",  TRUE },
    { "second", "string", "The second word", FALSE }
};

static gboolean
test_rec_handle_event(PodEventHandler  *handler,
                      const gchar      *event_name,
                      GVariant         *event_data,
                      GVariant         *params,
                      GVariant        **result)
{
    TestRec *self = TEST_REC(handler);

    (void)event_data;

    g_string_append(self->log, event_name);
    if (params != NULL)
    {
        gchar *text = g_variant_print(params, FALSE);

        g_string_append(self->log, text);
        g_free(text);
        g_clear_pointer(&self->last_params, g_variant_unref);
        self->last_params = g_variant_ref(params);
    }
    g_string_append_c(self->log, ' ');

    if (result != NULL)
    {
        GVariantDict dict;

        g_variant_dict_init(&dict, NULL);
        g_variant_dict_insert(&dict, "said", "s", event_name);
        *result = g_variant_dict_end(&dict);
    }

    return g_strcmp0(event_name, "boom") != 0;
}

static const gchar *const *
test_rec_get_supported_handlers(PodEventHandler *handler)
{
    static const gchar *handlers[] = { "*", NULL };

    (void)handler;
    return handlers;
}

static const PodHandlerParamInfo *
test_rec_get_handler_params(PodEventHandler *handler,
                            const gchar     *handler_name,
                            guint           *n_params)
{
    (void)handler;
    (void)handler_name;
    *n_params = G_N_ELEMENTS(rec_params);
    return rec_params;
}

static void
test_rec_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = test_rec_handle_event;
    iface->get_supported_handlers = test_rec_get_supported_handlers;
    iface->get_handler_params     = test_rec_get_handler_params;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestRec, test_rec, POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    test_rec_iface_init))

static const gchar *
test_rec_get_name(PodModule *module)
{
    return TEST_REC(module)->name;
}

static const gchar *
test_rec_get_description(PodModule *module)
{
    (void)module;
    return "Writes down every call";
}

static gboolean
test_rec_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
test_rec_deactivate(PodModule *module)
{
    (void)module;
}

static void
test_rec_finalize(GObject *object)
{
    TestRec *self = TEST_REC(object);

    g_free(self->name);
    g_string_free(self->log, TRUE);
    g_clear_pointer(&self->last_params, g_variant_unref);
    G_OBJECT_CLASS(test_rec_parent_class)->finalize(object);
}

static void
test_rec_class_init(TestRecClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    G_OBJECT_CLASS(klass)->finalize = test_rec_finalize;
    module_class->get_name          = test_rec_get_name;
    module_class->get_description   = test_rec_get_description;
    module_class->activate          = test_rec_activate;
    module_class->deactivate        = test_rec_deactivate;
}

static void
test_rec_init(TestRec *self)
{
    self->log = g_string_new(NULL);
}

/* ------------------------------------------------------------------ */
/* The bench: one engine, one recorder, and a stand-in for bash        */
/* ------------------------------------------------------------------ */

typedef struct {
    GMainContext *context;
    PodEngine    *engine;
    TestRec      *rec;    /* borrowed */
    TestRec      *bash;   /* borrowed */
} Bench;

static TestRec *
bench_add_recorder(Bench       *b,
                   const gchar *name)
{
    TestRec *rec = g_object_new(TEST_TYPE_REC, NULL);

    rec->name = g_strdup(name);
    g_assert_true(pod_module_manager_register(
        pod_engine_get_module_manager(b->engine), POD_MODULE(rec)));
    return rec;
}

static void
bench_parse(Bench       *b,
            const gchar *dsl)
{
    GError *error = NULL;

    pod_engine_parse_dsl(b->engine, dsl, &error);
    g_assert_no_error(error);
}

/* An engine with each of the @dsl programs parsed into it, running. */
static void
bench_init(Bench              *b,
           const gchar *const *dsl)
{
    GError *error = NULL;
    guint   i;

    b->context = g_main_context_new();
    g_main_context_push_thread_default(b->context);

    b->engine = pod_engine_new();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(b->engine),
                                           0);
    g_assert_true(pod_module_manager_register(
        pod_engine_get_module_manager(b->engine),
        POD_MODULE(g_object_new(TEST_TYPE_SRC, NULL))));
    b->rec  = bench_add_recorder(b, "rec");
    b->bash = bench_add_recorder(b, "bash");

    for (i = 0; dsl[i] != NULL; i++)
        bench_parse(b, dsl[i]);

    pod_engine_start_embedded(b->engine, &error);
    g_assert_no_error(error);
}

static void
bench_clear(Bench *b)
{
    pod_engine_stop(b->engine);
    g_object_unref(b->engine);
    g_main_context_pop_thread_default(b->context);
    g_main_context_unref(b->context);
}

/* Fires @event from pod @pod with the a{sv} written in @data. */
static void
bench_fire(Bench       *b,
           const gchar *pod,
           const gchar *event,
           const gchar *data)
{
    GVariant *payload = NULL;

    if (data != NULL)
        payload = g_variant_ref_sink(g_variant_new_parsed(data));

    g_signal_emit_by_name(
        pod_pod_get_source(pod_engine_get_pod(b->engine, pod)),
        "event-fired", event, payload);
    g_clear_pointer(&payload, g_variant_unref);
}

static void
assert_log(TestRec     *rec,
           const gchar *expected)
{
    g_assert_cmpstr(rec->log->str, ==, expected);
    g_string_truncate(rec->log, 0);
}

/* ------------------------------------------------------------------ */
/* where                                                               */
/* ------------------------------------------------------------------ */

/*
 * A guard of any shape decides. Only a single comparison used to reach
 * the running engine; a joined or negated one was parsed and dropped, and
 * the handler ran for every event.
 */
static void
test_guard_compound(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "s->on_x where event->a == \"1\" && event->b == \"1\" => rec->both();\n"
        "s->on_x where event->a == \"1\" || event->b == \"1\" => rec->any();\n"
        "s->on_x where !(event->a == \"1\") => rec->not_a();\n"
        "s->on_x where event->a == \"1\" => rec->one();\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);

    bench_fire(&b, "s", "on_x", "{'a': <'0'>, 'b': <'0'>}");
    assert_log(b.rec, "not_a ");
    bench_fire(&b, "s", "on_x", "{'a': <'1'>, 'b': <'0'>}");
    assert_log(b.rec, "any one ");
    bench_fire(&b, "s", "on_x", "{'a': <'1'>, 'b': <'1'>}");
    assert_log(b.rec, "both any one ");

    g_assert_cmpuint(pod_engine_get_stats(b.engine)->guards_evaluated,
                     ==, 12);
    g_assert_cmpuint(pod_engine_get_stats(b.engine)->guards_filtered,
                     ==, 6);

    bench_clear(&b);
}

/* The same inside a block, where the binding is made by another path. */
static void
test_guard_compound_nested(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "if event->go == \"y\" {\n"
        "    s->on_x where event->a == \"1\" && event->b == \"1\""
        " => rec->both();\n"
        "}\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x", "{'go': <'y'>, 'a': <'1'>, 'b': <'0'>}");
    assert_log(b.rec, "");
    bench_fire(&b, "s", "on_x", "{'go': <'y'>, 'a': <'1'>, 'b': <'1'>}");
    assert_log(b.rec, "both ");
    bench_clear(&b);
}

/* An inline body has a guard and an event name, like any handler. */
static void
test_guard_inline_body(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "s->on_x where event->a == \"1\" => bash { echo hi };\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x", "{'a': <'0'>}");
    assert_log(b.bash, "");
    bench_fire(&b, "s", "on_other", "{'a': <'1'>}");
    assert_log(b.bash, "");
    bench_fire(&b, "s", "on_x", "{'a': <'1'>}");
    g_assert_true(g_str_has_prefix(b.bash->log->str, "run_inline("));
    bench_clear(&b);
}

/*
 * An inline block runs for the event it was written after, whether or not
 * there is a where clause. A function call or an `if` in it names no
 * event, and used to run on every event of every pod.
 */
static void
test_guard_inline_block_event(void)
{
    static const gchar *const dsl[] = {
        "fn say(x) { rec->said(\"{x}\"); }\n"
        "pod s = src->new();\n"
        "pod t = src->new();\n"
        "s->on_x => sync {\n"
        "    say(\"fn\");\n"
        "    if event->a == \"1\" { say(\"if\"); }\n"
        "    rec->direct();\n"
        "};\n"
        "if event->a == \"1\" {\n"
        "    s->on_x => parallel { say(\"par\"); };\n"
        "}\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_y", "{'a': <'1'>}");
    assert_log(b.rec, "");
    bench_fire(&b, "t", "on_x", "{'a': <'1'>}");
    assert_log(b.rec, "");
    bench_fire(&b, "s", "on_x", "{'a': <'1'>}");
    assert_log(b.rec, "said('fn',) said('if',) direct said('par',) ");
    bench_clear(&b);
}

/* And so does an inline block, decided once for the whole block. */
static void
test_guard_inline_block(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "pod t = src->new();\n"
        "s->on_x where event->a == \"1\" => parallel {\n"
        "    rec->p1();\n"
        "    rec->p2();\n"
        "};\n"
        "s->on_x where event->a == \"1\" && event->b == \"1\" => sync {\n"
        "    rec->s1();\n"
        "};\n"
        "if event->go == \"y\" {\n"
        "    s->on_x where event->a == \"1\" => sync {\n"
        "        rec->n1();\n"
        "    };\n"
        "}\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x",
               "{'go': <'y'>, 'a': <'0'>, 'b': <'1'>}");
    assert_log(b.rec, "");
    bench_fire(&b, "s", "on_x",
               "{'go': <'n'>, 'a': <'1'>, 'b': <'0'>}");
    assert_log(b.rec, "p1 p2 ");
    bench_fire(&b, "s", "on_x",
               "{'go': <'y'>, 'a': <'1'>, 'b': <'1'>}");
    assert_log(b.rec, "p1 p2 s1 n1 ");
    bench_fire(&b, "t", "on_x",
               "{'go': <'y'>, 'a': <'1'>, 'b': <'1'>}");
    assert_log(b.rec, "");
    bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* Several programs in one engine                                      */
/* ------------------------------------------------------------------ */

/*
 * Every program parsed into an engine runs: there is one per automation
 * file. The last one with a variable, a block or a function in it used to
 * replace all the others, which were still listed as loaded. A failing
 * handler in one does not stop the next either.
 */
static void
test_programs_all_run(void)
{
    static const gchar *const dsl[] = {
        "var who = \"one\";\n"
        "pod a = src->new();\n"
        "a->on_x => rec->a(\"{who}\");\n",
        "pod b = src->new();\n"
        "b->on_x => rec->b();\n",
        "pod c = src->new();\n"
        "if event->go == \"y\" {\n    c->on_x => rec->boom();\n}\n",
        "pod d = src->new();\n"
        "d->on_x => rec->d1() | rec->d2(\"{pipe->said}\");\n",
        "fn say(what) { rec->said(\"{what}\"); }\n"
        "pod e = src->new();\n"
        "if event->go == \"y\" {\n    say(\"hey\");\n}\n",
        NULL
    };
    PodTestQuiet q;
    Bench        b;
    gchar       *said;

    bench_init(&b, dsl);
    bench_fire(&b, "a", "on_x", "{'go': <'n'>}");
    assert_log(b.rec, "a('one',) ");
    bench_fire(&b, "b", "on_x", "{'go': <'n'>}");
    assert_log(b.rec, "b ");
    bench_fire(&b, "d", "on_x", "{'go': <'n'>}");
    assert_log(b.rec, "d1 d2('d1',) ");

    pod_test_quiet_begin(&q);
    bench_fire(&b, "c", "on_x", "{'go': <'y'>}");
    said = pod_test_quiet_end(&q);
    g_free(said);
    assert_log(b.rec, "boom said('hey',) ");
    bench_clear(&b);
}

/* What two programs both call by one name is each one's own. */
static void
test_programs_keep_their_names(void)
{
    static const gchar *const dsl[] = {
        "var who = \"one\";\n"
        "var only_first = \"1st\";\n"
        "fn say() { rec->one(\"{who}\"); }\n"
        "pod s = src->new();\n"
        "s->on_x => rec->a(\"{who}\");\n"
        "if event->call == \"y\" {\n    say();\n}\n",
        "var who = \"two\";\n"
        "fn say() { rec->two(\"{who}\"); }\n"
        "pod s = src->new();\n"
        "s->on_x => rec->b(\"{who} {only_first}\");\n"
        "if event->call == \"y\" {\n    say();\n}\n",
        NULL
    };
    Bench      b;
    GPtrArray *pods;
    GVariant  *data;

    bench_init(&b, dsl);
    pods = pod_engine_get_pods(b.engine);
    g_assert_cmpuint(pods->len, ==, 2);

    data = g_variant_ref_sink(g_variant_new_parsed("{'call': <'n'>}"));
    g_signal_emit_by_name(pod_pod_get_source(g_ptr_array_index(pods, 0)),
                          "event-fired", "on_x", data);
    assert_log(b.rec, "a('one',) ");
    g_signal_emit_by_name(pod_pod_get_source(g_ptr_array_index(pods, 1)),
                          "event-fired", "on_x", data);
    assert_log(b.rec, "b('two 1st',) ");
    g_variant_unref(data);

    bench_fire(&b, "s", "on_other", "{'call': <'y'>}");
    assert_log(b.rec, "one('one',) two('two',) ");
    bench_clear(&b);
}

/*
 * A pod another program declared may be bound to again, and once it is
 * removed the statements that named it do nothing -- also when a new pod
 * takes the name.
 */
static void
test_programs_shared_and_removed_pod(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "s->on_x => rec->plain();\n",
        "var v = \"1\";\n"
        "s->on_x => rec->walked(\"{v}\");\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x", "{'go': <'y'>}");
    assert_log(b.rec, "plain walked('1',) ");

    g_assert_true(pod_engine_remove_pod(b.engine, "s"));
    bench_parse(&b, "pod s = src->new();\ns->on_x => rec->again();\n");
    bench_fire(&b, "s", "on_x", "{'go': <'y'>}");
    assert_log(b.rec, "again ");
    bench_clear(&b);
}

/*
 * The name table borrows its keys from the pods, so the entry of a pod
 * goes before the pod does. It went after, which compared the name with
 * freed memory (VENTURE #1143). Only a build with ASAN=1 sees that; the
 * rest holds in any build. The pod's own string is as good a name to
 * remove it by as any.
 */
static void
test_programs_removed_pod_is_not_found(void)
{
    static const gchar *const dsl[] = {
        "pod first_source = src->new();\n"
        "pod second_source = src->new();\n",
        NULL
    };
    Bench   b;
    PodPod *second;

    bench_init(&b, dsl);

    g_assert_true(pod_engine_remove_pod(b.engine, "first_source"));
    g_assert_null(pod_engine_get_pod(b.engine, "first_source"));
    g_assert_false(pod_engine_remove_pod(b.engine, "first_source"));

    /* The other pod is left alone. */
    second = pod_engine_get_pod(b.engine, "second_source");
    g_assert_nonnull(second);
    g_assert_cmpuint(pod_engine_get_pods(b.engine)->len, ==, 1);

    g_assert_true(pod_engine_remove_pod(b.engine, pod_pod_get_name(second)));
    g_assert_null(pod_engine_get_pod(b.engine, "second_source"));
    g_assert_cmpuint(pod_engine_get_pods(b.engine)->len, ==, 0);
    bench_clear(&b);
}

/*
 * A function runs as part of the program that declared it, whoever calls
 * it: the helper and the variable it names are its own program's, also
 * when the caller has some of the same name.
 */
static void
test_programs_function_keeps_its_program(void)
{
    static const gchar *const dsl[] = {
        "var who = \"lib\";\n"
        "fn helper() { rec->lib(\"{who}\"); }\n"
        "fn shared(x) { helper(); rec->shared(\"{who} {x}\"); }\n",
        "var who = \"caller\";\n"
        "fn helper() { rec->wrong(); }\n"
        "pod s = src->new();\n"
        "if event->go == \"y\" {\n    shared(\"{who}\");\n    helper();\n}\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x", "{'go': <'y'>}");
    assert_log(b.rec, "lib('lib',) shared('lib caller',) wrong ");
    bench_clear(&b);
}

/*
 * A program that is refused leaves nothing that acts behind. Its bindings used to
 * stay on the pods, where the handler that could not be found was looked
 * for again by every later parse, which failed for it.
 */
static void
test_programs_refused_leaves_nothing(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\ns->on_x => rec->plain();\n",
        NULL
    };
    static const gchar *const bad[] = {
        "s->on_x => rec->half();\ns->on_x => nosuch->thing();\n",
        "pod s = src->new();\ns->on_x => nosuch->thing();\n",
        "pod u = src->new();\nif event->a == \"1\" {\n"
        "    s->on_x => rec->boom() circuit_breaker(threshold: 1);\n"
        "    nopod->on_x => rec->x();\n}\n",
        "s->on_x => rec->half();\n"
        "s->on_x => rec->half() circuit_breaker(threshold: 1);\n"
        "s->on_x => retry(1) {\n    s->on_x => rec->half();\n"
        "} on_failure => nosuch->thing();\n",
        "pod rec = src->new();\ns->on_x => nosuch->thing();\n"
    };
    Bench  b;
    PodPod *pod;
    guint  i;

    bench_init(&b, dsl);
    pod = pod_engine_get_pod(b.engine, "s");

    for (i = 0; i < G_N_ELEMENTS(bad); i++)
    {
        g_autoptr(GError) error = NULL;

        g_assert_false(pod_engine_parse_dsl(b.engine, bad[i], &error));
        g_assert_nonnull(error);
        g_assert_true(pod_engine_get_pod(b.engine, "s") == pod);
        g_assert_cmpuint(pod_engine_get_pods(b.engine)->len, <=, 2);
        bench_fire(&b, "s", "on_x", "{'a': <'1'>}");
        assert_log(b.rec, "plain ");
    }

    bench_parse(&b, "var v = \"1\";\ns->on_x => rec->later(\"{v}\");\n");
    g_assert_cmpuint(pod_engine_get_pods(b.engine)->len, ==, 1);
    bench_fire(&b, "s", "on_x", "{'a': <'1'>}");
    assert_log(b.rec, "plain later('1',) ");
    bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* Named arguments                                                     */
/* ------------------------------------------------------------------ */

/* `name: "value"` means the same wherever a handler call can be written. */
static void
test_named_arguments_everywhere(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "fn say(what) { rec->in_fn(second: \"2\", first: \"{what}\"); }\n"
        "s->on_x => rec->top(first: \"a\")\n"
        "  | rec->stage(second: \"b\", first: \"{pipe->said}\");\n"
        "s->on_x => parallel { rec->par(first: \"c\"); };\n"
        "if event->go == \"y\" {\n    say(\"d\");\n}\n",
        NULL
    };
    Bench b;

    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x", "{'go': <'y'>}");
    assert_log(b.rec, "top('a', '') stage('top', 'b') par('c', '') "
                      "in_fn('d', '2') ");
    bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* Circuit breakers inside blocks                                      */
/* ------------------------------------------------------------------ */

static void
test_circuit_breaker_in_blocks(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "if event->block == \"if\" {\n"
        "    s->on_x => rec->boom() circuit_breaker(threshold: 2,"
        " reset: \"1h\");\n"
        "}\n"
        "if event->block == \"try\" {\n"
        "    try {\n"
        "        s->on_x => rec->boom() circuit_breaker(threshold: 2,"
        " reset: \"1h\");\n"
        "    } on_error {\n        wait \"0ms\";\n    };\n"
        "}\n"
        "if event->block == \"foreach\" {\n"
        "    foreach i in event->list {\n"
        "        s->on_x => rec->boom() circuit_breaker(threshold: 2,"
        " reset: \"1h\");\n"
        "    };\n"
        "}\n",
        NULL
    };
    static const gchar *const events[] = {
        "{'block': <'if'>}", "{'block': <'try'>}",
        "{'block': <'foreach'>, 'list': <'one'>}"
    };
    Bench b;
    guint i;

    bench_init(&b, dsl);
    /* Not the pod's own failure limit, which would stop it as well. */
    pod_config_set_pod_failure_threshold(pod_engine_get_config(b.engine),
                                         1000);

    for (i = 0; i < G_N_ELEMENTS(events); i++)
    {
        PodTestQuiet q;
        gchar       *said;
        guint        n;

        pod_test_quiet_begin(&q);
        for (n = 0; n < 6; n++)
            bench_fire(&b, "s", "on_x", events[i]);
        said = pod_test_quiet_end(&q);
        g_free(said);
        assert_log(b.rec, "boom boom ");
    }

    g_assert_cmpuint(
        pod_engine_get_stats(b.engine)->circuit_breaker_rejections, ==, 12);
    bench_clear(&b);
}

/* ------------------------------------------------------------------ */
/* What an event leaves behind                                         */
/* ------------------------------------------------------------------ */

#define LEAK_TEXT_SIZE (200 * 1024)
#define LEAK_EVENTS    (20)

/*
 * Fires @event @LEAK_EVENTS times and fails if the heap grew by anything
 * like one text per event. Under ASan mallinfo2() answers nothing and the
 * leak checker makes the same statement at exit.
 */
static void
assert_no_growth(Bench       *b,
                 const gchar *event,
                 GVariant    *data)
{
    PodModule       *source = pod_pod_get_source(
                                  pod_engine_get_pod(b->engine, "s"));
    struct mallinfo2 before;
    struct mallinfo2 after;
    guint            i;

    for (i = 0; i < LEAK_EVENTS + 2; i++)
    {
        /* The first two size the recorder's own buffers. */
        if (i == 2)
            before = mallinfo2();
        g_signal_emit_by_name(source, "event-fired", event, data);
        g_assert_cmpuint(b->rec->log->len + b->bash->log->len, >, 0);
        g_string_truncate(b->rec->log, 0);
        g_string_truncate(b->bash->log, 0);
    }
    after = mallinfo2();

    g_assert_cmpuint(after.uordblks + after.hblkhd, <,
                     before.uordblks + before.hblkhd +
                     LEAK_EVENTS * LEAK_TEXT_SIZE / 4);
}

static void
test_event_leaves_nothing(void)
{
    gchar *filler = g_strnfill(LEAK_TEXT_SIZE, 'x');
    gchar *script = g_strdup_printf(
        "pod s = src->new();\n"
        "s->on_inline => bash { %s };\n"
        "fn say() { rec->said(\"%s\"); }\n"
        "if event->go == \"fn\" {\n    say();\n}\n"
        "if event->go == \"foreach\" {\n"
        "    foreach i in event->list {\n"
        "        s->on_loop => rec->item();\n    };\n}\n"
        "if event->go == \"switch\" {\n"
        "    switch event->list {\n"
        "        case \"no\" { s->on_loop => rec->item(); }\n"
        "        default { s->on_loop => rec->other(); }\n    };\n}\n",
        filler, filler);
    const gchar *dsl[2] = { NULL, NULL };
    static const gchar *const kinds[] = { "fn", "foreach", "switch" };
    Bench b;
    guint i;

    dsl[0] = script;
    bench_init(&b, dsl);

    {
        GVariant *data = g_variant_ref_sink(
            g_variant_new_parsed("{'go': <'no'>}"));

        assert_no_growth(&b, "on_inline", data);
        g_variant_unref(data);
    }

    for (i = 0; i < G_N_ELEMENTS(kinds); i++)
    {
        GVariant *data = g_variant_ref_sink(g_variant_new_parsed(
            "{'go': <%s>, 'list': <%s>}", kinds[i], filler));

        assert_no_growth(&b, "on_loop", data);
        g_variant_unref(data);
    }

    bench_clear(&b);
    g_free(script);
    g_free(filler);
}

/* ------------------------------------------------------------------ */
/* Includes                                                            */
/* ------------------------------------------------------------------ */

/* Two files may share a third; one that comes back to itself may not. */
static void
test_include_diamond(void)
{
    g_autofree gchar  *dir = NULL;
    g_autofree gchar  *base = NULL;
    g_autofree gchar  *left = NULL;
    g_autofree gchar  *right = NULL;
    g_autofree gchar  *loop = NULL;
    g_autofree gchar  *base_text = NULL;
    g_autofree gchar  *left_text = NULL;
    g_autofree gchar  *right_text = NULL;
    g_autofree gchar  *loop_text = NULL;
    g_autofree gchar  *top = NULL;
    g_autoptr(GError)  error = NULL;
    const gchar       *dsl[2] = { NULL, NULL };
    Bench              b;

    dir = g_dir_make_tmp("pod-include-XXXXXX", NULL);
    base = g_build_filename(dir, "base.pod", NULL);
    left = g_build_filename(dir, "left.pod", NULL);
    right = g_build_filename(dir, "right.pod", NULL);
    loop = g_build_filename(dir, "loop.pod", NULL);

    base_text = g_strdup("pod s = src->new();\ns->on_x => rec->base();\n");
    left_text = g_strdup_printf(
        "include \"%s\";\ns->on_x => rec->left();\n", base);
    right_text = g_strdup_printf(
        "include \"%s\";\ns->on_x => rec->right();\n", base);
    loop_text = g_strdup_printf("include \"%s\";\n", loop);
    g_file_set_contents(base, base_text, -1, NULL);
    g_file_set_contents(left, left_text, -1, NULL);
    g_file_set_contents(right, right_text, -1, NULL);
    g_file_set_contents(loop, loop_text, -1, NULL);

    top = g_strdup_printf("include \"%s\";\ninclude \"%s\";\n", left, right);
    dsl[0] = top;
    bench_init(&b, dsl);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    assert_log(b.rec, "base left right ");

    g_assert_false(pod_engine_parse_dsl(b.engine, loop_text, &error));
    g_assert_nonnull(error);
    g_assert_nonnull(strstr(error->message, "cycle"));
    bench_clear(&b);

    g_unlink(base);
    g_unlink(left);
    g_unlink(right);
    g_unlink(loop);
    g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* Configuration                                                       */
/* ------------------------------------------------------------------ */

/* $( ) follows the config of the engine it runs in, lenient and strict. */
static void
test_config_shell_settings(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\n"
        "s->on_x => rec->out(\"$(echo RAN)\");\n",
        NULL
    };
    g_autoptr(GError) error = NULL;
    Bench             b;
    Bench             other;
    PodTestQuiet      q;
    g_autofree gchar *said = NULL;

    bench_init(&b, dsl);
    bench_init(&other, dsl);

    g_assert_true(pod_config_load_from_string(
        pod_engine_get_config(b.engine),
        "modules:\n  shell:\n    executable: /bin/echo\n    flag: ECHOED\n",
        &error));
    g_assert_no_error(error);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    assert_log(b.rec, "out('ECHOED echo RAN',) ");

    g_assert_true(pod_config_load_from_string(
        pod_engine_get_config(b.engine),
        "modules:\n  shell:\n    enabled: false\n", &error));
    g_assert_no_error(error);
    pod_test_quiet_begin(&q);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    said = pod_test_quiet_end(&q);
    assert_log(b.rec, "out('',) ");
    g_assert_nonnull(strstr(said, "disabled"));

    /* The engine beside it keeps its own. */
    bench_fire(&other, "s", "on_x", "@a{sv} {}");
    assert_log(other.rec, "out('RAN',) ");

    pod_config_get_default()->modules.shell.enabled = TRUE;
    bench_clear(&other);
    bench_clear(&b);
}

/* A reload reads the file again, and one that fails changes nothing. */
static void
test_config_reload(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\nvar v = \"{greeting}\";\n"
        "s->on_x => rec->out(\"{v}\");\n",
        NULL
    };
    g_autofree gchar  *dir = NULL;
    g_autofree gchar  *path = NULL;
    g_autoptr(GError)  error = NULL;
    PodConfig         *config;
    Bench              b;

    dir = g_dir_make_tmp("pod-reload-XXXXXX", NULL);
    path = g_build_filename(dir, "config.yaml", NULL);
    g_file_set_contents(path, "engine:\n  log_level: debug\n"
                              "variables:\n  global:\n"
                              "    greeting: one\n", -1, NULL);

    bench_init(&b, dsl);
    config = pod_engine_get_config(b.engine);
    g_assert_true(pod_config_load_from_file(config, path, &error));
    g_assert_no_error(error);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    assert_log(b.rec, "out('one',) ");

    g_file_set_contents(path, "engine:\n  log_level: debug\n"
                              "variables:\n  global:\n"
                              "    greeting: two\n", -1, NULL);
    g_assert_true(pod_engine_reload_config(b.engine, &error));
    g_assert_no_error(error);
    g_assert_cmpstr(pod_config_get_path(config), ==, path);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    assert_log(b.rec, "out('two',) ");

    g_file_set_contents(path, "- not\n- a config\n", -1, NULL);
    g_assert_false(pod_engine_reload_config(b.engine, &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_assert_cmpstr(pod_config_get_log_level(config), ==, "debug");
    g_assert_cmpstr(pod_config_get_path(config), ==, path);

    g_unlink(path);
    g_assert_false(pod_engine_reload_config(b.engine, &error));
    g_assert_nonnull(error);
    g_assert_cmpstr(pod_config_get_path(config), ==, path);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    assert_log(b.rec, "out('two',) ");

    bench_clear(&b);
    g_rmdir(dir);
}

static void
count_dispatched(PodEngine   *engine,
                 const gchar *pod_name,
                 const gchar *event_name,
                 GVariant    *event_data,
                 gpointer     user_data)
{
    (void)engine;
    (void)pod_name;
    (void)event_name;
    (void)event_data;
    (*(guint *)user_data)++;
}

/* The later stages of a pipe belong to the walk, as its first does: the
 * pod is not taken for one with plain bindings of its own. */
static void
test_programs_pipe_is_walked(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\npod t = src->new();\n"
        "s->on_x => rec->one() | rec->two();\n"
        "if event->a == \"1\" {\n"
        "    t->on_x => rec->three() | rec->four();\n}\n",
        NULL
    };
    guint n = 0;
    Bench b;

    bench_init(&b, dsl);
    g_signal_connect(b.engine, "event-dispatched",
                     G_CALLBACK(count_dispatched), &n);
    bench_fire(&b, "s", "on_x", "{'a': <'1'>}");
    bench_fire(&b, "t", "on_x", "{'a': <'1'>}");
    assert_log(b.rec, "one two three four ");
    g_assert_cmpuint(n, ==, 0);
    bench_clear(&b);
}

static PodEngine *reload_engine;  /* borrowed */

/* The error of the first reload asked for from inside a handler. */
static void
reload_in_handler_cb(GError      **error,
                     const gchar  *module,
                     const gchar  *handler,
                     gint64        took_us,
                     PodEngine    *engine)
{
    (void)module;
    (void)handler;
    (void)took_us;
    (void)engine;
    if (*error == NULL)
        g_assert_false(pod_engine_reload_config(reload_engine, error));
}

/* A reload refused because a handler is still running changes nothing. */
static void
test_config_reload_refused(void)
{
    static const gchar *const dsl[] = {
        "pod s = src->new();\nvar v = \"1\";\n"
        "s->on_x => rec->out(\"{v}\");\n",
        NULL
    };
    g_autofree gchar  *dir = g_dir_make_tmp("pod-reload-XXXXXX", NULL);
    g_autofree gchar  *path = g_build_filename(dir, "config.yaml", NULL);
    g_autoptr(GError)  error = NULL;
    PodConfig         *config;
    Bench              b;

    g_file_set_contents(path, "engine:\n  log_level: debug\n", -1, NULL);
    bench_init(&b, dsl);
    config = pod_engine_get_config(b.engine);
    g_assert_true(pod_config_load_from_file(config, path, NULL));
    g_file_set_contents(path, "engine:\n  log_level: error\n", -1, NULL);

    reload_engine = b.engine;
    g_signal_connect_swapped(b.engine, "handler-completed",
                             G_CALLBACK(reload_in_handler_cb), &error);
    bench_fire(&b, "s", "on_x", "@a{sv} {}");
    assert_log(b.rec, "out('1',) ");
    g_assert_error(error, POD_ERROR, POD_ERROR_RELOAD_FAILED);
    g_assert_cmpstr(pod_config_get_log_level(config), ==, "debug");

    bench_clear(&b);
    g_unlink(path);
    g_rmdir(dir);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/engine-dsl/guard/compound", test_guard_compound);
    g_test_add_func("/engine-dsl/guard/compound-nested",
                    test_guard_compound_nested);
    g_test_add_func("/engine-dsl/guard/inline-body",
                    test_guard_inline_body);
    g_test_add_func("/engine-dsl/guard/inline-block-event",
                    test_guard_inline_block_event);
    g_test_add_func("/engine-dsl/guard/inline-block",
                    test_guard_inline_block);
    g_test_add_func("/engine-dsl/programs/all-run", test_programs_all_run);
    g_test_add_func("/engine-dsl/programs/keep-their-names",
                    test_programs_keep_their_names);
    g_test_add_func("/engine-dsl/programs/shared-and-removed-pod",
                    test_programs_shared_and_removed_pod);
    g_test_add_func("/engine-dsl/programs/removed-pod-is-not-found",
                    test_programs_removed_pod_is_not_found);
    g_test_add_func("/engine-dsl/programs/function-keeps-its-program",
                    test_programs_function_keeps_its_program);
    g_test_add_func("/engine-dsl/programs/refused-leaves-nothing",
                    test_programs_refused_leaves_nothing);
    g_test_add_func("/engine-dsl/named-arguments/everywhere",
                    test_named_arguments_everywhere);
    g_test_add_func("/engine-dsl/circuit-breaker/in-blocks",
                    test_circuit_breaker_in_blocks);
    g_test_add_func("/engine-dsl/leaks/event-leaves-nothing",
                    test_event_leaves_nothing);
    g_test_add_func("/engine-dsl/include/diamond", test_include_diamond);
    g_test_add_func("/engine-dsl/config/shell-settings",
                    test_config_shell_settings);
    g_test_add_func("/engine-dsl/config/reload", test_config_reload);
    g_test_add_func("/engine-dsl/config/reload-refused",
                    test_config_reload_refused);
    g_test_add_func("/engine-dsl/programs/pipe-is-walked",
                    test_programs_pipe_is_walked);

    return g_test_run();
}
