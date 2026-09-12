/*
 * pod-registry-private.h - registry instance and worker ownership
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#pragma once
#include <gio/gio.h>
#include <libsoup/soup.h>
#include "pod-registry-module.h"

#define REGISTRY_DEFAULT_POLL_MIN (5)

struct _PodRegistryModule {
	PodModule parent_instance;
	gchar *base_url;
	gchar *repo;
	gchar *token;
	gchar *username;
	gchar *password;
	gchar *tag_pattern;
	guint poll_min;
	gboolean monitoring;
	GMainContext *context;       /* owned; task completion runs here */
	GSource *poll_source;
	GCancellable *pending;     /* identifies the current request generation */
	gboolean have_state;
	gboolean failed;
	guint generation;          /* invalidates reentrant and late emissions */
	gint64 next_poll;
	GHashTable *tags;           /* tag -> manifest digest, both owned */
};

typedef struct {
	gchar *base_url;
	gchar *repo;
	gchar *token;
	gchar *username;
	gchar *password;
	gchar *tag_pattern;
	gchar *authorization;
	SoupSession *session;      /* created and used only by the worker */
	gint status_code;
	guint retry_after;
} PodRegistryRequest;

/* Internal helpers; returned variants are owned, sunk a{sv} values. */
GVariant *pod_registry_tag_list(PodRegistryModule *self);
GVariant *pod_registry_digest_data(PodRegistryModule *self, const gchar *tag);
gboolean pod_registry_validate(PodRegistryModule *self, GError **error);
gboolean pod_registry_query(PodRegistryModule *self);
void pod_registry_apply_snapshot(PodRegistryModule *self, GHashTable *snapshot);
void pod_registry_request_free(gpointer data);
void pod_registry_worker(GTask *task, gpointer source_object, gpointer task_data, GCancellable *cancellable);
void pod_registry_module_event_source_init(PodEventSourceInterface *iface);
void pod_registry_module_event_handler_init(PodEventHandlerInterface *iface);
