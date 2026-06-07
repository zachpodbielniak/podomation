/*
 * test-acme-module.c - Unit tests for PodAcmeModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests introspection, handler-only role, constructor params, create_instance,
 * and safe degraded paths (missing args / nonexistent cert file).
 */

#include <podomation.h>
#include <string.h>

#include "../modules/acme/pod-acme-handler.c"
#include "../modules/acme/pod-acme-module.c"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (a == NULL)
        return 0;
    while (a[i] != NULL)
        i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (a == NULL)
        return FALSE;
    for (i = 0; a[i] != NULL; i++)
        if (g_strcmp0(a[i], n) == 0)
            return TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Type / interface tests                                             */
/* ------------------------------------------------------------------ */

static void
test_acme_type(void)
{
    g_assert_cmpstr(g_type_name(pod_acme_module_get_type()), ==,
                    "PodAcmeModule");
    g_assert_true(pod_module_register() == POD_TYPE_ACME_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_ACME_MODULE) == POD_TYPE_MODULE);
}

static void
test_acme_interfaces(void)
{
    PodAcmeModule *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);

    /* handler-only: IS a handler, NOT a source */
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_false(POD_IS_EVENT_SOURCE(m));

    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "acme");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Supported handlers                                                 */
/* ------------------------------------------------------------------ */

static void
test_acme_supported_handlers(void)
{
    PodAcmeModule      *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    g_assert_cmpuint(strv_count(h), ==, 4);
    g_assert_true(strv_has(h, "issue"));
    g_assert_true(strv_has(h, "renew"));
    g_assert_true(strv_has(h, "revoke"));
    g_assert_true(strv_has(h, "get_expiry"));

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Constructor params / create_instance                              */
/* ------------------------------------------------------------------ */

static void
test_acme_constructor_params(void)
{
    PodAcmeModule              *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    const PodConstructorParamInfo *p;
    guint                       n = 0;

    p = pod_module_get_constructor_params(POD_MODULE(m), &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_nonnull(p);
    g_assert_cmpstr(p[0].name, ==, "client");
    g_assert_false(p[0].required);

    g_object_unref(m);
}

static void
test_acme_create_instance_default(void)
{
    PodAcmeModule *proto  = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    PodModule     *inst;
    gchar         *client = NULL;

    inst = pod_module_create_instance(POD_MODULE(proto), "new", NULL);
    g_assert_nonnull(inst);
    g_object_get(inst, "client", &client, NULL);
    g_assert_cmpstr(client, ==, "acme.sh");
    g_free(client);

    g_object_unref(inst);
    g_object_unref(proto);
}

static void
test_acme_create_instance_certbot(void)
{
    PodAcmeModule *proto = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    GPtrArray     *args  = g_ptr_array_new_with_free_func(g_free);
    PodModule     *inst;
    gchar         *client = NULL;

    g_ptr_array_add(args, g_strdup("certbot"));
    inst = pod_module_create_instance(POD_MODULE(proto), "new", args);
    g_assert_nonnull(inst);
    g_object_get(inst, "client", &client, NULL);
    g_assert_cmpstr(client, ==, "certbot");
    g_free(client);

    g_object_unref(inst);
    g_ptr_array_unref(args);
    g_object_unref(proto);
}

/* ------------------------------------------------------------------ */
/* Handler params / return fields                                     */
/* ------------------------------------------------------------------ */

static void
test_acme_handler_params(void)
{
    PodAcmeModule             *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    PodEventHandler           *h = POD_EVENT_HANDLER(m);
    const PodHandlerParamInfo *p;
    guint                      n;

    /* issue: 1 required param "domain" */
    p = pod_event_handler_get_handler_params(h, "issue", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_nonnull(p);
    g_assert_cmpstr(p[0].name, ==, "domain");
    g_assert_true(p[0].required);

    /* revoke: 1 required param "domain" */
    p = pod_event_handler_get_handler_params(h, "revoke", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_nonnull(p);
    g_assert_cmpstr(p[0].name, ==, "domain");
    g_assert_true(p[0].required);

    /* renew: 1 optional param "domain" */
    p = pod_event_handler_get_handler_params(h, "renew", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_nonnull(p);
    g_assert_cmpstr(p[0].name, ==, "domain");
    g_assert_false(p[0].required);

    /* get_expiry: 1 required param "cert_path" */
    p = pod_event_handler_get_handler_params(h, "get_expiry", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_nonnull(p);
    g_assert_cmpstr(p[0].name, ==, "cert_path");
    g_assert_true(p[0].required);

    g_object_unref(m);
}

static void
test_acme_handler_return_fields(void)
{
    PodAcmeModule              *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    PodEventHandler            *h = POD_EVENT_HANDLER(m);
    const PodHandlerReturnInfo *r;
    guint                       n;
    gboolean has_cert_path, has_not_after, has_ok;
    guint i;

    /* get_expiry: 3 return fields: cert_path, not_after, ok */
    r = pod_event_handler_get_handler_return_fields(h, "get_expiry", &n);
    g_assert_cmpuint(n, ==, 3);
    g_assert_nonnull(r);

    has_cert_path = FALSE;
    has_not_after = FALSE;
    has_ok        = FALSE;
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0(r[i].name, "cert_path") == 0) has_cert_path = TRUE;
        if (g_strcmp0(r[i].name, "not_after")  == 0) has_not_after = TRUE;
        if (g_strcmp0(r[i].name, "ok")          == 0) has_ok        = TRUE;
    }
    g_assert_true(has_cert_path);
    g_assert_true(has_not_after);
    g_assert_true(has_ok);

    /* issue: 1 return field: ok */
    r = pod_event_handler_get_handler_return_fields(h, "issue", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "ok");

    /* renew, revoke: also just ok */
    r = pod_event_handler_get_handler_return_fields(h, "renew", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "ok");

    r = pod_event_handler_get_handler_return_fields(h, "revoke", &n);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "ok");

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Help / config example                                              */
/* ------------------------------------------------------------------ */

static void
test_acme_help(void)
{
    PodAcmeModule *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    const gchar   *h = pod_module_get_help(POD_MODULE(m));
    const gchar   *e = pod_module_get_config_example(POD_MODULE(m));

    g_assert_nonnull(h);
    g_assert_true(strstr(h, "CONSTRUCTOR") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "BACKEND") != NULL);
    g_assert_true(strstr(h, "EXAMPLES") != NULL);
    g_assert_true(strstr(h, "NOTES") != NULL);

    g_assert_nonnull(e);
    g_assert_true(strstr(e, "acme:") != NULL);

    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Degraded-path handler tests (safe: no real ACME client needed)    */
/* ------------------------------------------------------------------ */

static void
test_acme_issue_no_args(void)
{
    PodAcmeModule *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    gboolean       ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*issue*domain*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "issue", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

static void
test_acme_revoke_no_args(void)
{
    PodAcmeModule *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    gboolean       ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*revoke*domain*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "revoke", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

static void
test_acme_get_expiry_no_args(void)
{
    PodAcmeModule *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    gboolean       ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*get_expiry*cert_path*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "get_expiry", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

static void
test_acme_get_expiry_bogus_path(void)
{
    PodAcmeModule  *m      = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    GVariant       *params;
    GVariant       *res    = NULL;
    gboolean        ok;

    params = g_variant_new("(s)", "/nonexistent/cert.pem");

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*get_expiry*openssl*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "get_expiry", NULL, params, &res);
    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_assert_null(res);

    g_variant_unref(params);
    g_object_unref(m);
}

static void
test_acme_unknown_action(void)
{
    PodAcmeModule *m = g_object_new(POD_TYPE_ACME_MODULE, NULL);
    gboolean       ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unsupported*bogus_action*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "bogus_action", NULL, NULL, NULL);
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

    g_test_add_func("/acme/type",                       test_acme_type);
    g_test_add_func("/acme/interfaces",                 test_acme_interfaces);
    g_test_add_func("/acme/supported-handlers",         test_acme_supported_handlers);
    g_test_add_func("/acme/constructor-params",         test_acme_constructor_params);
    g_test_add_func("/acme/create-instance-default",    test_acme_create_instance_default);
    g_test_add_func("/acme/create-instance-certbot",    test_acme_create_instance_certbot);
    g_test_add_func("/acme/handler-params",             test_acme_handler_params);
    g_test_add_func("/acme/handler-return-fields",      test_acme_handler_return_fields);
    g_test_add_func("/acme/help",                       test_acme_help);
    g_test_add_func("/acme/issue-no-args",              test_acme_issue_no_args);
    g_test_add_func("/acme/revoke-no-args",             test_acme_revoke_no_args);
    g_test_add_func("/acme/get-expiry-no-args",         test_acme_get_expiry_no_args);
    g_test_add_func("/acme/get-expiry-bogus-path",      test_acme_get_expiry_bogus_path);
    g_test_add_func("/acme/unknown-action",             test_acme_unknown_action);

    return g_test_run();
}
