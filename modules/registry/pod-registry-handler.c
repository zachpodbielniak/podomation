/*
 * pod-registry-handler.c - cached state and asynchronous refresh handlers
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "pod-registry-private.h"

static const gchar *const supported_handlers[] = { "get_tags", "refresh", "get_digest", NULL };

static gboolean
pod_registry_module_handle_event(PodEventHandler *handler, const gchar *event_name,
	GVariant *event_data, GVariant *params, GVariant **result)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(handler);
	(void)event_data;
	if (result != NULL) *result = NULL;
	/* All methods reject surplus/mistyped arguments without GLib assertions. */
	if (g_strcmp0(event_name, "get_digest") == 0)
	{
		const gchar *tag;
		if (params == NULL ||
			(!g_variant_is_of_type(params, G_VARIANT_TYPE_STRING) &&
			 (!g_variant_is_container(params) || g_variant_n_children(params) != 1))) return FALSE;
		tag = pod_params_lookup_string(handler, event_name, params, "tag");
		if (tag == NULL || !g_regex_match_simple("^[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}$", tag, 0, 0)) return FALSE;
		if (result != NULL) *result = pod_registry_digest_data(self, tag);
		return TRUE;
	}
	if (params != NULL && !g_variant_is_of_type(params, G_VARIANT_TYPE_UNIT) &&
		!(g_variant_is_of_type(params, G_VARIANT_TYPE_VARDICT) && g_variant_n_children(params) == 0)) return FALSE;
	if (g_strcmp0(event_name, "get_tags") == 0)
	{
		if (result != NULL) *result = pod_registry_tag_list(self);
		return TRUE;
	}
	if (g_strcmp0(event_name, "refresh") == 0)
	{
		gboolean accepted = pod_registry_query(self);
		if (result != NULL)
		{
			GVariantBuilder builder;
			g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
			g_variant_builder_add(&builder, "{sv}", "ok", pod_variant_new_string_lossy(accepted ? "true" : "false"));
			*result = g_variant_ref_sink(g_variant_builder_end(&builder));
		}
		return accepted;
	}
	g_warning("Registry: unsupported handler event '%s'", event_name != NULL ? event_name : "(null)");
	return FALSE;
}

static const gchar *const *
pod_registry_module_get_supported_handlers(PodEventHandler *handler)
{
	(void)handler;
	return supported_handlers;
}

static const PodHandlerParamInfo *
pod_registry_module_get_handler_params(PodEventHandler *handler, const gchar *name, guint *n_params)
{
	static const PodHandlerParamInfo params[] = { { "tag", "string", "Exact cached tag name", TRUE } };
	(void)handler;
	*n_params = g_strcmp0(name, "get_digest") == 0 ? 1 : 0;
	return *n_params != 0 ? params : NULL;
}

static const PodHandlerReturnInfo *
pod_registry_module_get_handler_return_fields(PodEventHandler *handler, const gchar *name, guint *n_fields)
{
	static const PodHandlerReturnInfo tags[] = {
		{ "repo", "string", "Repository path" },
		{ "count", "integer", "Number of selected cached tags" },
		{ "tags", "string", "Sorted newline-separated tag names" },
		{ "initialized", "string", "true after a successful baseline poll" }
	};
	static const PodHandlerReturnInfo digest[] = {
		{ "repo", "string", "Repository path" }, { "tag", "string", "Tag name" },
		{ "digest", "string", "Cached manifest digest or empty" },
		{ "found", "string", "true if tag is in the cache" },
		{ "initialized", "string", "true after a successful baseline poll" }
	};
	static const PodHandlerReturnInfo refresh[] = { { "ok", "string", "true when poll was accepted/coalesced, not completed" } };
	(void)handler;
	*n_fields = 0;
	if (g_strcmp0(name, "get_tags") == 0) { *n_fields = G_N_ELEMENTS(tags); return tags; }
	if (g_strcmp0(name, "get_digest") == 0) { *n_fields = G_N_ELEMENTS(digest); return digest; }
	if (g_strcmp0(name, "refresh") == 0) { *n_fields = G_N_ELEMENTS(refresh); return refresh; }
	return NULL;
}

void
pod_registry_module_event_handler_init(PodEventHandlerInterface *iface)
{
	iface->handle_event = pod_registry_module_handle_event;
	iface->get_supported_handlers = pod_registry_module_get_supported_handlers;
	iface->get_handler_params = pod_registry_module_get_handler_params;
	iface->get_handler_return_fields = pod_registry_module_get_handler_return_fields;
}
