/*
 * pod-socket-handler.c - Socket PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles "send" events by writing messages to all connected clients.
 */

#include <podomation.h>
#include <string.h>

#include "pod-socket-private.h"

static const gchar *handler_events[] = {
    "send",
    NULL
};

static gboolean
pod_socket_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodSocketModule *self = POD_SOCKET_MODULE(handler);

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    if (g_strcmp0(event_name, "send") == 0)
    {
        const gchar *message = NULL;
        guint32      sent_count = 0;
        gboolean     sent = FALSE;

        /* Extract message from params tuple: first element is the message */
        if (params != NULL)
        {
            GVariant *v;

            if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
                g_variant_n_children(params) > 0)
            {
                v = g_variant_get_child_value(params, 0);
                if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                    message = g_variant_get_string(v, NULL);
                g_variant_unref(v);
            }
            else if (g_variant_is_of_type(params, G_VARIANT_TYPE_VARDICT))
            {
                v = g_variant_lookup_value(params, "message",
                                           G_VARIANT_TYPE_STRING);
                if (v != NULL)
                {
                    message = g_variant_get_string(v, NULL);
                    g_variant_unref(v);
                }
            }
        }

        if (message == NULL)
            message = "";

        /* Send message to all connected clients */
        {
        GList *l;
        for (l = self->clients; l != NULL; l = l->next)
        {
            PodSocketClient *client = l->data;
            GError *error = NULL;
            gchar *line;
            gsize written;

            if (client->output == NULL)
                continue;

            line = g_strdup_printf("%s\n", message);
            if (g_output_stream_write_all(client->output,
                                           line, strlen(line),
                                           &written, NULL, &error))
            {
                sent_count++;
                sent = TRUE;
            }
            else
            {
                g_warning("SocketModule: send failed: %s",
                          error != NULL ? error->message : "unknown");
                g_clear_error(&error);
            }
            g_free(line);
        }
        }

        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "sent",
                g_variant_new_boolean(sent));
            g_variant_builder_add(&rb, "{sv}", "client_count",
                g_variant_new_uint32(sent_count));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    return FALSE;
}

static const gchar *const *
pod_socket_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_socket_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
	static const PodHandlerParamInfo send_params[] = {
		{ "message", "string", "Message to send to all connected clients", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "send") == 0)
	{
		*n_params = G_N_ELEMENTS(send_params);
		return send_params;
	}

	*n_params = 0;
	return NULL;
}

void
pod_socket_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_socket_module_handle_event;
    iface->get_supported_handlers = pod_socket_module_get_supported_handlers;
    iface->get_handler_params     = pod_socket_module_get_handler_params;
}
