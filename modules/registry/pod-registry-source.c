/*
 * pod-registry-source.c - atomic snapshots and cancellable polling
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "pod-registry-private.h"

static const gchar *const supported_events[] = {
	"on_new_tag", "on_tag_updated", "on_tag_removed", "on_poll_failed", "on_recovered", NULL
};

/* Signal data owns copies: handlers may stop or refresh the source reentrantly. */
static void
registry_emit_tag(PodRegistryModule *self, const gchar *event_name,
	const gchar *tag, const gchar *digest, const gchar *previous)
{
	GVariantBuilder builder;
	guint generation = self->generation;
	g_autoptr(GVariant) data = NULL;
	g_autofree gchar *parameterized = g_strdup_printf("%s(%s)", event_name, tag);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "registry", g_variant_new_string(self->base_url));
	g_variant_builder_add(&builder, "{sv}", "repo", g_variant_new_string(self->repo));
	g_variant_builder_add(&builder, "{sv}", "tag", g_variant_new_string(tag));
	g_variant_builder_add(&builder, "{sv}", "digest", g_variant_new_string(digest != NULL ? digest : ""));
	g_variant_builder_add(&builder, "{sv}", "previous_digest", g_variant_new_string(previous != NULL ? previous : ""));
	data = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_signal_emit_by_name(self, "event-fired", event_name, data);
	if (generation == self->generation)
		g_signal_emit_by_name(self, "event-fired", parameterized, data);
}

/* Replace the cache before emitting, so get_tags/get_digest from a binding see
 * the committed state. Keep both tables alive through reentrant handlers. */
void
pod_registry_apply_snapshot(PodRegistryModule *self, GHashTable *snapshot)
{
	g_autoptr(GHashTable) previous = self->tags;
	g_autoptr(GHashTable) current = g_hash_table_ref(snapshot);
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gboolean emit = self->have_state;
	guint generation = self->generation;
	self->tags = g_hash_table_ref(snapshot);
	self->have_state = TRUE;
	if (!emit) return;
	g_hash_table_iter_init(&iter, current);
	while (g_hash_table_iter_next(&iter, &key, &value))
	{
		const gchar *old = g_hash_table_lookup(previous, key);
		if (generation != self->generation) return;
		if (old == NULL)
			registry_emit_tag(self, "on_new_tag", key, value, NULL);
		else if (g_strcmp0(old, value) != 0)
			registry_emit_tag(self, "on_tag_updated", key, value, old);
	}
	g_hash_table_iter_init(&iter, previous);
	while (g_hash_table_iter_next(&iter, &key, &value))
	{
		if (generation != self->generation) return;
		if (!g_hash_table_contains(current, key))
			registry_emit_tag(self, "on_tag_removed", key, NULL, value);
	}
}

/* Failure is an edge, not a stream of repeated alerts. Cancellation is silent;
 * health events include only sanitized diagnostics, never response bodies. */
static void
registry_health(PodRegistryModule *self, gboolean failed, gint status,
	guint retry_after, const gchar *message)
{
	GVariantBuilder builder;
	g_autoptr(GVariant) data = NULL;
	if (self->failed == failed) return;
	self->failed = failed;
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "registry", g_variant_new_string(self->base_url));
	g_variant_builder_add(&builder, "{sv}", "repo", g_variant_new_string(self->repo));
	g_variant_builder_add(&builder, "{sv}", "status_code", g_variant_new_int32(status));
	g_variant_builder_add(&builder, "{sv}", "retry_after", g_variant_new_int32((gint)retry_after));
	g_variant_builder_add(&builder, "{sv}", "message", g_variant_new_string(message));
	data = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_signal_emit_by_name(self, "event-fired", failed ? "on_poll_failed" : "on_recovered", data);
}

static void
registry_query_done(GObject *object, GAsyncResult *result, gpointer user_data)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(object);
	GTask *task = G_TASK(result);
	PodRegistryRequest *request = g_task_get_task_data(task);
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) snapshot = g_task_propagate_pointer(task, &error);
	guint generation = self->generation;
	(void)user_data;
	if (self->pending != g_task_get_cancellable(task)) return;
	g_clear_object(&self->pending);
	if (g_cancellable_is_cancelled(g_task_get_cancellable(task))) return;
	if (error != NULL)
	{
		self->next_poll = g_get_monotonic_time() + (gint64)MAX(request->retry_after, self->poll_min * 60) * G_USEC_PER_SEC;
		/* Network errors may embed URLs. Protocol errors above are sanitized;
		 * transport diagnostics use a stable code instead of raw messages. */
		registry_health(self, TRUE, request->status_code, request->retry_after,
			request->status_code != 0 ? error->message : "Registry transport failed");
		g_message("Registry: poll failed for %s/%s (HTTP %d, error %d)", self->base_url, self->repo, request->status_code, error->code);
		return;
	}
	self->next_poll = 0;
	pod_registry_apply_snapshot(self, snapshot);
	if (generation == self->generation)
		registry_health(self, FALSE, request->status_code, 0, "Registry polling recovered");
}

/* Return whether the refresh was accepted/coalesced. GTask owns the source
 * object through completion. stop detaches its cancellable generation so late
 * completions cannot change state after a restart. */
gboolean
pod_registry_query(PodRegistryModule *self)
{
	PodRegistryRequest *request;
	g_autoptr(GTask) task = NULL;
	GMainContext *context;
	if (!pod_registry_validate(self, NULL)) return FALSE;
	if (self->pending != NULL) return TRUE;
	if (g_get_monotonic_time() < self->next_poll) return FALSE;
	context = self->context != NULL ? self->context : g_main_context_get_thread_default();
	if (context == NULL) context = g_main_context_default();
	request = g_new0(PodRegistryRequest, 1);
	request->base_url = g_strdup(self->base_url);
	while (g_str_has_suffix(request->base_url, "/")) request->base_url[strlen(request->base_url) - 1] = '\0';
	request->repo = g_strdup(self->repo);
	request->token = g_strdup(self->token != NULL ? self->token : "");
	request->username = g_strdup(self->username != NULL ? self->username : "");
	request->password = g_strdup(self->password != NULL ? self->password : "");
	request->tag_pattern = g_strdup(self->tag_pattern);
	self->pending = g_cancellable_new();
	g_main_context_push_thread_default(context);
	task = g_task_new(self, self->pending, registry_query_done, NULL);
	g_main_context_pop_thread_default(context);
	g_task_set_task_data(task, request, pod_registry_request_free);
	g_task_run_in_thread(task, pod_registry_worker);
	return TRUE;
}

static gboolean
registry_poll_cb(gpointer user_data)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(user_data);
	if (!self->monitoring) return G_SOURCE_REMOVE;
	pod_registry_query(self);
	return G_SOURCE_CONTINUE;
}

static gboolean
pod_registry_module_start(PodEventSource *source, GMainContext *context, GError **error)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(source);
	if (self->monitoring) return TRUE;
	if (!pod_registry_validate(self, error)) return FALSE;
	/* Discard an earlier standalone refresh before taking a fresh baseline. */
	if (self->pending != NULL) g_cancellable_cancel(self->pending);
	g_clear_object(&self->pending);
	g_clear_pointer(&self->context, g_main_context_unref);
	self->context = g_main_context_ref(context != NULL ? context : g_main_context_default());
	self->have_state = FALSE;
	self->failed = FALSE;
	self->next_poll = 0;
	g_hash_table_remove_all(self->tags);
	self->monitoring = TRUE;
	self->poll_source = g_timeout_source_new_seconds(self->poll_min * 60);
	g_source_set_callback(self->poll_source, registry_poll_cb, self, NULL);
	g_source_attach(self->poll_source, self->context);
	pod_registry_query(self);
	return TRUE;
}

static void
pod_registry_module_stop(PodEventSource *source)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(source);
	self->generation++;
	self->monitoring = FALSE;
	if (self->poll_source != NULL)
	{
		g_source_destroy(self->poll_source);
		g_clear_pointer(&self->poll_source, g_source_unref);
	}
	if (self->pending != NULL) g_cancellable_cancel(self->pending);
	g_clear_object(&self->pending);
	g_clear_pointer(&self->context, g_main_context_unref);
}

static PodEventKind
pod_registry_module_get_event_kind(PodEventSource *source)
{
	(void)source;
	return POD_EVENT_KIND_REGISTRY;
}

static const gchar *const *
pod_registry_module_get_supported_events(PodEventSource *source)
{
	(void)source;
	return supported_events;
}

static const PodEventDataFieldInfo *
pod_registry_module_get_event_data_fields(PodEventSource *source, const gchar *event_name, guint *n_fields)
{
	static const PodEventDataFieldInfo tags[] = {
		{ "registry", "string", "Registry base URL" },
		{ "repo", "string", "Repository path" },
		{ "tag", "string", "Tag name" },
		{ "digest", "string", "Current manifest digest; empty after removal" },
		{ "previous_digest", "string", "Previous manifest digest; empty for new tags" }
	};
	static const PodEventDataFieldInfo health[] = {
		{ "registry", "string", "Registry base URL" },
		{ "repo", "string", "Repository path" },
		{ "status_code", "integer", "HTTP status; zero for transport failures" },
		{ "retry_after", "integer", "Server retry delay in seconds (capped at one day)" },
		{ "message", "string", "Poll diagnostic" }
	};
	guint i;
	(void)source;
	*n_fields = 0;
	for (i = 0; supported_events[i] != NULL; i++)
		if (g_strcmp0(event_name, supported_events[i]) == 0 ||
			(i < 3 && event_name != NULL && g_str_has_prefix(event_name, supported_events[i]) && event_name[strlen(supported_events[i])] == '('))
		{
			*n_fields = 5;
			return i < 3 ? tags : health;
		}
	return NULL;
}

void
pod_registry_module_event_source_init(PodEventSourceInterface *iface)
{
	iface->start = pod_registry_module_start;
	iface->stop = pod_registry_module_stop;
	iface->get_event_kind = pod_registry_module_get_event_kind;
	iface->get_supported_events = pod_registry_module_get_supported_events;
	iface->get_event_data_fields = pod_registry_module_get_event_data_fields;
}
