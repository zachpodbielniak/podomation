/*
 * pod-http-handler.c - HTTP server PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles "serve_text", "serve_file", and "serve_directory" events,
 * returning response data as GVariant dicts for the engine to dispatch.
 */

#include <podomation.h>
#include <string.h>

#include "pod-http-private.h"

static const gchar *handler_events[] = {
    "serve_text", "serve_file", "serve_directory",
    NULL
};

static gboolean
pod_http_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    (void)handler;
    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "serve_text") == 0)
    {
        const gchar *text         = NULL;
        const gchar *content_type = "text/plain";

        if (params != NULL)
        {
            GVariant *v;

            v = g_variant_lookup_value(params, "text", G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                text = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }

            v = g_variant_lookup_value(params, "content-type",
                                       G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                content_type = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
        }

        if (text == NULL)
            text = "";

        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "body",
                g_variant_new_string(text));
            g_variant_builder_add(&rb, "{sv}", "content-type",
                g_variant_new_string(content_type));
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_uint32(200));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }
    else if (g_strcmp0(event_name, "serve_file") == 0)
    {
        const gchar *file_path = NULL;
        gchar       *contents  = NULL;
        gsize        length    = 0;
        GError      *err       = NULL;

        if (params != NULL)
        {
            GVariant *v = g_variant_lookup_value(params, "path",
                                                 G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                file_path = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
        }

        if (file_path == NULL)
            return FALSE;

        if (!g_file_get_contents(file_path, &contents, &length, &err))
        {
            g_warning("HttpModule: serve_file failed: %s", err->message);
            g_error_free(err);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;
            gchar          *ct;
            gboolean        ct_uncertain;

            ct = g_content_type_guess(file_path, (const guchar *)contents,
                                      length, &ct_uncertain);

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "body",
                g_variant_new_string(contents));
            g_variant_builder_add(&rb, "{sv}", "content-type",
                g_variant_new_string(
                    ct != NULL ? ct : "application/octet-stream"));
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_uint32(200));
            *result = g_variant_builder_end(&rb);

            g_free(ct);
        }

        g_free(contents);
        return TRUE;
    }
    else if (g_strcmp0(event_name, "serve_directory") == 0)
    {
        const gchar *dir_path = NULL;
        GDir        *dir;
        GError      *err      = NULL;
        GString     *listing;
        const gchar *entry;

        if (params != NULL)
        {
            GVariant *v = g_variant_lookup_value(params, "path",
                                                 G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                dir_path = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
        }

        if (dir_path == NULL)
            return FALSE;

        dir = g_dir_open(dir_path, 0, &err);
        if (dir == NULL)
        {
            g_warning("HttpModule: serve_directory failed: %s", err->message);
            g_error_free(err);
            return FALSE;
        }

        listing = g_string_new("<html><body><h1>Directory Listing</h1><ul>\n");
        while ((entry = g_dir_read_name(dir)) != NULL)
            g_string_append_printf(listing, "<li>%s</li>\n", entry);
        g_string_append(listing, "</ul></body></html>\n");
        g_dir_close(dir);

        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "body",
                g_variant_new_string(listing->str));
            g_variant_builder_add(&rb, "{sv}", "content-type",
                g_variant_new_string("text/html"));
            g_variant_builder_add(&rb, "{sv}", "status",
                g_variant_new_uint32(200));
            *result = g_variant_builder_end(&rb);
        }

        g_string_free(listing, TRUE);
        return TRUE;
    }

    return FALSE;
}

static const gchar *const *
pod_http_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_http_module_get_handler_params(PodEventHandler  *self,
                                   const gchar      *handler_name,
                                   guint            *n_params)
{
    static const PodHandlerParamInfo serve_text_params[] = {
        { "text", "string", "Text content to serve (default empty)", FALSE },
        { "content_type", "string", "MIME type (default text/plain)", FALSE }
    };
    static const PodHandlerParamInfo serve_file_params[] = {
        { "path", "string", "Absolute file path to serve", TRUE }
    };
    static const PodHandlerParamInfo serve_directory_params[] = {
        { "path", "string", "Absolute directory path to list", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "serve_text") == 0)
    {
        *n_params = G_N_ELEMENTS(serve_text_params);
        return serve_text_params;
    }
    else if (g_strcmp0(handler_name, "serve_file") == 0)
    {
        *n_params = G_N_ELEMENTS(serve_file_params);
        return serve_file_params;
    }
    else if (g_strcmp0(handler_name, "serve_directory") == 0)
    {
        *n_params = G_N_ELEMENTS(serve_directory_params);
        return serve_directory_params;
    }

    *n_params = 0;
    return NULL;
}

void
pod_http_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_http_module_handle_event;
    iface->get_supported_handlers = pod_http_module_get_supported_handlers;
    iface->get_handler_params     = pod_http_module_get_handler_params;
}
