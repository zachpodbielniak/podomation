/*
 * test-telegram-module.c - Unit tests for PodTelegramModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "pod-test-stream.h"
#include "../modules/telegram/pod-telegram-source.c"
#include "../modules/telegram/pod-telegram-handler.c"
#include "../modules/telegram/pod-telegram-module.c"

/* ------------------------------------------------------------------ */
/* Small helpers                                                      */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (!a)
        return 0;
    while (a[i])
        i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (!a)
        return FALSE;
    for (i = 0; a[i]; i++)
        if (!g_strcmp0(a[i], n))
            return TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* EventLog recorder                                                  */
/* ------------------------------------------------------------------ */

typedef struct { GPtrArray *names; } EventLog;

static void
on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog *l = ud;
    (void)s;
    (void)d;
    g_ptr_array_add(l->names, g_strdup(name));
}

static guint
log_count(EventLog *l, const gchar *n)
{
    guint i;
    guint c = 0;
    for (i = 0; i < l->names->len; i++)
        if (!g_strcmp0(g_ptr_array_index(l->names, i), n))
            c++;
    return c;
}

static void
log_clear(EventLog *l)
{
    g_ptr_array_set_size(l->names, 0);
}

static PodTelegramModule *
tg_new_log(EventLog *log, gulong *id)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    log->names = g_ptr_array_new_with_free_func(g_free);
    *id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), log);
    return m;
}

static void
tg_free_log(PodTelegramModule *m, EventLog *log, gulong id)
{
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log->names);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Introspection tests                                                */
/* ------------------------------------------------------------------ */

static void
test_tg_type(void)
{
    g_assert_cmpstr(g_type_name(pod_telegram_module_get_type()), ==,
                    "PodTelegramModule");
    g_assert_true(pod_module_register() == POD_TYPE_TELEGRAM_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_TELEGRAM_MODULE) == POD_TYPE_MODULE);
}

static void
test_tg_interfaces(void)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "telegram");
    g_object_unref(m);
}

static void
test_tg_events_handlers(void)
{
    PodTelegramModule          *m;
    const gchar *const         *e;
    const gchar *const         *h;
    guint                       n = 0;
    const PodEventDataFieldInfo *fields;

    m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    h = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    g_assert_cmpuint(strv_count(e), ==, 3);
    g_assert_true(strv_has(e, "on_message"));
    g_assert_true(strv_has(e, "on_command"));
    g_assert_true(strv_has(e, "on_callback"));

    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_TELEGRAM);

    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                                                    "on_message", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 4);

    g_assert_cmpuint(strv_count(h), ==, 3);
    g_assert_true(strv_has(h, "send"));
    g_assert_true(strv_has(h, "reply"));
    g_assert_true(strv_has(h, "send_photo"));

    g_object_unref(m);
}

static void
test_tg_event_kind(void)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_TELEGRAM);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Constructor tests                                                  */
/* ------------------------------------------------------------------ */

static void
test_tg_constructor(void)
{
    PodTelegramModule              *t;
    const PodConstructorParamInfo  *p;
    guint                           n = 0;
    GPtrArray                      *args;
    PodModule                      *inst;
    gchar                          *token = NULL;

    t = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    p = pod_module_get_constructor_params(POD_MODULE(t), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "token");
    g_assert_true(p[0].required);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("TEST_TOKEN_123"));
    inst = pod_module_create_instance(POD_MODULE(t), "new", args);
    g_object_get(inst, "token", &token, NULL);
    g_assert_cmpstr(token, ==, "TEST_TOKEN_123");
    g_free(token);
    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(t);
}

/* ------------------------------------------------------------------ */
/* Help / config                                                      */
/* ------------------------------------------------------------------ */

static void
test_tg_help(void)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    const gchar       *h = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(h);
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_message") != NULL);
    g_assert_true(strstr(h, "on_command") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "BotFather") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)),
                         "telegram:") != NULL);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* handle_updates JSON parsing                                        */
/* ------------------------------------------------------------------ */

/* Sample getUpdates response with one normal message */
static const gchar *JSON_NORMAL_MSG =
    "{"
    "  \"ok\": true,"
    "  \"result\": ["
    "    {"
    "      \"update_id\": 100,"
    "      \"message\": {"
    "        \"message_id\": 1,"
    "        \"chat\": { \"id\": 42, \"type\": \"private\" },"
    "        \"from\": { \"id\": 7, \"username\": \"alice\" },"
    "        \"text\": \"hello world\""
    "      }"
    "    }"
    "  ]"
    "}";

/* Sample getUpdates response with a /start command */
static const gchar *JSON_CMD_MSG =
    "{"
    "  \"ok\": true,"
    "  \"result\": ["
    "    {"
    "      \"update_id\": 200,"
    "      \"message\": {"
    "        \"message_id\": 2,"
    "        \"chat\": { \"id\": 99, \"type\": \"private\" },"
    "        \"from\": { \"id\": 7, \"username\": \"bob\" },"
    "        \"text\": \"/start hello\""
    "      }"
    "    }"
    "  ]"
    "}";

static void
test_tg_handle_updates_normal(void)
{
    EventLog           log;
    gulong             id;
    PodTelegramModule *m = tg_new_log(&log, &id);

    pod_telegram_handle_updates(m, JSON_NORMAL_MSG,
                                strlen(JSON_NORMAL_MSG), TRUE);

    /* A plain message fires exactly one on_message, no on_command */
    g_assert_cmpuint(log_count(&log, "on_message"), ==, 1);
    g_assert_cmpuint(log_count(&log, "on_command"), ==, 0);

    /* offset must have advanced past update_id 100 */
    g_assert_cmpint(m->offset, ==, 101);

    /* last_chat_id should be "42" */
    g_assert_cmpstr(m->last_chat_id, ==, "42");

    tg_free_log(m, &log, id);
}

static void
test_tg_handle_updates_command(void)
{
    EventLog           log;
    gulong             id;
    PodTelegramModule *m = tg_new_log(&log, &id);

    pod_telegram_handle_updates(m, JSON_CMD_MSG,
                                strlen(JSON_CMD_MSG), TRUE);

    /* A /start message fires: on_message + on_command + on_command(/start) */
    g_assert_cmpuint(log_count(&log, "on_message"),        ==, 1);
    g_assert_cmpuint(log_count(&log, "on_command"),        ==, 1);
    g_assert_cmpuint(log_count(&log, "on_command(/start)"), ==, 1);

    /* offset must have advanced past update_id 200 */
    g_assert_cmpint(m->offset, ==, 201);

    tg_free_log(m, &log, id);
}

static void
test_tg_handle_updates_offset_advances(void)
{
    EventLog           log;
    gulong             id;
    PodTelegramModule *m = tg_new_log(&log, &id);

    /* Feed normal message, verify offset = 101 */
    pod_telegram_handle_updates(m, JSON_NORMAL_MSG,
                                strlen(JSON_NORMAL_MSG), TRUE);
    g_assert_cmpint(m->offset, ==, 101);

    /* Feed command message (update_id 200), offset should become 201 */
    log_clear(&log);
    pod_telegram_handle_updates(m, JSON_CMD_MSG,
                                strlen(JSON_CMD_MSG), TRUE);
    g_assert_cmpint(m->offset, ==, 201);

    tg_free_log(m, &log, id);
}

static void
test_tg_handle_updates_no_emit(void)
{
    EventLog           log;
    gulong             id;
    PodTelegramModule *m = tg_new_log(&log, &id);

    /* emit=FALSE: offset still advances but no events */
    pod_telegram_handle_updates(m, JSON_NORMAL_MSG,
                                strlen(JSON_NORMAL_MSG), FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);
    g_assert_cmpint(m->offset, ==, 101);

    tg_free_log(m, &log, id);
}

/* ------------------------------------------------------------------ */
/* Handler guard tests (no real network calls)                        */
/* ------------------------------------------------------------------ */

static void
test_tg_send_no_args(void)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    gboolean           ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*send requires*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "send",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void
test_tg_reply_no_args(void)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    gboolean           ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*reply requires*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "reply",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

static void
test_tg_unknown_handler(void)
{
    PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);
    gboolean           ok;
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), "nope",
                                        NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                               */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The long poll, and what is not taken from it                        */
/* ------------------------------------------------------------------ */

#define TG_UPDATE(id, text) \
	"{\"update_id\":" id ",\"message\":{\"chat\":{\"id\":1},\"text\":\"" \
	text "\"}}"

typedef struct
{
	const gchar *bad;      /* the answer to an offset of 0 */
	gint         asked;    /* (atomic): polls so far */
	const gchar *single;   /* (nullable): the same with limit=1 */
} TgServer;

/* Update 10 is the bad one. Past it there is one good one, and then none. */
static void
tg_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
          GHashTable *query, gpointer data)
{
	TgServer    *tg = data;
	const gchar *offset = g_hash_table_lookup(query, "offset");

	(void)server;
	(void)path;
	g_atomic_int_inc(&tg->asked);
	if (g_strcmp0(offset, "0") == 0 && tg->single != NULL &&
	    g_hash_table_contains(query, "limit"))
		pod_test_answer(msg, "application/json", tg->single);
	else if (g_strcmp0(offset, "0") == 0)
		pod_test_answer(msg, "application/json", tg->bad);
	else if (g_strcmp0(offset, "11") == 0)
		pod_test_answer(msg, "application/json",
		                "{\"ok\":true,\"result\":["
		                TG_UPDATE("11", "good") "]}");
	else
		pod_test_answer(msg, "application/json",
		                "{\"ok\":true,\"result\":[]}");
}

static PodTelegramModule *
tg_module(PodTestServer *server, GString *seen)
{
	PodTelegramModule *m = g_object_new(POD_TYPE_TELEGRAM_MODULE, NULL);

	g_signal_connect(m, "event-fired", G_CALLBACK(pod_test_seen_cb), seen);
	g_free(m->token);
	m->token = g_strdup("token");
	g_free(m->api_base);
	m->api_base = g_strconcat(server->url, "/bot", NULL);
	return m;
}

static gchar *
tg_follow_single(const gchar *bad, const gchar *single, gchar **logged,
                 gint64 *cpu)
{
	TgServer           tg = { bad, 0, single };
	PodTestServer     *server = pod_test_server_new(tg_answer, NULL, &tg);
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m = tg_module(server, seen);
	PodTestQuiet       quiet;
	gint64             from;

	pod_test_quiet_begin(&quiet);
	from = pod_test_cpu_ms();
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m),
	                                     g_main_context_default(), NULL));
	g_assert_true(pod_test_wait(seen, "on_message=good;", 20000));
	if (cpu != NULL)
		*cpu = pod_test_cpu_ms() - from;
	g_assert_false(m->one_at_a_time);
	g_assert_cmpint(m->offset, >=, 12);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	/* The poll on its way has no reference: let it end first. */
	pod_test_wait(seen, NULL, 100);
	*logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	return g_string_free(seen, FALSE);
}

static gchar *
tg_follow(const gchar *bad, gchar **logged, gint64 *cpu)
{
	return tg_follow_single(bad, NULL, logged, cpu);
}

static void
test_tg_stream_ordinary(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = tg_follow(
		"{\"ok\":true,\"result\":[" TG_UPDATE("10", "first") "]}",
		&logged, NULL);

	g_assert_nonnull(strstr(seen, "on_message=first;"));
	g_assert_null(strstr(logged, "dropped"));
}

static void
test_tg_stream_bad(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = tg_follow(
		"{\"ok\":true,\"result\":[{\"update_id\":10,nonsense", &logged,
		NULL);

	g_assert_cmpuint(pod_test_times(seen, "on_message="), ==, 1);
	g_assert_cmpuint(pod_test_times(logged, "dropped update 10"), ==, 1);
}

static void
test_tg_stream_colliding(void)
{
	g_autofree gchar *bad = pod_test_names(
		"{\"ok\":true,\"result\":[{\"update_id\":10,\"message\":"
		"{\"text\":\"bad\",\"update_id\":900,",
		"\"", "\":1", ",", "}}]}", 26000, TRUE);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            cpu = 0;

	seen = tg_follow(bad, &logged, &cpu);
	g_assert_null(strstr(seen, "on_message=bad;"));
	g_assert_cmpint(cpu, <, POD_TEST_CPU_LIMIT(700));
}

static void
test_tg_stream_too_long(void)
{
	g_autofree gchar *fill = g_strnfill(TELEGRAM_MAX_ANSWER, 'x');
	g_autofree gchar *bad = g_strconcat(
		"{\"ok\":true,\"result\":[{\"update_id\":10,\"message\":"
		"{\"text\":\"", fill, "\"}}]}", NULL);
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = tg_follow(bad, &logged, NULL);

	g_assert_cmpuint(pod_test_times(logged, "dropped update 10"), ==, 1);
}

/* Only the update at fault is lost, not the ones sent with it. */
static void
test_tg_stream_one_at_a_time(void)
{
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = tg_follow_single(
		"{\"ok\":true,\"result\":[{\"update_id\":10},"
		"{\"update_id\":50,nonsense",
		"{\"ok\":true,\"result\":[" TG_UPDATE("10", "first") "]}",
		&logged, NULL);

	g_assert_nonnull(strstr(seen, "on_message=first;"));
	g_assert_null(strstr(logged, "dropped"));
}

/* With no number to go past, it waits before it asks again. */
static void
test_tg_stream_no_number(void)
{
	TgServer           tg = { "not JSON at all", 0, NULL };
	PodTestServer     *server = pod_test_server_new(tg_answer, NULL, &tg);
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m = tg_module(server, seen);
	PodTestQuiet       quiet;
	g_autofree gchar  *logged = NULL;

	pod_test_quiet_begin(&quiet);
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m),
	                                     g_main_context_default(), NULL));
	pod_test_wait(seen, NULL, 600);
	g_assert_cmpint(g_atomic_int_get(&tg.asked), ==, 2);
	g_assert_nonnull(m->retry_source);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_assert_null(m->retry_source);
	logged = pod_test_quiet_end(&quiet);
	g_assert_cmpuint(pod_test_times(logged, "names no update"), ==, 1);

	g_string_free(seen, TRUE);
	g_object_unref(m);
	pod_test_server_free(server);
}


int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/telegram/type",               test_tg_type);
    g_test_add_func("/telegram/interfaces",         test_tg_interfaces);
    g_test_add_func("/telegram/events-handlers",    test_tg_events_handlers);
    g_test_add_func("/telegram/event-kind",         test_tg_event_kind);
    g_test_add_func("/telegram/constructor",        test_tg_constructor);
    g_test_add_func("/telegram/help",               test_tg_help);
    g_test_add_func("/telegram/handle-normal-msg",  test_tg_handle_updates_normal);
    g_test_add_func("/telegram/handle-command-msg", test_tg_handle_updates_command);
    g_test_add_func("/telegram/offset-advances",    test_tg_handle_updates_offset_advances);
    g_test_add_func("/telegram/no-emit",            test_tg_handle_updates_no_emit);
    g_test_add_func("/telegram/send-no-args",       test_tg_send_no_args);
    g_test_add_func("/telegram/reply-no-args",      test_tg_reply_no_args);
    g_test_add_func("/telegram/unknown-handler",    test_tg_unknown_handler);

	g_test_add_func("/telegram/stream/ordinary", test_tg_stream_ordinary);
	g_test_add_func("/telegram/stream/bad", test_tg_stream_bad);
	g_test_add_func("/telegram/stream/colliding", test_tg_stream_colliding);
	g_test_add_func("/telegram/stream/too-long", test_tg_stream_too_long);
	g_test_add_func("/telegram/stream/one-at-a-time", test_tg_stream_one_at_a_time);
	g_test_add_func("/telegram/stream/no-number", test_tg_stream_no_number);
    return g_test_run();
}
