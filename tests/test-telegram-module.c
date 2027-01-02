/*
 * test-telegram-module.c - Unit tests for PodTelegramModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "pod-test-stream.h"
#include "pod-test-loopback.h"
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


/* ------------------------------------------------------------------ */
/* A poll that is out when the module is stopped or dropped            */
/* ------------------------------------------------------------------ */

#define TG_TOKEN "s3cretTOKEN"
#define TG_OK    "{\"ok\":true,\"result\":[" TG_UPDATE("1", "held") "]}"

typedef struct
{
	GPtrArray *held;   /* the messages that are not answered yet */
	GMutex     lock;
	gint       asked;  /* (atomic) */
} TgHold;

static void
tg_hold_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
               GHashTable *query, gpointer data)
{
	TgHold *hold = data;

	(void)server;
	(void)path;
	(void)query;
	soup_server_message_pause(msg);
	g_mutex_lock(&hold->lock);
	g_ptr_array_add(hold->held, g_object_ref(msg));
	g_mutex_unlock(&hold->lock);
	g_atomic_int_inc(&hold->asked);
}

/* In the server's thread: answers all that is held. */
static gboolean
tg_hold_release(gpointer data)
{
	TgHold *hold = data;
	guint   i;

	g_mutex_lock(&hold->lock);
	for (i = 0; i < hold->held->len; i++)
	{
		SoupServerMessage *msg = g_ptr_array_index(hold->held, i);

		pod_test_answer(msg, "application/json", TG_OK);
		soup_server_message_unpause(msg);
	}
	g_ptr_array_set_size(hold->held, 0);
	g_mutex_unlock(&hold->lock);
	return G_SOURCE_REMOVE;
}

static void
tg_hold_init(TgHold *hold)
{
	hold->held  = g_ptr_array_new_with_free_func(g_object_unref);
	hold->asked = 0;
	g_mutex_init(&hold->lock);
}

static void
tg_hold_clear(TgHold *hold)
{
	g_ptr_array_unref(hold->held);
	g_mutex_clear(&hold->lock);
}

/* Runs the default context until @asked is @n, for 5 s at the most. */
static void
tg_wait_asked(gint *asked, gint n)
{
	gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;

	while (g_atomic_int_get(asked) < n && g_get_monotonic_time() < end)
	{
		g_main_context_iteration(NULL, FALSE);
		g_usleep(1000);
	}
	g_assert_cmpint(g_atomic_int_get(asked), >=, n);
}

static void
tg_run(guint ms)
{
	g_autoptr(GString) none = g_string_new(NULL);

	pod_test_wait(none, NULL, ms);
}

static void
tg_start(PodTelegramModule *m)
{
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m),
	                                     g_main_context_default(), NULL));
}

/* Dropped with a poll out, with and without stop() first. */
static void
tg_drop_with_poll_out(gboolean stop)
{
	TgHold             hold;
	PodTestServer     *server;
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m;
	gpointer           alive;

	tg_hold_init(&hold);
	server = pod_test_server_new(tg_hold_answer, NULL, &hold);
	m = tg_module(server, seen);
	m->retry_first_ms = 20;
	alive = m;
	g_object_add_weak_pointer(G_OBJECT(m), &alive);

	tg_start(m);
	tg_wait_asked(&hold.asked, 1);
	if (stop)
		pod_event_source_stop(POD_EVENT_SOURCE(m));
	g_object_unref(m);
	g_assert_null(alive);

	g_main_context_invoke(server->context, tg_hold_release, &hold);
	tg_run(300);
	g_assert_cmpstr(seen->str, ==, "");
	g_assert_cmpint(g_atomic_int_get(&hold.asked), ==, 1);

	pod_test_server_free(server);
	tg_hold_clear(&hold);
	g_string_free(seen, TRUE);
}

static void
test_tg_poll_stop_unref(void)
{
	tg_drop_with_poll_out(TRUE);
}

static void
test_tg_poll_unref(void)
{
	tg_drop_with_poll_out(FALSE);
}

static void
test_tg_poll_restart(void)
{
	TgHold             hold;
	PodTestServer     *server;
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m;

	tg_hold_init(&hold);
	server = pod_test_server_new(tg_hold_answer, NULL, &hold);
	m = tg_module(server, seen);
	m->retry_first_ms = 20;

	tg_start(m);
	tg_wait_asked(&hold.asked, 1);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	tg_start(m);
	tg_wait_asked(&hold.asked, 2);

	/* Both are answered: only the second start's asks again. */
	g_main_context_invoke(server->context, tg_hold_release, &hold);
	tg_wait_asked(&hold.asked, 3);
	tg_run(300);
	g_assert_cmpint(g_atomic_int_get(&hold.asked), ==, 3);
	g_assert_cmpuint(pod_test_times(seen->str, "on_message="), ==, 1);

	g_object_unref(m);
	pod_test_server_free(server);
	tg_hold_clear(&hold);
	g_string_free(seen, TRUE);
}

static void
tg_stop_in_event(PodEventSource *source, const gchar *name, GVariant *data,
                 gpointer restart)
{
	(void)data;
	if (g_strcmp0(name, "on_message") != 0)
		return;
	pod_event_source_stop(source);
	if (GPOINTER_TO_INT(restart))
		tg_start(POD_TELEGRAM_MODULE(source));
}

/* An event's handler stops, and may start, the module under the poll. */
static void
tg_event_stops(gboolean restart)
{
	TgHold             hold;
	PodTestServer     *server;
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m;
	gint               want = restart ? 2 : 1;
	gulong             id;

	tg_hold_init(&hold);
	server = pod_test_server_new(tg_hold_answer, NULL, &hold);
	m = tg_module(server, seen);
	id = g_signal_connect(m, "event-fired", G_CALLBACK(tg_stop_in_event),
	                      GINT_TO_POINTER(restart));

	tg_start(m);
	tg_wait_asked(&hold.asked, 1);
	g_main_context_invoke(server->context, tg_hold_release, &hold);
	g_assert_true(pod_test_wait(seen, "on_message=", 5000));
	tg_wait_asked(&hold.asked, want);
	tg_run(300);
	g_assert_cmpint(g_atomic_int_get(&hold.asked), ==, want);

	g_signal_handler_disconnect(m, id);
	g_object_unref(m);
	pod_test_server_free(server);
	tg_hold_clear(&hold);
	g_string_free(seen, TRUE);
}

static void
test_tg_poll_event_stops(void)
{
	tg_event_stops(FALSE);
}

static void
test_tg_poll_event_restarts(void)
{
	tg_event_stops(TRUE);
}

/* ------------------------------------------------------------------ */
/* Polls that fail                                                     */
/* ------------------------------------------------------------------ */

typedef struct
{
	guint        status;      /* 0: the connection is closed instead */
	const gchar *body;        /* (nullable) */
	const gchar *retry_after; /* (nullable): the header */
	guint        ok_at;       /* this request, from 1, is answered well */
	gint         asked;       /* (atomic) */
} TgFail;

static void
tg_fail_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
               GHashTable *query, gpointer data)
{
	TgFail *fail = data;
	guint   n = (guint)g_atomic_int_add(&fail->asked, 1) + 1;

	(void)server;
	(void)path;
	(void)query;
	if (n == fail->ok_at)
	{
		pod_test_answer(msg, "application/json",
		                "{\"ok\":true,\"result\":[]}");
		return;
	}
	if (fail->status == 0)
	{
		g_autoptr(GIOStream) stream =
			soup_server_message_steal_connection(msg);

		g_io_stream_close(stream, NULL, NULL);
		return;
	}
	soup_server_message_set_status(msg, fail->status, NULL);
	if (fail->retry_after != NULL)
		soup_message_headers_append(
			soup_server_message_get_response_headers(msg),
			"Retry-After", fail->retry_after);
	if (fail->body != NULL)
		soup_server_message_set_response(msg, "application/json",
		                                 SOUP_MEMORY_COPY, fail->body,
		                                 strlen(fail->body));
}

/* Runs a module against @fail for @ms; the log must not have the token. */
static PodTelegramModule *
tg_failing(PodTestServer *server, guint first_ms, guint ms, gchar **logged)
{
	static GString    *seen = NULL;
	PodTelegramModule *m;
	PodTestQuiet       quiet;

	if (seen == NULL)
		seen = g_string_new(NULL);
	m = tg_module(server, seen);
	g_free(m->token);
	m->token = g_strdup(TG_TOKEN);
	m->retry_first_ms = first_ms;

	pod_test_quiet_begin(&quiet);
	tg_start(m);
	tg_run(ms);
	*logged = pod_test_quiet_end(&quiet);
	g_assert_null(strstr(*logged, TG_TOKEN));
	return m;
}

static void
tg_counted(TgFail *fail)
{
	PodTestServer     *server = pod_test_server_new(tg_fail_answer, NULL,
	                                                fail);
	g_autofree gchar  *logged = NULL;
	PodTelegramModule *m = tg_failing(server, 200, 1000, &logged);

	/* At 0, 200 and 600 ms; the next is at 1400. */
	g_assert_cmpint(g_atomic_int_get(&fail->asked), >=, 2);
	g_assert_cmpint(g_atomic_int_get(&fail->asked), <=, 3);
	g_assert_nonnull(strstr(logged, "poll failed"));

	g_object_unref(m);
	pod_test_server_free(server);
}

static void
test_tg_fail_500(void)
{
	TgFail fail = { 500, "{\"ok\":false}", NULL, 0, 0 };

	tg_counted(&fail);
}

static void
test_tg_fail_closed(void)
{
	TgFail fail = { 0, NULL, NULL, 0, 0 };

	tg_counted(&fail);
}

static void
test_tg_fail_refused(void)
{
	PodTestServer      server = { 0 };
	g_autofree gchar  *url = g_strdup_printf("http://127.0.0.1:%u",
		pod_test_loopback_free_port());
	g_autofree gchar  *logged = NULL;
	PodTelegramModule *m;

	server.url = url;
	m = tg_failing(&server, 200, 1000, &logged);
	/* Nothing counts them: the wait after the third is the third. */
	g_assert_cmpuint(m->wait_ms, >=, 400);
	g_assert_cmpuint(m->wait_ms, <=, 800);
	g_object_unref(m);
}

/* One failure, and what is then waited for. */
static guint
tg_waits(guint status, const gchar *body, const gchar *header, gchar **logged)
{
	TgFail             fail = { status, body, header, 0, 0 };
	PodTestServer     *server = pod_test_server_new(tg_fail_answer, NULL,
	                                                &fail);
	PodTelegramModule *m = tg_failing(server, 20000, 300, logged);
	guint              wait = m->wait_ms;

	g_assert_cmpint(g_atomic_int_get(&fail.asked), ==, 1);
	g_object_unref(m);
	pod_test_server_free(server);
	return wait;
}

static void
test_tg_fail_retry_after(void)
{
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	g_autofree gchar *c = NULL;
	g_autofree gchar *d = NULL;
	g_autofree gchar *e = NULL;
	g_autofree gchar *f = NULL;

	g_assert_cmpuint(tg_waits(429, "{\"ok\":false,\"parameters\":"
	                          "{\"retry_after\":7}}", "9", &a), ==, 7000);
	g_assert_cmpuint(tg_waits(429, "{\"ok\":false}", "9", &b), ==, 9000);
	g_assert_cmpuint(tg_waits(429, "{\"parameters\":{\"retry_after\":999999}}",
	                          NULL, &c), ==, 3600 * 1000);
	g_assert_cmpuint(tg_waits(429, NULL, "99999999999999999999999", &d),
	                 ==, 3600 * 1000);
	g_assert_cmpuint(tg_waits(429, "not JSON", NULL, &e), ==, 20000);
	/* Only a 429 is believed. */
	g_assert_cmpuint(tg_waits(500, NULL, "9", &f), ==, 20000);
}

static void
test_tg_fail_retry_after_passes(void)
{
	TgFail             fail = { 429,
		"{\"parameters\":{\"retry_after\":1}}", NULL, 0, 0 };
	PodTestServer     *server = pod_test_server_new(tg_fail_answer, NULL,
	                                                &fail);
	g_autofree gchar  *logged = NULL;
	PodTelegramModule *m = tg_failing(server, 20, 700, &logged);

	g_assert_cmpint(g_atomic_int_get(&fail.asked), ==, 1);
	tg_run(700);
	g_assert_cmpint(g_atomic_int_get(&fail.asked), ==, 2);

	g_object_unref(m);
	pod_test_server_free(server);
}

static void
test_tg_fail_token(gconstpointer data)
{
	g_autofree gchar *logged = NULL;

	g_assert_cmpuint(tg_waits(GPOINTER_TO_UINT(data), NULL, NULL, &logged),
	                 ==, TELEGRAM_RETRY_MOST_MS);
	g_assert_nonnull(strstr(logged, "bot token is not accepted"));
}

static void
test_tg_fail_backoff(void)
{
	TgFail             fail = { 500, NULL, NULL, 0, 0 };
	PodTestServer     *server = pod_test_server_new(tg_fail_answer, NULL,
	                                                &fail);
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m = tg_module(server, seen);
	PodTestQuiet       quiet;
	g_autofree gchar  *logged = NULL;

	m->retry_first_ms = 10;
	m->retry_most_ms  = 40;
	pod_test_quiet_begin(&quiet);
	tg_start(m);
	tg_wait_asked(&fail.asked, 6);
	tg_run(5);
	g_assert_cmpuint(m->wait_ms, ==, 40);
	logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	g_string_free(seen, TRUE);
}

/* The wait starts over after an answer that was taken. */
static void
test_tg_fail_recovery(void)
{
	TgFail             fail = { 500, NULL, NULL, 4, 0 };
	PodTestServer     *server = pod_test_server_new(tg_fail_answer, NULL,
	                                                &fail);
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m = tg_module(server, seen);
	PodTestQuiet       quiet;
	g_autofree gchar  *logged = NULL;

	m->retry_first_ms = 100;
	pod_test_quiet_begin(&quiet);
	tg_start(m);
	/* Three fail (100, 200, 400), one is taken, the fifth fails. */
	tg_wait_asked(&fail.asked, 5);
	tg_run(40);
	g_assert_cmpuint(m->wait_ms, ==, 100);
	logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	g_string_free(seen, TRUE);
}

/* A new start() does not carry on with the last one's wait. */
static void
test_tg_fail_start_resets(void)
{
	TgFail             fail = { 500, NULL, NULL, 0, 0 };
	PodTestServer     *server = pod_test_server_new(tg_fail_answer, NULL,
	                                                &fail);
	GString           *seen = g_string_new(NULL);
	PodTelegramModule *m = tg_module(server, seen);
	PodTestQuiet       quiet;
	g_autofree gchar  *logged = NULL;

	m->retry_first_ms = 200;
	pod_test_quiet_begin(&quiet);
	tg_start(m);
	tg_wait_asked(&fail.asked, 2);
	tg_run(40);
	g_assert_cmpuint(m->wait_ms, ==, 400);
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	tg_start(m);
	tg_wait_asked(&fail.asked, 3);
	tg_run(40);
	g_assert_cmpuint(m->wait_ms, ==, 200);
	logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	g_string_free(seen, TRUE);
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
	g_test_add_func("/telegram/poll/stop-unref", test_tg_poll_stop_unref);
	g_test_add_func("/telegram/poll/unref", test_tg_poll_unref);
	g_test_add_func("/telegram/poll/restart", test_tg_poll_restart);
	g_test_add_func("/telegram/poll/event-stops", test_tg_poll_event_stops);
	g_test_add_func("/telegram/poll/event-restarts", test_tg_poll_event_restarts);
	g_test_add_func("/telegram/fail/500", test_tg_fail_500);
	g_test_add_func("/telegram/fail/closed", test_tg_fail_closed);
	g_test_add_func("/telegram/fail/refused", test_tg_fail_refused);
	g_test_add_func("/telegram/fail/retry-after", test_tg_fail_retry_after);
	g_test_add_func("/telegram/fail/retry-after-passes", test_tg_fail_retry_after_passes);
	g_test_add_func("/telegram/fail/backoff", test_tg_fail_backoff);
	g_test_add_func("/telegram/fail/recovery", test_tg_fail_recovery);
	g_test_add_data_func("/telegram/fail/401", GUINT_TO_POINTER(401),
	                     test_tg_fail_token);
	g_test_add_data_func("/telegram/fail/404", GUINT_TO_POINTER(404),
	                     test_tg_fail_token);
	g_test_add_func("/telegram/fail/start-resets", test_tg_fail_start_resets);
    return g_test_run();
}
