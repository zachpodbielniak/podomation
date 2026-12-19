/*
 * test-dsl-parallel.c - Unit tests for parallel block parsing
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_parallel_two_bindings(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);
    g_assert_nonnull(stmt->parallel_block);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 2);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_parallel_single_binding(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "    api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 1);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_parallel_empty_block(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 0);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

static void
test_parallel_with_retry_inside(void)
{
    PodDslParser *parser;
    PodDslProgram *program;
    PodDslStatement *stmt;
    PodDslParallelBlock *parallel;
    PodDslStatement *inner_stmt;
    GError *error = NULL;
    const gchar *src =
        "parallel {\n"
        "    retry(2, backoff: \"exponential\") {\n"
        "        api->on_get(\"/a\") => network->fetch(\"url1\");\n"
        "    };\n"
        "    api->on_get(\"/b\") => network->fetch(\"url2\");\n"
        "};";

    parser = pod_dsl_parser_new();
    program = pod_dsl_parser_parse(parser, src, &error);
    g_assert_no_error(error);
    g_assert_nonnull(program);
    g_assert_cmpuint(program->statements->len, >=, 1);

    stmt = g_ptr_array_index(program->statements, 0);
    g_assert_cmpint(stmt->kind, ==, POD_DSL_STMT_PARALLEL);

    parallel = stmt->parallel_block;
    g_assert_nonnull(parallel->body_stmts);
    g_assert_cmpuint(parallel->body_stmts->len, ==, 2);

    /* First inner statement should be a retry block */
    inner_stmt = g_ptr_array_index(parallel->body_stmts, 0);
    g_assert_cmpint(inner_stmt->kind, ==, POD_DSL_STMT_RETRY);
    g_assert_nonnull(inner_stmt->retry_block);
    g_assert_cmpuint(inner_stmt->retry_block->policy->max_retries, ==, 2);

    pod_dsl_program_free(program);
    g_object_unref(parser);
}

/* ================================================================== */
/* Runtime: what a parallel block actually does                        */
/*                                                                     */
/* The block is about scope isolation and the join, not about threads: */
/* branches run one after another in declaration order, on the         */
/* dispatching thread. The engine's stats, circuit breakers, chain     */
/* store, tracer and every module's handle_event are single-threaded   */
/* by construction.                                                    */
/*                                                                     */
/* The order assertion is deliberate. The code used to carry a comment */
/* claiming GTask threads and a nested join loop, beside a `remaining` */
/* nothing read and a `par_loop` nothing ran -- and no test could tell */
/* the two apart. This one can: a concurrent implementation cannot     */
/* guarantee this order, so making the block concurrent will fail here */
/* rather than quietly disagreeing with the documentation.             */
/* ================================================================== */

#define TEST_TYPE_PAR_SOURCE (test_par_source_get_type())

G_DECLARE_FINAL_TYPE(TestParSource, test_par_source,
                     TEST, PAR_SOURCE, PodModule)

struct _TestParSource
{
    PodModule parent_instance;
};

static gboolean
par_source_start(PodEventSource *self, GMainContext *context, GError **error)
{
    (void)self; (void)context; (void)error;
    return TRUE;
}

static void
par_source_stop(PodEventSource *self)
{
    (void)self;
}

static PodEventKind
par_source_kind(PodEventSource *self)
{
    (void)self;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
par_source_events(PodEventSource *self)
{
    static const gchar *events[] = { "*", NULL };
    (void)self;
    return events;
}

static void
test_par_source_iface_init(PodEventSourceInterface *iface)
{
    iface->start                = par_source_start;
    iface->stop                 = par_source_stop;
    iface->get_event_kind       = par_source_kind;
    iface->get_supported_events = par_source_events;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestParSource, test_par_source,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                                                    test_par_source_iface_init))

static const gchar *
par_source_name(PodModule *m) { (void)m; return "par_source"; }

static const gchar *
par_source_desc(PodModule *m) { (void)m; return "Fires on demand"; }

static gboolean
par_source_activate(PodModule *m) { (void)m; return TRUE; }

static void
par_source_deactivate(PodModule *m) { (void)m; }

static PodModule *
par_source_create(PodModule *self, const gchar *ctor, GPtrArray *args)
{
    (void)self; (void)ctor; (void)args;
    return POD_MODULE(g_object_new(TEST_TYPE_PAR_SOURCE, NULL));
}

static void
test_par_source_class_init(TestParSourceClass *klass)
{
    PodModuleClass *mc = POD_MODULE_CLASS(klass);

    mc->get_name        = par_source_name;
    mc->get_description = par_source_desc;
    mc->activate        = par_source_activate;
    mc->deactivate      = par_source_deactivate;
    mc->create_instance = par_source_create;
}

static void
test_par_source_init(TestParSource *self) { (void)self; }

/* A handler that writes down the order it was called in. */

#define TEST_TYPE_PAR_HANDLER (test_par_handler_get_type())

G_DECLARE_FINAL_TYPE(TestParHandler, test_par_handler,
                     TEST, PAR_HANDLER, PodModule)

struct _TestParHandler
{
    PodModule  parent_instance;
    GString   *order;
};

static gboolean
par_handler_handle_event(PodEventHandler  *handler,
                         const gchar      *event_name,
                         GVariant         *event_data,
                         GVariant         *params,
                         GVariant        **result)
{
    TestParHandler *self = TEST_PAR_HANDLER(handler);

    (void)event_data;

    if (self->order->len > 0)
        g_string_append_c(self->order, ',');
    g_string_append(self->order, event_name);

    /*
     * The first argument too, so the join is asserted and not just the
     * order: "{one->who}/{three->who}" can only interpolate if both
     * branch scopes merged back before this statement ran.
     */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *first = g_variant_get_child_value(params, 0);

        if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
            g_string_append_printf(self->order, "(%s)",
                                   g_variant_get_string(first, NULL));

        g_variant_unref(first);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "who",
                              g_variant_new_string(event_name));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static const gchar *const *
par_handler_supported(PodEventHandler *handler)
{
    static const gchar *handlers[] = { "*", NULL };
    (void)handler;
    return handlers;
}

static void
test_par_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = par_handler_handle_event;
    iface->get_supported_handlers = par_handler_supported;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestParHandler, test_par_handler,
                              POD_TYPE_MODULE,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    test_par_handler_iface_init))

static const gchar *
par_handler_name(PodModule *m) { (void)m; return "par_handler"; }

static const gchar *
par_handler_desc(PodModule *m) { (void)m; return "Records call order"; }

static gboolean
par_handler_activate(PodModule *m) { (void)m; return TRUE; }

static void
par_handler_deactivate(PodModule *m) { (void)m; }

/* The handler owns its record; without this it leaked (VENTURE #732). */
static void
test_par_handler_finalize(GObject *object)
{
    TestParHandler *self = TEST_PAR_HANDLER(object);

    g_string_free(self->order, TRUE);

    G_OBJECT_CLASS(test_par_handler_parent_class)->finalize(object);
}

static void
test_par_handler_class_init(TestParHandlerClass *klass)
{
    PodModuleClass *mc = POD_MODULE_CLASS(klass);

    G_OBJECT_CLASS(klass)->finalize = test_par_handler_finalize;

    mc->get_name        = par_handler_name;
    mc->get_description = par_handler_desc;
    mc->activate        = par_handler_activate;
    mc->deactivate      = par_handler_deactivate;
}

static void
test_par_handler_init(TestParHandler *self)
{
    self->order = g_string_new(NULL);
}

typedef struct
{
    PodEngine *engine;
    PodModule *source;
} ParFireCtx;

static gboolean
par_fire_and_stop(gpointer data)
{
    ParFireCtx *ctx = data;

    g_signal_emit_by_name(ctx->source, "event-fired", "on_test", NULL);
    pod_engine_stop(ctx->engine);

    return G_SOURCE_REMOVE;
}

static void
test_parallel_runs_branches_in_order(void)
{
    PodEngine        *engine;
    PodModuleManager *mgr;
    PodModule        *source_tmpl;
    PodModule        *handler;
    PodPod           *pod;
    ParFireCtx        ctx;
    GError           *error = NULL;
    const gchar      *dsl =
        "pod p = par_source->new();\n"
        "p->on_test => parallel {\n"
        "    res one := par_handler->first();\n"
        "    res two := par_handler->second();\n"
        "    res three := par_handler->third();\n"
        "};\n"
        "p->on_test => par_handler->after(\"{one->who}/{three->who}\");\n";

    engine = pod_engine_new();
    pod_config_set_handler_timeout_seconds(pod_engine_get_config(engine), 0);

    mgr = pod_engine_get_module_manager(engine);

    source_tmpl = POD_MODULE(g_object_new(TEST_TYPE_PAR_SOURCE, NULL));
    g_assert_true(pod_module_manager_register(mgr, source_tmpl));

    handler = POD_MODULE(g_object_new(TEST_TYPE_PAR_HANDLER, NULL));
    g_assert_true(pod_module_manager_register(mgr, handler));

    g_assert_true(pod_engine_parse_dsl(engine, dsl, &error));
    g_assert_no_error(error);

    pod = pod_engine_get_pod(engine, "p");
    g_assert_nonnull(pod);

    ctx.engine = engine;
    ctx.source = pod_pod_get_source(pod);
    g_assert_nonnull(ctx.source);

    g_object_ref(handler);

    g_idle_add(par_fire_and_stop, &ctx);
    pod_engine_start(engine, &error);
    g_assert_no_error(error);

    /*
     * Every branch ran, in the order they were written, and the
     * statement after the block saw both branches' results -- which is
     * the join.
     */
    g_assert_cmpstr(TEST_PAR_HANDLER(handler)->order->str, ==,
                    "first,second,third,after(first/third)");

    g_object_unref(engine);
    g_object_unref(handler);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/dsl/parallel/two-bindings", test_parallel_two_bindings);
    g_test_add_func("/dsl/parallel/single-binding", test_parallel_single_binding);
    g_test_add_func("/dsl/parallel/empty-block", test_parallel_empty_block);
    g_test_add_func("/dsl/parallel/with-retry-inside", test_parallel_with_retry_inside);
    g_test_add_func("/dsl/parallel/runs-branches-in-order",
                    test_parallel_runs_branches_in_order);

    return g_test_run();
}
