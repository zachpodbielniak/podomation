/*
 * test-gotify-module.c - Unit tests for PodGotifyModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

/*
 * Include module sources directly so we can test without separate
 * Makefile rules — single translation unit approach.
 */
#include "pod-test-context.h"
#include "pod-test-quiet.h"

#include "pod-test-stream.h"
#include "../modules/gotify/pod-gotify-module.c"
#include "../modules/gotify/pod-gotify-source.c"
#include "../modules/gotify/pod-gotify-handler.c"

/* ================================================================== */
/* GType registration tests                                           */
/* ================================================================== */

static void
test_gotify_type_registration(void)
{
    GType type;

    type = pod_gotify_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodGotifyModule");
}

static void
test_gotify_type_stable(void)
{
    GType a, b;

    a = pod_gotify_module_get_type();
    b = pod_gotify_module_get_type();
    g_assert_true(a == b);
}

/* ================================================================== */
/* Instance and type hierarchy tests                                  */
/* ================================================================== */

static void
test_gotify_instance_type(void)
{
    PodGotifyModule *m;

    m = pod_gotify_module_new();
    g_assert_nonnull(m);
    g_assert_true(POD_IS_GOTIFY_MODULE(m));
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ================================================================== */
/* Module name and description                                        */
/* ================================================================== */

static void
test_gotify_get_name(void)
{
    PodGotifyModule *m;
    const gchar     *name;

    m = pod_gotify_module_new();
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "gotify");
    g_object_unref(m);
}

static void
test_gotify_get_description(void)
{
    PodGotifyModule *m;
    const gchar     *desc;

    m = pod_gotify_module_new();
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_object_unref(m);
}

/* ================================================================== */
/* Supported events and handlers                                      */
/* ================================================================== */

static void
test_gotify_supported_events(void)
{
    PodGotifyModule     *m;
    const gchar * const *events;
    gboolean             found_message;
    gboolean             found_connected;
    gboolean             found_disconnected;
    guint                i;

    m = pod_gotify_module_new();
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);

    found_message = FALSE;
    found_connected = FALSE;
    found_disconnected = FALSE;
    for (i = 0; events[i] != NULL; i++)
    {
        if (g_strcmp0(events[i], "on_message") == 0)
            found_message = TRUE;
        else if (g_strcmp0(events[i], "on_connected") == 0)
            found_connected = TRUE;
        else if (g_strcmp0(events[i], "on_disconnected") == 0)
            found_disconnected = TRUE;
    }

    g_assert_true(found_message);
    g_assert_true(found_connected);
    g_assert_true(found_disconnected);
    g_object_unref(m);
}

static void
test_gotify_supported_handlers(void)
{
    PodGotifyModule     *m;
    const gchar * const *handlers;
    gboolean             found_send;
    gboolean             found_delete;
    gboolean             found_health;
    guint                i;

    m = pod_gotify_module_new();
    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    found_send = FALSE;
    found_delete = FALSE;
    found_health = FALSE;
    for (i = 0; handlers[i] != NULL; i++)
    {
        if (g_strcmp0(handlers[i], "send_message") == 0)
            found_send = TRUE;
        else if (g_strcmp0(handlers[i], "delete_message") == 0)
            found_delete = TRUE;
        else if (g_strcmp0(handlers[i], "health") == 0)
            found_health = TRUE;
    }

    g_assert_true(found_send);
    g_assert_true(found_delete);
    g_assert_true(found_health);
    g_object_unref(m);
}

static void
test_gotify_handler_count(void)
{
    PodGotifyModule     *m;
    const gchar * const *handlers;
    guint                count = 0;

    m = pod_gotify_module_new();
    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(m));

    while (handlers[count] != NULL)
        count++;

    g_assert_cmpuint(count, ==, 5);
    g_object_unref(m);
}

/* ================================================================== */
/* Property tests                                                     */
/* ================================================================== */

static void
test_gotify_default_properties(void)
{
    PodGotifyModule *m;
    gchar           *url = NULL;
    gchar           *client_token = NULL;
    gchar           *app_token = NULL;
    gboolean         auto_reconnect;
    guint            reconnect_interval;
    gint64           priority;

    m = pod_gotify_module_new();

    g_object_get(m,
                 "url", &url,
                 "client-token", &client_token,
                 "app-token", &app_token,
                 "auto-reconnect", &auto_reconnect,
                 "reconnect-interval", &reconnect_interval,
                 "default-priority", &priority,
                 NULL);

    g_assert_cmpstr(url, ==, "http://localhost:8080");
    g_assert_null(client_token);
    g_assert_null(app_token);
    g_assert_true(auto_reconnect);
    g_assert_cmpuint(reconnect_interval, ==, 10);
    g_assert_cmpint(priority, ==, 5);

    g_free(url);
    g_free(client_token);
    g_free(app_token);
    g_object_unref(m);
}

static void
test_gotify_set_properties(void)
{
    PodGotifyModule *m;
    gchar           *url = NULL;
    gchar           *client_token = NULL;
    gchar           *app_token = NULL;

    m = pod_gotify_module_new();

    g_object_set(m,
                 "url", "https://gotify.example.com",
                 "client-token", "ctest123",
                 "app-token", "atest456",
                 "auto-reconnect", FALSE,
                 "reconnect-interval", 30U,
                 "default-priority", (gint64)8,
                 NULL);

    g_object_get(m,
                 "url", &url,
                 "client-token", &client_token,
                 "app-token", &app_token,
                 NULL);

    g_assert_cmpstr(url, ==, "https://gotify.example.com");
    g_assert_cmpstr(client_token, ==, "ctest123");
    g_assert_cmpstr(app_token, ==, "atest456");

    g_free(url);
    g_free(client_token);
    g_free(app_token);
    g_object_unref(m);
}

/* ================================================================== */
/* Module activation                                                  */
/* ================================================================== */

static void
test_gotify_activate(void)
{
    PodGotifyModule *m;
    gboolean         ok;

    m = pod_gotify_module_new();
    ok = pod_module_activate(POD_MODULE(m));
    g_assert_true(ok);
    g_object_unref(m);
}

/* ================================================================== */
/* URL builder tests                                                  */
/* ================================================================== */

static void
test_gotify_ws_url_from_http(void)
{
    PodGotifyModule *m;
    gchar           *ws_url;

    m = pod_gotify_module_new();
    g_object_set(m,
                 "url", "http://gotify.local:8080",
                 "client-token", "tok123",
                 NULL);

    ws_url = gotify_build_ws_url(m);
    g_assert_cmpstr(ws_url, ==,
                    "ws://gotify.local:8080/stream");
    g_free(ws_url);
    g_object_unref(m);
}

static void
test_gotify_ws_url_from_https(void)
{
    PodGotifyModule *m;
    gchar           *ws_url;

    m = pod_gotify_module_new();
    g_object_set(m,
                 "url", "https://gotify.example.com",
                 "client-token", "securetoken",
                 NULL);

    ws_url = gotify_build_ws_url(m);
    g_assert_cmpstr(ws_url, ==,
                    "wss://gotify.example.com/stream");
    g_free(ws_url);
    g_object_unref(m);
}

static void
test_gotify_ws_url_already_ws(void)
{
    PodGotifyModule *m;
    gchar           *ws_url;

    m = pod_gotify_module_new();
    g_object_set(m,
                 "url", "ws://gotify:8080",
                 "client-token", "t1",
                 NULL);

    ws_url = gotify_build_ws_url(m);
    g_assert_cmpstr(ws_url, ==,
                    "ws://gotify:8080/stream");
    g_free(ws_url);
    g_object_unref(m);
}

static void
test_gotify_rest_url(void)
{
    PodGotifyModule *m;
    gchar           *url;

    m = pod_gotify_module_new();
    g_object_set(m, "url", "http://gotify.local:8080", NULL);

    url = gotify_build_rest_url(m, "message");
    g_assert_cmpstr(url, ==, "http://gotify.local:8080/message");
    g_free(url);

    g_object_unref(m);
}

static void
test_gotify_rest_url_trailing_slash(void)
{
    PodGotifyModule *m;
    gchar           *url;

    m = pod_gotify_module_new();
    g_object_set(m, "url", "http://gotify.local:8080/", NULL);

    url = gotify_build_rest_url(m, "message");
    g_assert_cmpstr(url, ==, "http://gotify.local:8080/message");
    g_free(url);

    g_object_unref(m);
}

/* ================================================================== */
/* Message parsing tests                                              */
/* ================================================================== */

static void
test_gotify_parse_message_basic(void)
{
    JsonParser *parser;
    JsonObject *obj;
    GVariant   *v;
    gint64      msg_id = 0;
    const gchar *msg;
    const gchar *title;
    gint64       priority;

    parser = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser,
        "{\"id\":42,\"appid\":1,\"message\":\"hello\","
        "\"title\":\"Test\",\"priority\":7,\"date\":\"2026-03-07T12:00:00Z\"}",
        -1, NULL));

    obj = json_node_get_object(json_parser_get_root(parser));
    v = parse_gotify_message(obj, &msg_id);
    g_assert_nonnull(v);
    g_assert_cmpint(msg_id, ==, 42);

    g_assert_true(g_variant_lookup(v, "message", "&s", &msg));
    g_assert_cmpstr(msg, ==, "hello");

    g_assert_true(g_variant_lookup(v, "title", "&s", &title));
    g_assert_cmpstr(title, ==, "Test");

    g_assert_true(g_variant_lookup(v, "priority", "x", &priority));
    g_assert_cmpint(priority, ==, 7);

    g_variant_unref(v);
    g_object_unref(parser);
}

static void
test_gotify_parse_message_empty_fields(void)
{
    JsonParser  *parser;
    JsonObject  *obj;
    GVariant    *v;
    gint64       msg_id = 0;
    const gchar *msg;
    const gchar *title;
    gint64       priority;

    parser = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser,
        "{\"id\":0,\"appid\":0,\"message\":\"\","
        "\"title\":\"\",\"priority\":0,\"date\":\"\"}",
        -1, NULL));

    obj = json_node_get_object(json_parser_get_root(parser));
    v = parse_gotify_message(obj, &msg_id);
    g_assert_nonnull(v);
    g_assert_cmpint(msg_id, ==, 0);

    g_assert_true(g_variant_lookup(v, "message", "&s", &msg));
    g_assert_cmpstr(msg, ==, "");

    g_assert_true(g_variant_lookup(v, "title", "&s", &title));
    g_assert_cmpstr(title, ==, "");

    g_assert_true(g_variant_lookup(v, "priority", "x", &priority));
    g_assert_cmpint(priority, ==, 0);

    g_variant_unref(v);
    g_object_unref(parser);
}

static void
test_gotify_parse_message_missing_fields(void)
{
    JsonParser  *parser;
    JsonObject  *obj;
    GVariant    *v;
    gint64       msg_id = 0;
    const gchar *msg;

    parser = json_parser_new();
    /* Minimal JSON with only required fields */
    g_assert_true(json_parser_load_from_data(parser,
        "{\"id\":99}", -1, NULL));

    obj = json_node_get_object(json_parser_get_root(parser));
    v = parse_gotify_message(obj, &msg_id);
    g_assert_nonnull(v);
    g_assert_cmpint(msg_id, ==, 99);

    /* Missing message defaults to "" */
    g_assert_true(g_variant_lookup(v, "message", "&s", &msg));
    g_assert_cmpstr(msg, ==, "");

    g_variant_unref(v);
    g_object_unref(parser);
}

static void
test_gotify_parse_message_with_extras(void)
{
    JsonParser  *parser;
    JsonObject  *obj;
    GVariant    *v;
    GVariant    *extras;
    gint64       msg_id = 0;

    parser = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser,
        "{\"id\":5,\"appid\":2,\"message\":\"md test\","
        "\"title\":\"MD\",\"priority\":3,\"date\":\"\","
        "\"extras\":{\"contentType\":\"text/markdown\"}}",
        -1, NULL));

    obj = json_node_get_object(json_parser_get_root(parser));
    v = parse_gotify_message(obj, &msg_id);
    g_assert_nonnull(v);
    g_assert_cmpint(msg_id, ==, 5);

    /* Extras should be present as a nested dict */
    extras = g_variant_lookup_value(v, "extras", G_VARIANT_TYPE("a{sv}"));
    g_assert_nonnull(extras);
    g_variant_unref(extras);

    g_variant_unref(v);
    g_object_unref(parser);
}

static void
test_gotify_parse_message_null_extras(void)
{
    JsonParser  *parser;
    JsonObject  *obj;
    GVariant    *v;
    GVariant    *extras;
    gint64       msg_id = 0;

    parser = json_parser_new();
    g_assert_true(json_parser_load_from_data(parser,
        "{\"id\":10,\"appid\":1,\"message\":\"no extras\","
        "\"title\":\"\",\"priority\":0,\"date\":\"\","
        "\"extras\":null}",
        -1, NULL));

    obj = json_node_get_object(json_parser_get_root(parser));
    v = parse_gotify_message(obj, &msg_id);
    g_assert_nonnull(v);

    /* Null extras should not be included */
    extras = g_variant_lookup_value(v, "extras", G_VARIANT_TYPE("a{sv}"));
    g_assert_null(extras);

    g_variant_unref(v);
    g_object_unref(parser);
}

/* ================================================================== */
/* Edge case: unknown handler event                                   */
/* ================================================================== */

static void
test_gotify_unknown_handler(void)
{
    PodGotifyModule *m;
    gboolean         ok;

    m = pod_gotify_module_new();

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unknown handler*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "nonexistent", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: send_message without app_token                          */
/* ================================================================== */

static void
test_gotify_send_no_token(void)
{
    PodGotifyModule *m;
    GVariant        *params;
    gboolean         ok;

    m = pod_gotify_module_new();
    /* app_token is NULL by default */

    params = g_variant_ref_sink(
        g_variant_new_parsed("{'message': <'test'>}"));

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*app_token*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "send_message", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: send_message without message param                      */
/* ================================================================== */

static void
test_gotify_send_no_message(void)
{
    PodGotifyModule *m;
    GVariant        *params;
    gboolean         ok;

    m = pod_gotify_module_new();
    g_object_set(m, "app-token", "test-token", NULL);

    params = g_variant_ref_sink(
        g_variant_new_parsed("{'title': <'only title'>}"));

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*message*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "send_message", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);
    g_variant_unref(params);
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: delete_message without id                               */
/* ================================================================== */

static void
test_gotify_delete_no_id(void)
{
    PodGotifyModule *m;
    gboolean         ok;

    m = pod_gotify_module_new();

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*delete_message*id*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "delete_message", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: multiple instances should be independent                */
/* ================================================================== */

static void
test_gotify_multiple_instances(void)
{
    PodGotifyModule *a, *b;
    gchar *url_a = NULL, *url_b = NULL;

    a = pod_gotify_module_new();
    b = pod_gotify_module_new();

    g_object_set(a, "url", "http://server-a:8080", NULL);
    g_object_set(b, "url", "http://server-b:9090", NULL);

    g_object_get(a, "url", &url_a, NULL);
    g_object_get(b, "url", &url_b, NULL);

    g_assert_cmpstr(url_a, ==, "http://server-a:8080");
    g_assert_cmpstr(url_b, ==, "http://server-b:9090");

    g_free(url_a);
    g_free(url_b);
    g_object_unref(a);
    g_object_unref(b);
}

/* ================================================================== */
/* Edge case: unref without start/stop should not crash               */
/* ================================================================== */

static void
test_gotify_unref_without_start(void)
{
    PodGotifyModule *m;

    m = pod_gotify_module_new();
    g_assert_nonnull(m);
    /* Immediate unref — should dispose cleanly without
     * ever starting the WebSocket */
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: start without client_token warns                        */
/* ================================================================== */

static void
test_gotify_start_no_token(void)
{
    PodGotifyModule *m;

    m = pod_gotify_module_new();
    /* client_token is NULL by default */

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*client_token*");
    pod_event_source_start(POD_EVENT_SOURCE(m), NULL, NULL);
    g_test_assert_expected_messages();

    /* Should still mark as listening (it will retry on reconnect) */
    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: property set then re-set replaces value                 */
/* ================================================================== */

static void
test_gotify_property_replace(void)
{
    PodGotifyModule *m;
    gchar *val = NULL;

    m = pod_gotify_module_new();
    g_object_set(m, "url", "http://first:8080", NULL);
    g_object_set(m, "url", "http://second:9090", NULL);

    g_object_get(m, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "http://second:9090");

    g_free(val);
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: ws_url with NULL url returns NULL                       */
/* ================================================================== */

static void
test_gotify_ws_url_null(void)
{
    PodGotifyModule *m;
    gchar           *ws_url;

    m = pod_gotify_module_new();
    g_free(m->url);
    m->url = NULL;

    ws_url = gotify_build_ws_url(m);
    g_assert_null(ws_url);

    m->url = g_strdup("http://localhost:8080");
    g_object_unref(m);
}

/* ================================================================== */
/* Edge case: rest_url with NULL url returns NULL                     */
/* ================================================================== */

static void
test_gotify_rest_url_null(void)
{
    PodGotifyModule *m;
    gchar           *url;

    m = pod_gotify_module_new();
    g_free(m->url);
    m->url = NULL;

    url = gotify_build_rest_url(m, "health");
    g_assert_null(url);

    m->url = g_strdup("http://localhost:8080");
    g_object_unref(m);
}

/* ================================================================== */
/* main                                                               */
/* ================================================================== */


/* ------------------------------------------------------------------ */
/* Per-pod targets                                                     */
/*                                                                     */
/* The module took its target only from the `modules:` YAML block, so   */
/* one engine could talk to exactly one server. Each pod now names its  */
/* own, falling back to the module-level config when it does not.       */
/* ------------------------------------------------------------------ */

static void
test_instance_keeps_ctor_target(void)
{
    PodGotifyModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_gotify_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodGotifyModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_gotify_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://b.example.com"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "url", &va, NULL);
    g_object_get(b, "url", &vb, NULL);

    g_assert_cmpstr(va, ==, "https://a.example.com");
    g_assert_cmpstr(vb, ==, "https://b.example.com");
    g_assert_true(a != b);

    g_free(va);
    g_free(vb);
    g_object_unref(a);
    g_object_unref(b);
    g_object_unref(tmpl);
}

/* No constructor argument: the module-level config must still apply. */
static void
test_instance_inherits_module_config(void)
{
    PodGotifyModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_gotify_module_new();
    g_object_set(tmpl, "url", "https://a.example.com", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

/* ================================================================== */
/* The reconnect timer lands on the context start() was handed        */
/*                                                                    */
/* schedule_reconnect() is reached from on_ws_closed() and            */
/* on_ws_error(), neither of which is handed a context, and it used   */
/* to call g_timeout_add_seconds() -- which attaches to the *global   */
/* default* context however the thread-default is set. Under an       */
/* embedded engine that is a loop nobody runs, so a Gotify connection */
/* that dropped was never re-established while the module went on     */
/* reporting itself as listening. The g_source_remove() that paired   */
/* with it searched the same default context, so stop() could not     */
/* have cancelled the timer either -- which is the second half here.  */
/* ================================================================== */

static void
test_gotify_reconnect_honours_its_context(void)
{
    PodGotifyModule *m;
    GMainContext    *context;
    PodTestQuiet     quiet;
    gchar           *logged;

    m = pod_gotify_module_new();
    m->auto_reconnect       = TRUE;
    m->reconnect_interval_s = 3600;

    context = g_main_context_new();

    /* No client_token: start() refuses to dial and says so. */
    pod_test_quiet_begin(&quiet);
    pod_event_source_start(POD_EVENT_SOURCE(m), context, NULL);
    logged = pod_test_quiet_end(&quiet);
    g_assert_nonnull(g_strstr_len(logged, -1, "client_token"));
    g_free(logged);

    pod_test_quiet_begin(&quiet);
    schedule_reconnect(m);
    g_free(pod_test_quiet_end(&quiet));

    pod_test_assert_source_on(m->reconnect_source, context);

    /*
     * Due now, and the default context still must not run it. This is
     * the assertion the old spelling fails: g_timeout_add_seconds() put
     * the timer exactly there.
     */
    pod_test_make_due(m->reconnect_source);
    pod_test_drain(g_main_context_default(), 20);
    g_assert_nonnull(m->reconnect_source);

    /* The context it was given does run it -- and it clears itself. */
    pod_test_quiet_begin(&quiet);
    pod_test_drain(context, 20);
    logged = pod_test_quiet_end(&quiet);
    g_assert_nonnull(g_strstr_len(logged, -1, "client_token"));
    g_free(logged);
    g_assert_null(m->reconnect_source);

    /*
     * And stop() reaches a pending one on the context it is on. The
     * evidence is that it does not fire afterwards, not that the field
     * went NULL: dropping the id without removing anything -- which is
     * what stop() did whenever g_source_remove() looked in the wrong
     * context -- leaves a live timer and a tidy-looking struct.
     */
    pod_test_quiet_begin(&quiet);
    schedule_reconnect(m);
    g_free(pod_test_quiet_end(&quiet));
    g_assert_nonnull(m->reconnect_source);
    pod_test_make_due(m->reconnect_source);

    pod_event_source_stop(POD_EVENT_SOURCE(m));
    g_assert_null(m->reconnect_source);

    pod_test_quiet_begin(&quiet);
    pod_test_drain(context, 20);
    logged = pod_test_quiet_end(&quiet);
    g_assert_null(g_strstr_len(logged, -1, "client_token"));
    g_free(logged);

    g_main_context_unref(context);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* The stream and the backfill, and what is not taken from them        */
/* ------------------------------------------------------------------ */

typedef struct
{
	const gchar             *pushed[4];  /* sent once connected */
	const gchar             *backfill;   /* (nullable) */
	SoupWebsocketConnection *ws;
} GotifyServer;

static void
gotify_answer(SoupServer *server, SoupServerMessage *msg, const char *path,
              GHashTable *query, gpointer data)
{
	GotifyServer *g = data;

	(void)server;
	(void)path;
	(void)query;
	pod_test_answer(msg, "application/json",
	                g->backfill != NULL ? g->backfill
	                                    : "{\"messages\":[]}");
}

static void
gotify_socket(SoupServer *server, SoupServerMessage *msg, const char *path,
              SoupWebsocketConnection *ws, gpointer data)
{
	GotifyServer *g = data;
	guint         i;

	(void)server;
	(void)msg;
	(void)path;
	g->ws = g_object_ref(ws);
	for (i = 0; i < G_N_ELEMENTS(g->pushed) && g->pushed[i] != NULL; i++)
		soup_websocket_connection_send_text(ws, g->pushed[i]);
}

/* Until the message "good" has arrived. @last is the number kept. */
static gchar *
gotify_follow(GotifyServer *g, gint64 since, gint64 *last, gchar **logged,
              gint64 *cpu)
{
	PodTestServer   *server = pod_test_server_new(gotify_answer,
	                                              gotify_socket, g);
	PodGotifyModule *m = g_object_new(POD_TYPE_GOTIFY_MODULE, NULL);
	GString         *seen = g_string_new(NULL);
	PodTestQuiet     quiet;
	gint64           from;

	g_signal_connect(m, "event-fired", G_CALLBACK(pod_test_seen_cb), seen);
	g_free(m->url);
	m->url = g_strdup(server->url);
	g_free(m->client_token);
	m->client_token = g_strdup("token");
	m->auto_reconnect = FALSE;
	m->last_message_id = since;

	pod_test_quiet_begin(&quiet);
	from = pod_test_cpu_ms();
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(m),
	                                     g_main_context_default(), NULL));
	g_assert_true(pod_test_wait(seen, "on_message=good;", 20000));
	if (cpu != NULL)
		*cpu = pod_test_cpu_ms() - from;
	*last = m->last_message_id;
	pod_event_source_stop(POD_EVENT_SOURCE(m));
	pod_test_wait(seen, NULL, 50);
	*logged = pod_test_quiet_end(&quiet);

	g_object_unref(m);
	pod_test_server_free(server);
	g_clear_object(&g->ws);
	return g_string_free(seen, FALSE);
}

#define GOTIFY_GOOD "{\"id\":3,\"message\":\"good\"}"

static void
test_gotify_stream_bad(void)
{
	GotifyServer      g = { { "{\"id\":7,bad", "{\"id\":8,worse",
	                          GOTIFY_GOOD, NULL }, NULL, NULL };
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            last = 0;

	seen = gotify_follow(&g, 0, &last, &logged, NULL);
	g_assert_cmpuint(pod_test_times(seen, "on_message="), ==, 1);
	g_assert_cmpint(last, ==, 8);
	g_assert_cmpuint(pod_test_times(logged, "dropped a text"), ==, 1);
}

/* libsoup takes no more than 128 KiB in one message of a WebSocket. */
static void
test_gotify_stream_colliding(void)
{
	g_autofree gchar *bad = pod_test_names(
		"{\"id\":7,\"message\":\"bad\",\"extras\":{",
		"\"", "\":1", ",", "}}", 3000, TRUE);
	GotifyServer      g = { { NULL, GOTIFY_GOOD, NULL }, NULL, NULL };
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            last = 0;
	gint64            cpu = 0;

	g.pushed[0] = bad;
	seen = gotify_follow(&g, 0, &last, &logged, &cpu);
	g_assert_null(strstr(seen, "on_message=bad;"));
	g_assert_cmpint(last, ==, 7);
	g_assert_cmpuint(pod_test_times(logged, "dropped a text"), ==, 1);
	g_assert_cmpint(cpu, <, POD_TEST_CPU_LIMIT(700));
}

static void
test_gotify_stream_backfill_ordinary(void)
{
	GotifyServer      g = { { NULL }, NULL, NULL };
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            last = 0;

	g.backfill = "{\"messages\":[{\"id\":9,\"message\":\"good\"}]}";
	seen = gotify_follow(&g, 5, &last, &logged, NULL);
	g_assert_cmpint(last, ==, 9);
	g_assert_null(strstr(logged, "dropped"));
}

static void
gotify_backfill_refused(const gchar *backfill, gint64 *cpu, const gchar *log)
{
	GotifyServer      g = { { GOTIFY_GOOD, NULL }, NULL, NULL };
	g_autofree gchar *logged = NULL;
	g_autofree gchar *seen = NULL;
	gint64            last = 0;

	g.backfill = backfill;
	seen = gotify_follow(&g, 5, &last, &logged, cpu);
	g_assert_null(strstr(seen, "on_message=bad;"));
	g_assert_cmpint(last, ==, 9);
	g_assert_cmpuint(pod_test_times(logged, log), ==, 1);
}

static void
test_gotify_stream_backfill_colliding(void)
{
	g_autofree gchar *bad = pod_test_names(
		"{\"messages\":[{\"id\":9,\"message\":\"bad\",\"extras\":{",
		"\"", "\":1", ",", "}}]}", 26000, TRUE);
	gint64 cpu = 0;

	gotify_backfill_refused(bad, &cpu, "dropped 1 of them");
	g_assert_cmpint(cpu, <, POD_TEST_CPU_LIMIT(700));
}

static void
test_gotify_stream_backfill_too_long(void)
{
	g_autofree gchar *fill = g_strnfill(GOTIFY_MAX_BACKFILL, 'x');
	g_autofree gchar *bad = g_strconcat(
		"{\"messages\":[{\"id\":9,\"message\":\"", fill, "\"}]}", NULL);

	gotify_backfill_refused(bad, NULL, "dropped a text");
}

/* Ten messages, 6 to 15, of which one is refused; and "good" after them on
 * the stream, which is what is waited for. */
static void
gotify_one_of_ten(guint at, const gchar *tail, const gchar *want,
                  gint64 want_last, const gchar *log)
{
	g_autofree gchar  *names = pod_test_names(",\"extras\":{", "\"", "\":1",
	                                          ",", "}", 3000, TRUE);
	g_autoptr(GString) page = g_string_new("{\"messages\":[");
	GotifyServer       g = { { GOTIFY_GOOD, NULL }, NULL, NULL };
	g_autofree gchar  *logged = NULL;
	g_autofree gchar  *seen = NULL;
	gint64             last = 0;
	guint              i;

	for (i = 0; i < 10; i++)
		g_string_append_printf(page, "%s{\"id\":%u,\"message\":\"m%u\"%s}",
		                       i > 0 ? "," : "", 6 + i, i,
		                       i == at ? names : "");
	g_string_append(page, tail);
	g.backfill = page->str;
	seen = gotify_follow(&g, 5, &last, &logged, NULL);
	g_assert_nonnull(strstr(seen, want));
	g_assert_cmpuint(pod_test_times(seen, "on_message=m"), ==,
	                 pod_test_times(want, "on_message=m"));
	g_assert_cmpint(last, ==, want_last);
	g_assert_cmpuint(pod_test_times(logged, log), ==, 1);
}

static void
test_gotify_stream_backfill_fifth(void)
{
	gotify_one_of_ten(4, "]}",
		"on_message=m0;on_message=m1;on_message=m2;on_message=m3;"
		"on_message=m5;on_message=m6;on_message=m7;on_message=m8;"
		"on_message=m9;", 15, "dropped 1 of them");
}

/* Its number counts also when it is the largest. */
static void
test_gotify_stream_backfill_last(void)
{
	gotify_one_of_ten(9, "]}",
		"on_message=m0;on_message=m1;on_message=m2;on_message=m3;"
		"on_message=m4;on_message=m5;on_message=m6;on_message=m7;"
		"on_message=m8;", 15, "dropped 1 of them");
}

static void
test_gotify_stream_backfill_broken(void)
{
	gotify_one_of_ten(4, "],\"paging\":", "on_message=good;", 15,
	                  "dropped a text");
}


int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Type and hierarchy */
    g_test_add_func("/gotify/type-registration",
                    test_gotify_type_registration);
    g_test_add_func("/gotify/type-stable",
                    test_gotify_type_stable);
    g_test_add_func("/gotify/instance-type",
                    test_gotify_instance_type);

    /* Module metadata */
    g_test_add_func("/gotify/get-name",
                    test_gotify_get_name);
    g_test_add_func("/gotify/get-description",
                    test_gotify_get_description);
    g_test_add_func("/gotify/supported-events",
                    test_gotify_supported_events);
    g_test_add_func("/gotify/supported-handlers",
                    test_gotify_supported_handlers);
    g_test_add_func("/gotify/handler-count",
                    test_gotify_handler_count);
    g_test_add_func("/gotify/activate",
                    test_gotify_activate);

    /* Properties */
    g_test_add_func("/gotify/default-properties",
                    test_gotify_default_properties);
    g_test_add_func("/gotify/set-properties",
                    test_gotify_set_properties);

    /* URL builders */
    g_test_add_func("/gotify/ws-url-from-http",
                    test_gotify_ws_url_from_http);
    g_test_add_func("/gotify/ws-url-from-https",
                    test_gotify_ws_url_from_https);
    g_test_add_func("/gotify/ws-url-already-ws",
                    test_gotify_ws_url_already_ws);
    g_test_add_func("/gotify/rest-url",
                    test_gotify_rest_url);
    g_test_add_func("/gotify/rest-url-trailing-slash",
                    test_gotify_rest_url_trailing_slash);

    /* Message parsing */
    g_test_add_func("/gotify/parse-message-basic",
                    test_gotify_parse_message_basic);
    g_test_add_func("/gotify/parse-message-empty-fields",
                    test_gotify_parse_message_empty_fields);
    g_test_add_func("/gotify/parse-message-missing-fields",
                    test_gotify_parse_message_missing_fields);
    g_test_add_func("/gotify/parse-message-with-extras",
                    test_gotify_parse_message_with_extras);
    g_test_add_func("/gotify/parse-message-null-extras",
                    test_gotify_parse_message_null_extras);

    /* Edge cases */
    g_test_add_func("/gotify/unknown-handler",
                    test_gotify_unknown_handler);
    g_test_add_func("/gotify/send-no-token",
                    test_gotify_send_no_token);
    g_test_add_func("/gotify/send-no-message",
                    test_gotify_send_no_message);
    g_test_add_func("/gotify/delete-no-id",
                    test_gotify_delete_no_id);
    g_test_add_func("/gotify/multiple-instances",
                    test_gotify_multiple_instances);
    g_test_add_func("/gotify/unref-without-start",
                    test_gotify_unref_without_start);
    g_test_add_func("/gotify/start-no-token",
                    test_gotify_start_no_token);
    g_test_add_func("/gotify/property-replace",
                    test_gotify_property_replace);
    g_test_add_func("/gotify/ws-url-null",
                    test_gotify_ws_url_null);
    g_test_add_func("/gotify/rest-url-null",
                    test_gotify_rest_url_null);

    g_test_add_func("/gotify/instance/keeps-ctor-target",
                    test_instance_keeps_ctor_target);
    g_test_add_func("/gotify/instance/different-servers",
                    test_instances_target_different_servers);
    g_test_add_func("/gotify/instance/inherits-config",
                    test_instance_inherits_module_config);

    g_test_add_func("/gotify/reconnect-honours-its-context",
                    test_gotify_reconnect_honours_its_context);

	g_test_add_func("/gotify/stream/bad", test_gotify_stream_bad);
	g_test_add_func("/gotify/stream/colliding", test_gotify_stream_colliding);
	g_test_add_func("/gotify/stream/backfill-ordinary", test_gotify_stream_backfill_ordinary);
	g_test_add_func("/gotify/stream/backfill-colliding", test_gotify_stream_backfill_colliding);
	g_test_add_func("/gotify/stream/backfill-too-long", test_gotify_stream_backfill_too_long);
	g_test_add_func("/gotify/stream/backfill-fifth", test_gotify_stream_backfill_fifth);
	g_test_add_func("/gotify/stream/backfill-last", test_gotify_stream_backfill_last);
	g_test_add_func("/gotify/stream/backfill-broken", test_gotify_stream_backfill_broken);
    return g_test_run();
}
