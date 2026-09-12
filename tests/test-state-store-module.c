/*
 * test-state-store-module.c - Unit tests for PodStateStoreModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/state_store/pod-state-store-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_type_registration(void)
{
	GType type;

	type = pod_state_store_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodStateStoreModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_TYPE_STATE_STORE_MODULE macro matches get_type()          */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_type_macro(void)
{
	g_assert_true(POD_TYPE_STATE_STORE_MODULE ==
	              pod_state_store_module_get_type());
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_STATE_STORE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: g_object_new creates a valid object with correct interfaces    */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_new_basic(void)
{
	PodStateStoreModule *m;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
	g_assert_nonnull(m);
	g_assert_true(POD_IS_STATE_STORE_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "state_store"                                */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_get_name(void)
{
	PodStateStoreModule *m;
	const gchar *name;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "state_store");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL string                       */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_get_description(void)
{
	PodStateStoreModule *m;
	const gchar *desc;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers includes set, get, delete, increment,  */
/*       and has                                                       */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_supported_handlers(void)
{
	PodStateStoreModule *m;
	const gchar *const *handlers;
	gboolean found_set = FALSE;
	gboolean found_get = FALSE;
	gboolean found_delete = FALSE;
	gboolean found_increment = FALSE;
	gboolean found_has = FALSE;
	gint i;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "set") == 0)
			found_set = TRUE;
		if (g_strcmp0(handlers[i], "get") == 0)
			found_get = TRUE;
		if (g_strcmp0(handlers[i], "delete") == 0)
			found_delete = TRUE;
		if (g_strcmp0(handlers[i], "increment") == 0)
			found_increment = TRUE;
		if (g_strcmp0(handlers[i], "has") == 0)
			found_has = TRUE;
	}

	g_assert_true(found_set);
	g_assert_true(found_get);
	g_assert_true(found_delete);
	g_assert_true(found_increment);
	g_assert_true(found_has);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported handlers list has exactly 5 entries                  */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_supported_handlers_count(void)
{
	PodStateStoreModule *m;
	const gchar *const *handlers;
	gint count = 0;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
	               POD_EVENT_HANDLER(m));

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: module is NOT an event source                                 */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_not_event_source(void)
{
	PodStateStoreModule *m;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
	g_assert_false(POD_IS_EVENT_SOURCE(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "set" stores a value                             */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_set(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	params = g_variant_new("(ss)", "mykey", "myvalue");
	g_variant_ref_sink(params);

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "set", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "get" retrieves a stored value                   */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_get(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *found_val;
	GVariant *value_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	/* First set a value */
	params = g_variant_new("(ss)", "testkey", "testvalue");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "set", NULL, params, NULL);
	g_assert_true(ok);
	g_variant_unref(params);

	/* Now get it back */
	params = g_variant_new("(s)", "testkey");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "get", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	found_val = g_variant_lookup_value(result, "found", G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(found_val);
	g_assert_true(g_variant_get_boolean(found_val));
	g_variant_unref(found_val);

	value_val = g_variant_lookup_value(result, "value", G_VARIANT_TYPE_STRING);
	g_assert_nonnull(value_val);
	g_assert_cmpstr(g_variant_get_string(value_val, NULL), ==, "testvalue");
	g_variant_unref(value_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "get" for non-existent key returns found=FALSE   */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_get_missing(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *found_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	params = g_variant_new("(s)", "nonexistent");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "get", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	found_val = g_variant_lookup_value(result, "found", G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(found_val);
	g_assert_false(g_variant_get_boolean(found_val));
	g_variant_unref(found_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "delete" removes a stored value                  */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_delete(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *deleted_val;
	GVariant *found_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	/* Set a value */
	params = g_variant_new("(ss)", "delkey", "delvalue");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "set", NULL, params, NULL);
	g_variant_unref(params);

	/* Delete it */
	params = g_variant_new("(s)", "delkey");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "delete", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	deleted_val = g_variant_lookup_value(result, "deleted",
	                                     G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(deleted_val);
	g_assert_true(g_variant_get_boolean(deleted_val));
	g_variant_unref(deleted_val);
	g_variant_unref(result);
	g_variant_unref(params);

	/* Verify it is gone */
	params = g_variant_new("(s)", "delkey");
	g_variant_ref_sink(params);
	result = NULL;
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "get", NULL, params, &result);
	g_assert_true(ok);

	found_val = g_variant_lookup_value(result, "found",
	                                   G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(found_val);
	g_assert_false(g_variant_get_boolean(found_val));
	g_variant_unref(found_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "delete" on missing key returns deleted=FALSE     */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_delete_missing(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *deleted_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	params = g_variant_new("(s)", "nosuchkey");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "delete", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	deleted_val = g_variant_lookup_value(result, "deleted",
	                                     G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(deleted_val);
	g_assert_false(g_variant_get_boolean(deleted_val));
	g_variant_unref(deleted_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "increment" starts at 1 for new key              */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_increment_new(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *new_value_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	params = g_variant_new("(s)", "counter");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "increment", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	new_value_val = g_variant_lookup_value(result, "new_value",
	                                       G_VARIANT_TYPE_INT32);
	g_assert_nonnull(new_value_val);
	g_assert_cmpint(g_variant_get_int32(new_value_val), ==, 1);
	g_variant_unref(new_value_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "increment" increments existing numeric value     */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_increment_existing(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *new_value_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	/* Set initial value to "5" */
	params = g_variant_new("(ss)", "counter2", "5");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "set", NULL, params, NULL);
	g_variant_unref(params);

	/* Increment it */
	params = g_variant_new("(s)", "counter2");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "increment", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	new_value_val = g_variant_lookup_value(result, "new_value",
	                                       G_VARIANT_TYPE_INT32);
	g_assert_nonnull(new_value_val);
	g_assert_cmpint(g_variant_get_int32(new_value_val), ==, 6);
	g_variant_unref(new_value_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "has" returns exists=TRUE for stored key          */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_has_exists(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *exists_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	/* Store a key */
	params = g_variant_new("(ss)", "haskey", "val");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "set", NULL, params, NULL);
	g_variant_unref(params);

	/* Check for it */
	params = g_variant_new("(s)", "haskey");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "has", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	exists_val = g_variant_lookup_value(result, "exists",
	                                    G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(exists_val);
	g_assert_true(g_variant_get_boolean(exists_val));
	g_variant_unref(exists_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handle_event "has" returns exists=FALSE for missing key        */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_has_missing(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	gboolean ok;
	GVariant *exists_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	params = g_variant_new("(s)", "nosuchkey");
	g_variant_ref_sink(params);
	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "has", NULL, params, &result);
	g_assert_true(ok);
	g_assert_nonnull(result);

	exists_val = g_variant_lookup_value(result, "exists",
	                                    G_VARIANT_TYPE_BOOLEAN);
	g_assert_nonnull(exists_val);
	g_assert_false(g_variant_get_boolean(exists_val));
	g_variant_unref(exists_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unsupported event name returns FALSE                          */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_handle_unsupported(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	gboolean ok;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	params = g_variant_new("(s)", "key");
	g_variant_ref_sink(params);

	/* The handler emits a g_warning for unsupported events; tell
	 * the test framework to expect it so it does not abort. */
	g_test_expect_message(G_LOG_DOMAIN,
	                      G_LOG_LEVEL_WARNING,
	                      "*unsupported event*");

	ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                                    "bogus_event", NULL, params, NULL);
	g_assert_false(ok);

	g_test_assert_expected_messages();

	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: "set" overwrites existing value                               */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_set_overwrite(void)
{
	PodStateStoreModule *m;
	GVariant *params;
	GVariant *result = NULL;
	GVariant *value_val;

	m = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);

	/* Set initial */
	params = g_variant_new("(ss)", "ow_key", "first");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "set", NULL, params, NULL);
	g_variant_unref(params);

	/* Overwrite */
	params = g_variant_new("(ss)", "ow_key", "second");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "set", NULL, params, NULL);
	g_variant_unref(params);

	/* Verify overwrite */
	params = g_variant_new("(s)", "ow_key");
	g_variant_ref_sink(params);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
	                               "get", NULL, params, &result);

	value_val = g_variant_lookup_value(result, "value",
	                                   G_VARIANT_TYPE_STRING);
	g_assert_cmpstr(g_variant_get_string(value_val, NULL), ==, "second");
	g_variant_unref(value_val);

	g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: repeated get_type calls return the same GType                 */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_type_stable(void)
{
	GType a, b;

	a = pod_state_store_module_get_type();
	b = pod_state_store_module_get_type();
	g_assert_true(a == b);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_state_store_module_parent_type(void)
{
	GType type;
	GType parent;

	type = pod_state_store_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/*
 * C callers pass named dictionaries; exercise every action with a seeded
 * value so reads, writes, and deletion must all reach the same storage key.
 */
static void
test_state_store_dictionary(gconstpointer data)
{
    const gchar *action = (const gchar *)data;
    g_autoptr(PodStateStoreModule) module = NULL;
    g_autoptr(GVariant) params = NULL;
    g_autoptr(GVariant) result = NULL;
    GVariantBuilder builder;
    const gchar *value;
    gboolean flag;
    gint32 number;

    module = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
    params = g_variant_ref_sink(g_variant_new("(ss)", "counter", "5"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                "set", NULL, params, NULL));
    g_clear_pointer(&params, g_variant_unref);
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    /* Reverse declaration order to require lookup by name, not position. */
    g_variant_builder_add(&builder, "{sv}", "value", g_variant_new_string("9"));
    g_variant_builder_add(&builder, "{sv}", "key", g_variant_new_string("counter"));
    params = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                action, NULL, params, &result));
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "key", "&s", &value));
    g_assert_cmpstr(value, ==, "counter");

    if (g_str_equal(action, "increment"))
    {
        g_assert_true(g_variant_lookup(result, "new_value", "i", &number));
        g_assert_cmpint(number, ==, 6);
    }
    else if (g_str_equal(action, "has") || g_str_equal(action, "delete"))
    {
        g_assert_true(g_variant_lookup(result,
                                       g_str_equal(action, "has") ? "exists" : "deleted",
                                       "b", &flag));
        g_assert_true(flag);
    }
    else
    {
        g_assert_true(g_variant_lookup(result, "value", "&s", &value));
        g_assert_cmpstr(value, ==, g_str_equal(action, "set") ? "9" : "5");
    }

    /* Observe the mutation through the public get handler, using a tuple. */
    g_clear_pointer(&params, g_variant_unref);
    g_clear_pointer(&result, g_variant_unref);
    params = g_variant_ref_sink(g_variant_new("(s)", "counter"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                "get", NULL, params, &result));
    g_assert_true(g_variant_lookup(result, "found", "b", &flag));
    g_assert_cmpint(flag, ==, !g_str_equal(action, "delete"));
    g_assert_true(g_variant_lookup(result, "value", "&s", &value));
    g_assert_cmpstr(value, ==, g_str_equal(action, "delete") ? "" :
                   g_str_equal(action, "set") ? "9" :
                   g_str_equal(action, "increment") ? "6" : "5");
}

/* Empty strings are legitimate stored data, in either argument shape. */
static void
test_state_store_empty_strings(gconstpointer data)
{
    gboolean dictionary = GPOINTER_TO_INT(data);
    g_autoptr(PodStateStoreModule) module = NULL;
    g_autoptr(GVariant) params = NULL;
    g_autoptr(GVariant) result = NULL;
    const gchar *value;
    gboolean found;

    module = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
    params = g_variant_ref_sink(dictionary ?
        g_variant_new_parsed("{'key': <''>, 'value': <''>}") :
        g_variant_new("(ss)", "", ""));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                "set", NULL, params, NULL));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                "get", NULL, params, &result));
    g_assert_true(g_variant_lookup(result, "found", "b", &found));
    g_assert_true(found);
    g_assert_true(g_variant_lookup(result, "value", "&s", &value));
    g_assert_cmpstr(value, ==, "");
}

/*
 * Save and reload through the lifecycle with a fresh module. Put an '='
 * beyond the old fgets boundary: a partial record must not become a key.
 */
static void
test_state_store_long_record(void)
{
    g_autoptr(PodStateStoreModule) module = NULL;
    g_autoptr(PodConfig) config = NULL;
    g_autoptr(GVariant) params = NULL;
    g_autoptr(GVariant) result = NULL;
    g_autoptr(GError) error = NULL;
    g_autofree gchar *directory = NULL;
    g_autofree gchar *path = NULL;
    g_autofree gchar *long_value = NULL;
    const gchar *value;
    gboolean found;

    directory = g_dir_make_tmp("pod-state-store-XXXXXX", &error);
    g_assert_no_error(error);
    path = g_build_filename(directory, "state.db", NULL);
    config = pod_config_new();
    g_free(config->modules.state_store.db_path);
    config->modules.state_store.db_path = g_strdup(path);
    long_value = g_strnfill(12000, 'x');
    long_value[6000] = '=';

    module = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
    pod_module_configure(POD_MODULE(module), config);
    g_assert_true(pod_module_activate(POD_MODULE(module)));
    params = g_variant_ref_sink(g_variant_new("(ss)", "payload", long_value));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                "set", NULL, params, NULL));
    pod_module_deactivate(POD_MODULE(module));
    g_clear_object(&module);
    g_clear_pointer(&params, g_variant_unref);

    module = g_object_new(POD_TYPE_STATE_STORE_MODULE, NULL);
    pod_module_configure(POD_MODULE(module), config);
    g_assert_true(pod_module_activate(POD_MODULE(module)));
    params = g_variant_ref_sink(g_variant_new("(s)", "payload"));
    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module),
                                                "get", NULL, params, &result));
    g_assert_true(g_variant_lookup(result, "found", "b", &found));
    g_assert_true(found);
    g_assert_true(g_variant_lookup(result, "value", "&s", &value));
    g_assert_cmpuint(strlen(value), ==, strlen(long_value));
    g_assert_cmpstr(value, ==, long_value);
    g_assert_cmpuint(g_hash_table_size(module->store), ==, 1);
    pod_module_deactivate(POD_MODULE(module));
    g_clear_object(&module);
    g_assert_cmpint(g_remove(path), ==, 0);
    g_assert_cmpint(g_rmdir(directory), ==, 0);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

    g_test_add_data_func("/state-store-module/dictionary/set", "set", test_state_store_dictionary);
    g_test_add_data_func("/state-store-module/dictionary/get", "get", test_state_store_dictionary);
    g_test_add_data_func("/state-store-module/dictionary/delete", "delete", test_state_store_dictionary);
    g_test_add_data_func("/state-store-module/dictionary/increment", "increment", test_state_store_dictionary);
    g_test_add_data_func("/state-store-module/dictionary/has", "has", test_state_store_dictionary);
    g_test_add_data_func("/state-store-module/empty/tuple", GINT_TO_POINTER(FALSE), test_state_store_empty_strings);
    g_test_add_data_func("/state-store-module/empty/dictionary", GINT_TO_POINTER(TRUE), test_state_store_empty_strings);
    g_test_add_func("/state-store-module/persistence/long-record", test_state_store_long_record);

	g_test_add_func("/state-store-module/type-registration",
	                test_state_store_module_type_registration);
	g_test_add_func("/state-store-module/type-macro",
	                test_state_store_module_type_macro);
	g_test_add_func("/state-store-module/register",
	                test_state_store_module_register);
	g_test_add_func("/state-store-module/new-basic",
	                test_state_store_module_new_basic);
	g_test_add_func("/state-store-module/get-name",
	                test_state_store_module_get_name);
	g_test_add_func("/state-store-module/get-description",
	                test_state_store_module_get_description);
	g_test_add_func("/state-store-module/supported-handlers",
	                test_state_store_module_supported_handlers);
	g_test_add_func("/state-store-module/supported-handlers-count",
	                test_state_store_module_supported_handlers_count);
	g_test_add_func("/state-store-module/not-event-source",
	                test_state_store_module_not_event_source);
	g_test_add_func("/state-store-module/handle-set",
	                test_state_store_module_handle_set);
	g_test_add_func("/state-store-module/handle-get",
	                test_state_store_module_handle_get);
	g_test_add_func("/state-store-module/handle-get-missing",
	                test_state_store_module_handle_get_missing);
	g_test_add_func("/state-store-module/handle-delete",
	                test_state_store_module_handle_delete);
	g_test_add_func("/state-store-module/handle-delete-missing",
	                test_state_store_module_handle_delete_missing);
	g_test_add_func("/state-store-module/handle-increment-new",
	                test_state_store_module_handle_increment_new);
	g_test_add_func("/state-store-module/handle-increment-existing",
	                test_state_store_module_handle_increment_existing);
	g_test_add_func("/state-store-module/handle-has-exists",
	                test_state_store_module_handle_has_exists);
	g_test_add_func("/state-store-module/handle-has-missing",
	                test_state_store_module_handle_has_missing);
	g_test_add_func("/state-store-module/handle-unsupported",
	                test_state_store_module_handle_unsupported);
	g_test_add_func("/state-store-module/set-overwrite",
	                test_state_store_module_set_overwrite);
	g_test_add_func("/state-store-module/type-stable",
	                test_state_store_module_type_stable);
	g_test_add_func("/state-store-module/parent-type",
	                test_state_store_module_parent_type);

	return g_test_run();
}
