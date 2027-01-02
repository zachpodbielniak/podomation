/*
 * test-network-module.c - Unit tests for PodNetworkModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Include the module source directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */

#include <podomation.h>
#include <glib/gstdio.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../modules/network/pod-network-module.c"

/* ================================================================== */
/* 1. Module lifecycle: new returns non-NULL                           */
/* ================================================================== */

static void
test_module_new_nonnull(void)
{
    PodNetworkModule *m;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    g_assert_nonnull(m);
    g_object_unref(m);
}

/* ================================================================== */
/* 2. Module name is "network"                                         */
/* ================================================================== */

static void
test_module_name(void)
{
    PodNetworkModule *m;
    const gchar *name;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    name = pod_module_get_name(POD_MODULE(m));
    g_assert_cmpstr(name, ==, "network");
    g_object_unref(m);
}

/* ================================================================== */
/* 3. Module description is non-empty and mentions HTTP                */
/* ================================================================== */

static void
test_module_description(void)
{
    PodNetworkModule *m;
    const gchar *desc;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    desc = pod_module_get_description(POD_MODULE(m));
    g_assert_nonnull(desc);
    g_assert_true(strlen(desc) > 0);
    g_assert_nonnull(strstr(desc, "HTTP"));
    g_object_unref(m);
}

/* ================================================================== */
/* 4. get_help is non-empty and contains key sections                  */
/* ================================================================== */

static void
test_module_get_help(void)
{
    PodNetworkModule *m;
    const gchar *help;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    help = pod_module_get_help(POD_MODULE(m));
    g_assert_nonnull(help);
    g_assert_true(strlen(help) > 0);
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));
    g_assert_nonnull(strstr(help, "http_get"));
    g_assert_nonnull(strstr(help, "http_put"));
    g_assert_nonnull(strstr(help, "http_delete"));
    g_assert_nonnull(strstr(help, "download"));
    g_assert_nonnull(strstr(help, "upload"));
    g_assert_nonnull(strstr(help, "oauth2_refresh"));
    g_assert_nonnull(strstr(help, "paginate"));
    g_object_unref(m);
}

/* ================================================================== */
/* 5. get_config_example is non-empty and contains expected keys       */
/* ================================================================== */

static void
test_module_config_example(void)
{
    PodNetworkModule *m;
    const gchar *example;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    example = pod_module_get_config_example(POD_MODULE(m));
    g_assert_nonnull(example);
    g_assert_true(strlen(example) > 0);
    g_assert_nonnull(strstr(example, "timeout_seconds"));
    g_assert_nonnull(strstr(example, "default_user_agent"));
    g_assert_nonnull(strstr(example, "max_redirects"));
    g_object_unref(m);
}

/* ================================================================== */
/* 6. Supported handlers includes ALL expected handlers                */
/* ================================================================== */

static void
test_supported_handlers(void)
{
    PodNetworkModule    *m;
    const gchar *const  *handlers;
    gboolean found_http_get      = FALSE;
    gboolean found_http_post     = FALSE;
    gboolean found_http_put      = FALSE;
    gboolean found_http_delete   = FALSE;
    gboolean found_http_patch    = FALSE;
    gboolean found_http_head     = FALSE;
    gboolean found_http_options  = FALSE;
    gboolean found_http_request  = FALSE;
    gboolean found_download      = FALSE;
    gboolean found_upload        = FALSE;
    gboolean found_oauth2        = FALSE;
    gboolean found_paginate      = FALSE;
    guint i;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    for (i = 0; handlers[i] != NULL; i++)
    {
        if (g_strcmp0(handlers[i], "http_get") == 0)
            found_http_get = TRUE;
        else if (g_strcmp0(handlers[i], "http_post") == 0)
            found_http_post = TRUE;
        else if (g_strcmp0(handlers[i], "http_put") == 0)
            found_http_put = TRUE;
        else if (g_strcmp0(handlers[i], "http_delete") == 0)
            found_http_delete = TRUE;
        else if (g_strcmp0(handlers[i], "http_patch") == 0)
            found_http_patch = TRUE;
        else if (g_strcmp0(handlers[i], "http_head") == 0)
            found_http_head = TRUE;
        else if (g_strcmp0(handlers[i], "http_options") == 0)
            found_http_options = TRUE;
        else if (g_strcmp0(handlers[i], "http_request") == 0)
            found_http_request = TRUE;
        else if (g_strcmp0(handlers[i], "download") == 0)
            found_download = TRUE;
        else if (g_strcmp0(handlers[i], "upload") == 0)
            found_upload = TRUE;
        else if (g_strcmp0(handlers[i], "oauth2_refresh") == 0)
            found_oauth2 = TRUE;
        else if (g_strcmp0(handlers[i], "paginate") == 0)
            found_paginate = TRUE;
    }

    g_assert_true(found_http_get);
    g_assert_true(found_http_post);
    g_assert_true(found_http_put);
    g_assert_true(found_http_delete);
    g_assert_true(found_http_patch);
    g_assert_true(found_http_head);
    g_assert_true(found_http_options);
    g_assert_true(found_http_request);
    g_assert_true(found_download);
    g_assert_true(found_upload);
    g_assert_true(found_oauth2);
    g_assert_true(found_paginate);

    g_object_unref(m);
}

/* ================================================================== */
/* 7. Handler params: http_get — 9 params, url required                */
/* ================================================================== */

static void
test_params_http_get(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_get", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);

    /* First param is url, required */
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    /* body is optional */
    g_assert_cmpstr(params[1].name, ==, "body");
    g_assert_false(params[1].required);

    /* auth_type is optional */
    g_assert_cmpstr(params[4].name, ==, "auth_type");
    g_assert_false(params[4].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 8. Handler params: http_post — same structure as http_get           */
/* ================================================================== */

static void
test_params_http_post(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_post", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 9. Handler params: http_put — same 9 params                         */
/* ================================================================== */

static void
test_params_http_put(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_put", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 10. Handler params: http_delete — same 9 params                     */
/* ================================================================== */

static void
test_params_http_delete(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_delete", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 11. Handler params: http_patch — same 9 params                      */
/* ================================================================== */

static void
test_params_http_patch(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_patch", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 12. Handler params: http_head — same 9 params                       */
/* ================================================================== */

static void
test_params_http_head(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_head", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 13. Handler params: http_options — same 9 params                    */
/* ================================================================== */

static void
test_params_http_options(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_options", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 9);
    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 14. Handler params: http_request — 10 params, method+url required   */
/* ================================================================== */

static void
test_params_http_request(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "http_request", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 10);

    g_assert_cmpstr(params[0].name, ==, "method");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "url");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "body");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 15. Handler params: download — 5 params                             */
/* ================================================================== */

static void
test_params_download(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "download", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 5);

    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "output_path");
    g_assert_true(params[1].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 16. Handler params: upload — 6 params                               */
/* ================================================================== */

static void
test_params_upload(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "upload", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 6);

    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "file_path");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "field_name");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 17. Handler params: oauth2_refresh — 5 params, 4 required           */
/* ================================================================== */

static void
test_params_oauth2_refresh(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "oauth2_refresh", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 5);

    g_assert_cmpstr(params[0].name, ==, "token_url");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "client_id");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "client_secret");
    g_assert_true(params[2].required);
    g_assert_cmpstr(params[3].name, ==, "refresh_token");
    g_assert_true(params[3].required);
    g_assert_cmpstr(params[4].name, ==, "scope");
    g_assert_false(params[4].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 18. Handler params: paginate — 8 params                             */
/* ================================================================== */

static void
test_params_paginate(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "paginate", &n);

    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 8);

    g_assert_cmpstr(params[0].name, ==, "url");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "strategy");
    g_assert_true(params[1].required);
    g_assert_cmpstr(params[2].name, ==, "max_pages");
    g_assert_false(params[2].required);

    g_object_unref(m);
}

/* ================================================================== */
/* 19. Handler params: unknown handler returns NULL                    */
/* ================================================================== */

static void
test_params_unknown_handler(void)
{
    PodNetworkModule        *m;
    const PodHandlerParamInfo *params;
    guint n = 42;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    params = pod_event_handler_get_handler_params(
                 POD_EVENT_HANDLER(m), "nonexistent_handler", &n);

    g_assert_null(params);
    g_assert_cmpuint(n, ==, 0);

    g_object_unref(m);
}

/* ================================================================== */
/* 20. build_auth_header_value: bearer                                 */
/* ================================================================== */

static void
test_auth_header_bearer(void)
{
    gchar *val;

    val = build_auth_header_value("bearer", "my-token-123");
    g_assert_nonnull(val);
    g_assert_cmpstr(val, ==, "Bearer my-token-123");
    g_free(val);
}

/* ================================================================== */
/* 21. build_auth_header_value: basic                                  */
/* ================================================================== */

static void
test_auth_header_basic(void)
{
    gchar *val;
    gchar *expected_b64;

    /* "user:pass" -> base64 */
    expected_b64 = g_base64_encode((const guchar *)"user:pass",
                                   strlen("user:pass"));

    val = build_auth_header_value("basic", "user:pass");
    g_assert_nonnull(val);

    /* Should be "Basic <base64>" */
    {
        gchar *expected = g_strdup_printf("Basic %s", expected_b64);
        g_assert_cmpstr(val, ==, expected);
        g_free(expected);
    }

    g_free(expected_b64);
    g_free(val);
}

/* ================================================================== */
/* 22. build_auth_header_value: unknown type returns NULL               */
/* ================================================================== */

static void
test_auth_header_unknown(void)
{
    gchar *val;

    val = build_auth_header_value("digest", "credentials");
    g_assert_null(val);
}

/* ================================================================== */
/* 23. build_auth_header_value: NULL inputs                            */
/* ================================================================== */

static void
test_auth_header_null(void)
{
    g_assert_null(build_auth_header_value(NULL, "token"));
    g_assert_null(build_auth_header_value("bearer", NULL));
    g_assert_null(build_auth_header_value(NULL, NULL));
}

/* ================================================================== */
/* 24. build_auth_header_value: bearer case insensitive                */
/* ================================================================== */

static void
test_auth_header_bearer_case_insensitive(void)
{
    gchar *val;

    val = build_auth_header_value("Bearer", "tok");
    g_assert_nonnull(val);
    g_assert_cmpstr(val, ==, "Bearer tok");
    g_free(val);

    val = build_auth_header_value("BEARER", "tok");
    g_assert_nonnull(val);
    g_assert_cmpstr(val, ==, "Bearer tok");
    g_free(val);
}

/* ================================================================== */
/* 25. get_string_param: extracts string from a{sv}                    */
/* ================================================================== */

static void
test_get_string_param(void)
{
    GVariantBuilder builder;
    GVariant *params;
    const gchar *val;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "url",
                          g_variant_new_string("https://example.com"));
    g_variant_builder_add(&builder, "{sv}", "body",
                          g_variant_new_string("hello"));
    params = g_variant_builder_end(&builder);

    val = get_string_param(params, "url");
    g_assert_cmpstr(val, ==, "https://example.com");

    val = get_string_param(params, "body");
    g_assert_cmpstr(val, ==, "hello");

    val = get_string_param(params, "nonexistent");
    g_assert_null(val);

    g_variant_unref(params);
}

/* ================================================================== */
/* Which requests carry a credential, and so never follow a redirect   */
/* ================================================================== */

static GVariant *
cred_params(const gchar *auth_type,
            const gchar *auth_value,
            const gchar *headers)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    if (auth_type != NULL)
        g_variant_builder_add(&builder, "{sv}", "auth_type",
                              g_variant_new_string(auth_type));
    if (auth_value != NULL)
        g_variant_builder_add(&builder, "{sv}", "auth_value",
                              g_variant_new_string(auth_value));
    if (headers != NULL)
        g_variant_builder_add(&builder, "{sv}", "headers",
                              g_variant_new_string(headers));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* Only the names on the short list are harmless, in any case of letters. */
static void
test_header_name_is_harmless(void)
{
    g_assert_true(header_name_is_harmless("Accept"));
    g_assert_true(header_name_is_harmless("accept-LANGUAGE"));
    g_assert_true(header_name_is_harmless("User-Agent"));

    g_assert_false(header_name_is_harmless("Authorization"));
    g_assert_false(header_name_is_harmless("Cookie"));
    g_assert_false(header_name_is_harmless("X-Vault-Token"));
    g_assert_false(header_name_is_harmless("X-Signature"));
    g_assert_false(header_name_is_harmless("X-Hub-Signature"));
    g_assert_false(header_name_is_harmless("X-Amz-Signature"));
    g_assert_false(header_name_is_harmless("Content-Type"));
    g_assert_false(header_name_is_harmless("Accept-Encoding"));
}

/*
 * auth params, URL userinfo and a header not known to be harmless each make
 * a request credentialed; a plain GET with Accept does not.
 */
static void
test_request_carries_credentials(void)
{
    GVariant *params;

    params = cred_params("bearer", "tok", NULL);
    g_assert_true(request_carries_credentials("https://api.example/", params));
    g_variant_unref(params);

    params = cred_params("api_key", "k", NULL);
    g_assert_true(request_carries_credentials("https://api.example/", params));
    g_variant_unref(params);

    params = cred_params(NULL, NULL, NULL);
    g_assert_true(request_carries_credentials(
        "https://user:pw@api.example/", params));
    g_assert_false(request_carries_credentials("https://api.example/", params));
    g_assert_false(request_carries_credentials(NULL, params));
    g_variant_unref(params);

    params = cred_params(NULL, NULL, "{\"X-Vault-Token\": \"s.x\"}");
    g_assert_true(request_carries_credentials("https://api.example/", params));
    g_variant_unref(params);

    params = cred_params(NULL, NULL, "{\"Accept\": \"application/json\"}");
    g_assert_false(request_carries_credentials("https://api.example/", params));
    g_variant_unref(params);

    /* Headers that do not parse are never applied, so carry nothing. */
    params = cred_params(NULL, NULL, "{not json");
    g_assert_false(request_carries_credentials("https://api.example/", params));
    g_variant_unref(params);

    /* An auth type without a value adds no header. */
    params = cred_params("bearer", NULL, NULL);
    g_assert_false(request_carries_credentials("https://api.example/", params));
    g_variant_unref(params);
}

/* create_http_message() marks exactly the credentialed ones. */
static void
test_create_http_message_declares(void)
{
    GVariant    *params;
    SoupMessage *msg;

    params = cred_params("bearer", "tok", NULL);
    msg = create_http_message("GET", "https://api.example/", params);
    g_assert_nonnull(msg);
    g_assert_true((soup_message_get_flags(msg) & SOUP_MESSAGE_NO_REDIRECT) != 0);
    g_object_unref(msg);
    g_variant_unref(params);

    params = cred_params(NULL, NULL, NULL);
    msg = create_http_message("GET", "https://api.example/", params);
    g_assert_nonnull(msg);
    g_assert_true((soup_message_get_flags(msg) & SOUP_MESSAGE_NO_REDIRECT) == 0);
    g_object_unref(msg);
    g_variant_unref(params);
}

/* ================================================================== */
/* Over loopback (POD_TEST_INTEGRATION): a redirect a credentialed     */
/* request is answered with                                            */
/* ================================================================== */

/*
 * The handlers send synchronously, so the servers run on a thread of
 * their own with its own context; on this thread a blocking send would
 * wait for an answer nobody turns the loop to give.
 */
typedef struct {
    GMutex        lock;
    GCond         cond;
    GMainContext *context;
    GMainLoop    *loop;
    GThread      *thread;
    SoupServer   *origin;
    SoupServer   *elsewhere;
    gchar        *origin_url;
    gchar        *elsewhere_url;
    guint         elsewhere_hits;   /* written on the server thread */
    gboolean      ready;
} Redirector;

static guint
redirector_listen(SoupServer *server)
{
    GSList *uris;
    guint   port;

    g_assert_true(soup_server_listen_local(server, 0,
                                           SOUP_SERVER_LISTEN_IPV4_ONLY,
                                           NULL));
    uris = soup_server_get_uris(server);
    g_assert_nonnull(uris);
    port = (guint)g_uri_get_port(uris->data);
    g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);

    return port;
}

static void
redirector_origin_handler(SoupServer        *server,
                          SoupServerMessage *msg,
                          const char        *path,
                          GHashTable        *query,
                          gpointer           user_data)
{
    Redirector       *r = user_data;
    g_autofree gchar *target = NULL;

    (void)server;
    (void)query;

    target = g_strconcat(r->elsewhere_url, path, NULL);
    soup_server_message_set_redirect(msg, SOUP_STATUS_FOUND, target);
}

static void
redirector_elsewhere_handler(SoupServer        *server,
                             SoupServerMessage *msg,
                             const char        *path,
                             GHashTable        *query,
                             gpointer           user_data)
{
    Redirector *r = user_data;

    (void)server;
    (void)path;
    (void)query;

    g_atomic_int_inc(&r->elsewhere_hits);
    soup_server_message_set_status(msg, SOUP_STATUS_OK, NULL);
    soup_server_message_set_response(msg, "text/plain", SOUP_MEMORY_STATIC,
                                     "landed", 6);
}

static gpointer
redirector_thread(gpointer data)
{
    Redirector *r = data;

    g_main_context_push_thread_default(r->context);

    r->elsewhere = soup_server_new(NULL, NULL);
    soup_server_add_handler(r->elsewhere, NULL,
                            redirector_elsewhere_handler, r, NULL);
    r->elsewhere_url = g_strdup_printf("http://127.0.0.1:%u",
                                       redirector_listen(r->elsewhere));

    r->origin = soup_server_new(NULL, NULL);
    soup_server_add_handler(r->origin, NULL,
                            redirector_origin_handler, r, NULL);
    r->origin_url = g_strdup_printf("http://127.0.0.1:%u",
                                    redirector_listen(r->origin));

    g_mutex_lock(&r->lock);
    r->ready = TRUE;
    g_cond_signal(&r->cond);
    g_mutex_unlock(&r->lock);

    g_main_loop_run(r->loop);

    soup_server_disconnect(r->origin);
    soup_server_disconnect(r->elsewhere);
    g_clear_object(&r->origin);
    g_clear_object(&r->elsewhere);

    g_main_context_pop_thread_default(r->context);
    return NULL;
}

static Redirector *
redirector_start(void)
{
    Redirector *r = g_new0(Redirector, 1);

    g_mutex_init(&r->lock);
    g_cond_init(&r->cond);
    r->context = g_main_context_new();
    r->loop    = g_main_loop_new(r->context, FALSE);
    r->thread  = g_thread_new("redirector", redirector_thread, r);

    g_mutex_lock(&r->lock);
    while (!r->ready)
        g_cond_wait(&r->cond, &r->lock);
    g_mutex_unlock(&r->lock);

    return r;
}

static void
redirector_stop(Redirector *r)
{
    g_main_loop_quit(r->loop);
    g_thread_join(r->thread);
    g_main_loop_unref(r->loop);
    g_main_context_unref(r->context);
    g_mutex_clear(&r->lock);
    g_cond_clear(&r->cond);
    g_free(r->origin_url);
    g_free(r->elsewhere_url);
    g_free(r);
}

static GVariant *
redirect_params(gboolean with_auth, const gchar *follow)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    if (with_auth)
    {
        g_variant_builder_add(&builder, "{sv}", "auth_type",
                              g_variant_new_string("bearer"));
        g_variant_builder_add(&builder, "{sv}", "auth_value",
                              g_variant_new_string("hunter2"));
    }
    if (follow != NULL)
        g_variant_builder_add(&builder, "{sv}", "follow_redirects",
                              g_variant_new_string(follow));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static guint32
result_status(GVariant *result)
{
    guint32 status = 0;

    g_assert_true(g_variant_lookup(result, "status_code", "u", &status));
    return status;
}

/* With auth, the default (follow) refuses the redirect and says why. */
static void
test_loopback_credentialed_request_refuses(void)
{
    PodNetworkModule *m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    Redirector       *r = redirector_start();
    g_autofree gchar *url = g_strconcat(r->origin_url, "/api", NULL);
    GVariant         *params = redirect_params(TRUE, NULL);
    GVariant         *result = NULL;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*never sends a credential across a redirect*");
    g_assert_false(execute_http_request(m, "GET", url, params, &result));
    g_test_assert_expected_messages();

    g_assert_null(result);
    g_assert_cmpuint(g_atomic_int_get(&r->elsewhere_hits), ==, 0);

    g_variant_unref(params);
    redirector_stop(r);
    g_object_unref(m);
}

/* follow_redirects: false still hands back the 3xx itself, as before. */
static void
test_loopback_follow_false_returns_the_redirect(void)
{
    PodNetworkModule *m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    Redirector       *r = redirector_start();
    g_autofree gchar *url = g_strconcat(r->origin_url, "/api", NULL);
    GVariant         *params = redirect_params(TRUE, "false");
    GVariant         *result = NULL;

    g_assert_true(execute_http_request(m, "GET", url, params, &result));
    g_assert_nonnull(result);
    g_assert_cmpuint(result_status(result), ==, SOUP_STATUS_FOUND);
    g_assert_cmpuint(g_atomic_int_get(&r->elsewhere_hits), ==, 0);

    g_variant_unref(result);
    g_variant_unref(params);
    redirector_stop(r);
    g_object_unref(m);
}

/* Without auth there is nothing to leak, and the redirect is followed. */
static void
test_loopback_anonymous_request_follows(void)
{
    PodNetworkModule *m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    Redirector       *r = redirector_start();
    g_autofree gchar *url = g_strconcat(r->origin_url, "/feed", NULL);
    GVariant         *params = redirect_params(FALSE, NULL);
    GVariant         *result = NULL;

    g_assert_true(execute_http_request(m, "GET", url, params, &result));
    g_assert_nonnull(result);
    g_assert_cmpuint(result_status(result), ==, SOUP_STATUS_OK);
    g_assert_cmpuint(g_atomic_int_get(&r->elsewhere_hits), ==, 1);

    g_variant_unref(result);
    g_variant_unref(params);
    redirector_stop(r);
    g_object_unref(m);
}

static void
skip_loopback(void)
{
    g_test_skip("loopback HTTP tests: set POD_TEST_INTEGRATION=1");
}

/* ================================================================== */
/* 26. get_string_param: NULL params returns NULL                      */
/* ================================================================== */

static void
test_get_string_param_null(void)
{
    g_assert_null(get_string_param(NULL, "url"));
}

/* ================================================================== */
/* 27. get_bool_param: various formats                                 */
/* ================================================================== */

static void
test_get_bool_param(void)
{
    GVariantBuilder builder;
    GVariant *params;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "flag_true",
                          g_variant_new_string("true"));
    g_variant_builder_add(&builder, "{sv}", "flag_false",
                          g_variant_new_string("false"));
    g_variant_builder_add(&builder, "{sv}", "flag_bool",
                          g_variant_new_boolean(TRUE));
    params = g_variant_builder_end(&builder);

    g_assert_true(get_bool_param(params, "flag_true", FALSE));
    g_assert_false(get_bool_param(params, "flag_false", TRUE));
    g_assert_true(get_bool_param(params, "flag_bool", FALSE));
    /* Missing key -> default */
    g_assert_true(get_bool_param(params, "missing", TRUE));
    g_assert_false(get_bool_param(params, "missing", FALSE));

    g_variant_unref(params);
}

/* ================================================================== */
/* 28. get_uint_param: various formats                                 */
/* ================================================================== */

static void
test_get_uint_param(void)
{
    GVariantBuilder builder;
    GVariant *params;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "timeout_u",
                          g_variant_new_uint32(42));
    g_variant_builder_add(&builder, "{sv}", "timeout_i",
                          g_variant_new_int64(99));
    g_variant_builder_add(&builder, "{sv}", "timeout_s",
                          g_variant_new_string("123"));
    params = g_variant_builder_end(&builder);

    g_assert_cmpuint(get_uint_param(params, "timeout_u", 0), ==, 42);
    g_assert_cmpuint(get_uint_param(params, "timeout_i", 0), ==, 99);
    g_assert_cmpuint(get_uint_param(params, "timeout_s", 0), ==, 123);
    /* Missing -> default */
    g_assert_cmpuint(get_uint_param(params, "missing", 77), ==, 77);

    g_variant_unref(params);
}

/* ================================================================== */
/* 29. handler_name_to_method mapping                                  */
/* ================================================================== */

static void
test_handler_name_to_method(void)
{
    g_assert_cmpstr(handler_name_to_method("http_get"), ==, SOUP_METHOD_GET);
    g_assert_cmpstr(handler_name_to_method("http_post"), ==, SOUP_METHOD_POST);
    g_assert_cmpstr(handler_name_to_method("http_put"), ==, SOUP_METHOD_PUT);
    g_assert_cmpstr(handler_name_to_method("http_delete"), ==, SOUP_METHOD_DELETE);
    g_assert_cmpstr(handler_name_to_method("http_patch"), ==, SOUP_METHOD_PATCH);
    g_assert_cmpstr(handler_name_to_method("http_head"), ==, SOUP_METHOD_HEAD);
    g_assert_cmpstr(handler_name_to_method("http_options"), ==, SOUP_METHOD_OPTIONS);
    g_assert_null(handler_name_to_method("unknown"));
    g_assert_null(handler_name_to_method("download"));
}

/* ================================================================== */
/* 30. normalize_params: a{sv} passthrough                             */
/* ================================================================== */

static void
test_normalize_params_dict(void)
{
    GVariantBuilder builder;
    GVariant *params;
    GVariant *norm;
    const gchar *url_val = NULL;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "url",
                          g_variant_new_string("https://test.com"));
    params = g_variant_builder_end(&builder);

    norm = normalize_params("http_get", params);
    g_assert_nonnull(norm);
    g_assert_true(g_variant_is_of_type(norm, G_VARIANT_TYPE("a{sv}")));
    g_variant_lookup(norm, "url", "&s", &url_val);
    g_assert_cmpstr(url_val, ==, "https://test.com");

    g_variant_unref(norm);
    g_variant_unref(params);
}

/* ================================================================== */
/* 31. normalize_params: single string becomes url                     */
/* ================================================================== */

static void
test_normalize_params_string(void)
{
    GVariant *params;
    GVariant *norm;
    const gchar *url_val = NULL;

    params = g_variant_new_string("https://test.com");

    norm = normalize_params("http_get", params);
    g_assert_nonnull(norm);
    g_assert_true(g_variant_is_of_type(norm, G_VARIANT_TYPE("a{sv}")));
    g_variant_lookup(norm, "url", "&s", &url_val);
    g_assert_cmpstr(url_val, ==, "https://test.com");

    g_variant_unref(norm);
    g_variant_unref(params);
}

/* ================================================================== */
/* 32. normalize_params: tuple becomes url + body                      */
/* ================================================================== */

static void
test_normalize_params_tuple(void)
{
    GVariant *params;
    GVariant *norm;
    const gchar *url_val = NULL;
    const gchar *body_val = NULL;

    params = g_variant_new("(ss)", "https://test.com", "data=1");

    norm = normalize_params("http_post", params);
    g_assert_nonnull(norm);
    g_assert_true(g_variant_is_of_type(norm, G_VARIANT_TYPE("a{sv}")));
    g_variant_lookup(norm, "url", "&s", &url_val);
    g_assert_cmpstr(url_val, ==, "https://test.com");
    g_variant_lookup(norm, "body", "&s", &body_val);
    g_assert_cmpstr(body_val, ==, "data=1");

    g_variant_unref(norm);
    g_variant_unref(params);
}

/* ================================================================== */
/* 33. normalize_params: NULL yields empty dict                        */
/* ================================================================== */

static void
test_normalize_params_null(void)
{
    GVariant *norm;

    norm = normalize_params("http_get", NULL);
    g_assert_nonnull(norm);
    g_assert_true(g_variant_is_of_type(norm, G_VARIANT_TYPE("a{sv}")));
    g_assert_cmpuint(g_variant_n_children(norm), ==, 0);

    g_variant_unref(norm);
}

/* extract_json_cursor() of the tree of @body. */
static gchar *
cursor_of(const gchar *body, const gchar *path)
{
    g_autoptr(JsonParser) parser = NULL;

    if (body != NULL)
        parser = network_json_parse(body);
    return extract_json_cursor(
        parser != NULL ? json_parser_get_root(parser) : NULL, path);
}

/* ================================================================== */
/* 34. extract_json_cursor: simple dot path                            */
/* ================================================================== */

static void
test_extract_json_cursor_simple(void)
{
    const gchar *json = "{\"next_cursor\": \"abc123\"}";
    gchar *cursor;

    cursor = cursor_of(json, "next_cursor");
    g_assert_nonnull(cursor);
    g_assert_cmpstr(cursor, ==, "abc123");
    g_free(cursor);
}

/* ================================================================== */
/* 35. extract_json_cursor: nested dot path                            */
/* ================================================================== */

static void
test_extract_json_cursor_nested(void)
{
    const gchar *json = "{\"meta\": {\"cursors\": {\"next\": \"xyz789\"}}}";
    gchar *cursor;

    cursor = cursor_of(json, "meta.cursors.next");
    g_assert_nonnull(cursor);
    g_assert_cmpstr(cursor, ==, "xyz789");
    g_free(cursor);
}

/* ================================================================== */
/* 36. extract_json_cursor: missing path returns NULL                   */
/* ================================================================== */

static void
test_extract_json_cursor_missing(void)
{
    const gchar *json = "{\"data\": [1, 2, 3]}";
    gchar *cursor;

    cursor = cursor_of(json, "meta.next");
    g_assert_null(cursor);
}

/* ================================================================== */
/* 37. extract_json_cursor: integer cursor                             */
/* ================================================================== */

static void
test_extract_json_cursor_integer(void)
{
    const gchar *json = "{\"next_page\": 42}";
    gchar *cursor;

    cursor = cursor_of(json, "next_page");
    g_assert_nonnull(cursor);
    g_assert_cmpstr(cursor, ==, "42");
    g_free(cursor);
}

/* ================================================================== */
/* 38. extract_json_cursor: NULL inputs                                */
/* ================================================================== */

static void
test_extract_json_cursor_null(void)
{
    g_assert_null(cursor_of(NULL, "cursor"));
    g_assert_null(cursor_of("{}", NULL));
    g_assert_null(cursor_of(NULL, NULL));
}

/* ================================================================== */
/* 39. extract_link_header_next: valid Link header                     */
/* ================================================================== */

static void
test_extract_link_header_next(void)
{
    SoupMessage *msg;
    SoupMessageHeaders *hdrs;
    gchar *next;

    msg = soup_message_new("GET", "https://example.com/page1");
    g_assert_nonnull(msg);

    hdrs = soup_message_get_response_headers(msg);
    soup_message_headers_append(hdrs, "Link",
        "<https://example.com/page2>; rel=\"next\", "
        "<https://example.com/page1>; rel=\"prev\"");

    next = extract_link_header_next(msg);
    g_assert_nonnull(next);
    g_assert_cmpstr(next, ==, "https://example.com/page2");
    g_free(next);

    g_object_unref(msg);
}

/* ================================================================== */
/* 40. extract_link_header_next: no next link                          */
/* ================================================================== */

static void
test_extract_link_header_no_next(void)
{
    SoupMessage *msg;
    SoupMessageHeaders *hdrs;
    gchar *next;

    msg = soup_message_new("GET", "https://example.com/page1");
    g_assert_nonnull(msg);

    hdrs = soup_message_get_response_headers(msg);
    soup_message_headers_append(hdrs, "Link",
        "<https://example.com/page0>; rel=\"prev\"");

    next = extract_link_header_next(msg);
    g_assert_null(next);

    g_object_unref(msg);
}

/* ================================================================== */
/* 41. extract_link_header_next: no Link header at all                 */
/* ================================================================== */

static void
test_extract_link_header_missing(void)
{
    SoupMessage *msg;
    gchar *next;

    msg = soup_message_new("GET", "https://example.com/page1");
    g_assert_nonnull(msg);

    next = extract_link_header_next(msg);
    g_assert_null(next);

    g_object_unref(msg);
}

/* ================================================================== */
/* 42. Module entry point returns correct GType                        */
/* ================================================================== */

static void
test_module_register(void)
{
    GType t = pod_module_register();
    g_assert_true(t == POD_TYPE_NETWORK_MODULE);
}

/* ================================================================== */
/* 43. Supported handlers count matches expected                       */
/* ================================================================== */

static void
test_supported_handlers_count(void)
{
    PodNetworkModule    *m;
    const gchar *const  *handlers;
    guint count = 0;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
    g_assert_nonnull(handlers);

    while (handlers[count] != NULL)
        count++;

    /* 12 handlers total */
    g_assert_cmpuint(count, ==, 12);

    g_object_unref(m);
}

/* ================================================================== */
/* 44. Default timeout_seconds is 30                                   */
/* ================================================================== */

static void
test_default_timeout(void)
{
    PodNetworkModule *m;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    g_assert_cmpuint(m->timeout_seconds, ==, 30);
    g_object_unref(m);
}

/* ================================================================== */
/* 45. Default user_agent is "Podomation/1.0"                          */
/* ================================================================== */

static void
test_default_user_agent(void)
{
    PodNetworkModule *m;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    g_assert_cmpstr(m->default_user_agent, ==, "Podomation/1.0");
    g_object_unref(m);
}

/* ================================================================== */
/* 46. Default max_redirects is 5                                      */
/* ================================================================== */

static void
test_default_max_redirects(void)
{
    PodNetworkModule *m;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    g_assert_cmpuint(m->max_redirects, ==, 5);
    g_object_unref(m);
}

/* ================================================================== */
/* 47. handle_event rejects unsupported event names                    */
/* ================================================================== */

static void
test_handle_event_unsupported(void)
{
    PodNetworkModule *m;
    GVariant *result = NULL;
    gboolean ret;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);

    /* Suppress expected warning */
    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*unsupported event*");

    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "bogus_event",
                                          NULL, NULL, &result);
    g_assert_false(ret);
    g_assert_null(result);

    g_test_assert_expected_messages();
    g_object_unref(m);
}

/* ================================================================== */
/* 48. handle_event: http_get without URL fails gracefully             */
/* ================================================================== */

static void
test_handle_event_no_url(void)
{
    PodNetworkModule *m;
    GVariantBuilder builder;
    GVariant *params;
    GVariant *result = NULL;
    gboolean ret;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "body",
                          g_variant_new_string("hello"));
    params = g_variant_builder_end(&builder);

    g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                          "*requires*url*");

    ret = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                          "http_get",
                                          NULL, params, &result);
    g_assert_false(ret);
    g_assert_null(result);

    g_test_assert_expected_messages();
    g_variant_unref(params);
    g_object_unref(m);
}

/* ================================================================== */
/* How much of an answer is taken, over loopback                       */
/* ================================================================== */

/*
 * A server on a thread of its own, one more for each connection. What it
 * answers is in the path:
 *
 *   /size/N          N bytes, with their Content-Length
 *   /bomb            200 MB of zeros as a few hundred KB of gzip
 *   /endless         64 MiB, then a byte now and then, with no end
 *   /redirect        a 302 with the same body
 *   /page/N/SIZE     SIZE bytes and, while N > 1, a link to page N - 1
 *   /cut/TOTAL/SENT  announces TOTAL, sends SENT and closes
 *   /cut-chunked     a chunk, and closes before the last one
 *   /hold/SENT       announces more than SENT and then says nothing
 */
#define MIB             (1024 * 1024)
#define BOMB_BYTES      (200 * MIB)
#define ENDLESS_SECONDS (20)   /* so that no test can hang for good */

typedef struct
{
    GSocketListener *listener;
    GCancellable    *stop;
    GThread         *thread;
    GPtrArray       *threads;     /* the accepting thread's */
    GBytes          *bomb;
    guint16          port;
    gint             gone;        /* atomic: endless answers given up */
} Big;

typedef struct
{
    Big               *big;
    GSocketConnection *connection;
} BigPeer;

static gboolean
big_write(GOutputStream *out,
          const gchar   *data,
          gsize          length)
{
    return g_output_stream_write_all(out, data, length, NULL, NULL, NULL);
}

static gboolean
big_write_text(GOutputStream *out,
               const gchar   *format,
               ...) G_GNUC_PRINTF(2, 3);

static gboolean
big_write_text(GOutputStream *out,
               const gchar   *format,
               ...)
{
    g_autofree gchar *text = NULL;
    va_list           args;

    va_start(args, format);
    text = g_strdup_vprintf(format, args);
    va_end(args);
    return big_write(out, text, strlen(text));
}

static gboolean
big_fill(GOutputStream *out,
         guint64        length)
{
    g_autofree gchar *chunk = g_malloc(65536);

    memset(chunk, 'a', 65536);
    while (length > 0)
    {
        gsize now = (gsize)MIN(length, 65536);

        if (!big_write(out, chunk, now))
            return FALSE;
        length -= now;
    }
    return TRUE;
}

/* The request's head and body, and its path. */
static gchar *
big_read_request(GInputStream *in)
{
    GString     *head = g_string_new(NULL);
    gchar        c;
    const gchar *length;
    gchar      **words;
    gchar       *path = NULL;
    guint64      left;

    while (strstr(head->str, "\r\n\r\n") == NULL &&
           g_input_stream_read(in, &c, 1, NULL, NULL) == 1)
        g_string_append_c(head, c);

    length = strstr(head->str, "Content-Length: ");
    left = length != NULL ? g_ascii_strtoull(length + 16, NULL, 10) : 0;
    while (left > 0)
    {
        gchar  rest[4096];
        gssize got = g_input_stream_read(in, rest, MIN(left, sizeof(rest)),
                                         NULL, NULL);

        if (got <= 0)
            break;
        left -= (guint64)got;
    }

    words = g_strsplit(head->str, " ", 3);
    if (words[0] != NULL && words[1] != NULL)
        path = g_strdup(words[1]);
    g_strfreev(words);
    g_string_free(head, TRUE);
    return path;
}

#define BIG_OK "HTTP/1.1 200 OK\r\nConnection: close\r\n"

static gpointer
big_peer_thread(gpointer data)
{
    BigPeer          *peer = data;
    Big              *big  = peer->big;
    GInputStream     *in;
    GOutputStream    *out;
    g_autofree gchar *path = NULL;
    gchar           **part;

    in = g_io_stream_get_input_stream(G_IO_STREAM(peer->connection));
    out = g_io_stream_get_output_stream(G_IO_STREAM(peer->connection));
    path = big_read_request(in);
    part = g_strsplit(path != NULL ? path + 1 : "", "/", 4);

    if (g_strcmp0(part[0], "size") == 0)
    {
        guint64 length = g_ascii_strtoull(part[1], NULL, 10);

        if (big_write_text(out, BIG_OK "Content-Length: %" G_GUINT64_FORMAT
                           "\r\n\r\n", length))
            big_fill(out, length);
    }
    else if (g_strcmp0(part[0], "bomb") == 0)
    {
        if (big_write_text(out, BIG_OK "Content-Encoding: gzip\r\n"
                           "Content-Length: %" G_GSIZE_FORMAT "\r\n\r\n",
                           g_bytes_get_size(big->bomb)))
            big_write(out, g_bytes_get_data(big->bomb, NULL),
                      g_bytes_get_size(big->bomb));
    }
    else if (g_strcmp0(part[0], "endless") == 0 ||
             g_strcmp0(part[0], "redirect") == 0)
    {
        gboolean ok;
        guint    i;

        /* chunked and kept alive, so that a client which means to use the
         * connection again has a reason to read on */
        ok = big_write_text(out, "HTTP/1.1 %s\r\n"
                            "Transfer-Encoding: chunked\r\n"
                            "Location: /size/1\r\n\r\n",
                            part[0][0] == 'r' ? "302 Found" : "200 OK");
        for (i = 0; ok && i < 64 * 16; i++)
            ok = big_write_text(out, "10000\r\n") &&
                 big_fill(out, 65536) && big_write_text(out, "\r\n");
        for (i = 0; ok && i < ENDLESS_SECONDS * 20; i++)
        {
            g_usleep(G_USEC_PER_SEC / 20);
            ok = big_write_text(out, "1\r\na\r\n");
        }
        if (!ok)
            g_atomic_int_inc(&big->gone);
    }
    else if (g_strcmp0(part[0], "page") == 0)
    {
        guint64          page = g_ascii_strtoull(part[1], NULL, 10);
        guint64          size = g_ascii_strtoull(part[2], NULL, 10);
        g_autofree gchar *link = NULL;

        link = page > 1
               ? g_strdup_printf("Link: <http://127.0.0.1:%u/page/%"
                                 G_GUINT64_FORMAT "/%" G_GUINT64_FORMAT
                                 ">; rel=\"next\"\r\n",
                                 big->port, page - 1, size)
               : g_strdup("");
        if (big_write_text(out, BIG_OK "%sContent-Length: %"
                           G_GUINT64_FORMAT "\r\n\r\n", link, size))
            big_fill(out, size);
    }
    else if (g_strcmp0(part[0], "cut") == 0)
    {
        if (big_write_text(out, BIG_OK "Content-Length: %s\r\n\r\n", part[1]))
            big_fill(out, g_ascii_strtoull(part[2], NULL, 10));
    }
    else if (g_strcmp0(part[0], "cut-chunked") == 0)
    {
        big_write_text(out, BIG_OK "Transfer-Encoding: chunked\r\n\r\n"
                       "4\r\nhalf\r\n");
    }
    else if (g_strcmp0(part[0], "hold") == 0)
    {
        guint64 sent = g_ascii_strtoull(part[1], NULL, 10);
        gchar   c;

        if (big_write_text(out, BIG_OK "Content-Length: %" G_GUINT64_FORMAT
                           "\r\n\r\n", sent + 1) && big_fill(out, sent))
        {
            g_socket_set_timeout(
                g_socket_connection_get_socket(peer->connection),
                ENDLESS_SECONDS);
            /* until the client closes */
            g_input_stream_read(in, &c, 1, NULL, NULL);
        }
    }

    g_strfreev(part);
    g_io_stream_close(G_IO_STREAM(peer->connection), NULL, NULL);
    g_object_unref(peer->connection);
    g_free(peer);
    return NULL;
}

static gpointer
big_accept_thread(gpointer data)
{
    Big               *big = data;
    GSocketConnection *connection;

    while ((connection = g_socket_listener_accept(big->listener, NULL,
                                                  big->stop, NULL)) != NULL)
    {
        BigPeer *peer = g_new0(BigPeer, 1);

        peer->big = big;
        peer->connection = connection;
        g_ptr_array_add(big->threads,
                        g_thread_new("big-peer", big_peer_thread, peer));
    }
    return NULL;
}

/* BOMB_BYTES of zeros, compressed without ever holding them. */
static GBytes *
big_bomb(void)
{
    g_autoptr(GZlibCompressor) zip = NULL;
    g_autoptr(GOutputStream)   memory = NULL;
    g_autoptr(GOutputStream)   out = NULL;
    g_autofree gchar          *zeros = g_malloc0(MIB);
    guint                      i;

    zip = g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP, 9);
    memory = g_memory_output_stream_new_resizable();
    out = g_converter_output_stream_new(memory, G_CONVERTER(zip));
    for (i = 0; i < BOMB_BYTES / MIB; i++)
        g_assert_true(big_write(out, zeros, MIB));
    g_assert_true(g_output_stream_close(out, NULL, NULL));
    return g_memory_output_stream_steal_as_bytes(
        G_MEMORY_OUTPUT_STREAM(memory));
}

static Big *
big_start(void)
{
    Big *big = g_new0(Big, 1);

    big->listener = g_socket_listener_new();
    big->stop = g_cancellable_new();
    big->threads = g_ptr_array_new();
    big->port = g_socket_listener_add_any_inet_port(big->listener, NULL,
                                                    NULL);
    g_assert_cmpuint(big->port, !=, 0);
    big->bomb = big_bomb();
    big->thread = g_thread_new("big", big_accept_thread, big);
    return big;
}

static void
big_stop(Big *big)
{
    guint i;

    g_cancellable_cancel(big->stop);
    g_thread_join(big->thread);
    for (i = 0; i < big->threads->len; i++)
        g_thread_join(g_ptr_array_index(big->threads, i));
    g_ptr_array_unref(big->threads);
    g_socket_listener_close(big->listener);
    g_object_unref(big->listener);
    g_object_unref(big->stop);
    g_bytes_unref(big->bomb);
    g_free(big);
}

/* {'url': .../@path, @key: @value, ...}; the list ends with NULL. */
static GVariant *
big_params(Big         *big,
           const gchar *path,
           ...)
{
    GVariantBuilder  builder;
    const gchar     *key;
    va_list          args;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}",
                          "url", g_variant_new_take_string(g_strdup_printf(
                              "http://127.0.0.1:%u%s", big->port, path)));
    va_start(args, path);
    while ((key = va_arg(args, const gchar *)) != NULL)
        g_variant_builder_add(&builder, "{sv}", key,
                              g_variant_new_string(va_arg(args,
                                                          const gchar *)));
    va_end(args);
    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* One of the handlers, which is to answer, or to fail saying @failure. */
static GVariant *
big_handle(PodNetworkModule *m,
           const gchar      *handler,
           GVariant         *params,
           const gchar      *failure)
{
    GVariant *result = NULL;
    gboolean  ok;

    if (failure != NULL)
        g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, failure);
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m), handler, NULL,
                                        params, &result);
    if (failure != NULL)
    {
        g_test_assert_expected_messages();
        g_assert_false(ok);
        g_assert_null(result);
    }
    else
        g_assert_true(ok);
    g_variant_unref(params);
    return result;
}

#define TOO_LARGE "*larger than the 16777216 bytes*"

static gsize
body_length(GVariant *result)
{
    const gchar *body = NULL;

    g_assert_true(g_variant_lookup(result, "message_body", "&s", &body));
    return strlen(body);
}

/* The limit at the 16 MiB these tests are written for. */
static PodNetworkModule *
limit_module(void)
{
    return g_object_new(POD_TYPE_NETWORK_MODULE,
                        "max-response-bytes", (guint)POD_OUTPUT_MAX, NULL);
}

static void
test_limit_exact(void)
{
    PodNetworkModule    *m = limit_module();
    Big                 *big = big_start();
    g_autofree gchar    *exact = g_strdup_printf("/size/%d", POD_OUTPUT_MAX);
    g_autofree gchar    *more = g_strdup_printf("/size/%d",
                                                POD_OUTPUT_MAX + 1);
    g_autoptr(GVariant)  result = NULL;

    result = big_handle(m, "http_get", big_params(big, exact, NULL), NULL);
    g_assert_cmpuint(body_length(result), ==, POD_OUTPUT_MAX);
    big_handle(m, "http_get", big_params(big, more, NULL), TOO_LARGE);

    big_stop(big);
    g_object_unref(m);
}

/* upload's answer and oauth2_refresh's go the same way. */
static void
test_limit_upload_oauth2(void)
{
    PodNetworkModule *m = limit_module();
    Big              *big = big_start();
    g_autofree gchar *more = g_strdup_printf("/size/%d", POD_OUTPUT_MAX + 1);
    g_autofree gchar *token = g_strdup_printf("http://127.0.0.1:%u%s",
                                              big->port, more);

    {
        g_autofree gchar *file = NULL;
        gint              fd;

        fd = g_file_open_tmp("pod-net-XXXXXX", &file, NULL);
        g_assert_cmpint(fd, >=, 0);
        g_close(fd, NULL);
        big_handle(m, "upload",
                   big_params(big, more, "file_path", file, NULL),
                   TOO_LARGE);
        g_unlink(file);
    }
    big_handle(m, "oauth2_refresh",
               big_params(big, more, "token_url", token, "client_id", "i",
                          "client_secret", "s", "refresh_token", "r", NULL),
               TOO_LARGE);

    big_stop(big);
    g_object_unref(m);
}

/* With no end in sight it fails at the limit, and closes. */
static void
test_limit_endless(void)
{
    PodNetworkModule *m = limit_module();
    Big              *big = big_start();
    gint64            began = g_get_monotonic_time();

    big_handle(m, "http_get", big_params(big, "/endless", NULL), TOO_LARGE);
    big_handle(m, "http_get",
               big_params(big, "/redirect", "follow_redirects", "false",
                          NULL),
               TOO_LARGE);
    /* refused, not read */
    big_handle(m, "http_get",
               big_params(big, "/redirect", "auth_type", "bearer",
                          "auth_value", "x", NULL),
               "*never sends a credential across a redirect*");
    g_assert_cmpint(g_get_monotonic_time() - began, <,
                    10 * G_USEC_PER_SEC);

    /* the server finds out with its next bytes */
    while (g_atomic_int_get(&big->gone) < 3 &&
           g_get_monotonic_time() - began < 10 * G_USEC_PER_SEC)
        g_usleep(10000);
    g_assert_cmpint(g_atomic_int_get(&big->gone), ==, 3);

    big_stop(big);
    g_object_unref(m);
}

static void
big_async_cb(GObject      *source,
             GAsyncResult *result,
             gpointer      user_data)
{
    GError **error = user_data;
    GBytes  *body;

    body = pod_http_send_and_read_bounded_finish(SOUP_SESSION(source),
                                                 result, error);
    g_assert_null(body);
}

/* The bounded helpers of pod-http, which rss and webhook use, on the same
 * endless answer: on a loop, reading the rest of it would keep the loop. */
static void
test_limit_helpers_close(void)
{
    Big                      *big = big_start();
    g_autofree gchar         *url = NULL;
    g_autoptr(GMainContext)   context = g_main_context_new();
    g_autoptr(SoupSession)    session = NULL;
    g_autoptr(SoupMessage)    first = NULL;
    g_autoptr(SoupMessage)    second = NULL;
    g_autoptr(GError)         error = NULL;
    g_autoptr(GError)         async_error = NULL;
    g_autoptr(GBytes)         cut = NULL;
    gboolean                  truncated = FALSE;
    gint64                    began = g_get_monotonic_time();

    url = g_strdup_printf("http://127.0.0.1:%u/endless", big->port);
    g_main_context_push_thread_default(context);
    session = soup_session_new();

    first = pod_http_message_new("GET", url, POD_HTTP_NO_CREDENTIALS);
    cut = pod_http_send_and_read_bounded(session, first, MIB, &truncated,
                                         NULL, &error);
    g_assert_no_error(error);
    g_assert_true(truncated);
    g_assert_cmpuint(g_bytes_get_size(cut), ==, MIB);

    second = pod_http_message_new("GET", url, POD_HTTP_NO_CREDENTIALS);
    pod_http_send_and_read_bounded_async(session, second, MIB, NULL,
                                         big_async_cb, &async_error);
    while (async_error == NULL)
        g_main_context_iteration(context, TRUE);
    while (g_main_context_iteration(context, FALSE))
        ;
    g_assert_error(async_error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
    g_assert_cmpint(g_get_monotonic_time() - began, <,
                    10 * G_USEC_PER_SEC);
    g_main_context_pop_thread_default(context);

    big_stop(big);
}

static void
test_limit_paginate(void)
{
    PodNetworkModule    *m = limit_module();
    Big                 *big = big_start();
    g_autoptr(GVariant)  few = NULL;
    g_autoptr(GVariant)  full = NULL;
    g_autoptr(GVariant)  pages = NULL;
    g_autofree gchar    *half = g_strdup_printf("/page/2/%d",
                                                POD_OUTPUT_MAX / 2);
    g_autofree gchar    *over = g_strdup_printf("/page/2/%d",
                                                POD_OUTPUT_MAX / 2 + 1);

    few = big_handle(m, "paginate",
                     big_params(big, "/page/3/100", "strategy",
                                "link_header", NULL), NULL);
    pages = g_variant_lookup_value(few, "pages", G_VARIANT_TYPE("as"));
    g_assert_cmpuint(g_variant_n_children(pages), ==, 3);

    full = big_handle(m, "paginate",
                      big_params(big, half, "strategy", "link_header", NULL),
                      NULL);
    g_clear_pointer(&pages, g_variant_unref);
    pages = g_variant_lookup_value(full, "pages", G_VARIANT_TYPE("as"));
    g_assert_cmpuint(g_variant_n_children(pages), ==, 2);

    big_handle(m, "paginate",
               big_params(big, over, "strategy", "link_header", NULL),
               "*pages together are larger than the 16777216 bytes*");

    big_stop(big);
    g_object_unref(m);
}

/* This process's peak resident set in KiB, from now on if @reset. */
static glong
peak_rss(gboolean reset)
{
    g_autofree gchar *status = NULL;
    const gchar      *line;

    if (reset)
    {
        gint fd = open("/proc/self/clear_refs", O_WRONLY);

        g_assert_cmpint(fd, >=, 0);
        g_assert_cmpint(write(fd, "5", 1), ==, 1);
        g_assert_true(g_close(fd, NULL));
    }
    g_assert_true(g_file_get_contents("/proc/self/status", &status, NULL,
                                      NULL));
    line = strstr(status, "VmHWM:");
    g_assert_nonnull(line);
    return (glong)g_ascii_strtoll(line + 6, NULL, 10);
}

static void
assert_peak_growth(glong before,
                   glong limit_mib)
{
    glong grown = peak_rss(FALSE) - before;

    g_test_message("peak RSS grew by %ld KiB", grown);
    g_printerr("peak RSS grew by %ld KiB\n", grown);
#ifndef __SANITIZE_ADDRESS__   /* keeps what is freed */
    g_assert_cmpint(grown, <, limit_mib * 1024);
#else
    (void)limit_mib;
#endif
}

/* Each in a process of its own, whose peak is its own. */
static gboolean
in_own_process(void)
{
    if (g_test_subprocess())
        return TRUE;
    g_test_trap_subprocess(NULL, 60 * G_USEC_PER_SEC,
                           G_TEST_SUBPROCESS_DEFAULT);
    g_test_trap_assert_passed();
    return FALSE;
}

static void
test_limit_gzip(void)
{
    PodNetworkModule *m;
    Big              *big;
    glong             before;

    if (!in_own_process())
        return;

    m = limit_module();
    big = big_start();
    g_assert_cmpuint(g_bytes_get_size(big->bomb), <, MIB);
    before = peak_rss(TRUE);
    big_handle(m, "http_get", big_params(big, "/bomb", NULL), TOO_LARGE);
    assert_peak_growth(before, 40);
    big_stop(big);
    g_object_unref(m);
}

/* The names in @directory, which is where a temporary file would be left. */
static guint
count_files(const gchar *directory)
{
    GDir  *dir = g_dir_open(directory, 0, NULL);
    guint  n = 0;

    g_assert_nonnull(dir);
    while (g_dir_read_name(dir) != NULL)
        n++;
    g_dir_close(dir);
    return n;
}

static void
assert_file_is(const gchar *path,
               const gchar *text)
{
    g_autofree gchar *contents = NULL;

    g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
    g_assert_cmpstr(contents, ==, text);
}

static void
test_download_bounded(void)
{
    PodNetworkModule    *m;
    Big                 *big;
    g_autofree gchar    *dir = NULL;
    g_autofree gchar    *path = NULL;
    g_autofree gchar    *url = NULL;
    g_autoptr(GVariant)  result = NULL;
    struct stat          there;
    guint64              written = 0;
    glong                before;
    mode_t               mask;

    if (!in_own_process())
        return;

    m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    big = big_start();
    dir = g_dir_make_tmp("pod-net-XXXXXX", NULL);
    path = g_build_filename(dir, "file", NULL);
    url = g_strdup_printf("/size/%d", 100 * MIB);
    mask = umask(027);
    before = peak_rss(TRUE);
    result = big_handle(m, "download",
                        big_params(big, url, "output_path", path, NULL),
                        NULL);
    assert_peak_growth(before, 20);
    umask(mask);

    g_assert_true(g_variant_lookup(result, "bytes_written", "t", &written));
    g_assert_cmpuint(written, ==, 100 * MIB);
    g_assert_cmpint(stat(path, &there), ==, 0);
    g_assert_cmpint(there.st_size, ==, 100 * MIB);
    g_assert_cmpint(there.st_mode & 0777, ==, 0640);
    g_assert_cmpuint(count_files(dir), ==, 1);

    g_unlink(path);
    g_rmdir(dir);
    big_stop(big);
    g_object_unref(m);
}

/* What is there stays unless the new file is complete. */
static void
test_download_incomplete(void)
{
    static const gchar *const cuts[] = { "/cut/200000/100000",
                                         "/cut-chunked" };
    PodNetworkModule *m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    Big              *big = big_start();
    g_autofree gchar *dir = g_dir_make_tmp("pod-net-XXXXXX", NULL);
    g_autofree gchar *path = g_build_filename(dir, "file", NULL);
    GVariant         *params;
    GVariant         *result = NULL;
    guint             i;

    for (i = 0; i < G_N_ELEMENTS(cuts); i++)
    {
        big_handle(m, "download",
                   big_params(big, cuts[i], "output_path", path, NULL),
                   "*download*failed*");
        g_assert_cmpuint(count_files(dir), ==, 0);
    }

    g_assert_true(g_file_set_contents(path, "old", -1, NULL));
    for (i = 0; i < G_N_ELEMENTS(cuts); i++)
    {
        big_handle(m, "download",
                   big_params(big, cuts[i], "output_path", path, NULL),
                   "*download*failed*");
        assert_file_is(path, "old");
        g_assert_cmpuint(count_files(dir), ==, 1);
    }

    /* an empty answer writes nothing, as before */
    params = big_params(big, "/size/0", "output_path", path, NULL);
    g_assert_false(handle_download(m, params, &result));
    g_assert_nonnull(result);
    g_clear_pointer(&result, g_variant_unref);
    g_variant_unref(params);
    assert_file_is(path, "old");

    /* a complete one replaces it */
    result = big_handle(m, "download",
                        big_params(big, "/size/3", "output_path", path, NULL),
                        NULL);
    g_clear_pointer(&result, g_variant_unref);
    assert_file_is(path, "aaa");
    g_assert_cmpuint(count_files(dir), ==, 1);

    /* a directory that is not there is the file's fault, not the server's */
    {
        g_autofree gchar *nowhere = g_build_filename(dir, "no", "file",
                                                     NULL);

        params = big_params(big, "/size/3", "output_path", nowhere, NULL);
        g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                              "*failed to write to*");
        g_assert_false(handle_download(m, params, &result));
        g_test_assert_expected_messages();
        g_assert_nonnull(result);
        g_variant_unref(result);
        g_variant_unref(params);
    }

    g_unlink(path);
    g_rmdir(dir);
    big_stop(big);
    g_object_unref(m);
}

typedef struct
{
    const gchar  *directory;
    GCancellable *cancellable;
} Canceller;

/* Cancels once the file beside the old one is there. */
static gpointer
canceller_thread(gpointer data)
{
    Canceller *c = data;
    guint      i;

    for (i = 0; i < 500 && count_files(c->directory) < 2; i++)
        g_usleep(10000);
    g_assert_cmpuint(count_files(c->directory), ==, 2);
    g_cancellable_cancel(c->cancellable);
    return NULL;
}

static void
test_download_cancelled(void)
{
    PodNetworkModule        *m = g_object_new(POD_TYPE_NETWORK_MODULE, NULL);
    Big                     *big = big_start();
    g_autofree gchar        *dir = g_dir_make_tmp("pod-net-XXXXXX", NULL);
    g_autofree gchar        *path = g_build_filename(dir, "file", NULL);
    g_autoptr(GCancellable)  cancellable = g_cancellable_new();
    g_autoptr(GError)        error = NULL;
    Canceller                canceller;
    NetworkJob              *job = g_new0(NetworkJob, 1);
    GThread                 *thread;

    g_assert_true(g_file_set_contents(path, "old", -1, NULL));
    job->session = network_session_for(m, 0);
    job->hold = network_hold_new();
    job->url = g_strdup_printf("http://127.0.0.1:%u/hold/200000", big->port);
    job->params = big_params(big, "/", "output_path", path, NULL);

    canceller.directory = dir;
    canceller.cancellable = cancellable;
    thread = g_thread_new("canceller", canceller_thread, &canceller);
    g_assert_null(download_work(job, cancellable, &error));
    g_thread_join(thread);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    assert_file_is(path, "old");
    g_assert_cmpuint(count_files(dir), ==, 1);

    network_job_free(job);
    g_unlink(path);
    g_rmdir(dir);
    big_stop(big);
    g_object_unref(m);
}

/* ================================================================== */
/* main                                                                */
/* ================================================================== */

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    /* Module lifecycle */
    g_test_add_func("/network/module/new-nonnull",
                    test_module_new_nonnull);
    g_test_add_func("/network/module/name",
                    test_module_name);
    g_test_add_func("/network/module/description",
                    test_module_description);
    g_test_add_func("/network/module/get-help",
                    test_module_get_help);
    g_test_add_func("/network/module/config-example",
                    test_module_config_example);
    g_test_add_func("/network/module/register",
                    test_module_register);

    /* Supported handlers */
    g_test_add_func("/network/handlers/supported-handlers",
                    test_supported_handlers);
    g_test_add_func("/network/handlers/supported-handlers-count",
                    test_supported_handlers_count);

    /* Handler params introspection */
    g_test_add_func("/network/params/http-get",
                    test_params_http_get);
    g_test_add_func("/network/params/http-post",
                    test_params_http_post);
    g_test_add_func("/network/params/http-put",
                    test_params_http_put);
    g_test_add_func("/network/params/http-delete",
                    test_params_http_delete);
    g_test_add_func("/network/params/http-patch",
                    test_params_http_patch);
    g_test_add_func("/network/params/http-head",
                    test_params_http_head);
    g_test_add_func("/network/params/http-options",
                    test_params_http_options);
    g_test_add_func("/network/params/http-request",
                    test_params_http_request);
    g_test_add_func("/network/params/download",
                    test_params_download);
    g_test_add_func("/network/params/upload",
                    test_params_upload);
    g_test_add_func("/network/params/oauth2-refresh",
                    test_params_oauth2_refresh);
    g_test_add_func("/network/params/paginate",
                    test_params_paginate);
    g_test_add_func("/network/params/unknown-handler",
                    test_params_unknown_handler);

    /* Auth header building */
    g_test_add_func("/network/auth/bearer",
                    test_auth_header_bearer);
    g_test_add_func("/network/auth/basic",
                    test_auth_header_basic);
    g_test_add_func("/network/auth/unknown",
                    test_auth_header_unknown);
    g_test_add_func("/network/auth/null",
                    test_auth_header_null);
    g_test_add_func("/network/auth/bearer-case-insensitive",
                    test_auth_header_bearer_case_insensitive);

    /* URL parameter helpers */
    g_test_add_func("/network/helpers/get-string-param",
                    test_get_string_param);
    g_test_add_func("/network/helpers/get-string-param-null",
                    test_get_string_param_null);
    g_test_add_func("/network/helpers/get-bool-param",
                    test_get_bool_param);
    g_test_add_func("/network/helpers/get-uint-param",
                    test_get_uint_param);

    /* Method mapping */
    g_test_add_func("/network/helpers/handler-name-to-method",
                    test_handler_name_to_method);

    /* Param normalization */
    g_test_add_func("/network/normalize/dict",
                    test_normalize_params_dict);
    g_test_add_func("/network/normalize/string",
                    test_normalize_params_string);
    g_test_add_func("/network/normalize/tuple",
                    test_normalize_params_tuple);
    g_test_add_func("/network/normalize/null",
                    test_normalize_params_null);

    /* JSON cursor extraction */
    g_test_add_func("/network/pagination/cursor-simple",
                    test_extract_json_cursor_simple);
    g_test_add_func("/network/pagination/cursor-nested",
                    test_extract_json_cursor_nested);
    g_test_add_func("/network/pagination/cursor-missing",
                    test_extract_json_cursor_missing);
    g_test_add_func("/network/pagination/cursor-integer",
                    test_extract_json_cursor_integer);
    g_test_add_func("/network/pagination/cursor-null",
                    test_extract_json_cursor_null);

    /* Link header parsing */
    g_test_add_func("/network/pagination/link-header-next",
                    test_extract_link_header_next);
    g_test_add_func("/network/pagination/link-header-no-next",
                    test_extract_link_header_no_next);
    g_test_add_func("/network/pagination/link-header-missing",
                    test_extract_link_header_missing);

    /* Default config values */
    g_test_add_func("/network/config/default-timeout",
                    test_default_timeout);
    g_test_add_func("/network/config/default-user-agent",
                    test_default_user_agent);
    g_test_add_func("/network/config/default-max-redirects",
                    test_default_max_redirects);

    /* Event handling edge cases */
    g_test_add_func("/network/handle-event/unsupported",
                    test_handle_event_unsupported);
    g_test_add_func("/network/handle-event/no-url",
                    test_handle_event_no_url);

    g_test_add_func("/network/redirects/header-name-is-credential",
                    test_header_name_is_harmless);
    g_test_add_func("/network/redirects/request-carries-credentials",
                    test_request_carries_credentials);
    g_test_add_func("/network/redirects/create-http-message-declares",
                    test_create_http_message_declares);

    if (g_getenv("POD_TEST_INTEGRATION") == NULL)
    {
        g_test_add_func("/network/redirects/loopback", skip_loopback);
    }
    else
    {
        g_test_add_func("/network/redirects/loopback/credentialed-request-refuses",
                        test_loopback_credentialed_request_refuses);
        g_test_add_func("/network/redirects/loopback/follow-false-returns-the-redirect",
                        test_loopback_follow_false_returns_the_redirect);
        g_test_add_func("/network/redirects/loopback/anonymous-request-follows",
                        test_loopback_anonymous_request_follows);
    }

    /* How much of an answer is taken */
    g_test_add_func("/network/limit/exact", test_limit_exact);
    g_test_add_func("/network/limit/upload-oauth2",
                    test_limit_upload_oauth2);
    g_test_add_func("/network/limit/endless", test_limit_endless);
    g_test_add_func("/network/limit/helpers-close",
                    test_limit_helpers_close);
    g_test_add_func("/network/limit/paginate", test_limit_paginate);
    g_test_add_func("/network/limit/gzip", test_limit_gzip);
    g_test_add_func("/network/download/bounded", test_download_bounded);
    g_test_add_func("/network/download/incomplete",
                    test_download_incomplete);
    g_test_add_func("/network/download/cancelled", test_download_cancelled);

    return g_test_run();
}
