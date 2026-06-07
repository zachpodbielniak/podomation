/*
 * test-firewall-module.c - Unit tests for PodFirewallModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The mutating handlers (ban/unban/block_port/allow_port/flush) modify live
 * nftables rules and require root.  They are NEVER invoked on the happy path
 * here.  Only the missing-arg paths, the unknown-action path, the list handler
 * (read-only, but only the result structure is inspected), and introspection
 * are exercised.
 */

#include <podomation.h>
#include <string.h>

#include "../modules/firewall/pod-firewall-handler.c"
#include "../modules/firewall/pod-firewall-module.c"

static guint
strv_count(const gchar *const *a)
{
    guint i = 0;
    if (!a) return 0;
    while (a[i]) i++;
    return i;
}

static gboolean
strv_has(const gchar *const *a, const gchar *n)
{
    guint i;
    if (!a) return FALSE;
    for (i = 0; a[i]; i++)
        if (!g_strcmp0(a[i], n)) return TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Introspection tests                                                 */
/* ------------------------------------------------------------------ */

static void
test_fw_type(void)
{
    g_assert_cmpstr(g_type_name(pod_firewall_module_get_type()), ==,
                    "PodFirewallModule");
    g_assert_true(pod_module_register() == POD_TYPE_FIREWALL_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_FIREWALL_MODULE) == POD_TYPE_MODULE);
}

static void
test_fw_interfaces(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_HANDLER(m));
    g_assert_false(POD_IS_EVENT_SOURCE(m));
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "firewall");
    g_object_unref(m);
}

static void
test_fw_supported_handlers(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    const gchar *const *h =
        pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));

    g_assert_cmpuint(strv_count(h), ==, 6);
    g_assert_true(strv_has(h, "ban"));
    g_assert_true(strv_has(h, "unban"));
    g_assert_true(strv_has(h, "block_port"));
    g_assert_true(strv_has(h, "allow_port"));
    g_assert_true(strv_has(h, "list"));
    g_assert_true(strv_has(h, "flush"));

    g_object_unref(m);
}

static void
test_fw_handler_params_ban(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint n = 0;

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m), "ban", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(p[0].name, ==, "ip");
    g_assert_cmpstr(p[0].type_name, ==, "string");
    g_assert_true(p[0].required);

    g_object_unref(m);
}

static void
test_fw_handler_params_block_port(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    const PodHandlerParamInfo *p;
    guint n = 0;

    p = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(m),
                                              "block_port", &n);
    g_assert_nonnull(p);
    g_assert_cmpuint(n, ==, 2);
    g_assert_cmpstr(p[0].name, ==, "port");
    g_assert_true(p[0].required);
    g_assert_cmpstr(p[1].name, ==, "proto");
    g_assert_false(p[1].required);

    g_object_unref(m);
}

static void
test_fw_handler_return_list(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    const PodHandlerReturnInfo *r;
    guint n = 0;

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                     "list", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "table");

    g_object_unref(m);
}

static void
test_fw_handler_return_ban(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    const PodHandlerReturnInfo *r;
    guint n = 0;

    r = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(m),
                                                     "ban", &n);
    g_assert_nonnull(r);
    g_assert_cmpuint(n, ==, 1);
    g_assert_cmpstr(r[0].name, ==, "ok");

    g_object_unref(m);
}

static void
test_fw_help(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "BACKEND") != NULL);
    g_assert_true(strstr(h, "HANDLERS") != NULL);
    g_assert_true(strstr(h, "EXAMPLES") != NULL);
    g_assert_true(strstr(h, "NOTES") != NULL);
    g_assert_true(strstr(h, "root") != NULL);
    g_assert_true(strstr(h, "nftables") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)),
                         "firewall:") != NULL);
    g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Missing-arg / unknown-action paths (warn + FALSE; no nft calls)   */
/* ------------------------------------------------------------------ */

static void
test_fw_ban_missing_arg(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    gboolean ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*ban requires an ip*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "ban", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

static void
test_fw_block_port_missing_arg(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    gboolean ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*block_port requires a port*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "block_port", NULL, NULL, NULL);
    g_test_assert_expected_messages();
    g_assert_false(ok);

    g_object_unref(m);
}

static void
test_fw_unknown_action(void)
{
    PodFirewallModule *m = g_object_new(POD_TYPE_FIREWALL_MODULE, NULL);
    gboolean ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING,
                          "*unsupported handler event*");
    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(m),
                                        "nope", NULL, NULL, NULL);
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

    g_test_add_func("/firewall/type",                   test_fw_type);
    g_test_add_func("/firewall/interfaces",             test_fw_interfaces);
    g_test_add_func("/firewall/supported-handlers",     test_fw_supported_handlers);
    g_test_add_func("/firewall/handler-params-ban",     test_fw_handler_params_ban);
    g_test_add_func("/firewall/handler-params-block-port",
                    test_fw_handler_params_block_port);
    g_test_add_func("/firewall/handler-return-list",    test_fw_handler_return_list);
    g_test_add_func("/firewall/handler-return-ban",     test_fw_handler_return_ban);
    g_test_add_func("/firewall/help",                   test_fw_help);
    g_test_add_func("/firewall/ban-missing-arg",        test_fw_ban_missing_arg);
    g_test_add_func("/firewall/block-port-missing-arg", test_fw_block_port_missing_arg);
    g_test_add_func("/firewall/unknown-action",         test_fw_unknown_action);

    return g_test_run();
}
