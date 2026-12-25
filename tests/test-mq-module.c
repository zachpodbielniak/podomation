/*
 * test-mq-module.c - Unit tests for the MQ module hierarchy (PodFifoModule)
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "pod-test-context.h"
#include "pod-test-quiet.h"

#include "../modules/mq/base/pod-mq-module.c"
#include "../modules/mq/fifo/pod-fifo-broker.c"
#include "../modules/mq/fifo/pod-fifo-module.c"

/* ================================================================== */
/* Test: GType registration                                            */
/* ================================================================== */

static void
test_mq_fifo_type_registration(void)
{
	GType type;

	type = pod_fifo_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodFifoModule");
}

/* ================================================================== */
/* Test: type macros                                                   */
/* ================================================================== */

static void
test_mq_fifo_type_macro(void)
{
	PodFifoModule *m;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	g_assert_nonnull(m);

	g_assert_true(POD_IS_FIFO_MODULE(m));
	g_assert_true(POD_IS_MQ_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ================================================================== */
/* Test: pod_module_register returns POD_TYPE_FIFO_MODULE              */
/* ================================================================== */

static void
test_mq_fifo_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_FIFO_MODULE);
}

/* ================================================================== */
/* Test: get_name returns "mq_fifo"                                    */
/* ================================================================== */

static void
test_mq_fifo_get_name(void)
{
	PodFifoModule *m;
	const gchar   *name;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "mq_fifo");
	g_object_unref(m);
}

/* ================================================================== */
/* Test: get_description returns a non-empty string                    */
/* ================================================================== */

static void
test_mq_fifo_get_description(void)
{
	PodFifoModule *m;
	const gchar   *desc;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_cmpuint(strlen(desc), >, 0);
	g_object_unref(m);
}

/* ================================================================== */
/* Test: supported events — on_message                                 */
/* ================================================================== */

static void
test_mq_fifo_supported_events(void)
{
	PodFifoModule       *m;
	const gchar * const *events;
	gboolean             found_message = FALSE;
	guint                i;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_message") == 0)
			found_message = TRUE;
	}

	g_assert_true(found_message);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: supported events count is 1                                   */
/* ================================================================== */

static void
test_mq_fifo_supported_events_count(void)
{
	PodFifoModule       *m;
	const gchar * const *events;
	guint                count = 0;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	while (events[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 1);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: supported handlers — publish                                  */
/* ================================================================== */

static void
test_mq_fifo_supported_handlers(void)
{
	PodFifoModule       *m;
	const gchar * const *handlers;
	gboolean             found_publish = FALSE;
	guint                i;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "publish") == 0)
			found_publish = TRUE;
	}

	g_assert_true(found_publish);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: handler count is 1                                            */
/* ================================================================== */

static void
test_mq_fifo_handler_count(void)
{
	PodFifoModule       *m;
	const gchar * const *handlers;
	guint                count = 0;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	handlers = pod_event_handler_get_supported_handlers(
		POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 1);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: event kind is POD_EVENT_KIND_MESSAGE                          */
/* ================================================================== */

static void
test_mq_fifo_event_kind(void)
{
	PodFifoModule *m;
	PodEventKind   kind;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_MESSAGE);
	g_object_unref(m);
}

/* ================================================================== */
/* Test: property defaults                                             */
/* ================================================================== */

static void
test_mq_fifo_property_defaults(void)
{
	PodFifoModule *m;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);

	/* fifo_dir defaults to NULL */
	g_assert_null(m->fifo_dir);

	/* line_delimited defaults to TRUE */
	g_assert_true(m->line_delimited);

	/* create_on_subscribe defaults to TRUE */
	g_assert_true(m->create_on_subscribe);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: property roundtrip                                            */
/* ================================================================== */

static void
test_mq_fifo_property_roundtrip(void)
{
	PodFifoModule *m;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);

	/* Set values and verify roundtrip */
	g_free(m->fifo_dir);
	m->fifo_dir = g_strdup("/tmp/test-fifos");
	g_assert_cmpstr(m->fifo_dir, ==, "/tmp/test-fifos");

	m->line_delimited = FALSE;
	g_assert_false(m->line_delimited);

	m->create_on_subscribe = FALSE;
	g_assert_false(m->create_on_subscribe);

	/* Verify independence */
	m->line_delimited = TRUE;
	g_assert_true(m->line_delimited);
	g_assert_false(m->create_on_subscribe);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: help text                                                     */
/* ================================================================== */

static void
test_mq_fifo_help_text(void)
{
	PodFifoModule *m;
	const gchar   *help;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_cmpuint(strlen(help), >, 0);

	/* Verify it contains key sections */
	g_assert_nonnull(strstr(help, "CONFIG"));
	g_assert_nonnull(strstr(help, "EVENTS"));
	g_assert_nonnull(strstr(help, "HANDLERS"));
	g_assert_nonnull(strstr(help, "EXAMPLES"));
	g_assert_nonnull(strstr(help, "NOTES"));

	g_object_unref(m);
}

/* ================================================================== */
/* Test: config example                                                */
/* ================================================================== */

static void
test_mq_fifo_config_example(void)
{
	PodFifoModule *m;
	const gchar   *cfg;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	cfg = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(cfg);
	g_assert_cmpuint(strlen(cfg), >, 0);
	g_assert_nonnull(strstr(cfg, "mq_fifo:"));
	g_assert_nonnull(strstr(cfg, "fifo_dir:"));
	g_object_unref(m);
}

/* ================================================================== */
/* Test: activate                                                      */
/* ================================================================== */

static void
test_mq_fifo_activate(void)
{
	PodFifoModule *m;
	gboolean       ret;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);

	/*
	 * Activate with defaults: fifo_dir is NULL so the FIFO-specific
	 * connect step is skipped, but the base PodMqModule::activate
	 * creates the broker successfully.
	 */
	ret = pod_module_activate(POD_MODULE(m));
	g_assert_true(ret);

	/* Broker should have been created */
	g_assert_nonnull(pod_mq_module_get_broker(POD_MQ_MODULE(m)));

	g_object_unref(m);
}

/* ================================================================== */
/* Test: unref does not crash                                          */
/* ================================================================== */

static void
test_mq_fifo_unref(void)
{
	PodFifoModule *m;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ================================================================== */
/* Test: unknown handler returns FALSE                                 */
/* ================================================================== */

static void
test_mq_fifo_unknown_handler(void)
{
	PodFifoModule *m;
	gboolean       ok;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);

	ok = pod_event_handler_handle_event(
		POD_EVENT_HANDLER(m), "nonexistent_handler", NULL, NULL, NULL);

	g_assert_false(ok);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: multiple instances are independent                            */
/* ================================================================== */

static void
test_mq_fifo_multiple_instances(void)
{
	PodFifoModule *m1;
	PodFifoModule *m2;

	m1 = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	m2 = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

	g_free(m1->fifo_dir);
	m1->fifo_dir = g_strdup("/tmp/fifo-a");

	g_free(m2->fifo_dir);
	m2->fifo_dir = g_strdup("/tmp/fifo-b");

	g_assert_cmpstr(m1->fifo_dir, ==, "/tmp/fifo-a");
	g_assert_cmpstr(m2->fifo_dir, ==, "/tmp/fifo-b");

	m1->line_delimited = FALSE;
	g_assert_false(m1->line_delimited);
	g_assert_true(m2->line_delimited);

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ================================================================== */
/* Test: parent type is POD_TYPE_MQ_MODULE                             */
/* ================================================================== */

static void
test_mq_fifo_parent_type(void)
{
	GType fifo_type;
	GType parent_type;

	fifo_type = POD_TYPE_FIFO_MODULE;
	parent_type = g_type_parent(fifo_type);

	g_assert_true(parent_type == POD_TYPE_MQ_MODULE);
	g_assert_true(parent_type != POD_TYPE_MODULE);
}

/* ================================================================== */
/* Test: handler params for publish                                    */
/* ================================================================== */

static void
test_mq_fifo_handler_params_publish(void)
{
	PodFifoModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n = 0;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "publish", &n);

	g_assert_cmpuint(n, ==, 2);
	g_assert_nonnull(params);

	/* topic — required */
	g_assert_cmpstr(params[0].name, ==, "topic");
	g_assert_true(params[0].required);

	/* payload — optional */
	g_assert_cmpstr(params[1].name, ==, "payload");
	g_assert_false(params[1].required);

	g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for unknown handler                            */
/* ================================================================== */

static void
test_mq_fifo_handler_params_unknown(void)
{
	PodFifoModule             *m;
	const PodHandlerParamInfo *params;
	guint                      n = 99;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent", &n);

	g_assert_cmpuint(n, ==, 0);
	g_assert_null(params);

	g_object_unref(m);
}

/* ================================================================== */
/* Both marshallings reach the handler                                 */
/*                                                                     */
/* The DSL sends a positional tuple for both call forms; a C caller     */
/* sends an a{sv}. This module read only the a{sv}, so every publish    */
/* written in DSL was refused for a topic that had been supplied --     */
/* and the refusal names the argument rather than the marshalling.      */
/* ================================================================== */

static gchar *
mq_publish_and_capture(GVariant *params)
{
	PodFifoModule *m;
	GVariant      *result = NULL;
	PodTestQuiet   quiet;
	gchar         *log;

	m = g_object_new(POD_TYPE_FIFO_MODULE, NULL);

	pod_test_quiet_begin(&quiet);
	pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "publish",
	                               NULL, params, &result);
	log = pod_test_quiet_end(&quiet);

	if (result != NULL)
		g_variant_unref(result);
	g_variant_unref(params);
	g_object_unref(m);

	return log;
}

static void
test_mq_fifo_positional_publish_is_read(void)
{
	gchar *log;

	/*
	 * The tuple the DSL builds: declared order, padded to the
	 * handler's width. No broker is connected, so the publish must
	 * fail -- on the broker, not on the topic.
	 */
	log = mq_publish_and_capture(
		g_variant_ref_sink(g_variant_new("(ss)", "alerts", "hello")));

	g_assert_null(strstr(log, "missing"));
	g_assert_nonnull(strstr(log, "broker"));

	g_free(log);
}

static void
test_mq_fifo_kwargs_publish_is_read(void)
{
	GVariantBuilder b;
	gchar          *log;

	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "topic",
	                      g_variant_new_string("alerts"));
	g_variant_builder_add(&b, "{sv}", "payload",
	                      g_variant_new_string("hello"));

	log = mq_publish_and_capture(
		g_variant_ref_sink(g_variant_builder_end(&b)));

	g_assert_null(strstr(log, "missing"));
	g_assert_nonnull(strstr(log, "broker"));

	g_free(log);
}

/*
 * And a publish that really is missing its topic must still say so, in
 * both shapes -- otherwise the test above would pass against a module
 * that stopped checking.
 */
static void
test_mq_fifo_missing_topic_still_refused(void)
{
	GVariantBuilder b;
	gchar          *log;

	log = mq_publish_and_capture(
		g_variant_ref_sink(g_variant_new("(ss)", "", "hello")));
	g_assert_nonnull(strstr(log, "missing"));
	g_free(log);

	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "payload",
	                      g_variant_new_string("hello"));
	log = mq_publish_and_capture(
		g_variant_ref_sink(g_variant_builder_end(&b)));
	g_assert_nonnull(strstr(log, "missing"));
	g_free(log);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

/* ------------------------------------------------------------------ */
/* The FIFO subscription's watch reads the thread-default context      */
/*                                                                     */
/* A PodMessageBroker is handed no context -- the interface has no     */
/* place for one -- and this used g_io_add_watch(), which attaches to  */
/* the *global default* however the thread-default is set. Under an    */
/* embedded engine the FIFO was read by a loop nobody runs, so no      */
/* message ever arrived from a subscription that reported success.     */
/* Passing NULL would be the same bug spelled differently, which is    */
/* why the push below is the whole point of the test.                  */
/*                                                                     */
/* The g_source_remove() that paired with it searched the same default */
/* context, so unsubscribing could not have cancelled the watch -- and */
/* that is asked of a reference taken beforehand, because a handle     */
/* dropped without a destroy leaves a live watch and a tidy struct.    */
/* ------------------------------------------------------------------ */

static void
test_mq_fifo_watch_reads_the_thread_default(void)
{
	PodFifoBroker    *broker;
	GMainContext     *context;
	FifoSubscription *sub;
	GSource          *held;
	gchar            *dir;
	gchar            *fifo;
	GError           *error = NULL;

	dir = g_dir_make_tmp("pod-fifo-ctx-XXXXXX", &error);
	g_assert_no_error(error);

	broker  = pod_fifo_broker_new();
	context = g_main_context_new();

	g_assert_true(pod_message_broker_connect(POD_MESSAGE_BROKER(broker),
	                                         dir, &error));
	g_assert_no_error(error);

	g_main_context_push_thread_default(context);
	g_assert_true(pod_message_broker_subscribe(POD_MESSAGE_BROKER(broker),
	                                           "t", &error));
	g_main_context_pop_thread_default(context);
	g_assert_no_error(error);

	sub = g_hash_table_lookup(broker->subscriptions, "t");
	g_assert_nonnull(sub);
	pod_test_assert_source_on(sub->watch_source, context);

	held = g_source_ref(sub->watch_source);
	g_assert_true(pod_message_broker_unsubscribe(POD_MESSAGE_BROKER(broker),
	                                             "t", &error));
	g_assert_no_error(error);
	pod_test_assert_source_destroyed(held);
	g_source_unref(held);

	g_object_unref(broker);
	g_main_context_unref(context);

	/*
	 * Asserted, not attempted: a green run that leaves a directory
	 * behind still looks green, and g_rmdir() does nothing at all to a
	 * non-empty one -- so unlinking the FIFO and removing the directory
	 * have to be checked separately or the tidy-looking pair is a lie.
	 */
	fifo = g_build_filename(dir, "t", NULL);
	g_assert_cmpint(g_unlink(fifo), ==, 0);
	g_assert_cmpint(g_rmdir(dir), ==, 0);
	g_free(fifo);
	g_free(dir);
}

/* ------------------------------------------------------------------ */
/* Test: a pod's directory is the module's, or its own argument        */
/* ------------------------------------------------------------------ */

static void
test_mq_fifo_instance_directory(void)
{
	PodModule           *tmpl = g_object_new(POD_TYPE_FIFO_MODULE, NULL);
	g_autoptr(PodModule) plain = NULL;
	g_autoptr(PodModule) own = NULL;
	g_autofree gchar    *topics = NULL;
	GPtrArray           *args = g_ptr_array_new();
	PodConfig           *config = pod_config_new();

	g_free(config->modules.mq_fifo.fifo_dir);
	config->modules.mq_fifo.fifo_dir = g_strdup("/configured");
	pod_module_configure(tmpl, config);

	/* It was called "new", which is the constructor's name. */
	plain = pod_module_create_instance(tmpl, "new", NULL);
	g_assert_cmpstr(POD_FIFO_MODULE(plain)->fifo_dir, ==, "/configured");

	g_ptr_array_add(args, (gpointer)"/own");
	g_ptr_array_add(args, (gpointer)"jobs");
	own = pod_module_create_instance(tmpl, "new", args);
	g_assert_cmpstr(POD_FIFO_MODULE(own)->fifo_dir, ==, "/own");
	g_object_get(own, "topics", &topics, NULL);
	g_assert_cmpstr(topics, ==, "jobs");

	g_ptr_array_unref(args);
	g_object_unref(tmpl);
	g_object_unref(config);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/mq/fifo/instance-directory",
	                test_mq_fifo_instance_directory);

	/* Module lifecycle tests */
	g_test_add_func("/mq/fifo/type-registration",
	                test_mq_fifo_type_registration);
	g_test_add_func("/mq/fifo/type-macro",
	                test_mq_fifo_type_macro);
	g_test_add_func("/mq/fifo/register",
	                test_mq_fifo_register);
	g_test_add_func("/mq/fifo/get-name",
	                test_mq_fifo_get_name);
	g_test_add_func("/mq/fifo/get-description",
	                test_mq_fifo_get_description);

	/* Event/handler introspection */
	g_test_add_func("/mq/fifo/supported-events",
	                test_mq_fifo_supported_events);
	g_test_add_func("/mq/fifo/supported-events-count",
	                test_mq_fifo_supported_events_count);
	g_test_add_func("/mq/fifo/supported-handlers",
	                test_mq_fifo_supported_handlers);
	g_test_add_func("/mq/fifo/handler-count",
	                test_mq_fifo_handler_count);
	g_test_add_func("/mq/fifo/event-kind",
	                test_mq_fifo_event_kind);

	/* Properties */
	g_test_add_func("/mq/fifo/property-defaults",
	                test_mq_fifo_property_defaults);
	g_test_add_func("/mq/fifo/property-roundtrip",
	                test_mq_fifo_property_roundtrip);

	/* Help and config */
	g_test_add_func("/mq/fifo/help-text",
	                test_mq_fifo_help_text);
	g_test_add_func("/mq/fifo/config-example",
	                test_mq_fifo_config_example);

	/* Activation and lifecycle */
	g_test_add_func("/mq/fifo/activate",
	                test_mq_fifo_activate);
	g_test_add_func("/mq/fifo/unref",
	                test_mq_fifo_unref);
	g_test_add_func("/mq/fifo/unknown-handler",
	                test_mq_fifo_unknown_handler);
	g_test_add_func("/mq/fifo/multiple-instances",
	                test_mq_fifo_multiple_instances);

	/* Type hierarchy */
	g_test_add_func("/mq/fifo/parent-type",
	                test_mq_fifo_parent_type);

	/* Handler params */
	g_test_add_func("/mq/fifo/handler-params/publish",
	                test_mq_fifo_handler_params_publish);
	g_test_add_func("/mq/fifo/positional-publish-is-read",
	                test_mq_fifo_positional_publish_is_read);
	g_test_add_func("/mq/fifo/kwargs-publish-is-read",
	                test_mq_fifo_kwargs_publish_is_read);
	g_test_add_func("/mq/fifo/missing-topic-still-refused",
	                test_mq_fifo_missing_topic_still_refused);
	g_test_add_func("/mq/fifo/handler-params/unknown",
	                test_mq_fifo_handler_params_unknown);

	g_test_add_func("/mq/fifo/watch-reads-the-thread-default",
	                test_mq_fifo_watch_reads_the_thread_default);
	return g_test_run();
}
