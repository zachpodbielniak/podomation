/*
 * test-nats-module.c - Unit tests for PodNatsModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include "pod-test-variant.h"
#include "pod-test-quiet.h"
#include "pod-test-socketpair.h"

/*
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "../modules/nats/pod-nats-module.c"

/* ================================================================== */
/* Test: GType registration                                            */
/* ================================================================== */

static void
test_nats_type_registration(void)
{
    GType type;

    type = pod_nats_module_get_type();
    g_assert_true(type != G_TYPE_INVALID);
    g_assert_cmpstr(g_type_name(type), ==, "PodNatsModule");
}

/* ================================================================== */
/* Test: repeated GType calls return same value                        */
/* ================================================================== */

static void
test_nats_type_stable(void)
{
    GType a, b;

    a = pod_nats_module_get_type();
    b = pod_nats_module_get_type();
    g_assert_true(a == b);
}

/* ================================================================== */
/* Test: create instance and verify type hierarchy                     */
/* ================================================================== */

static void
test_nats_instance_type(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    g_assert_nonnull(m);
    g_assert_true(POD_IS_NATS_MODULE(m));
    g_assert_true(POD_IS_MODULE(m));
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_object_unref(m);
}

/* ================================================================== */
/* Test: get_name returns "nats"                                       */
/* ================================================================== */

static void
test_nats_get_name(void)
{
    PodNatsModule *m;
    const gchar   *name;

    m = pod_nats_module_new();
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "nats");
    g_object_unref(m);
}

/* ================================================================== */
/* Test: get_description returns a non-empty string                    */
/* ================================================================== */

static void
test_nats_get_description(void)
{
    PodNatsModule *m;
    const gchar   *desc;

    m = pod_nats_module_new();
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_cmpuint(strlen(desc), >, 0);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: get_help returns a non-empty string                           */
/* ================================================================== */

static void
test_nats_get_help(void)
{
    PodNatsModule *m;
    const gchar   *help;

    m = pod_nats_module_new();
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
/* Test: get_config_example returns a non-empty string                 */
/* ================================================================== */

static void
test_nats_get_config_example(void)
{
    PodNatsModule *m;
    const gchar   *cfg;

    m = pod_nats_module_new();
    cfg = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(cfg);
    g_assert_cmpuint(strlen(cfg), >, 0);
    g_assert_nonnull(strstr(cfg, "nats:"));
    g_assert_nonnull(strstr(cfg, "url:"));
    g_object_unref(m);
}

/* ================================================================== */
/* Test: supported events include all expected events                  */
/* ================================================================== */

static void
test_nats_supported_events(void)
{
    PodNatsModule       *m;
    const gchar * const *events;
    gboolean             found_message    = FALSE;
    gboolean             found_connect    = FALSE;
    gboolean             found_disconnect = FALSE;
    gboolean             found_error      = FALSE;
    guint                i;

    m = pod_nats_module_new();
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);

    for (i = 0; events[i] != NULL; i++)
    {
        if (g_strcmp0(events[i], "on_message") == 0)
            found_message = TRUE;
        else if (g_strcmp0(events[i], "on_connect") == 0)
            found_connect = TRUE;
        else if (g_strcmp0(events[i], "on_disconnect") == 0)
            found_disconnect = TRUE;
        else if (g_strcmp0(events[i], "on_error") == 0)
            found_error = TRUE;
    }

    g_assert_true(found_message);
    g_assert_true(found_connect);
    g_assert_true(found_disconnect);
    g_assert_true(found_error);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: event count is 4                                              */
/* ================================================================== */

static void
test_nats_event_count(void)
{
    PodNatsModule       *m;
    const gchar * const *events;
    guint                count = 0;

    m = pod_nats_module_new();
    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    g_assert_nonnull(events);

    while (events[count] != NULL)
        count++;

    g_assert_cmpuint(count, ==, 4);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: supported handlers include all expected handlers              */
/* ================================================================== */

static void
test_nats_supported_handlers(void)
{
    PodNatsModule       *m;
    const gchar * const *handlers;
    gboolean             found_publish     = FALSE;
    gboolean             found_subscribe   = FALSE;
    gboolean             found_unsubscribe = FALSE;
    gboolean             found_request     = FALSE;
    gboolean             found_flush       = FALSE;
    gboolean             found_status      = FALSE;
    guint                i;

    m = pod_nats_module_new();
    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    for (i = 0; handlers[i] != NULL; i++)
    {
        if (g_strcmp0(handlers[i], "publish") == 0)
            found_publish = TRUE;
        else if (g_strcmp0(handlers[i], "subscribe") == 0)
            found_subscribe = TRUE;
        else if (g_strcmp0(handlers[i], "unsubscribe") == 0)
            found_unsubscribe = TRUE;
        else if (g_strcmp0(handlers[i], "request") == 0)
            found_request = TRUE;
        else if (g_strcmp0(handlers[i], "flush") == 0)
            found_flush = TRUE;
        else if (g_strcmp0(handlers[i], "status") == 0)
            found_status = TRUE;
    }

    g_assert_true(found_publish);
    g_assert_true(found_subscribe);
    g_assert_true(found_unsubscribe);
    g_assert_true(found_request);
    g_assert_true(found_flush);
    g_assert_true(found_status);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler count is 6                                            */
/* ================================================================== */

static void
test_nats_handler_count(void)
{
    PodNatsModule       *m;
    const gchar * const *handlers;
    guint                count = 0;

    m = pod_nats_module_new();
    handlers = pod_event_handler_get_supported_handlers(
        POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    while (handlers[count] != NULL)
        count++;

    g_assert_cmpuint(count, ==, 6);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: event kind is POD_EVENT_KIND_MESSAGE                          */
/* ================================================================== */

static void
test_nats_event_kind(void)
{
    PodNatsModule *m;
    PodEventKind   kind;

    m = pod_nats_module_new();
    kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
    g_assert_cmpint(kind, ==, POD_EVENT_KIND_MESSAGE);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for publish                                    */
/* ================================================================== */

static void
test_nats_handler_params_publish(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 0;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "publish", &n);

    g_assert_cmpuint(n, ==, 3);
    g_assert_nonnull(params);

    g_assert_cmpstr(params[0].name, ==, "subject");
    g_assert_true(params[0].required);

    g_assert_cmpstr(params[1].name, ==, "data");
    g_assert_true(params[1].required);

    g_assert_cmpstr(params[2].name, ==, "reply_to");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for subscribe                                  */
/* ================================================================== */

static void
test_nats_handler_params_subscribe(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 0;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "subscribe", &n);

    g_assert_cmpuint(n, ==, 2);
    g_assert_nonnull(params);

    g_assert_cmpstr(params[0].name, ==, "subject");
    g_assert_true(params[0].required);

    g_assert_cmpstr(params[1].name, ==, "queue_group");
    g_assert_false(params[1].required);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for unsubscribe                                */
/* ================================================================== */

static void
test_nats_handler_params_unsubscribe(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 0;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "unsubscribe", &n);

    g_assert_cmpuint(n, ==, 2);
    g_assert_nonnull(params);

    g_assert_cmpstr(params[0].name, ==, "sid");
    g_assert_true(params[0].required);

    g_assert_cmpstr(params[1].name, ==, "max_msgs");
    g_assert_false(params[1].required);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for request                                    */
/* ================================================================== */

static void
test_nats_handler_params_request(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 0;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "request", &n);

    g_assert_cmpuint(n, ==, 3);
    g_assert_nonnull(params);

    g_assert_cmpstr(params[0].name, ==, "subject");
    g_assert_true(params[0].required);

    g_assert_cmpstr(params[1].name, ==, "data");
    g_assert_true(params[1].required);

    g_assert_cmpstr(params[2].name, ==, "timeout_ms");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for flush (no params)                          */
/* ================================================================== */

static void
test_nats_handler_params_flush(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 99;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "flush", &n);

    g_assert_cmpuint(n, ==, 0);
    g_assert_null(params);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for status (no params)                         */
/* ================================================================== */

static void
test_nats_handler_params_status(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 99;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "status", &n);

    g_assert_cmpuint(n, ==, 0);
    g_assert_null(params);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: handler params for unknown handler                            */
/* ================================================================== */

static void
test_nats_handler_params_unknown(void)
{
    PodNatsModule             *m;
    const PodHandlerParamInfo *params;
    guint                      n = 99;

    m = pod_nats_module_new();
    params = pod_event_handler_get_handler_params(
        POD_EVENT_HANDLER(m), "nonexistent", &n);

    g_assert_cmpuint(n, ==, 0);
    g_assert_null(params);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: default URL property                                          */
/* ================================================================== */

static void
test_nats_property_url_default(void)
{
    PodNatsModule *m;
    gchar         *url = NULL;

    m = pod_nats_module_new();
    g_object_get(G_OBJECT(m), "url", &url, NULL);
    g_assert_nonnull(url);
    g_assert_cmpstr(url, ==, "nats://localhost:4222");
    g_free(url);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: set and get URL property                                      */
/* ================================================================== */

static void
test_nats_property_url_set(void)
{
    PodNatsModule *m;
    gchar         *url = NULL;

    m = pod_nats_module_new();
    g_object_set(G_OBJECT(m), "url", "nats://10.0.0.1:5222", NULL);
    g_object_get(G_OBJECT(m), "url", &url, NULL);
    g_assert_cmpstr(url, ==, "nats://10.0.0.1:5222");
    g_free(url);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: default reconnect delay                                       */
/* ================================================================== */

static void
test_nats_property_reconnect_delay(void)
{
    PodNatsModule *m;
    guint          delay = 0;

    m = pod_nats_module_new();
    g_object_get(G_OBJECT(m), "reconnect-delay-ms", &delay, NULL);
    g_assert_cmpuint(delay, ==, 2000);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: default max reconnects                                        */
/* ================================================================== */

static void
test_nats_property_max_reconnects(void)
{
    PodNatsModule *m;
    guint          max_r = 0;

    m = pod_nats_module_new();
    g_object_get(G_OBJECT(m), "max-reconnects", &max_r, NULL);
    g_assert_cmpuint(max_r, ==, 60);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: activate returns TRUE                                         */
/* ================================================================== */

static void
test_nats_activate(void)
{
    PodNatsModule *m;
    gboolean       ret;

    m = pod_nats_module_new();
    ret = pod_module_activate(POD_MODULE(m));
    g_assert_true(ret);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: unref does not crash                                          */
/* ================================================================== */

static void
test_nats_unref(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    g_assert_nonnull(m);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: multiple instances are independent                            */
/* ================================================================== */

static void
test_nats_multiple_instances(void)
{
    PodNatsModule *m1;
    PodNatsModule *m2;
    gchar         *url1 = NULL;
    gchar         *url2 = NULL;

    m1 = pod_nats_module_new();
    m2 = pod_nats_module_new();
    g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));

    g_object_set(G_OBJECT(m1), "url", "nats://host1:4222", NULL);
    g_object_set(G_OBJECT(m2), "url", "nats://host2:4222", NULL);

    g_object_get(G_OBJECT(m1), "url", &url1, NULL);
    g_object_get(G_OBJECT(m2), "url", &url2, NULL);

    g_assert_cmpstr(url1, ==, "nats://host1:4222");
    g_assert_cmpstr(url2, ==, "nats://host2:4222");

    g_free(url1);
    g_free(url2);
    g_object_unref(m1);
    g_object_unref(m2);
}

/* ================================================================== */
/* Test: pod_module_register returns the correct GType                 */
/* ================================================================== */

static void
test_nats_module_register(void)
{
    GType type;

    type = pod_module_register();
    g_assert_true(type == POD_TYPE_NATS_MODULE);
}

/* ================================================================== */
/* Protocol tests: NATS message formatting                             */
/* ================================================================== */

/* Test: build CONNECT command */
static void
test_nats_protocol_build_connect(void)
{
    PodNatsModule *m;
    gchar         *cmd;

    m = pod_nats_module_new();
    cmd = nats_build_connect_cmd(m);

    g_assert_nonnull(cmd);
    g_assert_true(g_str_has_prefix(cmd, "CONNECT {"));
    g_assert_nonnull(strstr(cmd, "\"verbose\":false"));
    g_assert_nonnull(strstr(cmd, "\"pedantic\":false"));
    g_assert_true(g_str_has_suffix(cmd, "}\r\n"));

    g_free(cmd);
    g_object_unref(m);
}

/* Test: build CONNECT with auth token */
static void
test_nats_protocol_build_connect_with_token(void)
{
    PodNatsModule *m;
    gchar         *cmd;

    m = pod_nats_module_new();
    g_object_set(G_OBJECT(m), "token", "mytoken123", NULL);
    cmd = nats_build_connect_cmd(m);

    g_assert_nonnull(strstr(cmd, "\"auth_token\":\"mytoken123\""));

    g_free(cmd);
    g_object_unref(m);
}

/* Test: build CONNECT with user/pass */
static void
test_nats_protocol_build_connect_with_userpass(void)
{
    PodNatsModule *m;
    gchar         *cmd;

    m = pod_nats_module_new();
    g_object_set(G_OBJECT(m), "user", "admin", "password", "secret", NULL);
    cmd = nats_build_connect_cmd(m);

    g_assert_nonnull(strstr(cmd, "\"user\":\"admin\""));
    g_assert_nonnull(strstr(cmd, "\"pass\":\"secret\""));

    g_free(cmd);
    g_object_unref(m);
}

/* Test: build SUB command without queue group */
static void
test_nats_protocol_build_sub(void)
{
    gchar *cmd;

    cmd = nats_build_sub_cmd("foo.bar", NULL, 1);
    g_assert_cmpstr(cmd, ==, "SUB foo.bar 1\r\n");
    g_free(cmd);
}

/* Test: build SUB command with queue group */
static void
test_nats_protocol_build_sub_queue(void)
{
    gchar *cmd;

    cmd = nats_build_sub_cmd("foo.bar", "workers", 42);
    g_assert_cmpstr(cmd, ==, "SUB foo.bar workers 42\r\n");
    g_free(cmd);
}

/* Test: build UNSUB command without max_msgs */
static void
test_nats_protocol_build_unsub(void)
{
    gchar *cmd;

    cmd = nats_build_unsub_cmd(5, 0);
    g_assert_cmpstr(cmd, ==, "UNSUB 5\r\n");
    g_free(cmd);
}

/* Test: build UNSUB command with max_msgs */
static void
test_nats_protocol_build_unsub_max(void)
{
    gchar *cmd;

    cmd = nats_build_unsub_cmd(5, 10);
    g_assert_cmpstr(cmd, ==, "UNSUB 5 10\r\n");
    g_free(cmd);
}

/* Test: build PUB command without reply_to */
static void
test_nats_protocol_build_pub(void)
{
    gchar *cmd;

    cmd = nats_build_pub_cmd("greeting", NULL, "hello", 5);
    g_assert_cmpstr(cmd, ==, "PUB greeting 5\r\nhello\r\n");
    g_free(cmd);
}

/* Test: build PUB command with reply_to */
static void
test_nats_protocol_build_pub_reply(void)
{
    gchar *cmd;

    cmd = nats_build_pub_cmd("request.topic", "_INBOX.123", "ping", 4);
    g_assert_cmpstr(cmd, ==, "PUB request.topic _INBOX.123 4\r\nping\r\n");
    g_free(cmd);
}

/* Test: build PUB with empty data */
static void
test_nats_protocol_build_pub_empty(void)
{
    gchar *cmd;

    cmd = nats_build_pub_cmd("events.tick", NULL, "", 0);
    g_assert_cmpstr(cmd, ==, "PUB events.tick 0\r\n\r\n");
    g_free(cmd);
}

/* ================================================================== */
/* Protocol tests: NATS message parsing                                */
/* ================================================================== */

/* Test: parse MSG with 3 fields (no reply_to) */
static void
test_nats_protocol_parse_msg_3fields(void)
{
    gchar   *subject = NULL;
    gchar   *sid     = NULL;
    gchar   *reply   = NULL;
    gsize    plen    = 0;
    gsize    hlen    = 0;
    gboolean ok;

    ok = nats_parse_msg_line("MSG foo.bar 1 11", &subject, &sid, &reply, &hlen, &plen);

    g_assert_true(ok);
    g_assert_cmpstr(subject, ==, "foo.bar");
    g_assert_cmpstr(sid, ==, "1");
    g_assert_null(reply);
    g_assert_cmpuint(plen, ==, 11);

    g_free(subject);
    g_free(sid);
    g_free(reply);
}

/* Test: parse MSG with 4 fields (with reply_to) */
static void
test_nats_protocol_parse_msg_4fields(void)
{
    gchar   *subject = NULL;
    gchar   *sid     = NULL;
    gchar   *reply   = NULL;
    gsize    plen    = 0;
    gsize    hlen    = 0;
    gboolean ok;

    ok = nats_parse_msg_line("MSG foo.bar 1 _INBOX.abc 5",
                             &subject, &sid, &reply, &hlen, &plen);

    g_assert_true(ok);
    g_assert_cmpstr(subject, ==, "foo.bar");
    g_assert_cmpstr(sid, ==, "1");
    g_assert_cmpstr(reply, ==, "_INBOX.abc");
    g_assert_cmpuint(plen, ==, 5);

    g_free(subject);
    g_free(sid);
    g_free(reply);
}

/* Test: parse MSG with invalid prefix */
static void
test_nats_protocol_parse_msg_invalid_prefix(void)
{
    gchar   *subject = NULL;
    gchar   *sid     = NULL;
    gchar   *reply   = NULL;
    gsize    plen    = 0;
    gsize    hlen    = 0;
    gboolean ok;

    ok = nats_parse_msg_line("PUB foo 5", &subject, &sid, &reply, &hlen, &plen);

    g_assert_false(ok);
    g_assert_null(subject);
    g_assert_null(sid);
}

/* Test: parse MSG with too few fields */
static void
test_nats_protocol_parse_msg_too_few(void)
{
    gchar   *subject = NULL;
    gchar   *sid     = NULL;
    gchar   *reply   = NULL;
    gsize    plen    = 0;
    gsize    hlen    = 0;
    gboolean ok;

    ok = nats_parse_msg_line("MSG foo", &subject, &sid, &reply, &hlen, &plen);

    g_assert_false(ok);
}

/* Test: parse MSG with too many fields */
static void
test_nats_protocol_parse_msg_too_many(void)
{
    gchar   *subject = NULL;
    gchar   *sid     = NULL;
    gchar   *reply   = NULL;
    gsize    plen    = 0;
    gsize    hlen    = 0;
    gboolean ok;

    ok = nats_parse_msg_line("MSG a b c d e", &subject, &sid, &reply, &hlen, &plen);

    g_assert_false(ok);
}

/* Test: parse INFO JSON */
static void
test_nats_protocol_parse_info(void)
{
    gchar   *server_id = NULL;
    gchar   *version   = NULL;
    gsize    max_payload = 7;
    gboolean ok;

    ok = nats_parse_info(
        "{\"server_id\":\"NCXYZ\",\"version\":\"2.10.0\",\"proto\":1,"
        "\"max_payload\":2048}",
        &server_id, &version, &max_payload);

    g_assert_true(ok);
    g_assert_cmpstr(server_id, ==, "NCXYZ");
    g_assert_cmpstr(version, ==, "2.10.0");
    g_assert_cmpuint(max_payload, ==, 2048);

    g_free(server_id);
    g_free(version);
}

/* Test: parse INFO with minimal JSON */
static void
test_nats_protocol_parse_info_minimal(void)
{
    gchar   *server_id = NULL;
    gchar   *version   = NULL;
    gsize    max_payload = 7;
    gboolean ok;

    ok = nats_parse_info("{}", &server_id, &version, &max_payload);

    g_assert_true(ok);
    g_assert_null(server_id);
    g_assert_null(version);
    g_assert_cmpuint(max_payload, ==, 7);
}

/* Test: parse INFO with invalid JSON */
static void
test_nats_protocol_parse_info_invalid(void)
{
    gchar   *server_id = NULL;
    gchar   *version   = NULL;
    gsize    max_payload = 7;
    gboolean ok;

    ok = nats_parse_info("not json at all", &server_id, &version, &max_payload);

    g_assert_false(ok);
    g_assert_null(server_id);
    g_assert_null(version);
}

/* ================================================================== */
/* Protocol tests: URL parsing                                         */
/* ================================================================== */

static void
test_nats_url_parse_full(void)
{
    gchar  *host = NULL;
    guint16 port = 0;

    nats_parse_url("nats://myhost:5555", &host, &port);

    g_assert_cmpstr(host, ==, "myhost");
    g_assert_cmpuint(port, ==, 5555);

    g_free(host);
}

static void
test_nats_url_parse_no_port(void)
{
    gchar  *host = NULL;
    guint16 port = 0;

    nats_parse_url("nats://myhost", &host, &port);

    g_assert_cmpstr(host, ==, "myhost");
    g_assert_cmpuint(port, ==, 4222);

    g_free(host);
}

static void
test_nats_url_parse_no_scheme(void)
{
    gchar  *host = NULL;
    guint16 port = 0;

    nats_parse_url("example.com:9999", &host, &port);

    g_assert_cmpstr(host, ==, "example.com");
    g_assert_cmpuint(port, ==, 9999);

    g_free(host);
}

static void
test_nats_url_parse_null(void)
{
    gchar  *host = NULL;
    guint16 port = 0;

    nats_parse_url(NULL, &host, &port);

    g_assert_cmpstr(host, ==, "localhost");
    g_assert_cmpuint(port, ==, 4222);

    g_free(host);
}

/* ================================================================== */
/* Protocol tests: PING/PONG and -ERR processing                      */
/* ================================================================== */

/* Test: process_line handles PING (warns when not connected) */
static void
test_nats_process_line_ping(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    /* PING without connection will warn; expect the warning */
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: failed to send PONG*");
    nats_process_line(m, "PING");
    g_test_assert_expected_messages();
    g_object_unref(m);
}

/* Test: process_line handles PONG (no-op) */
static void
test_nats_process_line_pong(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    nats_process_line(m, "PONG");
    g_object_unref(m);
}

/* Test: process_line handles +OK (no-op) */
static void
test_nats_process_line_ok(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    nats_process_line(m, "+OK");
    g_object_unref(m);
}

/* Callback to capture error event */
static gboolean err_test_got_error = FALSE;
static gchar   *err_test_error_msg = NULL;

static void
on_err_test_event(GObject     *source,
                  const gchar *event_name,
                  GVariant    *event_data,
                  gpointer     user_data)
{
    (void)source;
    (void)user_data;

    if (g_strcmp0(event_name, "on_error") == 0)
    {
        const gchar *msg = NULL;

        err_test_got_error = TRUE;
        if (event_data != NULL)
            g_variant_lookup(event_data, "error", "&s", &msg);
        g_free(err_test_error_msg);
        err_test_error_msg = g_strdup(msg);
    }
}

/* Test: process_line handles -ERR */
static void
test_nats_process_line_err(void)
{
    PodNatsModule *m;

    err_test_got_error = FALSE;
    g_clear_pointer(&err_test_error_msg, g_free);

    m = pod_nats_module_new();

    g_signal_connect(m, "event-fired",
                     G_CALLBACK(on_err_test_event), NULL);

    nats_process_line(m, "-ERR 'Authorization Violation'");

    g_assert_true(err_test_got_error);
    g_assert_nonnull(err_test_error_msg);
    g_assert_nonnull(strstr(err_test_error_msg, "Authorization Violation"));

    g_free(err_test_error_msg);
    err_test_error_msg = NULL;
    g_object_unref(m);
}

/* Test: process_line handles MSG header and sets reading_payload */
static void
test_nats_process_line_msg(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    nats_process_line(m, "MSG test.subject 1 5");

    g_assert_true(m->reading_payload);
    g_assert_cmpstr(m->pending_subject, ==, "test.subject");
    g_assert_cmpstr(m->pending_sid, ==, "1");
    g_assert_null(m->pending_reply);
    g_assert_cmpuint(m->pending_len, ==, 5);

    g_object_unref(m);
}

/* Test: process_line handles MSG header with reply_to */
static void
test_nats_process_line_msg_reply(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();
    nats_process_line(m, "MSG test.sub 7 _INBOX.42 12");

    g_assert_true(m->reading_payload);
    g_assert_cmpstr(m->pending_subject, ==, "test.sub");
    g_assert_cmpstr(m->pending_sid, ==, "7");
    g_assert_cmpstr(m->pending_reply, ==, "_INBOX.42");
    g_assert_cmpuint(m->pending_len, ==, 12);

    g_object_unref(m);
}

/* Test: process_payload increments message counter */
static void
test_nats_process_payload(void)
{
    PodNatsModule *m;

    m = pod_nats_module_new();

    /* Set up pending state as if we just parsed a MSG header */
    m->pending_subject = g_strdup("test.sub");
    m->pending_sid     = g_strdup("1");
    m->pending_reply   = NULL;
    m->pending_len     = 5;
    m->reading_payload = TRUE;

    g_assert_cmpuint(m->msgs_received, ==, 0);

    nats_process_payload(m, "hello", 5);

    g_assert_cmpuint(m->msgs_received, ==, 1);
    g_assert_false(m->reading_payload);
    g_assert_null(m->pending_subject);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: status handler returns correct initial state                  */
/* ================================================================== */

static void
test_nats_handler_status_offline(void)
{
    PodNatsModule *m;
    GVariant      *result = NULL;
    gboolean       ok;
    gboolean       conn = TRUE;
    gint64         subs = -1;
    gint64         recv_count = -1;
    gint64         sent_count = -1;

    m = pod_nats_module_new();
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "status", NULL, NULL, &result);

    g_assert_true(ok);
    g_assert_nonnull(result);

    g_variant_lookup(result, "connected",         "b", &conn);
    g_variant_lookup(result, "subscriptions",     "x", &subs);
    g_variant_lookup(result, "messages_received", "x", &recv_count);
    g_variant_lookup(result, "messages_sent",     "x", &sent_count);

    g_assert_false(conn);
    g_assert_cmpint(subs, ==, 0);
    g_assert_cmpint(recv_count, ==, 0);
    g_assert_cmpint(sent_count, ==, 0);

    g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: subscribe handler tracks subscriptions offline                */
/* ================================================================== */

static void
test_nats_handler_subscribe_offline(void)
{
    PodNatsModule *m;
    GVariant      *params;
    GVariant      *result = NULL;
    gboolean       ok;
    const gchar   *sid_str = NULL;

    m = pod_nats_module_new();

    params = pod_test_variant_owned(g_variant_new_parsed("{'subject': <'test.events'>}"));
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "subscribe", NULL, params, &result);

    g_assert_true(ok);
    g_assert_nonnull(result);

    g_variant_lookup(result, "sid", "&s", &sid_str);
    g_assert_nonnull(sid_str);
    g_assert_cmpstr(sid_str, ==, "1");

    /* Verify subscription is tracked */
    g_assert_cmpuint(g_hash_table_size(m->subscriptions), ==, 1);

    g_variant_unref(result);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: publish handler fails when not connected                      */
/* ================================================================== */

static void
test_nats_handler_publish_not_connected(void)
{
    PodNatsModule *m;
    GVariant      *params;
    gboolean       ok;

    m = pod_nats_module_new();

    params = pod_test_variant_owned(g_variant_new_parsed(
        "{'subject': <'test.pub'>, 'data': <'hello'>}"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: publish: not connected");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "publish", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: subscribe requires subject param                              */
/* ================================================================== */

static void
test_nats_handler_subscribe_no_subject(void)
{
    PodNatsModule *m;
    GVariant      *params;
    gboolean       ok;

    m = pod_nats_module_new();

    params = pod_test_variant_owned(g_variant_new_parsed("{'queue_group': <'workers'>}"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: subscribe requires*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "subscribe", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: unsubscribe requires sid param                                */
/* ================================================================== */

static void
test_nats_handler_unsubscribe_no_sid(void)
{
    PodNatsModule *m;
    gboolean       ok;

    m = pod_nats_module_new();

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: unsubscribe requires*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "unsubscribe", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: publish requires subject param                                */
/* ================================================================== */

static void
test_nats_handler_publish_no_subject(void)
{
    PodNatsModule *m;
    GVariant      *params;
    gboolean       ok;

    m = pod_nats_module_new();

    params = pod_test_variant_owned(g_variant_new_parsed("{'data': <'hello'>}"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: publish requires*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "publish", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: unknown handler returns FALSE                                 */
/* ================================================================== */

static void
test_nats_handler_unknown(void)
{
    PodNatsModule *m;
    gboolean       ok;

    m = pod_nats_module_new();

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: unknown handler*");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "nonexistent_handler", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: flush fails when not connected                                */
/* ================================================================== */

static void
test_nats_handler_flush_not_connected(void)
{
    PodNatsModule *m;
    gboolean       ok;

    m = pod_nats_module_new();

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: flush: not connected");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "flush", NULL, NULL, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: request fails when not connected                              */
/* ================================================================== */

static void
test_nats_handler_request_not_connected(void)
{
    PodNatsModule *m;
    GVariant      *params;
    gboolean       ok;

    m = pod_nats_module_new();

    params = pod_test_variant_owned(g_variant_new_parsed(
        "{'subject': <'test.req'>, 'data': <'ping'>}"));
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "nats: request: not connected");
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "request", NULL, params, NULL);
    g_test_assert_expected_messages();

    g_assert_false(ok);

    g_object_unref(m);
}

/* ================================================================== */
/* Test: unsubscribe removes subscription from tracking                */
/* ================================================================== */

static void
test_nats_handler_unsubscribe_removes(void)
{
    PodNatsModule *m;
    GVariant      *params;
    GVariant      *sub_result = NULL;
    gboolean       ok;
    const gchar   *sid_str = NULL;
    GVariant      *unsub_params;

    m = pod_nats_module_new();

    /* Subscribe first */
    params = pod_test_variant_owned(g_variant_new_parsed("{'subject': <'test.topic'>}"));
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "subscribe", NULL, params, &sub_result);
    g_assert_true(ok);
    g_assert_nonnull(sub_result);

    g_variant_lookup(sub_result, "sid", "&s", &sid_str);
    g_assert_cmpuint(g_hash_table_size(m->subscriptions), ==, 1);

    /* Unsubscribe */
    unsub_params = pod_test_variant_owned(g_variant_new_parsed("{'sid': <'1'>}"));
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "unsubscribe", NULL, unsub_params, NULL);
    g_assert_true(ok);

    g_assert_cmpuint(g_hash_table_size(m->subscriptions), ==, 0);

    g_variant_unref(sub_result);
    g_object_unref(m);
}

/* ================================================================== */
/* Test: multiple subscriptions increment SID                          */
/* ================================================================== */

static void
test_nats_handler_subscribe_increments_sid(void)
{
    PodNatsModule *m;
    GVariant      *params;
    GVariant      *result1 = NULL;
    GVariant      *result2 = NULL;
    gboolean       ok;
    const gchar   *sid1 = NULL;
    const gchar   *sid2 = NULL;

    m = pod_nats_module_new();

    params = pod_test_variant_owned(g_variant_new_parsed("{'subject': <'sub.one'>}"));
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "subscribe", NULL, params, &result1);
    g_assert_true(ok);

    params = pod_test_variant_owned(g_variant_new_parsed("{'subject': <'sub.two'>}"));
    ok = pod_event_handler_handle_event(
        POD_EVENT_HANDLER(m), "subscribe", NULL, params, &result2);
    g_assert_true(ok);

    g_variant_lookup(result1, "sid", "&s", &sid1);
    g_variant_lookup(result2, "sid", "&s", &sid2);

    g_assert_cmpstr(sid1, ==, "1");
    g_assert_cmpstr(sid2, ==, "2");

    g_assert_cmpuint(g_hash_table_size(m->subscriptions), ==, 2);

    g_variant_unref(result1);
    g_variant_unref(result2);
    g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */
/* The stream: a connection, with the test as the server               */
/* ================================================================== */

typedef struct
{
    PodNatsModule *module;
    GMainContext  *context;
    GSocket       *server;
    GString       *events;    /* "name:data;" for each event */
    gboolean       ask;       /* make a request from the first message */
    gchar         *answer;
} NatsWire;

static void
nats_wire_event(PodNatsModule *module,
                const gchar   *name,
                GVariant      *data,
                NatsWire      *wire)
{
    const gchar *text = "";

    if (!g_variant_lookup(data, "data", "&s", &text) &&
        !g_variant_lookup(data, "error", "&s", &text))
        g_variant_lookup(data, "reason", "&s", &text);

    g_string_append_printf(wire->events, "%s:%s;", name, text);

    if (wire->ask && g_strcmp0(name, "on_message") == 0)
    {
        GVariant *result = NULL;

        wire->ask = FALSE;
        g_assert_true(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(module), "request", NULL,
            pod_test_variant_owned(g_variant_new_parsed("{'subject': <'q'>, 'data': <'?'>}")),
            &result));
        g_assert_true(g_variant_lookup(result, "response", "s",
                                       &wire->answer));
        g_variant_unref(g_variant_ref_sink(result));
    }
}

static void
nats_wire_open(NatsWire *wire)
{
    GSocketConnection *ours;
    GError            *error = NULL;

    wire->context = g_main_context_new();
    wire->events  = g_string_new(NULL);
    wire->ask     = FALSE;
    wire->answer  = NULL;
    wire->module  = pod_nats_module_new();
    g_signal_connect(wire->module, "event-fired",
                     G_CALLBACK(nats_wire_event), wire);

    wire->module->main_context = g_main_context_ref(wire->context);
    wire->module->running = TRUE;

    pod_test_socketpair(&ours, &wire->server);
    g_assert_true(nats_adopt_connection(wire->module, ours, &error));
    g_assert_no_error(error);
    g_free(pod_test_socketpair_read_until(wire->server, wire->context,
                                          "}\r\n"));
}

static void
nats_wire_close(NatsWire *wire)
{
    PodTestQuiet quiet;

    pod_test_quiet_begin(&quiet);
    pod_event_source_stop(POD_EVENT_SOURCE(wire->module));
    g_free(pod_test_quiet_end(&quiet));
    pod_test_drain(wire->context, 100);

    g_object_unref(wire->module);
    g_object_unref(wire->server);
    g_main_context_unref(wire->context);
    g_string_free(wire->events, TRUE);
    g_free(wire->answer);
}

static void
nats_wire_send(NatsWire    *wire,
               const gchar *data,
               gssize       len)
{
    pod_test_socketpair_send(wire->server, wire->context, data, len);
}

/* A message's data is as long as the server says, whatever is in it: a
 * line break used to end it, and the rest was read as the server's own
 * lines. */
static void
test_nats_wire_payload_is_counted(void)
{
    NatsWire wire;

    nats_wire_open(&wire);
    nats_wire_send(&wire,
                   "MSG a 1 22\r\none\r\nMSG b 2 3\r\nnot\r\nx\r\n"
                   "MSG a 1 0\r\n\r\n"
                   "HMSG a 1 12 16\r\nNATS/1.0\r\n\r\nbody\r\n"
                   "MSG a 1 4\r\nlast\r\n", -1);
    g_assert_cmpstr(wire.events->str, ==,
                    "on_message:one\r\nMSG b 2 3\r\nnot\r\nx;"
                    "on_message:;on_message:body;on_message:last;");
    g_assert_cmpuint(wire.module->msgs_received, ==, 4);
    nats_wire_close(&wire);
}

/* Has @module try a connection whose other end is gone already. */
static void
nats_try_dead_connection(PodNatsModule *module)
{
    GSocketConnection *ours;
    GSocket           *server;
    g_autoptr(GError)  error = NULL;

    pod_test_socketpair(&ours, &server);
    g_object_unref(server);
    g_assert_false(nats_adopt_connection(module, ours, &error));
    g_assert_nonnull(error);
}

/* However an attempt fails there is one timer for the next, on the
 * module's context, and a stop leaves none. */
static void
test_nats_reconnect_one_timer(void)
{
    PodTestQuiet  quiet;
    NatsWire      wire;
    GSource      *timer;
    guint         i;

    nats_wire_open(&wire);
    g_object_set(wire.module, "reconnect-delay-ms", (guint)3600000, NULL);
    pod_test_quiet_begin(&quiet);

    nats_disconnect(wire.module, "test");
    timer = wire.module->reconnect_source;
    pod_test_assert_source_on(timer, wire.context);

    /* One that is lost while it is made, and says so, has both reasons. */
    for (i = 0; i < 5; i++)
    {
        nats_try_dead_connection(wire.module);
        nats_schedule_reconnect(wire.module);
        g_assert_true(wire.module->reconnect_source == timer);
    }

    g_source_ref(timer);
    pod_event_source_stop(POD_EVENT_SOURCE(wire.module));
    g_assert_null(wire.module->reconnect_source);
    pod_test_assert_source_destroyed(timer);
    g_source_unref(timer);

    g_free(pod_test_quiet_end(&quiet));
    nats_wire_close(&wire);
}

/* Being accepted is not being served: only what a server says starts the
 * count of failed attempts again. */
static void
test_nats_reconnect_count(void)
{
    PodTestQuiet quiet;
    NatsWire     wire;

    nats_wire_open(&wire);
    wire.module->reconnect_count = 7;

    pod_test_quiet_begin(&quiet);
    nats_disconnect(wire.module, "test");
    {
        GSocketConnection *ours;

        g_object_unref(wire.server);
        pod_test_socketpair(&ours, &wire.server);
        g_assert_true(nats_adopt_connection(wire.module, ours, NULL));
    }
    g_free(pod_test_quiet_end(&quiet));
    g_assert_cmpuint(wire.module->reconnect_count, ==, 7);

    nats_wire_send(&wire, "INFO {\"server_id\":\"x\"}\r\n", -1);
    g_assert_cmpuint(wire.module->reconnect_count, ==, 0);
    wire.module->reconnect_count = 7;
    nats_wire_send(&wire, "PONG\r\n", -1);
    g_assert_cmpuint(wire.module->reconnect_count, ==, 0);
    nats_wire_close(&wire);
}

/* The same however the bytes arrive. */
static void
test_nats_wire_split_anywhere(void)
{
    static const gchar text[] =
        "PING\r\nMSG a 1 6\r\n\r\n\r\n\r\n\r\nMSG a 1 2\r\nok\r\n";
    NatsWire wire;
    guint    i;

    nats_wire_open(&wire);
    for (i = 0; i < sizeof(text) - 1; i++)
        nats_wire_send(&wire, text + i, 1);
    g_assert_cmpstr(wire.events->str, ==,
                    "on_message:\r\n\r\n\r\n;on_message:ok;");
    nats_wire_close(&wire);
}

/* Each of these leaves no way to tell where the next line starts. */
static void
test_nats_wire_refuses(gconstpointer data)
{
    const gchar  *text = data;
    PodTestQuiet  quiet;
    NatsWire      wire;
    gchar        *said;

    nats_wire_open(&wire);
    pod_test_quiet_begin(&quiet);
    nats_wire_send(&wire, text, -1);
    nats_wire_send(&wire, "\r\nMSG a 1 2\r\nno\r\n", -1);
    said = pod_test_quiet_end(&quiet);

    g_assert_nonnull(strstr(said, "closing the connection"));
    g_assert_false(wire.module->connected);
    g_assert_null(strstr(wire.events->str, "on_message"));
    g_assert_nonnull(strstr(wire.events->str, "on_error:"));
    g_assert_nonnull(strstr(wire.events->str, "on_disconnect:"));
    g_free(said);
    nats_wire_close(&wire);
}

/* A line with no end is given up on before it fills the memory. */
static void
test_nats_wire_endless_line(void)
{
    PodTestQuiet quiet;
    NatsWire     wire;
    gchar       *chunk;
    guint        i;

    chunk = g_strnfill(64 * 1024, 'x');
    nats_wire_open(&wire);
    pod_test_quiet_begin(&quiet);
    for (i = 0; i < 40 && wire.module->connected; i++)
        nats_wire_send(&wire, chunk, -1);
    g_free(pod_test_quiet_end(&quiet));
    g_free(chunk);

    g_assert_false(wire.module->connected);
    g_assert_cmpuint(i, >=, 16);
    g_assert_cmpuint(i, <=, 20);
    nats_wire_close(&wire);
}

/* A handler that waits for a reply is given it, though it runs from
 * inside the reading of another message. */
static gboolean
nats_wire_answer(gpointer user_data)
{
    NatsWire         *wire = user_data;
    g_autofree gchar *sent = NULL;
    gchar           **words;
    gchar            *reply;

    sent = pod_test_socketpair_read_now(wire->server);
    if (sent == NULL || strstr(sent, "PUB q ") == NULL)
        return G_SOURCE_CONTINUE;

    words = g_strsplit(strstr(sent, "PUB q "), " ", 4);
    reply = g_strdup_printf("MSG %s 1 3\r\nyes\r\n", words[2]);
    pod_test_socketpair_write(wire->server, reply, -1);
    g_free(reply);
    g_strfreev(words);
    return G_SOURCE_REMOVE;
}

static void
test_nats_wire_request_from_a_message(void)
{
    NatsWire  wire;
    GSource  *source;

    nats_wire_open(&wire);
    wire.ask = TRUE;
    source = g_idle_source_new();
    g_source_set_callback(source, nats_wire_answer, &wire, NULL);
    g_source_attach(source, wire.context);
    g_source_unref(source);

    nats_wire_send(&wire, "MSG a 1 2\r\ngo\r\n", -1);
    g_assert_cmpstr(wire.answer, ==, "yes");
    nats_wire_close(&wire);
}

/* A subject is a word in a line, and a password a string in JSON. */
static void
test_nats_wire_names_are_words(void)
{
    static const gchar *const bad[] = { "a b", "a\r\nPING", "a\tb", NULL };
    NatsWire       wire;
    PodNatsModule *m;
    gchar         *connect_cmd;
    guint          i;

    nats_wire_open(&wire);
    for (i = 0; bad[i] != NULL; i++)
    {
        PodTestQuiet quiet;
        gchar       *said;

        pod_test_quiet_begin(&quiet);
        g_assert_false(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(wire.module), "publish", NULL,
            pod_test_variant_owned(g_variant_new("(ss)", bad[i], "x")), NULL));
        g_assert_false(pod_event_handler_handle_event(
            POD_EVENT_HANDLER(wire.module), "subscribe", NULL,
            pod_test_variant_owned(g_variant_new("(s)", bad[i])), NULL));
        said = pod_test_quiet_end(&quiet);
        g_assert_nonnull(strstr(said, "refused"));
        g_free(said);
    }
    g_assert_null(pod_test_socketpair_read_now(wire.server));
    nats_wire_close(&wire);

    m = pod_nats_module_new();
    g_object_set(m, "user", "u", "password", "a\"b\\c", NULL);
    connect_cmd = nats_build_connect_cmd(m);
    g_assert_nonnull(strstr(connect_cmd, "\"pass\":\"a\\\"b\\\\c\"}"));
    g_free(connect_cmd);
    g_object_unref(m);
}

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
    PodNatsModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_nats_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nats://a:4222"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "nats://a:4222");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodNatsModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_nats_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nats://a:4222"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("nats://b:4222"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "url", &va, NULL);
    g_object_get(b, "url", &vb, NULL);

    g_assert_cmpstr(va, ==, "nats://a:4222");
    g_assert_cmpstr(vb, ==, "nats://b:4222");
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
    PodNatsModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_nats_module_new();
    g_object_set(tmpl, "url", "nats://a:4222", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "url", &val, NULL);
    g_assert_cmpstr(val, ==, "nats://a:4222");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Module lifecycle tests */
    g_test_add_func("/nats/type-registration",
                    test_nats_type_registration);
    g_test_add_func("/nats/type-stable",
                    test_nats_type_stable);
    g_test_add_func("/nats/instance-type",
                    test_nats_instance_type);
    g_test_add_func("/nats/get-name",
                    test_nats_get_name);
    g_test_add_func("/nats/get-description",
                    test_nats_get_description);
    g_test_add_func("/nats/get-help",
                    test_nats_get_help);
    g_test_add_func("/nats/get-config-example",
                    test_nats_get_config_example);
    g_test_add_func("/nats/activate",
                    test_nats_activate);
    g_test_add_func("/nats/unref",
                    test_nats_unref);
    g_test_add_func("/nats/multiple-instances",
                    test_nats_multiple_instances);
    g_test_add_func("/nats/module-register",
                    test_nats_module_register);

    /* Events and handlers */
    g_test_add_func("/nats/supported-events",
                    test_nats_supported_events);
    g_test_add_func("/nats/event-count",
                    test_nats_event_count);
    g_test_add_func("/nats/supported-handlers",
                    test_nats_supported_handlers);
    g_test_add_func("/nats/handler-count",
                    test_nats_handler_count);
    g_test_add_func("/nats/event-kind",
                    test_nats_event_kind);

    /* Handler params */
    g_test_add_func("/nats/handler-params/publish",
                    test_nats_handler_params_publish);
    g_test_add_func("/nats/handler-params/subscribe",
                    test_nats_handler_params_subscribe);
    g_test_add_func("/nats/handler-params/unsubscribe",
                    test_nats_handler_params_unsubscribe);
    g_test_add_func("/nats/handler-params/request",
                    test_nats_handler_params_request);
    g_test_add_func("/nats/handler-params/flush",
                    test_nats_handler_params_flush);
    g_test_add_func("/nats/handler-params/status",
                    test_nats_handler_params_status);
    g_test_add_func("/nats/handler-params/unknown",
                    test_nats_handler_params_unknown);

    /* Properties */
    g_test_add_func("/nats/property/url-default",
                    test_nats_property_url_default);
    g_test_add_func("/nats/property/url-set",
                    test_nats_property_url_set);
    g_test_add_func("/nats/property/reconnect-delay",
                    test_nats_property_reconnect_delay);
    g_test_add_func("/nats/property/max-reconnects",
                    test_nats_property_max_reconnects);

    /* Protocol formatting */
    g_test_add_func("/nats/protocol/build-connect",
                    test_nats_protocol_build_connect);
    g_test_add_func("/nats/protocol/build-connect-token",
                    test_nats_protocol_build_connect_with_token);
    g_test_add_func("/nats/protocol/build-connect-userpass",
                    test_nats_protocol_build_connect_with_userpass);
    g_test_add_func("/nats/protocol/build-sub",
                    test_nats_protocol_build_sub);
    g_test_add_func("/nats/protocol/build-sub-queue",
                    test_nats_protocol_build_sub_queue);
    g_test_add_func("/nats/protocol/build-unsub",
                    test_nats_protocol_build_unsub);
    g_test_add_func("/nats/protocol/build-unsub-max",
                    test_nats_protocol_build_unsub_max);
    g_test_add_func("/nats/protocol/build-pub",
                    test_nats_protocol_build_pub);
    g_test_add_func("/nats/protocol/build-pub-reply",
                    test_nats_protocol_build_pub_reply);
    g_test_add_func("/nats/protocol/build-pub-empty",
                    test_nats_protocol_build_pub_empty);

    /* Protocol parsing */
    g_test_add_func("/nats/protocol/parse-msg-3fields",
                    test_nats_protocol_parse_msg_3fields);
    g_test_add_func("/nats/protocol/parse-msg-4fields",
                    test_nats_protocol_parse_msg_4fields);
    g_test_add_func("/nats/protocol/parse-msg-invalid-prefix",
                    test_nats_protocol_parse_msg_invalid_prefix);
    g_test_add_func("/nats/protocol/parse-msg-too-few",
                    test_nats_protocol_parse_msg_too_few);
    g_test_add_func("/nats/protocol/parse-msg-too-many",
                    test_nats_protocol_parse_msg_too_many);
    g_test_add_func("/nats/protocol/parse-info",
                    test_nats_protocol_parse_info);
    g_test_add_func("/nats/protocol/parse-info-minimal",
                    test_nats_protocol_parse_info_minimal);
    g_test_add_func("/nats/protocol/parse-info-invalid",
                    test_nats_protocol_parse_info_invalid);

    /* URL parsing */
    g_test_add_func("/nats/url/parse-full",
                    test_nats_url_parse_full);
    g_test_add_func("/nats/url/parse-no-port",
                    test_nats_url_parse_no_port);
    g_test_add_func("/nats/url/parse-no-scheme",
                    test_nats_url_parse_no_scheme);
    g_test_add_func("/nats/url/parse-null",
                    test_nats_url_parse_null);

    /* Line processing */
    g_test_add_func("/nats/process-line/ping",
                    test_nats_process_line_ping);
    g_test_add_func("/nats/process-line/pong",
                    test_nats_process_line_pong);
    g_test_add_func("/nats/process-line/ok",
                    test_nats_process_line_ok);
    g_test_add_func("/nats/process-line/err",
                    test_nats_process_line_err);
    g_test_add_func("/nats/process-line/msg",
                    test_nats_process_line_msg);
    g_test_add_func("/nats/process-line/msg-reply",
                    test_nats_process_line_msg_reply);
    g_test_add_func("/nats/process-payload",
                    test_nats_process_payload);

    /* Handler behavior */
    g_test_add_func("/nats/handler/status-offline",
                    test_nats_handler_status_offline);
    g_test_add_func("/nats/handler/subscribe-offline",
                    test_nats_handler_subscribe_offline);
    g_test_add_func("/nats/handler/publish-not-connected",
                    test_nats_handler_publish_not_connected);
    g_test_add_func("/nats/handler/subscribe-no-subject",
                    test_nats_handler_subscribe_no_subject);
    g_test_add_func("/nats/handler/unsubscribe-no-sid",
                    test_nats_handler_unsubscribe_no_sid);
    g_test_add_func("/nats/handler/publish-no-subject",
                    test_nats_handler_publish_no_subject);
    g_test_add_func("/nats/handler/unknown",
                    test_nats_handler_unknown);
    g_test_add_func("/nats/handler/flush-not-connected",
                    test_nats_handler_flush_not_connected);
    g_test_add_func("/nats/handler/request-not-connected",
                    test_nats_handler_request_not_connected);
    g_test_add_func("/nats/handler/unsubscribe-removes",
                    test_nats_handler_unsubscribe_removes);
    g_test_add_func("/nats/handler/subscribe-increments-sid",
                    test_nats_handler_subscribe_increments_sid);

    g_test_add_func("/nats/instance/keeps-ctor-target",
                    test_instance_keeps_ctor_target);
    g_test_add_func("/nats/instance/different-servers",
                    test_instances_target_different_servers);
    g_test_add_func("/nats/instance/inherits-config",
                    test_instance_inherits_module_config);

    g_test_add_func("/nats/reconnect/one-timer",
                    test_nats_reconnect_one_timer);
    g_test_add_func("/nats/reconnect/count", test_nats_reconnect_count);
    g_test_add_func("/nats/wire/payload-is-counted",
                    test_nats_wire_payload_is_counted);
    g_test_add_func("/nats/wire/split-anywhere",
                    test_nats_wire_split_anywhere);
    g_test_add_data_func("/nats/wire/refuses/too-large",
                         "MSG a 1 1048577", test_nats_wire_refuses);
    g_test_add_data_func("/nats/wire/refuses/wrapping-length",
                         "MSG a 1 18446744073709551615",
                         test_nats_wire_refuses);
    g_test_add_data_func("/nats/wire/refuses/no-length",
                         "MSG a 1 many", test_nats_wire_refuses);
    g_test_add_data_func("/nats/wire/refuses/headers-past-the-end",
                         "HMSG a 1 9 4", test_nats_wire_refuses);
    g_test_add_data_func("/nats/wire/refuses/wrong-end",
                         "MSG a 1 2\r\nmore", test_nats_wire_refuses);
    g_test_add_func("/nats/wire/endless-line", test_nats_wire_endless_line);
    g_test_add_func("/nats/wire/request-from-a-message",
                    test_nats_wire_request_from_a_message);
    g_test_add_func("/nats/wire/names-are-words",
                    test_nats_wire_names_are_words);

    return g_test_run();
}
