/*
 * test-params.c - Handler arguments read the same in both marshallings
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A handler's arguments arrive two ways. From the DSL they are a
 * positional GVariant tuple -- both call forms build one, because
 * build_params_from_kwargs() maps the names onto the declared order
 * first. From a C caller (clawtilla's pod bridge, the REPL, an embedding
 * application) they are an a{sv} keyed by the same names.
 *
 * A module that reads only one shape receives nothing from the other,
 * and g_variant_lookup() on a tuple is a GLib CRITICAL on top. The tests
 * here assert the two shapes give the same answer, which is the property
 * a module reading only one cannot have.
 */

#include <podomation.h>

#include <string.h>

/* ================================================================== */
/* A handler that declares parameters, so the lookup family has an     */
/* order to read                                                       */
/* ================================================================== */

#define TEST_TYPE_DECL_HANDLER (test_decl_handler_get_type())

G_DECLARE_FINAL_TYPE(TestDeclHandler, test_decl_handler,
                     TEST, DECL_HANDLER, GObject)

struct _TestDeclHandler
{
    GObject parent_instance;
};

static gboolean
decl_handle_event(PodEventHandler  *self,
                  const gchar      *event_name,
                  GVariant         *event_data,
                  GVariant         *params,
                  GVariant        **result)
{
    (void)self;
    (void)event_name;
    (void)event_data;
    (void)params;

    if (result != NULL)
        *result = NULL;

    return TRUE;
}

static const gchar *const *
decl_get_supported(PodEventHandler *self)
{
    static const gchar *handlers[] = { "send", NULL };

    (void)self;

    return handlers;
}

static const PodHandlerParamInfo *
decl_get_handler_params(PodEventHandler *self,
                        const gchar     *handler_name,
                        guint           *n_params)
{
    static const PodHandlerParamInfo send_params[] = {
        { "topic",   "string",  "where to send",   TRUE  },
        { "payload", "string",  "what to send",    TRUE  },
        { "retries", "integer", "how many times",  FALSE },
        { "urgent",  "boolean", "jump the queue",  FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "send") != 0)
        return NULL;

    if (n_params != NULL)
        *n_params = G_N_ELEMENTS(send_params);

    return send_params;
}

static void
test_decl_handler_iface_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = decl_handle_event;
    iface->get_supported_handlers = decl_get_supported;
    iface->get_handler_params     = decl_get_handler_params;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestDeclHandler, test_decl_handler,
                              G_TYPE_OBJECT,
                              G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                                                    test_decl_handler_iface_init))

static void
test_decl_handler_class_init(TestDeclHandlerClass *klass)
{
    (void)klass;
}

static void
test_decl_handler_init(TestDeclHandler *self)
{
    (void)self;
}

/* ================================================================== */
/* Fixtures                                                            */
/* ================================================================== */

/*
 * What the DSL builds: a tuple in declared order, padded out to the
 * handler's width with empty strings for the optionals nobody supplied.
 * That padding is the shape build_params_from_kwargs() emits.
 */
static GVariant *
make_tuple_params(void)
{
    return g_variant_ref_sink(
        g_variant_new("(ssss)", "alerts", "disk full", "", ""));
}

/*
 * What a C caller builds: an a{sv} holding only what it meant to pass.
 */
static GVariant *
make_dict_params(void)
{
    GVariantBuilder b;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "topic",
                          g_variant_new_string("alerts"));
    g_variant_builder_add(&b, "{sv}", "payload",
                          g_variant_new_string("disk full"));

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ================================================================== */
/* The index-based family                                              */
/* ================================================================== */

static void
test_get_string_reads_both_shapes(void)
{
    GVariant *tuple = make_tuple_params();
    GVariant *dict  = make_dict_params();

    g_assert_cmpstr(pod_params_get_string(tuple, "topic", 0), ==, "alerts");
    g_assert_cmpstr(pod_params_get_string(dict,  "topic", 0), ==, "alerts");

    g_assert_cmpstr(pod_params_get_string(tuple, "payload", 1), ==,
                    "disk full");
    g_assert_cmpstr(pod_params_get_string(dict,  "payload", 1), ==,
                    "disk full");

    g_variant_unref(tuple);
    g_variant_unref(dict);
}

/*
 * The padding is not a value. Reading it as one made _or() hand back ""
 * in place of the caller's fallback on every call, which is how a
 * module's configured default was replaced with nothing and nothing
 * said so.
 */
static void
test_padding_reads_as_absent(void)
{
    GVariant *tuple = make_tuple_params();
    GVariant *dict  = make_dict_params();

    g_assert_null(pod_params_get_string(tuple, "retries", 2));
    g_assert_null(pod_params_get_string(dict,  "retries", 2));

    g_assert_cmpstr(pod_params_get_string_or(tuple, "retries", 2,
                                             "from-config"),
                    ==, "from-config");
    g_assert_cmpstr(pod_params_get_string_or(dict, "retries", 2,
                                             "from-config"),
                    ==, "from-config");

    g_assert_false(pod_params_has(tuple, "retries", 2));
    g_assert_false(pod_params_has(dict,  "retries", 2));

    /* ...and a parameter that *was* supplied still reads as supplied. */
    g_assert_true(pod_params_has(tuple, "topic", 0));
    g_assert_true(pod_params_has(dict,  "topic", 0));

    g_variant_unref(tuple);
    g_variant_unref(dict);
}

/* ================================================================== */
/* The lookup family: the index comes from the declaration             */
/* ================================================================== */

static void
test_lookup_string_reads_both_shapes(void)
{
    TestDeclHandler *h     = g_object_new(TEST_TYPE_DECL_HANDLER, NULL);
    PodEventHandler *eh    = POD_EVENT_HANDLER(h);
    GVariant        *tuple = make_tuple_params();
    GVariant        *dict  = make_dict_params();

    g_assert_cmpstr(pod_params_lookup_string(eh, "send", tuple, "topic"),
                    ==, "alerts");
    g_assert_cmpstr(pod_params_lookup_string(eh, "send", dict, "topic"),
                    ==, "alerts");

    g_assert_cmpstr(pod_params_lookup_string(eh, "send", tuple, "payload"),
                    ==, "disk full");
    g_assert_cmpstr(pod_params_lookup_string(eh, "send", dict, "payload"),
                    ==, "disk full");

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(h);
}

static void
test_lookup_scalars_read_both_shapes(void)
{
    TestDeclHandler *h  = g_object_new(TEST_TYPE_DECL_HANDLER, NULL);
    PodEventHandler *eh = POD_EVENT_HANDLER(h);
    GVariant        *tuple;
    GVariant        *dict;
    GVariantBuilder  b;

    /* Every DSL argument is a string, including the numbers and flags. */
    tuple = g_variant_ref_sink(
        g_variant_new("(ssss)", "alerts", "disk full", "3", "true"));

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "topic",
                          g_variant_new_string("alerts"));
    g_variant_builder_add(&b, "{sv}", "payload",
                          g_variant_new_string("disk full"));
    g_variant_builder_add(&b, "{sv}", "retries",
                          g_variant_new_int64(3));
    g_variant_builder_add(&b, "{sv}", "urgent",
                          g_variant_new_boolean(TRUE));
    dict = g_variant_ref_sink(g_variant_builder_end(&b));

    g_assert_cmpint(pod_params_lookup_int64(eh, "send", tuple,
                                            "retries", 1), ==, 3);
    g_assert_cmpint(pod_params_lookup_int64(eh, "send", dict,
                                            "retries", 1), ==, 3);

    g_assert_true(pod_params_lookup_boolean(eh, "send", tuple,
                                            "urgent", FALSE));
    g_assert_true(pod_params_lookup_boolean(eh, "send", dict,
                                            "urgent", FALSE));

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(h);
}

/*
 * The whole point of the lookup family: the position is read out of the
 * handler's declaration, so inserting a parameter cannot leave a stale
 * number behind at a call site.
 */
static void
test_lookup_takes_index_from_declaration(void)
{
    TestDeclHandler *h     = g_object_new(TEST_TYPE_DECL_HANDLER, NULL);
    PodEventHandler *eh    = POD_EVENT_HANDLER(h);
    GVariant        *tuple = make_tuple_params();

    /* "payload" is declared second, and that is where it is read from. */
    g_assert_cmpstr(pod_params_lookup_string(eh, "send", tuple, "payload"),
                    ==, pod_params_get_string(tuple, "payload", 1));

    /* A name the handler does not declare has no position at all. */
    g_assert_null(pod_params_lookup_string(eh, "send", tuple, "nonesuch"));

    /* Nor does any name, for a handler function that declares nothing. */
    g_assert_null(pod_params_lookup_string(eh, "unknown", tuple, "topic"));

    g_variant_unref(tuple);
    g_object_unref(h);
}

static void
test_lookup_or_falls_back_on_padding(void)
{
    TestDeclHandler *h     = g_object_new(TEST_TYPE_DECL_HANDLER, NULL);
    PodEventHandler *eh    = POD_EVENT_HANDLER(h);
    GVariant        *tuple = make_tuple_params();
    GVariant        *dict  = make_dict_params();

    g_assert_cmpstr(pod_params_lookup_string_or(eh, "send", tuple,
                                                "retries", "5"),
                    ==, "5");
    g_assert_cmpstr(pod_params_lookup_string_or(eh, "send", dict,
                                                "retries", "5"),
                    ==, "5");

    g_assert_false(pod_params_lookup_has(eh, "send", tuple, "retries"));
    g_assert_false(pod_params_lookup_has(eh, "send", dict,  "retries"));
    g_assert_true(pod_params_lookup_has(eh, "send", tuple, "topic"));
    g_assert_true(pod_params_lookup_has(eh, "send", dict,  "topic"));

    g_variant_unref(tuple);
    g_variant_unref(dict);
    g_object_unref(h);
}

/*
 * NULL params must not reach g_variant_lookup(), which is where the
 * CRITICAL comes from.
 */
static void
test_null_params_are_safe(void)
{
    TestDeclHandler *h  = g_object_new(TEST_TYPE_DECL_HANDLER, NULL);
    PodEventHandler *eh = POD_EVENT_HANDLER(h);

    g_assert_null(pod_params_get_string(NULL, "topic", 0));
    g_assert_null(pod_params_lookup_string(eh, "send", NULL, "topic"));
    g_assert_cmpstr(pod_params_lookup_string_or(eh, "send", NULL,
                                                "topic", "d"), ==, "d");
    g_assert_cmpint(pod_params_lookup_int64(eh, "send", NULL,
                                            "retries", 7), ==, 7);
    g_assert_false(pod_params_lookup_boolean(eh, "send", NULL,
                                             "urgent", FALSE));
    g_assert_false(pod_params_lookup_has(eh, "send", NULL, "topic"));

    g_object_unref(h);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/params/get-string-reads-both-shapes",
                    test_get_string_reads_both_shapes);
    g_test_add_func("/params/padding-reads-as-absent",
                    test_padding_reads_as_absent);
    g_test_add_func("/params/lookup-string-reads-both-shapes",
                    test_lookup_string_reads_both_shapes);
    g_test_add_func("/params/lookup-scalars-read-both-shapes",
                    test_lookup_scalars_read_both_shapes);
    g_test_add_func("/params/lookup-takes-index-from-declaration",
                    test_lookup_takes_index_from_declaration);
    g_test_add_func("/params/lookup-or-falls-back-on-padding",
                    test_lookup_or_falls_back_on_padding);
    g_test_add_func("/params/null-params-are-safe",
                    test_null_params_are_safe);

    return g_test_run();
}
