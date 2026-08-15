/*
 * test-vault-module.c - Unit tests for PodVaultModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 * Order: source and handler first, then the main module file.
 */
#include "../modules/vault/pod-vault-source.c"
#include "../modules/vault/pod-vault-handler.c"
#include "../modules/vault/pod-vault-module.c"

/* ------------------------------------------------------------------ */
/* Test: GType registration returns a valid, non-zero type             */
/* ------------------------------------------------------------------ */

static void
test_vault_module_type_registration(void)
{
	GType type;

	type = pod_vault_module_get_type();
	g_assert_true(type != G_TYPE_INVALID);
	g_assert_cmpstr(g_type_name(type), ==, "PodVaultModule");
}

/* ------------------------------------------------------------------ */
/* Test: POD_IS_VAULT_MODULE and interface type macros work            */
/* ------------------------------------------------------------------ */

static void
test_vault_module_type_macro(void)
{
	PodVaultModule *m;

	m = pod_vault_module_new();
	g_assert_true(POD_IS_VAULT_MODULE(m));
	g_assert_true(POD_IS_MODULE(m));
	g_assert_true(POD_IS_EVENT_SOURCE(m));
	g_assert_true(POD_IS_EVENT_HANDLER(m));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: pod_module_register() returns the correct GType               */
/* ------------------------------------------------------------------ */

static void
test_vault_module_register(void)
{
	GType type;

	type = pod_module_register();
	g_assert_true(type == POD_TYPE_VAULT_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: get_name returns "vault"                                      */
/* ------------------------------------------------------------------ */

static void
test_vault_module_get_name(void)
{
	PodVaultModule *m;
	const gchar    *name;

	m    = pod_vault_module_new();
	name = pod_module_get_name(POD_MODULE(m));
	g_assert_cmpstr(name, ==, "vault");

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_description returns non-NULL, non-empty string            */
/* ------------------------------------------------------------------ */

static void
test_vault_module_get_description(void)
{
	PodVaultModule *m;
	const gchar    *desc;

	m    = pod_vault_module_new();
	desc = pod_module_get_description(POD_MODULE(m));
	g_assert_nonnull(desc);
	g_assert_true(strlen(desc) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_events enumerates all five expected events      */
/* ------------------------------------------------------------------ */

static void
test_vault_module_supported_events(void)
{
	PodVaultModule         *m;
	const gchar *const     *events;
	gboolean found_on_token_expiring = FALSE;
	gboolean found_on_token_renewed  = FALSE;
	gboolean found_on_token_expired  = FALSE;
	gboolean found_on_lease_expiring = FALSE;
	gboolean found_on_auth_error     = FALSE;
	gint i;

	m      = pod_vault_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
	g_assert_nonnull(events);

	for (i = 0; events[i] != NULL; i++)
	{
		if (g_strcmp0(events[i], "on_token_expiring") == 0)
			found_on_token_expiring = TRUE;
		else if (g_strcmp0(events[i], "on_token_renewed") == 0)
			found_on_token_renewed = TRUE;
		else if (g_strcmp0(events[i], "on_token_expired") == 0)
			found_on_token_expired = TRUE;
		else if (g_strcmp0(events[i], "on_lease_expiring") == 0)
			found_on_lease_expiring = TRUE;
		else if (g_strcmp0(events[i], "on_auth_error") == 0)
			found_on_auth_error = TRUE;
	}

	g_assert_true(found_on_token_expiring);
	g_assert_true(found_on_token_renewed);
	g_assert_true(found_on_token_expired);
	g_assert_true(found_on_lease_expiring);
	g_assert_true(found_on_auth_error);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: supported events count == 5                                   */
/* ------------------------------------------------------------------ */

static void
test_vault_module_supported_events_count(void)
{
	PodVaultModule         *m;
	const gchar *const     *events;
	gint                    count = 0;

	m      = pod_vault_module_new();
	events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));

	while (events[count] != NULL)
		count++;

	g_assert_cmpint(count, ==, 5);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_supported_handlers enumerates all seven expected handlers */
/* ------------------------------------------------------------------ */

static void
test_vault_module_supported_handlers(void)
{
	PodVaultModule         *m;
	const gchar *const     *handlers;
	gboolean found_read_secret    = FALSE;
	gboolean found_write_secret   = FALSE;
	gboolean found_delete_secret  = FALSE;
	gboolean found_list_secrets   = FALSE;
	gboolean found_rotate_secret  = FALSE;
	gboolean found_renew_token    = FALSE;
	gboolean found_login_approle  = FALSE;
	guint i;

	m        = pod_vault_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	for (i = 0; handlers[i] != NULL; i++)
	{
		if (g_strcmp0(handlers[i], "read_secret") == 0)
			found_read_secret = TRUE;
		else if (g_strcmp0(handlers[i], "write_secret") == 0)
			found_write_secret = TRUE;
		else if (g_strcmp0(handlers[i], "delete_secret") == 0)
			found_delete_secret = TRUE;
		else if (g_strcmp0(handlers[i], "list_secrets") == 0)
			found_list_secrets = TRUE;
		else if (g_strcmp0(handlers[i], "rotate_secret") == 0)
			found_rotate_secret = TRUE;
		else if (g_strcmp0(handlers[i], "renew_token") == 0)
			found_renew_token = TRUE;
		else if (g_strcmp0(handlers[i], "login_approle") == 0)
			found_login_approle = TRUE;
	}

	g_assert_true(found_read_secret);
	g_assert_true(found_write_secret);
	g_assert_true(found_delete_secret);
	g_assert_true(found_list_secrets);
	g_assert_true(found_rotate_secret);
	g_assert_true(found_renew_token);
	g_assert_true(found_login_approle);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler count == 7                                            */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_count(void)
{
	PodVaultModule         *m;
	const gchar *const     *handlers;
	guint                   count = 0;

	m        = pod_vault_module_new();
	handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(m));
	g_assert_nonnull(handlers);

	while (handlers[count] != NULL)
		count++;

	g_assert_cmpuint(count, ==, 7);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_event_kind returns POD_EVENT_KIND_CUSTOM                  */
/* ------------------------------------------------------------------ */

static void
test_vault_module_event_kind(void)
{
	PodVaultModule *m;
	PodEventKind    kind;

	m    = pod_vault_module_new();
	kind = pod_event_source_get_event_kind(POD_EVENT_SOURCE(m));
	g_assert_cmpint(kind, ==, POD_EVENT_KIND_CUSTOM);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - address is "http://127.0.0.1:8200"       */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_address(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;

	m = pod_vault_module_new();
	g_object_get(m, "address", &val, NULL);
	g_assert_cmpstr(val, ==, "http://127.0.0.1:8200");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - token is NULL                            */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_token(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;

	m = pod_vault_module_new();
	g_object_get(m, "token", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - role-id is NULL                          */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_role_id(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;

	m = pod_vault_module_new();
	g_object_get(m, "role-id", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - secret-id is NULL                        */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_secret_id(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;

	m = pod_vault_module_new();
	g_object_get(m, "secret-id", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - auth-method is "token"                   */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_auth_method(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;

	m = pod_vault_module_new();
	g_object_get(m, "auth-method", &val, NULL);
	g_assert_cmpstr(val, ==, "token");
	g_free(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - namespace is NULL                        */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_namespace(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;

	m = pod_vault_module_new();
	g_object_get(m, "namespace", &val, NULL);
	g_assert_null(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - auto-renew is TRUE                       */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_auto_renew(void)
{
	PodVaultModule *m;
	gboolean        val = FALSE;

	m = pod_vault_module_new();
	g_object_get(m, "auto-renew", &val, NULL);
	g_assert_true(val);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property defaults - lease-watch-interval is 60               */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_lease_watch_interval(void)
{
	PodVaultModule *m;
	guint           val = 0;

	m = pod_vault_module_new();
	g_object_get(m, "lease-watch-interval", &val, NULL);
	g_assert_cmpuint(val, ==, 60);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: property set/get roundtrip for writable properties           */
/* ------------------------------------------------------------------ */

static void
test_vault_module_property_roundtrip(void)
{
	PodVaultModule *m;
	gchar          *val = NULL;
	guint           uval = 0;
	gboolean        bval = FALSE;

	m = pod_vault_module_new();

	/* address */
	g_object_set(m, "address", "https://vault.example.com:8200", NULL);
	g_object_get(m, "address", &val, NULL);
	g_assert_cmpstr(val, ==, "https://vault.example.com:8200");
	g_free(val);
	val = NULL;

	/* token */
	g_object_set(m, "token", "hvs.test-token-abc123", NULL);
	g_object_get(m, "token", &val, NULL);
	g_assert_cmpstr(val, ==, "hvs.test-token-abc123");
	g_free(val);
	val = NULL;

	/* auth-method */
	g_object_set(m, "auth-method", "approle", NULL);
	g_object_get(m, "auth-method", &val, NULL);
	g_assert_cmpstr(val, ==, "approle");
	g_free(val);
	val = NULL;

	/* lease-watch-interval */
	g_object_set(m, "lease-watch-interval", (guint)120, NULL);
	g_object_get(m, "lease-watch-interval", &uval, NULL);
	g_assert_cmpuint(uval, ==, 120);

	/* auto-renew */
	g_object_set(m, "auto-renew", FALSE, NULL);
	g_object_get(m, "auto-renew", &bval, NULL);
	g_assert_false(bval);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_help returns non-NULL, non-empty string                   */
/* ------------------------------------------------------------------ */

static void
test_vault_module_help_text(void)
{
	PodVaultModule *m;
	const gchar    *help;

	m    = pod_vault_module_new();
	help = pod_module_get_help(POD_MODULE(m));
	g_assert_nonnull(help);
	g_assert_true(strlen(help) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: get_config_example returns non-NULL, non-empty string         */
/* ------------------------------------------------------------------ */

static void
test_vault_module_config_example(void)
{
	PodVaultModule *m;
	const gchar    *example;

	m       = pod_vault_module_new();
	example = pod_module_get_config_example(POD_MODULE(m));
	g_assert_nonnull(example);
	g_assert_true(strlen(example) > 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: activate logs a warning (no real Vault connection)            */
/* ------------------------------------------------------------------ */

static void
test_vault_module_activate(void)
{
	PodVaultModule *m;

	m = pod_vault_module_new();

	g_assert_true(pod_module_activate(POD_MODULE(m)));

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unref doesn't crash                                           */
/* ------------------------------------------------------------------ */

static void
test_vault_module_unref(void)
{
	PodVaultModule *m;

	m = pod_vault_module_new();
	g_assert_nonnull(m);
	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: unknown handler logs a warning and returns FALSE              */
/* ------------------------------------------------------------------ */

static void
test_vault_module_unknown_handler(void)
{
	PodVaultModule  *m;
	PodEventHandler *handler;
	GVariant        *result = NULL;
	gboolean         ret;

	m       = pod_vault_module_new();
	handler = POD_EVENT_HANDLER(m);

	g_test_expect_message("Podomation",
	                      G_LOG_LEVEL_WARNING,
	                      "*");
	ret = pod_event_handler_handle_event(handler, "nonexistent",
	                                     NULL, NULL, &result);
	g_test_assert_expected_messages();
	g_assert_false(ret);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: multiple instances are independent objects                    */
/* ------------------------------------------------------------------ */

static void
test_vault_module_multiple_instances(void)
{
	PodVaultModule *m1;
	PodVaultModule *m2;

	m1 = pod_vault_module_new();
	m2 = pod_vault_module_new();
	g_assert_true(G_OBJECT(m1) != G_OBJECT(m2));
	g_assert_true(POD_IS_VAULT_MODULE(m1));
	g_assert_true(POD_IS_VAULT_MODULE(m2));

	g_object_unref(m1);
	g_object_unref(m2);
}

/* ------------------------------------------------------------------ */
/* Test: parent type is PodModule                                      */
/* ------------------------------------------------------------------ */

static void
test_vault_module_parent_type(void)
{
	GType type;
	GType parent;

	type   = pod_vault_module_get_type();
	parent = g_type_parent(type);
	g_assert_true(parent == POD_TYPE_MODULE);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - read_secret                    */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_read_secret(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	guint                      i;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "read_secret", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_path);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - write_secret                   */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_write_secret(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	gboolean                   found_data = FALSE;
	guint                      i;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "write_secret", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 2);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_true(params[i].required);
		}
		else if (g_strcmp0(params[i].name, "data") == 0)
		{
			found_data = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_path);
	g_assert_true(found_data);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - delete_secret                  */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_delete_secret(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	guint                      i;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "delete_secret", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_path);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - list_secrets                   */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_list_secrets(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_path = FALSE;
	guint                      i;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "list_secrets", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "path") == 0)
		{
			found_path = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_path);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - rotate_secret                  */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_rotate_secret(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 0;
	gboolean                   found_role = FALSE;
	guint                      i;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "rotate_secret", &n_params);

	g_assert_nonnull(params);
	g_assert_cmpuint(n_params, >=, 1);

	for (i = 0; i < n_params; i++)
	{
		if (g_strcmp0(params[i].name, "role") == 0)
		{
			found_role = TRUE;
			g_assert_true(params[i].required);
		}
	}

	g_assert_true(found_role);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - renew_token (no params)        */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_renew_token(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 99;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "renew_token", &n_params);

	if (params == NULL)
		g_assert_cmpuint(n_params, ==, 0);
	else
		g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - login_approle (no params)      */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_login_approle(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 99;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "login_approle", &n_params);

	if (params == NULL)
		g_assert_cmpuint(n_params, ==, 0);
	else
		g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* Test: handler params introspection - unknown handler yields NULL    */
/* ------------------------------------------------------------------ */

static void
test_vault_module_handler_params_unknown(void)
{
	PodVaultModule            *m;
	const PodHandlerParamInfo *params;
	guint                      n_params = 99;

	m      = pod_vault_module_new();
	params = pod_event_handler_get_handler_params(
		POD_EVENT_HANDLER(m), "nonexistent_handler", &n_params);

	g_assert_null(params);
	g_assert_cmpuint(n_params, ==, 0);

	g_object_unref(m);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */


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
    PodVaultModule    *tmpl;
    PodModule *inst;
    GPtrArray *args;
    gchar     *val = NULL;

    tmpl = pod_vault_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_assert_nonnull(inst);

    g_object_get(inst, "address", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_ptr_array_unref(args);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

static void
test_instances_target_different_servers(void)
{
    PodVaultModule    *tmpl;
    PodModule *a;
    PodModule *b;
    GPtrArray *args;
    gchar     *va = NULL;
    gchar     *vb = NULL;

    tmpl = pod_vault_module_new();

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://a.example.com"));
    a = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("https://b.example.com"));
    b = pod_module_create_instance(POD_MODULE(tmpl), "new", args);
    g_ptr_array_unref(args);

    g_object_get(a, "address", &va, NULL);
    g_object_get(b, "address", &vb, NULL);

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
    PodVaultModule    *tmpl;
    PodModule *inst;
    gchar     *val = NULL;

    tmpl = pod_vault_module_new();
    g_object_set(tmpl, "address", "https://a.example.com", NULL);

    inst = pod_module_create_instance(POD_MODULE(tmpl), "new", NULL);
    g_assert_nonnull(inst);

    g_object_get(inst, "address", &val, NULL);
    g_assert_cmpstr(val, ==, "https://a.example.com");

    g_free(val);
    g_object_unref(inst);
    g_object_unref(tmpl);
}

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/vault-module/type-registration",
	                test_vault_module_type_registration);
	g_test_add_func("/vault-module/type-macro",
	                test_vault_module_type_macro);
	g_test_add_func("/vault-module/register",
	                test_vault_module_register);
	g_test_add_func("/vault-module/get-name",
	                test_vault_module_get_name);
	g_test_add_func("/vault-module/get-description",
	                test_vault_module_get_description);
	g_test_add_func("/vault-module/supported-events",
	                test_vault_module_supported_events);
	g_test_add_func("/vault-module/supported-events-count",
	                test_vault_module_supported_events_count);
	g_test_add_func("/vault-module/supported-handlers",
	                test_vault_module_supported_handlers);
	g_test_add_func("/vault-module/handler-count",
	                test_vault_module_handler_count);
	g_test_add_func("/vault-module/event-kind",
	                test_vault_module_event_kind);
	g_test_add_func("/vault-module/property-address",
	                test_vault_module_property_address);
	g_test_add_func("/vault-module/property-token",
	                test_vault_module_property_token);
	g_test_add_func("/vault-module/property-role-id",
	                test_vault_module_property_role_id);
	g_test_add_func("/vault-module/property-secret-id",
	                test_vault_module_property_secret_id);
	g_test_add_func("/vault-module/property-auth-method",
	                test_vault_module_property_auth_method);
	g_test_add_func("/vault-module/property-namespace",
	                test_vault_module_property_namespace);
	g_test_add_func("/vault-module/property-auto-renew",
	                test_vault_module_property_auto_renew);
	g_test_add_func("/vault-module/property-lease-watch-interval",
	                test_vault_module_property_lease_watch_interval);
	g_test_add_func("/vault-module/property-roundtrip",
	                test_vault_module_property_roundtrip);
	g_test_add_func("/vault-module/help-text",
	                test_vault_module_help_text);
	g_test_add_func("/vault-module/config-example",
	                test_vault_module_config_example);
	g_test_add_func("/vault-module/activate",
	                test_vault_module_activate);
	g_test_add_func("/vault-module/unref",
	                test_vault_module_unref);
	g_test_add_func("/vault-module/unknown-handler",
	                test_vault_module_unknown_handler);
	g_test_add_func("/vault-module/multiple-instances",
	                test_vault_module_multiple_instances);
	g_test_add_func("/vault-module/parent-type",
	                test_vault_module_parent_type);
	g_test_add_func("/vault-module/handler-params-read-secret",
	                test_vault_module_handler_params_read_secret);
	g_test_add_func("/vault-module/handler-params-write-secret",
	                test_vault_module_handler_params_write_secret);
	g_test_add_func("/vault-module/handler-params-delete-secret",
	                test_vault_module_handler_params_delete_secret);
	g_test_add_func("/vault-module/handler-params-list-secrets",
	                test_vault_module_handler_params_list_secrets);
	g_test_add_func("/vault-module/handler-params-rotate-secret",
	                test_vault_module_handler_params_rotate_secret);
	g_test_add_func("/vault-module/handler-params-renew-token",
	                test_vault_module_handler_params_renew_token);
	g_test_add_func("/vault-module/handler-params-login-approle",
	                test_vault_module_handler_params_login_approle);
	g_test_add_func("/vault-module/handler-params-unknown",
	                test_vault_module_handler_params_unknown);

	g_test_add_func("/vault/instance/keeps-ctor-target",
	                test_instance_keeps_ctor_target);
	g_test_add_func("/vault/instance/different-servers",
	                test_instances_target_different_servers);
	g_test_add_func("/vault/instance/inherits-config",
	                test_instance_inherits_module_config);

	return g_test_run();
}
