/*
 * test-telegram-module.c - Unit tests for PodTelegramModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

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

    return g_test_run();
}
