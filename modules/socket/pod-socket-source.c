/*
 * pod-socket-source.c - Socket PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Listens for TCP connections using GSocketService and emits
 * "on_connect", "on_message", and "on_disconnect" events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-socket-private.h"

static const gchar *source_events[] = {
    "on_message", "on_connect", "on_disconnect",
    NULL
};

/* --- Build connection event data --- */

static GVariant *
build_connection_data(const gchar *remote_address, guint remote_port)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "remote_address",
        pod_variant_new_string_lossy(remote_address != NULL ? remote_address : ""));
    g_variant_builder_add(&builder, "{sv}", "remote_port",
        g_variant_new_uint32(remote_port));

    return g_variant_builder_end(&builder);
}

/* --- Read lines from connected client --- */

static void
pod_socket_module_read_line_cb(GObject      *source_object,
                                GAsyncResult *res,
                                gpointer      user_data);

static void
schedule_read(PodSocketModule *self, PodSocketClient *client)
{
    g_data_input_stream_read_line_async(client->input,
                                        G_PRIORITY_DEFAULT,
                                        NULL,
                                        pod_socket_module_read_line_cb,
                                        self);
}

static void
remove_client(PodSocketModule *self, PodSocketClient *client)
{
    GVariant *event_data;

    event_data = g_variant_ref_sink(
        build_connection_data(client->remote_address,
                              client->remote_port));
    g_signal_emit_by_name(self, "event-fired", "on_disconnect", event_data);
    g_variant_unref(event_data);

    self->clients = g_list_remove(self->clients, client);

    g_clear_object(&client->input);
    g_clear_object(&client->connection);
    g_free(client->remote_address);
    g_free(client);
}

static void
pod_socket_module_read_line_cb(GObject      *source_object,
                                GAsyncResult *res,
                                gpointer      user_data)
{
    PodSocketModule *self = POD_SOCKET_MODULE(user_data);
    GDataInputStream *stream = G_DATA_INPUT_STREAM(source_object);
    gchar *line;
    gsize length;
    GError *error = NULL;
    PodSocketClient *client = NULL;

    line = g_data_input_stream_read_line_finish(stream, res, &length, &error);

    /* Find the client that owns this stream */
    {
    GList *l;
    for (l = self->clients; l != NULL; l = l->next)
    {
        PodSocketClient *c = l->data;
        if (c->input == stream)
        {
            client = c;
            break;
        }
    }
    }

    if (client == NULL)
    {
        g_free(line);
        g_clear_error(&error);
        return;
    }

    if (line == NULL)
    {
        /* Client disconnected or error */
        g_clear_error(&error);
        remove_client(self, client);
        return;
    }

    /* Fire on_message event */
    {
        GVariantBuilder builder;
        GVariant *event_data;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "message",
            pod_variant_new_string_lossy(line));
        g_variant_builder_add(&builder, "{sv}", "remote_address",
            pod_variant_new_string_lossy(client->remote_address != NULL
                                 ? client->remote_address : ""));
        g_variant_builder_add(&builder, "{sv}", "remote_port",
            g_variant_new_uint32(client->remote_port));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        g_signal_emit_by_name(self, "event-fired", "on_message", event_data);
        g_variant_unref(event_data);
    }

    g_free(line);

    /* Schedule next read */
    schedule_read(self, client);
}

/* --- Incoming connection handler --- */

static gboolean
pod_socket_module_incoming_cb(GSocketService    *service,
                               GSocketConnection *connection,
                               GObject           *source_object,
                               gpointer           user_data)
{
    PodSocketModule *self = POD_SOCKET_MODULE(user_data);
    PodSocketClient *client;
    GSocketAddress  *remote_addr;
    GInetAddress    *inet_addr;
    GInputStream    *raw_input;
    GVariant        *event_data;

    (void)service;
    (void)source_object;

    client = g_new0(PodSocketClient, 1);
    client->connection = g_object_ref(connection);

    raw_input = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    client->input = g_data_input_stream_new(raw_input);
    g_data_input_stream_set_newline_type(client->input,
                                         G_DATA_STREAM_NEWLINE_TYPE_ANY);

    client->output = g_io_stream_get_output_stream(G_IO_STREAM(connection));

    remote_addr = g_socket_connection_get_remote_address(connection, NULL);
    if (remote_addr != NULL && G_IS_INET_SOCKET_ADDRESS(remote_addr))
    {
        GInetSocketAddress *inet_sock = G_INET_SOCKET_ADDRESS(remote_addr);
        inet_addr = g_inet_socket_address_get_address(inet_sock);
        client->remote_address = g_inet_address_to_string(inet_addr);
        client->remote_port = g_inet_socket_address_get_port(inet_sock);
    }
    else
    {
        client->remote_address = g_strdup("unknown");
        client->remote_port = 0;
    }
    g_clear_object(&remote_addr);

    self->clients = g_list_prepend(self->clients, client);

    /* Fire on_connect event */
    event_data = g_variant_ref_sink(
        build_connection_data(client->remote_address,
                              client->remote_port));
    g_signal_emit_by_name(self, "event-fired", "on_connect", event_data);
    g_variant_unref(event_data);

    /* Start reading lines */
    schedule_read(self, client);

    return TRUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_socket_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodSocketModule *self = POD_SOCKET_MODULE(source);
    GSocketAddress  *addr;
    GInetAddress    *inet_addr;
    GError          *local_error = NULL;
    gboolean         ok;

    (void)context;

    if (self->listening)
        return TRUE;

    if (self->service == NULL)
        self->service = g_socket_service_new();

    if (self->address != NULL && *self->address != '\0')
        inet_addr = g_inet_address_new_from_string(self->address);
    else
        inet_addr = g_inet_address_new_any(G_SOCKET_FAMILY_IPV4);

    addr = g_inet_socket_address_new(inet_addr, (guint16)self->port);

    ok = g_socket_listener_add_address(G_SOCKET_LISTENER(self->service),
                                        addr,
                                        G_SOCKET_TYPE_STREAM,
                                        G_SOCKET_PROTOCOL_TCP,
                                        NULL,
                                        NULL,
                                        &local_error);
    g_object_unref(addr);
    g_object_unref(inet_addr);

    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    g_signal_connect(self->service, "incoming",
                     G_CALLBACK(pod_socket_module_incoming_cb), self);

    g_socket_service_start(self->service);
    self->listening = TRUE;

    return TRUE;
}

static void
pod_socket_module_stop(PodEventSource *source)
{
    PodSocketModule *self = POD_SOCKET_MODULE(source);

    if (self->service != NULL && self->listening)
    {
        g_socket_service_stop(self->service);
        self->listening = FALSE;
    }

    /* Close all client connections */
    {
    GList *l;
    for (l = self->clients; l != NULL; l = l->next)
    {
        PodSocketClient *client = l->data;
        g_clear_object(&client->input);
        g_clear_object(&client->connection);
        g_free(client->remote_address);
        g_free(client);
    }
    }
    g_list_free(self->clients);
    self->clients = NULL;
}

static PodEventKind
pod_socket_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_SOCKET;
}

static const gchar *const *
pod_socket_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

void
pod_socket_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_socket_module_start;
    iface->stop                 = pod_socket_module_stop;
    iface->get_event_kind       = pod_socket_module_get_event_kind;
    iface->get_supported_events = pod_socket_module_get_supported_events;
}
