/*
 * test-registry-module.c - hermetic Registry v2 protocol and lifecycle tests
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "../modules/registry/pod-registry-client.c"
#include "../modules/registry/pod-registry-source.c"
#include "../modules/registry/pod-registry-handler.c"
#include "../modules/registry/pod-registry-module.c"

#define DIGEST_A "sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define DIGEST_B "sha256:bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"

typedef struct {
	GMainContext *context;
	SoupServer *server;
	PodRegistryModule *module;
	gchar *url;
	GPtrArray *names;
	GPtrArray *payloads;
	guint phase;
	guint requests;
	guint tag_requests;
	guint manifest_gets;
	guint token_requests;
	guint auth_mode;       /* 1 anonymous bearer, 2 private bearer, 3 basic */
	guint fail_status;
	gboolean fail_second;
	gboolean malformed;
	gboolean head_fallback;
	gboolean no_digest;
	gboolean bad_token;
	gboolean unsafe_realm;
	gboolean bad_link;
	gboolean loop_link;
	gboolean redirect;
	gboolean unsafe_redirect;
	gboolean missing;
	gboolean renew;
	gboolean stall;
	gboolean legacy_pages;
	SoupServerMessage *paused;
} RegistryFixture;

static void
record_event(PodEventSource *source, const gchar *name, GVariant *data, gpointer user_data)
{
	RegistryFixture *fixture = user_data;
	(void)source;
	g_ptr_array_add(fixture->names, g_strdup(name));
	g_ptr_array_add(fixture->payloads, g_variant_ref(data));
}

static guint
count_event(RegistryFixture *fixture, const gchar *name)
{
	guint i;
	guint count = 0;
	for (i = 0; i < fixture->names->len; i++)
		if (g_strcmp0(g_ptr_array_index(fixture->names, i), name) == 0) count++;
	return count;
}

static void
assert_field(GVariant *data, const gchar *name, const gchar *expected)
{
	const gchar *value = NULL;
	g_assert_true(g_variant_lookup(data, name, "&s", &value));
	g_assert_cmpstr(value, ==, expected);
}

static void
respond_json(SoupServerMessage *message, guint status, const gchar *body)
{
	soup_server_message_set_status(message, status, NULL);
	soup_server_message_set_response(message, "application/json", SOUP_MEMORY_COPY, body, strlen(body));
}

/* One loopback server models the standard protocol, not provider APIs. All
 * assertions execute on the fixture's private main context. */
static void
registry_server(SoupServer *server, SoupServerMessage *message, const gchar *path,
	GHashTable *query, gpointer user_data)
{
	RegistryFixture *fixture = user_data;
	SoupMessageHeaders *headers = soup_server_message_get_response_headers(message);
	const gchar *authorization = soup_message_headers_get_one(soup_server_message_get_request_headers(message), "Authorization");
	const gchar *method = soup_server_message_get_method(message);
	gboolean second = query != NULL && g_hash_table_contains(query, "last");
	(void)server;
	fixture->requests++;
	if (fixture->stall)
	{
		fixture->paused = g_object_ref(message);
		soup_server_message_pause(message);
		return;
	}
	if (g_strcmp0(path, "/token") == 0)
	{
		fixture->token_requests++;
		g_assert_cmpstr(g_hash_table_lookup(query, "scope"), ==, "repository:team/app:pull");
		g_assert_cmpstr(g_hash_table_lookup(query, "service"), ==, "test-registry");
		if (fixture->auth_mode == 2) g_assert_cmpstr(authorization, ==, "Basic dXNlcjpwYXNz");
		else g_assert_null(authorization);
		respond_json(message, 200, fixture->bad_token ? "{\"access_token\":42}" :
			(fixture->renew && fixture->token_requests > 1 ? "{\"token\":\"renewed\"}" : "{\"access_token\":\"issued\"}"));
		return;
	}
	if (fixture->auth_mode != 0)
	{
		const gchar *expected = fixture->auth_mode == 3 ? "Basic dXNlcjpwYXNz" :
			(fixture->renew && strstr(path, "/manifests/") != NULL ? "Bearer renewed" : "Bearer issued");
		if (g_strcmp0(authorization, expected) != 0)
		{
			g_autofree gchar *challenge = fixture->auth_mode == 3 ? g_strdup("Basic realm=\"test\"") :
				g_strdup_printf("bEaReR realm=\"%s/token\",service=\"test-registry\",scope=\"repository:team/app:pull,push\"",
					fixture->unsafe_realm ? "http://example.invalid" : fixture->url);
			soup_message_headers_replace(headers, "WWW-Authenticate", challenge);
			respond_json(message, 401, "{}");
			return;
		}
	}
	if (fixture->fail_status != 0 && (!fixture->fail_second || second))
	{
		soup_message_headers_replace(headers, "Retry-After", "120");
		respond_json(message, fixture->fail_status, "{\"tags\":[]}");
		return;
	}
	if (g_str_has_suffix(path, "/tags/list"))
	{
		fixture->tag_requests++;
		if (fixture->legacy_pages)
		{
			g_autoptr(GString) body = g_string_new("{\"tags\":[\"latest\"");
			guint i;
			for (i = 1; i < 100; i++) g_string_append_printf(body, ",\"v%03u\"", i);
			g_string_append(body, "]}");
			respond_json(message, 200, second ? "{\"tags\":[\"v100\"]}" : body->str);
			return;
		}
		if (fixture->bad_link || fixture->loop_link)
			soup_message_headers_replace(headers, "Link", fixture->bad_link ?
				"<http://example.invalid/v2/team/app/tags/list?n=100>; rel=\"next\"" :
				"</v2/team/app/tags/list?n=100>; rel=\"next\"");
		else if (!second)
			soup_message_headers_replace(headers, "Link", "</v2/team/app/tags/list?n=100&last=latest>; rel=\"next\"");
		respond_json(message, 200, fixture->malformed && second ? "{\"tags\":[42]}" :
			(!second ? "{\"name\":\"team/app\",\"tags\":[\"latest\"]}" :
			 (fixture->phase == 0 ? "{\"tags\":[\"v1\"]}" : "{\"tags\":[\"v2\"]}")));
		return;
	}
	if (fixture->redirect && g_str_has_suffix(path, "/manifests/latest"))
	{
		soup_message_headers_replace(headers, "Location", fixture->unsafe_redirect ?
			"http://example.invalid/v2/team/app/manifests/redirected" : "/v2/team/app/manifests/redirected");
		respond_json(message, 307, "{}");
		return;
	}
	if (strstr(path, "/manifests/") != NULL)
	{
		const gchar *accept = soup_message_headers_get_one(soup_server_message_get_request_headers(message), "Accept");
		g_assert_nonnull(strstr(accept, "application/vnd.oci.image.index.v1+json"));
		if (fixture->missing) { respond_json(message, 404, "{}"); return; }
		if (g_strcmp0(method, "HEAD") == 0 && fixture->head_fallback)
		{
			respond_json(message, 405, "{}");
			return;
		}
		if (g_strcmp0(method, "GET") == 0) fixture->manifest_gets++;
		if (!fixture->no_digest)
			soup_message_headers_replace(headers, "Docker-Content-Digest", fixture->phase == 0 ? DIGEST_A : DIGEST_B);
		respond_json(message, 200, "{\"schemaVersion\":2,\"manifests\":[]}");
		return;
	}
	respond_json(message, 404, "{}");
}

static RegistryFixture *
fixture_new(const gchar *pattern)
{
	RegistryFixture *fixture = g_new0(RegistryFixture, 1);
	GSList *uris;
	g_autoptr(GError) error = NULL;
	fixture->context = g_main_context_new();
	g_main_context_push_thread_default(fixture->context);
	fixture->server = soup_server_new(NULL, NULL);
	soup_server_add_handler(fixture->server, NULL, registry_server, fixture, NULL);
	g_assert_true(soup_server_listen_local(fixture->server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error));
	g_assert_no_error(error);
	uris = soup_server_get_uris(fixture->server);
	fixture->url = g_uri_to_string(uris->data);
	fixture->url[strlen(fixture->url) - 1] = '\0';
	g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);
	fixture->module = g_object_new(POD_TYPE_REGISTRY_MODULE, "base-url", fixture->url,
		"repo", "team/app", "tag-pattern", pattern, "username", "user", "password", "pass", NULL);
	fixture->module->context = g_main_context_ref(fixture->context);
	fixture->names = g_ptr_array_new_with_free_func(g_free);
	fixture->payloads = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	g_signal_connect(fixture->module, "event-fired", G_CALLBACK(record_event), fixture);
	g_main_context_pop_thread_default(fixture->context);
	return fixture;
}

/* A bounded private-context pump catches callbacks incorrectly attached to the
 * global context. No external server, registry login or container is needed. */
static void
wait_poll(RegistryFixture *fixture)
{
	gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
	g_main_context_push_thread_default(fixture->context);
	while (fixture->module->pending != NULL && g_get_monotonic_time() < deadline)
	{
		g_main_context_iteration(fixture->context, FALSE);
		g_usleep(1000);
	}
	g_assert_null(fixture->module->pending);
	g_main_context_pop_thread_default(fixture->context);
}

static void
poll_fixture(RegistryFixture *fixture)
{
	g_assert_true(pod_registry_query(fixture->module));
	wait_poll(fixture);
}

static void
fixture_free(RegistryFixture *fixture)
{
	gpointer weak = fixture->module;
	gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
	g_main_context_push_thread_default(fixture->context);
	g_signal_handlers_disconnect_by_data(fixture->module, fixture);
	g_object_add_weak_pointer(G_OBJECT(fixture->module), &weak);
	pod_event_source_stop(POD_EVENT_SOURCE(fixture->module));
	g_object_unref(fixture->module);
	while (weak != NULL && g_get_monotonic_time() < deadline)
	{
		g_main_context_iteration(fixture->context, FALSE);
		g_usleep(1000);
	}
	g_assert_null(weak);
	if (fixture->paused != NULL)
	{
		soup_server_message_unpause(fixture->paused);
		g_clear_object(&fixture->paused);
	}
	soup_server_disconnect(fixture->server);
	g_object_unref(fixture->server);
	while (g_main_context_iteration(fixture->context, FALSE)) { }
	g_main_context_pop_thread_default(fixture->context);
	g_main_context_unref(fixture->context);
	g_ptr_array_unref(fixture->names);
	g_ptr_array_unref(fixture->payloads);
	g_free(fixture->url);
	g_free(fixture);
}

static void
test_introspection(void)
{
	g_autoptr(PodRegistryModule) module = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
	const gchar *sections[] = { "CONFIG", "CONSTRUCTOR", "EVENTS (source)", "HANDLERS", "EXAMPLES", "NOTES" };
	const gchar *const *events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(module));
	const gchar *const *handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(module));
	guint i;
	guint count;
	g_assert_true(pod_module_register() == POD_TYPE_REGISTRY_MODULE);
	g_assert_true(g_type_parent(POD_TYPE_REGISTRY_MODULE) == POD_TYPE_MODULE);
	g_assert_true(POD_IS_EVENT_SOURCE(module));
	g_assert_true(POD_IS_EVENT_HANDLER(module));
	g_assert_cmpstr(pod_module_get_name(POD_MODULE(module)), ==, "registry");
	g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(module)), ==, POD_EVENT_KIND_REGISTRY);
	for (i = 0; events[i] != NULL; i++)
	{
		g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(module), events[i], &count));
		g_assert_cmpuint(count, ==, 5);
	}
	g_assert_cmpuint(i, ==, 5);
	for (i = 0; handlers[i] != NULL; i++)
	{
		g_assert_nonnull(pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(module), handlers[i], &count));
		g_assert_cmpuint(count, >, 0);
	}
	g_assert_cmpuint(i, ==, 3);
	g_assert_nonnull(pod_event_handler_get_handler_params(POD_EVENT_HANDLER(module), "get_digest", &count));
	g_assert_cmpuint(count, ==, 1);
	g_assert_null(pod_event_handler_get_handler_params(POD_EVENT_HANDLER(module), "get_tags", &count));
	g_assert_cmpuint(count, ==, 0);
	g_assert_null(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(module), "unknown", &count));
	g_assert_cmpuint(count, ==, 0);
	g_assert_null(pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(module), "unknown", &count));
	g_assert_cmpuint(count, ==, 0);
	g_assert_nonnull(pod_module_get_constructor_params(POD_MODULE(module), &count));
	g_assert_cmpuint(count, ==, 7);
	for (i = 0; i < G_N_ELEMENTS(sections); i++)
		g_assert_nonnull(strstr(pod_module_get_help(POD_MODULE(module)), sections[i]));
	g_assert_nonnull(strstr(pod_module_get_config_example(POD_MODULE(module)), "registry:"));
}

static void
test_constructor(void)
{
	g_autoptr(PodRegistryModule) module = g_object_new(POD_TYPE_REGISTRY_MODULE, NULL);
	g_autoptr(GPtrArray) args = g_ptr_array_new();
	g_autoptr(PodModule) instance = NULL;
	const gchar *bad[] = { "0", "-1", "1x", "999999999999999" };
	g_autoptr(GError) error = NULL;
	guint i;
	g_assert_null(pod_module_create_instance(POD_MODULE(module), "new", NULL));
	g_assert_false(pod_event_source_start(POD_EVENT_SOURCE(module), NULL, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_ptr_array_add(args, "https://registry-1.docker.io/");
	g_ptr_array_add(args, "library/alpine");
	instance = pod_module_create_instance(POD_MODULE(module), "new", args);
	g_assert_nonnull(instance);
	g_assert_cmpstr(POD_REGISTRY_MODULE(instance)->tag_pattern, ==, "*");
	g_clear_object(&instance);
	g_ptr_array_add(args, "");
	g_ptr_array_add(args, "2");
	g_ptr_array_add(args, "v*");
	g_ptr_array_add(args, "robot");
	g_ptr_array_add(args, "secret");
	instance = pod_module_create_instance(POD_MODULE(module), "new", args);
	g_assert_cmpuint(POD_REGISTRY_MODULE(instance)->poll_min, ==, 2);
	g_assert_cmpstr(POD_REGISTRY_MODULE(instance)->username, ==, "robot");
	for (i = 0; i < G_N_ELEMENTS(bad); i++)
	{
		g_ptr_array_index(args, 3) = (gpointer)bad[i];
		g_assert_null(pod_module_create_instance(POD_MODULE(module), "new", args));
	}
	g_ptr_array_index(args, 3) = "2";
	g_ptr_array_index(args, 0) = "https://user:pass@registry.example.com";
	g_assert_null(pod_module_create_instance(POD_MODULE(module), "new", args));
	g_ptr_array_index(args, 0) = "https://registry.example.com";
	g_ptr_array_index(args, 1) = "../app";
	g_assert_null(pod_module_create_instance(POD_MODULE(module), "new", args));
	g_ptr_array_index(args, 1) = "team/app";
	g_ptr_array_index(args, 3) = "";
	g_ptr_array_index(args, 4) = "";
	g_clear_object(&instance);
	instance = pod_module_create_instance(POD_MODULE(module), "new", args);
	g_assert_nonnull(instance);
	g_assert_cmpuint(POD_REGISTRY_MODULE(instance)->poll_min, ==, 5);
	g_assert_cmpstr(POD_REGISTRY_MODULE(instance)->tag_pattern, ==, "*");
	g_ptr_array_index(args, 4) = "tag?query=value";
	g_assert_null(pod_module_create_instance(POD_MODULE(module), "new", args));
	g_assert_null(pod_module_create_instance(POD_MODULE(module), "other", args));
}

static void
test_snapshots(void)
{
	RegistryFixture *fixture = fixture_new("*");
	guint i;
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpuint(g_hash_table_size(fixture->module->tags), ==, 2);
	g_assert_cmpuint(fixture->names->len, ==, 0);
	g_assert_cmpuint(fixture->tag_requests, ==, 2);
	g_assert_cmpuint(fixture->manifest_gets, ==, 0);
	fixture->phase = 1;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_new_tag(v2)"), ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_tag_updated(latest)"), ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_tag_removed(v1)"), ==, 1);
	g_assert_cmpuint(fixture->names->len, ==, 6);
	for (i = 0; i < fixture->names->len; i++)
		if (g_strcmp0(g_ptr_array_index(fixture->names, i), "on_tag_updated") == 0)
		{
			assert_field(g_ptr_array_index(fixture->payloads, i), "digest", DIGEST_B);
			assert_field(g_ptr_array_index(fixture->payloads, i), "previous_digest", DIGEST_A);
		}
	poll_fixture(fixture);
	g_assert_cmpuint(fixture->names->len, ==, 6);
	fixture->phase = 0;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_new_tag(v1)"), ==, 1);
	fixture_free(fixture);
}

static void
test_auth(gconstpointer data)
{
	RegistryFixture *fixture = fixture_new("*");
	fixture->auth_mode = GPOINTER_TO_UINT(data);
	if (fixture->auth_mode == 1)
	{
		g_free(fixture->module->username);
		fixture->module->username = g_strdup("");
	}
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpuint(fixture->token_requests, ==, fixture->auth_mode == 3 ? 0 : 1);
	g_assert_cmpuint(fixture->names->len, ==, 0);
	fixture_free(fixture);
}

static void
test_auth_failures(void)
{
	RegistryFixture *fixture = fixture_new("latest");
	fixture->auth_mode = 2;
	fixture->bad_token = TRUE;
	poll_fixture(fixture);
	g_assert_false(fixture->module->have_state);
	g_assert_cmpuint(count_event(fixture, "on_poll_failed"), ==, 1);
	fixture->module->next_poll = 0;
	fixture->bad_token = FALSE;
	fixture->unsafe_realm = TRUE;
	poll_fixture(fixture);
	g_assert_cmpuint(fixture->token_requests, ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_poll_failed"), ==, 1);
	fixture->module->next_poll = 0;
	fixture->unsafe_realm = FALSE;
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpuint(count_event(fixture, "on_recovered"), ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_new_tag"), ==, 0);
	fixture_free(fixture);
}

static void
test_token_renewal(void)
{
	RegistryFixture *fixture = fixture_new("*");
	fixture->auth_mode = 2;
	fixture->renew = TRUE;
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpuint(fixture->token_requests, ==, 2);
	fixture_free(fixture);
}

static void
test_failures(void)
{
	RegistryFixture *fixture = fixture_new("*");
	const guint failures[] = { 403, 404, 429, 500, 503 };
	guint i;
	poll_fixture(fixture);
	fixture->phase = 1;
	fixture->fail_second = TRUE;
	for (i = 0; i < G_N_ELEMENTS(failures); i++)
	{
		fixture->fail_status = failures[i];
		fixture->module->next_poll = 0;
		poll_fixture(fixture);
		g_assert_false(pod_registry_query(fixture->module));
		g_assert_cmpstr(g_hash_table_lookup(fixture->module->tags, "latest"), ==, DIGEST_A);
		g_assert_true(g_hash_table_contains(fixture->module->tags, "v1"));
	}
	g_assert_cmpuint(count_event(fixture, "on_poll_failed"), ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_tag_removed"), ==, 0);
	fixture->fail_status = 0;
	fixture->module->next_poll = 0;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_recovered"), ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_tag_updated"), ==, 1);
	fixture_free(fixture);
}

static void
test_invalid_pages(void)
{
	RegistryFixture *fixture = fixture_new("*");
	poll_fixture(fixture);
	fixture->malformed = TRUE;
	poll_fixture(fixture);
	g_assert_cmpuint(g_hash_table_size(fixture->module->tags), ==, 2);
	fixture->malformed = FALSE;
	fixture->bad_link = TRUE;
	fixture->module->next_poll = 0;
	poll_fixture(fixture);
	fixture->bad_link = FALSE;
	fixture->loop_link = TRUE;
	fixture->module->next_poll = 0;
	poll_fixture(fixture);
	g_assert_cmpuint(g_hash_table_size(fixture->module->tags), ==, 2);
	g_assert_cmpuint(count_event(fixture, "on_tag_removed"), ==, 0);
	fixture_free(fixture);
}

static void
test_tag_race(void)
{
	RegistryFixture *fixture = fixture_new("*");
	poll_fixture(fixture);
	fixture->missing = TRUE;
	poll_fixture(fixture);
	g_assert_cmpuint(g_hash_table_size(fixture->module->tags), ==, 2);
	g_assert_cmpuint(count_event(fixture, "on_tag_removed"), ==, 0);
	g_assert_cmpuint(count_event(fixture, "on_poll_failed"), ==, 1);
	fixture_free(fixture);
}

static void
test_exact_tag(void)
{
	RegistryFixture *fixture = fixture_new("latest");
	fixture->missing = TRUE;
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpuint(fixture->names->len, ==, 0);
	fixture->missing = FALSE;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_new_tag(latest)"), ==, 1);
	fixture->phase = 1;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_tag_updated(latest)"), ==, 1);
	fixture->missing = TRUE;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_tag_removed(latest)"), ==, 1);
	g_assert_cmpuint(fixture->tag_requests, ==, 0);
	fixture_free(fixture);
}

static void
test_filter(void)
{
	RegistryFixture *fixture = fixture_new("v?");
	poll_fixture(fixture);
	g_assert_cmpuint(g_hash_table_size(fixture->module->tags), ==, 1);
	g_assert_false(g_hash_table_contains(fixture->module->tags, "latest"));
	fixture->phase = 1;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_new_tag(v2)"), ==, 1);
	g_assert_cmpuint(count_event(fixture, "on_tag_updated"), ==, 0);
	fixture_free(fixture);
}

static void
test_fallback(gconstpointer data)
{
	RegistryFixture *fixture = fixture_new("latest");
	g_autofree gchar *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "{\"schemaVersion\":2,\"manifests\":[]}", -1);
	g_autofree gchar *expected = g_strconcat("sha256:", hash, NULL);
	fixture->head_fallback = GPOINTER_TO_UINT(data) == 1;
	fixture->no_digest = TRUE;
	poll_fixture(fixture);
	g_assert_cmpstr(g_hash_table_lookup(fixture->module->tags, "latest"), ==, expected);
	g_assert_cmpuint(fixture->manifest_gets, ==, 1);
	fixture_free(fixture);
}

static void
test_redirects(void)
{
	RegistryFixture *fixture = fixture_new("latest");
	fixture->redirect = TRUE;
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	fixture->unsafe_redirect = TRUE;
	poll_fixture(fixture);
	g_assert_cmpuint(count_event(fixture, "on_poll_failed"), ==, 1);
	g_assert_cmpstr(g_hash_table_lookup(fixture->module->tags, "latest"), ==, DIGEST_A);
	fixture_free(fixture);
}

static void
test_handlers(void)
{
	RegistryFixture *fixture = fixture_new("*");
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) params = g_variant_ref_sink(g_variant_new("(s)", "latest"));
	g_autoptr(GVariant) bad_params = g_variant_ref_sink(g_variant_new("(i)", 1));
	PodEventHandler *handler = POD_EVENT_HANDLER(fixture->module);
	g_assert_true(pod_event_handler_handle_event(handler, "get_tags", NULL, NULL, &result));
	assert_field(result, "initialized", "false");
	g_clear_pointer(&result, g_variant_unref);
	g_assert_true(pod_event_handler_handle_event(handler, "refresh", NULL, NULL, &result));
	assert_field(result, "ok", "true");
	/* A simultaneous refresh coalesces; it must not race the cache. */
	g_assert_true(pod_registry_query(fixture->module));
	wait_poll(fixture);
	g_assert_cmpuint(fixture->tag_requests, ==, 2);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_true(pod_event_handler_handle_event(handler, "get_tags", NULL, NULL, &result));
	assert_field(result, "tags", "latest\nv1");
	g_clear_pointer(&result, g_variant_unref);
	g_assert_true(pod_event_handler_handle_event(handler, "get_digest", NULL, params, &result));
	assert_field(result, "digest", DIGEST_A);
	assert_field(result, "found", "true");
	g_clear_pointer(&result, g_variant_unref);
	{
		GVariantBuilder builder;
		g_autoptr(GVariant) named = NULL;
		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&builder, "{sv}", "tag", g_variant_new_string("latest"));
		named = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_true(pod_event_handler_handle_event(handler, "get_digest", NULL, named, &result));
		assert_field(result, "digest", DIGEST_A);
	}
	g_assert_false(pod_event_handler_handle_event(handler, "get_digest", NULL, bad_params, NULL));
	g_assert_false(pod_event_handler_handle_event(handler, "get_digest", NULL, NULL, NULL));
	g_assert_false(pod_event_handler_handle_event(handler, "get_tags", NULL, params, NULL));
	g_clear_pointer(&result, g_variant_unref);
	g_clear_pointer(&params, g_variant_unref);
	params = g_variant_ref_sink(g_variant_new("(s)", "absent"));
	g_assert_true(pod_event_handler_handle_event(handler, "get_digest", NULL, params, &result));
	assert_field(result, "found", "false");
	g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unsupported*");
	g_assert_false(pod_event_handler_handle_event(handler, "unknown", NULL, NULL, NULL));
	g_test_assert_expected_messages();
	fixture_free(fixture);
}

static void
test_lifecycle(void)
{
	RegistryFixture *fixture = fixture_new("latest");
	g_autoptr(GError) error = NULL;
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(fixture->module), fixture->context, &error));
	g_assert_no_error(error);
	pod_event_source_stop(POD_EVENT_SOURCE(fixture->module));
	g_assert_null(fixture->module->pending);
	g_assert_null(fixture->module->poll_source);
	fixture->phase = 1;
	g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(fixture->module), fixture->context, &error));
	wait_poll(fixture);
	g_assert_cmpuint(fixture->names->len, ==, 0);
	g_assert_cmpstr(g_hash_table_lookup(fixture->module->tags, "latest"), ==, DIGEST_B);
	g_assert_true(pod_registry_query(fixture->module));
	/* Dropping the final external reference with a cancelled request must be safe. */
	fixture_free(fixture);
}

static void
test_parser(void)
{
	const gchar *bad[] = { "", "[]", "{}", "{\"tags\":42}", "{\"tags\":[null]}", "{\"tags\":[\"../x\"]}", "{\"tags\":[true]}" };
	g_autoptr(GHashTable) tags = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(GBytes) empty = g_bytes_new_static("{\"tags\":null}", 13);
	guint i;
	for (i = 0; i < G_N_ELEMENTS(bad); i++)
	{
		g_autoptr(GBytes) body = g_bytes_new(bad[i], strlen(bad[i]));
		g_autoptr(GError) error = NULL;
		g_assert_false(registry_parse_tags(body, tags, "*", NULL, &error));
		g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	}
	g_assert_true(registry_parse_tags(empty, tags, "*", NULL, NULL));
	g_assert_cmpuint(g_hash_table_size(tags), ==, 0);
}

/* Stop from inside event dispatch must also stop parameterized and subsequent
 * tag emissions from the same completed snapshot. */
static void
stop_on_event(PodEventSource *source, const gchar *name, GVariant *data, gpointer user_data)
{
	(void)name;
	(void)data;
	(void)user_data;
	pod_event_source_stop(source);
}

static void
test_reentrant_stop(void)
{
	RegistryFixture *fixture = fixture_new("*");
	poll_fixture(fixture);
	g_signal_connect(fixture->module, "event-fired", G_CALLBACK(stop_on_event), NULL);
	fixture->phase = 1;
	poll_fixture(fixture);
	g_assert_cmpuint(fixture->names->len, ==, 1);
	fixture_free(fixture);
}

static void
start_on_event(PodEventSource *source, const gchar *name, GVariant *data, gpointer user_data)
{
	RegistryFixture *fixture = user_data;
	g_autoptr(GError) error = NULL;
	(void)name;
	(void)data;
	g_assert_true(pod_event_source_start(source, fixture->context, &error));
	g_assert_no_error(error);
}

/* A start during a standalone refresh clears the just-committed cache. Its
 * iterator must be abandoned before asking GLib for another entry. */
static void
test_reentrant_start(void)
{
	RegistryFixture *fixture = fixture_new("*");
	poll_fixture(fixture);
	g_signal_connect(fixture->module, "event-fired", G_CALLBACK(start_on_event), fixture);
	fixture->phase = 1;
	poll_fixture(fixture);
	g_assert_cmpuint(fixture->names->len, ==, 1);
	g_assert_true(fixture->module->monitoring);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpstr(g_hash_table_lookup(fixture->module->tags, "latest"), ==, DIGEST_B);
	fixture_free(fixture);
}

static void
test_cancel_in_flight(void)
{
	RegistryFixture *fixture = fixture_new("latest");
	gint64 deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
	fixture->stall = TRUE;
	g_assert_true(pod_registry_query(fixture->module));
	g_main_context_push_thread_default(fixture->context);
	while (fixture->paused == NULL && g_get_monotonic_time() < deadline)
	{
		g_main_context_iteration(fixture->context, FALSE);
		g_usleep(1000);
	}
	g_main_context_pop_thread_default(fixture->context);
	g_assert_nonnull(fixture->paused);
	g_assert_cmpuint(fixture->names->len, ==, 0);
	fixture_free(fixture);
}

static void
test_legacy_pagination(void)
{
	RegistryFixture *fixture = fixture_new("lat*");
	fixture->legacy_pages = TRUE;
	poll_fixture(fixture);
	g_assert_true(fixture->module->have_state);
	g_assert_cmpuint(fixture->tag_requests, ==, 2);
	g_assert_cmpuint(g_hash_table_size(fixture->module->tags), ==, 1);
	fixture_free(fixture);
}

/* Core transition/handler behavior is checked without a socket. The protocol
 * suite below opts into loopback sockets via the project's integration flag. */
static void
test_state_without_network(void)
{
	RegistryFixture fixture = { 0 };
	g_autoptr(GHashTable) initial = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(GHashTable) changed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(GHashTable) empty = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(PodRegistryModule) module = g_object_new(POD_TYPE_REGISTRY_MODULE,
		"base-url", "https://example.invalid", "repo", "team/app", NULL);
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) params = g_variant_ref_sink(g_variant_new("(s)", "latest"));
	fixture.names = g_ptr_array_new_with_free_func(g_free);
	fixture.payloads = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	g_signal_connect(module, "event-fired", G_CALLBACK(record_event), &fixture);
	g_hash_table_insert(initial, g_strdup("latest"), g_strdup(DIGEST_A));
	g_hash_table_insert(initial, g_strdup("v1"), g_strdup(DIGEST_A));
	g_hash_table_insert(changed, g_strdup("latest"), g_strdup(DIGEST_B));
	g_hash_table_insert(changed, g_strdup("v2"), g_strdup(DIGEST_B));
	pod_registry_apply_snapshot(module, initial);
	g_assert_cmpuint(fixture.names->len, ==, 0);
	pod_registry_apply_snapshot(module, changed);
	g_assert_cmpuint(count_event(&fixture, "on_new_tag(v2)"), ==, 1);
	g_assert_cmpuint(count_event(&fixture, "on_tag_updated(latest)"), ==, 1);
	g_assert_cmpuint(count_event(&fixture, "on_tag_removed(v1)"), ==, 1);
	pod_registry_apply_snapshot(module, changed);
	g_assert_cmpuint(fixture.names->len, ==, 6);
	g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(module), "get_digest", NULL, params, &result));
	assert_field(result, "digest", DIGEST_B);
	registry_health(module, TRUE, 503, 120, "failed");
	registry_health(module, TRUE, 503, 120, "failed again");
	registry_health(module, FALSE, 200, 0, "recovered");
	g_assert_cmpuint(count_event(&fixture, "on_poll_failed"), ==, 1);
	g_assert_cmpuint(count_event(&fixture, "on_recovered"), ==, 1);
	pod_registry_apply_snapshot(module, empty);
	pod_registry_apply_snapshot(module, initial);
	g_assert_cmpuint(count_event(&fixture, "on_new_tag(latest)"), ==, 1);
	g_assert_cmpuint(count_event(&fixture, "on_tag_removed(latest)"), ==, 1);
	g_signal_handlers_disconnect_by_data(module, &fixture);
	g_ptr_array_unref(fixture.names);
	g_ptr_array_unref(fixture.payloads);
}

static void
skip_protocol(void)
{
	g_test_skip("loopback HTTP tests: set POD_TEST_INTEGRATION=1");
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/registry/introspection", test_introspection);
	g_test_add_func("/registry/constructor", test_constructor);
	g_test_add_func("/registry/parser", test_parser);
	g_test_add_func("/registry/state-without-network", test_state_without_network);
	if (g_getenv("POD_TEST_INTEGRATION") == NULL)
	{
		g_test_add_func("/registry/protocol", skip_protocol);
		return g_test_run();
	}
	g_test_add_func("/registry/snapshots", test_snapshots);
	g_test_add_data_func("/registry/auth/anonymous", GUINT_TO_POINTER(1), test_auth);
	g_test_add_data_func("/registry/auth/private", GUINT_TO_POINTER(2), test_auth);
	g_test_add_data_func("/registry/auth/basic", GUINT_TO_POINTER(3), test_auth);
	g_test_add_func("/registry/auth/failure", test_auth_failures);
	g_test_add_func("/registry/auth/renewal", test_token_renewal);
	g_test_add_func("/registry/failures", test_failures);
	g_test_add_func("/registry/invalid-pages", test_invalid_pages);
	g_test_add_func("/registry/tag-race", test_tag_race);
	g_test_add_func("/registry/exact-tag", test_exact_tag);
	g_test_add_func("/registry/filter", test_filter);
	g_test_add_data_func("/registry/fallback/head", GUINT_TO_POINTER(1), test_fallback);
	g_test_add_data_func("/registry/fallback/digest", GUINT_TO_POINTER(0), test_fallback);
	g_test_add_func("/registry/redirects", test_redirects);
	g_test_add_func("/registry/handlers", test_handlers);
	g_test_add_func("/registry/lifecycle", test_lifecycle);
	g_test_add_func("/registry/reentrant-stop", test_reentrant_stop);
	g_test_add_func("/registry/reentrant-start", test_reentrant_start);
	g_test_add_func("/registry/cancel-in-flight", test_cancel_in_flight);
	g_test_add_func("/registry/legacy-pagination", test_legacy_pagination);
	return g_test_run();
}
