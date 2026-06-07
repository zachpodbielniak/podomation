/*
 * pod-registry-source.c - registry PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls a Docker Registry v2 tag list and emits on_new_tag for new tags.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-registry-private.h"

static const gchar *const supported_events[] = {
    "on_new_tag",
    NULL
};

void
pod_registry_apply_tags(PodRegistryModule *self, gchar **tags, gboolean emit)
{
    guint i;

    for (i = 0; tags != NULL && tags[i] != NULL; i++)
    {
        const gchar *tag = tags[i];
        if (g_hash_table_contains(self->tags, tag))
            continue;

        if (emit && self->have_state)
        {
            gchar    *pn = g_strdup_printf("on_new_tag(%s)", tag);
            GVariant *d = pod_registry_tag_data(self->repo, tag);
            g_signal_emit_by_name(self, "event-fired", "on_new_tag", d);
            g_signal_emit_by_name(self, "event-fired", pn, d);
            g_variant_unref(d);
            g_free(pn);
        }
        g_hash_table_add(self->tags, g_strdup(tag));
    }
    self->have_state = TRUE;
}

/* Parse a /v2/<repo>/tags/list response and apply the tag set. */
static void
registry_handle_json(PodRegistryModule *self, const gchar *json, gsize len,
                     gboolean emit)
{
    JsonParser *parser = json_parser_new();

    if (json_parser_load_from_data(parser, json, (gssize)len, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *o = json_node_get_object(root);
            if (json_object_has_member(o, "tags") &&
                JSON_NODE_HOLDS_ARRAY(json_object_get_member(o, "tags")))
            {
                JsonArray *arr = json_object_get_array_member(o, "tags");
                guint      n = json_array_get_length(arr);
                guint      i;
                gchar    **tags = g_new0(gchar *, n + 1);
                for (i = 0; i < n; i++)
                    tags[i] = g_strdup(
                        json_array_get_string_element(arr, i));
                pod_registry_apply_tags(self, tags, emit);
                g_strfreev(tags);
            }
        }
    }
    g_object_unref(parser);
}

static void
registry_cb(GObject *src, GAsyncResult *res, gpointer user_data)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(user_data);
    GBytes            *body;
    const gchar       *data;
    gsize              len;

    body = soup_session_send_and_read_finish(SOUP_SESSION(src), res, NULL);
    if (body == NULL)
        return;
    data = g_bytes_get_data(body, &len);
    registry_handle_json(self, data, len, TRUE);
    g_bytes_unref(body);
}

void
pod_registry_query(PodRegistryModule *self)
{
    SoupMessage *msg;
    gchar       *url;

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s/v2/%s/tags/list", self->base_url, self->repo);
    msg = soup_message_new("GET", url);
    g_free(url);
    if (msg == NULL)
        return;
    if (self->token != NULL && self->token[0] != '\0')
    {
        gchar *bearer = g_strdup_printf("Bearer %s", self->token);
        soup_message_headers_append(soup_message_get_request_headers(msg),
                                    "Authorization", bearer);
        g_free(bearer);
    }
    soup_session_send_and_read_async(self->session, msg, G_PRIORITY_DEFAULT,
                                     NULL, registry_cb, self);
    g_object_unref(msg);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
registry_poll_cb(gpointer user_data)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(user_data);
    if (!self->monitoring)
        return G_SOURCE_REMOVE;
    pod_registry_query(self);
    return G_SOURCE_CONTINUE;
}

static gboolean
pod_registry_module_start(PodEventSource  *source,
                          GMainContext    *context,
                          GError         **error)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(source);

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;
    pod_registry_query(self);   /* first poll seeds the set */

    self->poll_source = g_timeout_source_new_seconds(self->poll_min * 60);
    g_source_set_callback(self->poll_source, registry_poll_cb, self, NULL);
    g_source_attach(self->poll_source,
                    context != NULL ? context : g_main_context_default());

    self->monitoring = TRUE;
    g_message("Registry: monitoring %s/%s every %u min",
              self->base_url, self->repo, self->poll_min);
    return TRUE;
}

static void
pod_registry_module_stop(PodEventSource *source)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;
    if (self->poll_source != NULL)
    {
        g_source_destroy(self->poll_source);
        g_source_unref(self->poll_source);
        self->poll_source = NULL;
    }
    g_message("Registry: stopped monitoring");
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
pod_registry_module_get_event_data_fields(PodEventSource *source,
                                          const gchar    *event_name,
                                          guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "repo", "string", "Repository path" },
        { "tag",  "string", "Tag name" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_registry_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_registry_module_start;
    iface->stop                  = pod_registry_module_stop;
    iface->get_event_kind        = pod_registry_module_get_event_kind;
    iface->get_supported_events  = pod_registry_module_get_supported_events;
    iface->get_event_data_fields = pod_registry_module_get_event_data_fields;
}
