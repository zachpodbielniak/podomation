/*
 * pod-octoprint-handler.c - OctoPrint PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handlers: pause, resume, cancel, get_status, set_temp.
 *
 * pause/resume/cancel POST to /api/job.
 * set_temp POSTs to /api/printer/tool.
 * get_status returns the cached OctoStatus with no network call.
 *
 * WARNING: pause/resume/cancel/set_temp control a real printer.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-octoprint-private.h"

static const gchar *const supported_handlers[] = {
    "pause",
    "resume",
    "cancel",
    "get_status",
    "set_temp",
    NULL
};

/* ------------------------------------------------------------------ */
/* Synchronous POST helper                                            */
/* ------------------------------------------------------------------ */

static gboolean
octoprint_post_sync(PodOctoprintModule *self,
                    const gchar        *path,
                    const gchar        *json_body)
{
    SoupMessage *msg;
    GBytes      *body_bytes;
    GBytes      *response;
    gchar       *url;

    if (self->base_url == NULL || self->base_url[0] == '\0')
    {
        g_warning("OctoPrint: base_url is not set");
        return FALSE;
    }
    if (self->api_key == NULL || self->api_key[0] == '\0')
    {
        g_warning("OctoPrint: api_key is not set");
        return FALSE;
    }

    if (self->session == NULL)
        self->session = soup_session_new();

    url = g_strdup_printf("%s%s", self->base_url, path);
    msg = pod_http_message_new("POST", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free(url);
    if (msg == NULL)
        return FALSE;

    soup_message_headers_append(soup_message_get_request_headers(msg),
                                "X-Api-Key", self->api_key);

    body_bytes = g_bytes_new_static(json_body, strlen(json_body));
    soup_message_set_request_body_from_bytes(msg, "application/json",
                                             body_bytes);
    g_bytes_unref(body_bytes);

    response = pod_http_send_and_read(self->session, msg, NULL, NULL);
    g_object_unref(msg);

    if (response != NULL)
    {
        g_bytes_unref(response);
        return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Build ok result                                                    */
/* ------------------------------------------------------------------ */

static GVariant *
ok_variant(gboolean success)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok",
                          pod_variant_new_string_lossy(success ? "true" : "false"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

/* ------------------------------------------------------------------ */
/* handle_event                                                       */
/* ------------------------------------------------------------------ */

static gboolean
pod_octoprint_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(handler);
    gboolean ok;

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* ---- get_status: read-only, no network ---- */
    if (g_strcmp0(event_name, "get_status") == 0)
    {
        if (result != NULL)
            *result = pod_octoprint_status_variant(self);
        return TRUE;
    }

    /* ---- pause ---- */
    if (g_strcmp0(event_name, "pause") == 0)
    {
        ok = octoprint_post_sync(self, "/api/job",
                                 "{\"command\":\"pause\",\"action\":\"pause\"}");
        if (result != NULL)
            *result = ok_variant(ok);
        return ok;
    }

    /* ---- resume ---- */
    if (g_strcmp0(event_name, "resume") == 0)
    {
        ok = octoprint_post_sync(self, "/api/job",
                                 "{\"command\":\"pause\",\"action\":\"resume\"}");
        if (result != NULL)
            *result = ok_variant(ok);
        return ok;
    }

    /* ---- cancel ---- */
    if (g_strcmp0(event_name, "cancel") == 0)
    {
        ok = octoprint_post_sync(self, "/api/job", "{\"command\":\"cancel\"}");
        if (result != NULL)
            *result = ok_variant(ok);
        return ok;
    }

    /* ---- set_temp ---- */
    if (g_strcmp0(event_name, "set_temp") == 0)
    {
        const gchar *tool = NULL;
        const gchar *temp = NULL;
        gchar       *body;

        if (params != NULL)
        {
            tool = pod_params_get_string_or(params, "tool", 0, tool);
            temp = pod_params_get_string_or(params, "temp", 1, temp);
        }

        if (tool == NULL || temp == NULL)
        {
            g_warning("OctoPrint: set_temp requires 'tool' and 'temp' params");
            if (result != NULL)
                *result = ok_variant(FALSE);
            return FALSE;
        }

        body = g_strdup_printf(
            "{\"command\":\"target\",\"targets\":{\"%s\":%s}}",
            tool, temp);
        ok = octoprint_post_sync(self, "/api/printer/tool", body);
        g_free(body);
        if (result != NULL)
            *result = ok_variant(ok);
        return ok;
    }

    g_warning("OctoPrint: unsupported handler event '%s'", event_name);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static const gchar *const *
pod_octoprint_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_octoprint_module_get_handler_params(PodEventHandler *self,
                                        const gchar     *handler_name,
                                        guint           *n_params)
{
    static const PodHandlerParamInfo set_temp_params[] = {
        { "tool", "string", "Heater identifier (e.g. \"tool0\")", TRUE },
        { "temp", "string", "Target temperature in degrees C",     TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set_temp") == 0)
    {
        *n_params = G_N_ELEMENTS(set_temp_params);
        return set_temp_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_octoprint_module_get_handler_return_fields(PodEventHandler *self,
                                               const gchar     *handler_name,
                                               guint           *n_fields)
{
    static const PodHandlerReturnInfo status_fields[] = {
        { "state",      "string",  "Printer state string"                       },
        { "job",        "string",  "Current print file name"                    },
        { "completion", "number",  "Print completion percentage (0-100)"        },
        { "time_left",  "integer", "Estimated seconds remaining (-1 if unknown)" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_status") == 0)
    {
        *n_fields = G_N_ELEMENTS(status_fields);
        return status_fields;
    }

    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_octoprint_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_octoprint_module_handle_event;
    iface->get_supported_handlers    = pod_octoprint_module_get_supported_handlers;
    iface->get_handler_params        = pod_octoprint_module_get_handler_params;
    iface->get_handler_return_fields = pod_octoprint_module_get_handler_return_fields;
}
