/*
 * pod-registry-client.c - bounded Registry v2 HTTP snapshot client
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include "pod-registry-private.h"

#define REGISTRY_ACCEPT "application/vnd.oci.image.index.v1+json, " \
	"application/vnd.oci.image.manifest.v1+json, " \
	"application/vnd.docker.distribution.manifest.list.v2+json, " \
	"application/vnd.docker.distribution.manifest.v2+json"
#define REGISTRY_BODY_LIMIT (8 * 1024 * 1024)
#define REGISTRY_TAG_LIMIT (10000)

/* HTTP is allowed only when explicitly configured. Credentials never follow
 * redirects to a different origin; pagination must stay on the tags endpoint. */
static gboolean
registry_same_origin(GUri *a, GUri *b)
{
	gint pa = g_uri_get_port(a);
	gint pb = g_uri_get_port(b);
	if (pa < 0) pa = g_strcmp0(g_uri_get_scheme(a), "https") == 0 ? 443 : 80;
	if (pb < 0) pb = g_strcmp0(g_uri_get_scheme(b), "https") == 0 ? 443 : 80;
	return g_ascii_strcasecmp(g_uri_get_scheme(a), g_uri_get_scheme(b)) == 0 &&
		g_ascii_strcasecmp(g_uri_get_host(a), g_uri_get_host(b)) == 0 && pa == pb;
}

static gboolean
registry_valid_url(const gchar *url)
{
	g_autoptr(GUri) uri = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
	return uri != NULL && g_uri_get_host(uri) != NULL &&
		g_uri_get_host(uri)[0] != '\0' && g_uri_get_userinfo(uri) == NULL &&
		g_uri_get_fragment(uri) == NULL &&
		(g_strcmp0(g_uri_get_scheme(uri), "https") == 0 ||
		 g_strcmp0(g_uri_get_scheme(uri), "http") == 0);
}

/* Configuration validation is shared by constructors, start and refresh. */
gboolean
pod_registry_validate(PodRegistryModule *self, GError **error)
{
	g_autoptr(GUri) uri = NULL;
	if (self->base_url == NULL || !registry_valid_url(self->base_url))
		goto invalid;
	uri = g_uri_parse(self->base_url, G_URI_FLAGS_NONE, NULL);
	if (g_uri_get_query(uri) != NULL || self->repo == NULL ||
		strlen(self->repo) > 255 ||
		!g_regex_match_simple("^[a-z0-9]+(?:(?:[._]|__|-+)[a-z0-9]+)*(?:/[a-z0-9]+(?:(?:[._]|__|-+)[a-z0-9]+)*)$",
			self->repo, 0, 0) || self->tag_pattern == NULL ||
		!g_regex_match_simple("^[A-Za-z0-9_.*?][A-Za-z0-9_.*?-]{0,127}$", self->tag_pattern, 0, 0) ||
		self->poll_min == 0 || self->poll_min > G_MAXUINT / 60 ||
		(self->username != NULL && strchr(self->username, ':') != NULL) ||
		(self->token != NULL && strpbrk(self->token, "\r\n") != NULL))
		goto invalid;
	return TRUE;
invalid:
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		"Registry requires an HTTP(S) base URL without userinfo/query/fragment, a repository path, a valid tag/glob and a positive bounded poll interval");
	return FALSE;
}

/* A worker owns all configuration and network objects. It never reads mutable
 * module state or emits signals. The completion commits a whole snapshot. */
void
pod_registry_request_free(gpointer data)
{
	PodRegistryRequest *request = (PodRegistryRequest *)data;
	g_free(request->base_url);
	g_free(request->repo);
	g_free(request->token);
	g_free(request->username);
	g_free(request->password);
	g_free(request->tag_pattern);
	g_free(request->authorization);
	g_clear_object(&request->session);
	g_free(request);
}

/* Bound the response before allocating it, including chunked responses. */
static GBytes *
registry_send(PodRegistryRequest *request, SoupMessage *message,
	GCancellable *cancellable, GError **error)
{
	g_autoptr(GInputStream) stream = NULL;
	g_autoptr(GByteArray) body = g_byte_array_new();
	guint8 buffer[8192];
	gssize size;

	soup_message_add_flags(message, SOUP_MESSAGE_NO_REDIRECT);
	request->status_code = 0;
	stream = soup_session_send(request->session, message, cancellable, error);
	if (stream == NULL) return NULL;
	request->status_code = (gint)soup_message_get_status(message);
	if (request->status_code == 429 || request->status_code == 503)
	{
		const gchar *retry = soup_message_headers_get_one(
			soup_message_get_response_headers(message), "Retry-After");
		if (retry != NULL)
		{
			guint64 seconds;
			if (g_ascii_string_to_unsigned(retry, 10, 0, G_MAXUINT, &seconds, NULL))
				request->retry_after = (guint)MIN(seconds, 86400);
			else
			{
				g_autoptr(GDateTime) date = soup_date_time_new_from_http_string(retry);
				if (date != NULL)
					request->retry_after = (guint)CLAMP(g_date_time_to_unix(date) -
						g_get_real_time() / G_USEC_PER_SEC, 0, 86400);
			}
		}
	}
	while ((size = g_input_stream_read(stream, buffer, sizeof(buffer), cancellable, error)) > 0)
	{
		if (body->len + (gsize)size > REGISTRY_BODY_LIMIT)
		{
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "Registry response exceeds 8 MiB");
			return NULL;
		}
		g_byte_array_append(body, buffer, (guint)size);
	}
	if (size < 0)
	{
		request->status_code = 0;
		return NULL;
	}
	return g_byte_array_free_to_bytes(g_steal_pointer(&body));
}

/* Parse JSON defensively: provider error bodies are never treated as state or
 * included in logs (they may contain credentials or other private metadata). */
static JsonParser *
registry_parse_object(GBytes *body, GError **error)
{
	g_autoptr(JsonParser) parser = json_parser_new();
	gsize size;
	const gchar *data = g_bytes_get_data(body, &size);
	if (size == 0 || !json_parser_load_from_data(parser, data, (gssize)size, NULL) ||
		!JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser)))
	{
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Registry returned an invalid JSON object");
		return NULL;
	}
	return g_steal_pointer(&parser);
}

static const gchar *
registry_json_string(JsonObject *object, const gchar *key)
{
	JsonNode *node = json_object_get_member(object, key);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string(node);
}

static gchar *
registry_basic(PodRegistryRequest *request)
{
	g_autofree gchar *pair = g_strdup_printf("%s:%s", request->username, request->password);
	g_autofree gchar *encoded = g_base64_encode((const guchar *)pair, strlen(pair));
	return g_strconcat("Basic ", encoded, NULL);
}

/* Negotiate a pull-only bearer token, anonymously or with username/password.
 * A registry's HTTPS challenge is the trust root for its token service. Never
 * send credentials to a downgraded realm or follow token-service redirects. */
static gboolean
registry_authenticate(PodRegistryRequest *request, const gchar *challenge,
	GCancellable *cancellable, GError **error)
{
	g_autoptr(GHashTable) params = NULL;
	g_autoptr(GUri) base = NULL;
	g_autoptr(GUri) realm_uri = NULL;
	g_autoptr(SoupMessage) message = NULL;
	g_autoptr(GBytes) body = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autofree gchar *scope = NULL;
	g_autofree gchar *query = NULL;
	g_autofree gchar *url = NULL;
	const gchar *realm;
	const gchar *service;
	const gchar *token;

	if (challenge != NULL && g_ascii_strncasecmp(challenge, "Basic ", 6) == 0 && request->username[0] != '\0')
	{
		g_free(request->authorization);
		request->authorization = registry_basic(request);
		return TRUE;
	}
	if (challenge == NULL || g_ascii_strncasecmp(challenge, "Bearer ", 7) != 0)
		goto invalid;
	params = soup_header_parse_param_list_strict(challenge + 7);
	if (params == NULL) goto invalid;
	realm = g_hash_table_lookup(params, "realm");
	service = g_hash_table_lookup(params, "service");
	if (realm == NULL || !registry_valid_url(realm)) goto invalid;
	base = g_uri_parse(request->base_url, G_URI_FLAGS_NONE, NULL);
	realm_uri = g_uri_parse(realm, G_URI_FLAGS_NONE, NULL);
	if (g_strcmp0(g_uri_get_scheme(realm_uri), "https") != 0 &&
		!(g_strcmp0(g_uri_get_scheme(base), "http") == 0 && registry_same_origin(base, realm_uri)))
		goto invalid;
	scope = g_strdup_printf("repository:%s:pull", request->repo);
	query = soup_form_encode("service", service != NULL ? service : "", "scope", scope, NULL);
	url = g_strdup_printf("%s%c%s", realm, strchr(realm, '?') != NULL ? '&' : '?', query);
	message = soup_message_new("GET", url);
	if (message == NULL) goto invalid;
	if (request->username[0] != '\0')
	{
		g_autofree gchar *basic = registry_basic(request);
		soup_message_headers_replace(soup_message_get_request_headers(message), "Authorization", basic);
	}
	body = registry_send(request, message, cancellable, error);
	if (body == NULL) return FALSE;
	if (soup_message_get_status(message) != SOUP_STATUS_OK) goto invalid;
	parser = registry_parse_object(body, error);
	if (parser == NULL) return FALSE;
	token = registry_json_string(json_node_get_object(json_parser_get_root(parser)), "token");
	if (token == NULL || token[0] == '\0')
		token = registry_json_string(json_node_get_object(json_parser_get_root(parser)), "access_token");
	if (token == NULL || token[0] == '\0' || strpbrk(token, "\r\n") != NULL) goto invalid;
	g_free(request->authorization);
	request->authorization = g_strconcat("Bearer ", token, NULL);
	return TRUE;
invalid:
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "Registry authentication failed or returned an unsafe challenge");
	return FALSE;
}

/* One challenge retry per request; redirect hops remain on the original
 * origin and cannot carry credentials into userinfo or another service. */
static GBytes *
registry_fetch(PodRegistryRequest *request, const gchar *method, const gchar *url,
	GCancellable *cancellable, SoupMessage **response, GError **error)
{
	g_autofree gchar *current = g_strdup(url);
	g_autoptr(GUri) origin = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
	gboolean authenticated = FALSE;
	guint hops = 0;
	while (hops < 5)
	{
		g_autoptr(SoupMessage) message = soup_message_new(method, current);
		g_autoptr(GBytes) body = NULL;
		SoupMessageHeaders *headers;
		guint status;
		if (message == NULL)
		{
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Registry request URL is invalid");
			return NULL;
		}
		headers = soup_message_get_request_headers(message);
		soup_message_headers_replace(headers, "Accept", REGISTRY_ACCEPT);
		if (request->authorization != NULL)
			soup_message_headers_replace(headers, "Authorization", request->authorization);
		body = registry_send(request, message, cancellable, error);
		if (body == NULL) return NULL;
		status = soup_message_get_status(message);
		if (status == SOUP_STATUS_UNAUTHORIZED && !authenticated)
		{
			if (!registry_authenticate(request, soup_message_headers_get_one(
				soup_message_get_response_headers(message), "WWW-Authenticate"), cancellable, error))
				return NULL;
			authenticated = TRUE;
			continue;
		}
		if (SOUP_STATUS_IS_REDIRECTION(status))
		{
			const gchar *location = soup_message_headers_get_one(soup_message_get_response_headers(message), "Location");
			g_autofree gchar *next = location != NULL ? g_uri_resolve_relative(current, location, G_URI_FLAGS_NONE, NULL) : NULL;
			g_autoptr(GUri) uri = next != NULL ? g_uri_parse(next, G_URI_FLAGS_NONE, NULL) : NULL;
			if (uri == NULL || !registry_valid_url(next) || !registry_same_origin(origin, uri)) break;
			g_free(current);
			current = g_steal_pointer(&next);
			hops++;
			continue;
		}
		*response = g_steal_pointer(&message);
		return g_steal_pointer(&body);
	}
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Registry redirect is unsafe or exceeds the hop limit");
	return NULL;
}

static gboolean
registry_http_ok(SoupMessage *message, GError **error)
{
	if (soup_message_get_status(message) == SOUP_STATUS_OK) return TRUE;
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Registry request returned HTTP %u", soup_message_get_status(message));
	return FALSE;
}

/* Validate every tag, even filtered-out ones, so malformed pages cannot cause
 * false deletions. null tags represents an empty repository. */
static gboolean
registry_parse_tags(GBytes *body, GHashTable *tags, const gchar *pattern, gchar **last_tag, GError **error)
{
	g_autoptr(JsonParser) parser = registry_parse_object(body, error);
	JsonNode *node;
	JsonArray *array;
	guint i;
	if (parser == NULL) return FALSE;
	node = json_object_get_member(json_node_get_object(json_parser_get_root(parser)), "tags");
	if (node != NULL && JSON_NODE_HOLDS_NULL(node)) return TRUE;
	if (node == NULL || !JSON_NODE_HOLDS_ARRAY(node)) goto invalid;
	array = json_node_get_array(node);
	for (i = 0; i < json_array_get_length(array); i++)
	{
		const gchar *tag;
		node = json_array_get_element(array, i);
		if (!JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING) goto invalid;
		tag = json_node_get_string(node);
		if (!g_regex_match_simple("^[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}$", tag, 0, 0)) goto invalid;
		if (g_pattern_match_simple(pattern, tag))
			g_hash_table_replace(tags, g_strdup(tag), g_strdup(""));
		if (g_hash_table_size(tags) > REGISTRY_TAG_LIMIT) goto invalid;
	}
	/* Older v2 registries may omit Link on a full page. An extra request
	 * after exactly 100 entries distinguishes truncation from completion. */
	if (last_tag != NULL && json_array_get_length(array) == 100)
		*last_tag = g_strdup(json_array_get_string_element(array, 99));
	return TRUE;
invalid:
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Registry tag list is malformed or exceeds 10000 selected tags");
	return FALSE;
}

/* RFC Link targets can be relative or absolute. Reject unexpected relations
 * rather than silently treating a partial list as a complete snapshot. */
static gchar *
registry_next_page(const gchar *url, const gchar *link, GError **error)
{
	g_autofree gchar *target = NULL;
	g_autofree gchar *next = NULL;
	g_autoptr(GUri) original = NULL;
	g_autoptr(GUri) uri = NULL;
	g_autoptr(GHashTable) params = NULL;
	const gchar *end;
	if (link == NULL) return NULL;
	while (g_ascii_isspace(*link)) link++;
	end = strchr(link, '>');
	if (*link != '<' || end == NULL) goto invalid;
	params = soup_header_parse_semi_param_list_strict(end + 1);
	if (params == NULL || g_strcmp0(g_hash_table_lookup(params, "rel"), "next") != 0) goto invalid;
	target = g_strndup(link + 1, (gsize)(end - link - 1));
	next = g_uri_resolve_relative(url, target, G_URI_FLAGS_NONE, NULL);
	if (next == NULL || !registry_valid_url(next)) goto invalid;
	original = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
	uri = g_uri_parse(next, G_URI_FLAGS_NONE, NULL);
	if (!registry_same_origin(original, uri) || g_strcmp0(g_uri_get_path(original), g_uri_get_path(uri)) != 0) goto invalid;
	return g_steal_pointer(&next);
invalid:
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Registry pagination Link is malformed or leaves the tags endpoint");
	return NULL;
}

/* HEAD avoids downloading manifests and layers. Fall back to GET only when
 * HEAD or the digest header is unavailable, hashing the returned manifest. */
static gchar *
registry_manifest(PodRegistryRequest *request, const gchar *tag,
	GCancellable *cancellable, gboolean *missing, GError **error)
{
	g_autofree gchar *url = g_strdup_printf("%s/v2/%s/manifests/%s", request->base_url, request->repo, tag);
	g_autoptr(SoupMessage) message = NULL;
	g_autoptr(GBytes) body = registry_fetch(request, "HEAD", url, cancellable, &message, error);
	const gchar *digest;
	if (body == NULL) return NULL;
	if (soup_message_get_status(message) == SOUP_STATUS_NOT_FOUND)
	{
		*missing = TRUE;
		return NULL;
	}
	digest = soup_message_headers_get_one(soup_message_get_response_headers(message), "Docker-Content-Digest");
	if (soup_message_get_status(message) == SOUP_STATUS_OK && digest != NULL &&
		g_regex_match_simple("^[a-zA-Z0-9_+.-]+:[a-fA-F0-9]{32,}$", digest, 0, 0))
		return g_strdup(digest);
	if (soup_message_get_status(message) != SOUP_STATUS_METHOD_NOT_ALLOWED &&
		soup_message_get_status(message) != SOUP_STATUS_NOT_IMPLEMENTED && !registry_http_ok(message, error))
		return NULL;
	g_clear_pointer(&body, g_bytes_unref);
	g_clear_object(&message);
	body = registry_fetch(request, "GET", url, cancellable, &message, error);
	if (body == NULL || !registry_http_ok(message, error)) return NULL;
	{
		g_autoptr(JsonParser) parser = registry_parse_object(body, error);
		g_autofree gchar *hash = NULL;
		JsonNode *version;
		if (parser == NULL) return NULL;
		version = json_object_get_member(json_node_get_object(json_parser_get_root(parser)), "schemaVersion");
		if (version == NULL || !JSON_NODE_HOLDS_VALUE(version) || json_node_get_value_type(version) != G_TYPE_INT64 || json_node_get_int(version) != 2)
		{
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Registry manifest is not schema version 2");
			return NULL;
		}
		hash = g_compute_checksum_for_bytes(G_CHECKSUM_SHA256, body);
		return g_strconcat("sha256:", hash, NULL);
	}
}

void
pod_registry_worker(GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable)
{
	PodRegistryRequest *request = (PodRegistryRequest *)task_data;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) snapshot = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(GHashTable) visited = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree gchar *url = NULL;
	GHashTableIter iter;
	gpointer key;
	gboolean exact = strpbrk(request->tag_pattern, "*?") == NULL;
	(void)source_object;
	request->session = soup_session_new_with_options("timeout", 30, "user-agent", "podomation-registry", NULL);
	if (request->token[0] != '\0') request->authorization = g_strconcat("Bearer ", request->token, NULL);
	if (exact)
		g_hash_table_insert(snapshot, g_strdup(request->tag_pattern), g_strdup(""));
	else
		url = g_strdup_printf("%s/v2/%s/tags/list?n=100", request->base_url, request->repo);
	while (url != NULL)
	{
		g_autoptr(SoupMessage) message = NULL;
		g_autoptr(GBytes) body = NULL;
		g_autofree gchar *last_tag = NULL;
		const gchar *link;
		gchar *next;
		if (g_hash_table_contains(visited, url) || g_hash_table_size(visited) >= 1000)
		{
			g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Registry pagination repeats or exceeds 1000 pages");
			goto failed;
		}
		g_hash_table_add(visited, g_strdup(url));
		body = registry_fetch(request, "GET", url, cancellable, &message, &error);
		if (body == NULL || !registry_http_ok(message, &error) ||
			!registry_parse_tags(body, snapshot, request->tag_pattern, &last_tag, &error)) goto failed;
		link = soup_message_headers_get_one(soup_message_get_response_headers(message), "Link");
		next = registry_next_page(url, link, &error);
		if (link == NULL && last_tag != NULL)
			next = g_strdup_printf("%s/v2/%s/tags/list?n=100&last=%s", request->base_url, request->repo, last_tag);
		g_free(url);
		url = next;
		if (error != NULL) goto failed;
	}
	g_hash_table_iter_init(&iter, snapshot);
	while (g_hash_table_iter_next(&iter, &key, NULL))
	{
		gboolean missing = FALSE;
		gchar *digest = registry_manifest(request, (const gchar *)key, cancellable, &missing, &error);
		if (digest == NULL)
		{
			if (missing && exact)
			{
				g_hash_table_iter_remove(&iter);
				continue;
			}
			if (error == NULL) g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Listed tag disappeared during polling; retaining the previous snapshot");
			goto failed;
		}
		g_hash_table_iter_replace(&iter, digest);
	}
	g_task_return_pointer(task, g_steal_pointer(&snapshot), (GDestroyNotify)g_hash_table_unref);
	return;
failed:
	g_task_return_error(task, g_steal_pointer(&error));
}
