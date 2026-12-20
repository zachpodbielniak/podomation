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

void
pod_socket_client_free(PodSocketClient *client)
{
    if (client == NULL)
        return;

    if (client->connection != NULL)
        g_io_stream_close(G_IO_STREAM(client->connection), NULL, NULL);
    g_clear_object(&client->connection);
    if (client->pending != NULL)
        g_byte_array_unref(client->pending);
    g_free(client->remote_address);
    g_free(client);
}

static void
pod_socket_module_read_cb(GObject      *source_object,
                          GAsyncResult *res,
                          gpointer      user_data);

/*
 * Reads are made with the module's context pushed: an async read
 * delivers to the thread-default context, and the engine names its
 * context without necessarily pushing it, so a read scheduled from the
 * accept callback went to a loop nobody ran (VENTURE #896).
 *
 * The read holds a reference to the module, and the client is found
 * again in the callback rather than carried, because stop() frees
 * clients while a read is still in flight.
 */
static void
schedule_read(PodSocketModule *self, PodSocketClient *client)
{
    if (self->context != NULL)
        g_main_context_push_thread_default(self->context);

    g_input_stream_read_async(client->input,
                              client->chunk, sizeof(client->chunk),
                              G_PRIORITY_DEFAULT,
                              self->cancellable,
                              pod_socket_module_read_cb,
                              g_object_ref(self));

    if (self->context != NULL)
        g_main_context_pop_thread_default(self->context);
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
    pod_socket_client_free(client);
}

static void
fire_message(PodSocketModule *self,
             PodSocketClient *client,
             const gchar     *line)
{
    GVariantBuilder builder;
    GVariant       *event_data;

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

/*
 * Splits what has arrived into lines (ended by "\n", with a "\r" before
 * it dropped) and fires one event per line. Returns FALSE when the
 * client must be dropped: a line longer than POD_SOCKET_MAX_LINE_BYTES.
 * The bound is on what is held, checked as it accumulates -- a cap
 * applied to a line already read would be a check on memory already
 * spent.
 */
static gboolean
drain_lines(PodSocketModule *self, PodSocketClient *client)
{
    for (;;)
    {
        guint8 *nl;
        gsize   line_len;
        gchar  *line;

        nl = memchr(client->pending->data, '\n', client->pending->len);
        if (nl == NULL)
            break;

        line_len = (gsize)(nl - client->pending->data);
        if (line_len > POD_SOCKET_MAX_LINE_BYTES)
            return FALSE;

        line = g_strndup((const gchar *)client->pending->data, line_len);
        if (line_len > 0 && line[line_len - 1] == '\r')
            line[line_len - 1] = '\0';
        g_byte_array_remove_range(client->pending, 0, (guint)line_len + 1);

        fire_message(self, client, line);
        g_free(line);

        /* A handler may have stopped the module and freed this client. */
        if (g_list_find(self->clients, client) == NULL)
            return TRUE;
    }

    return client->pending->len <= POD_SOCKET_MAX_LINE_BYTES;
}

static void
pod_socket_module_read_cb(GObject      *source_object,
                          GAsyncResult *res,
                          gpointer      user_data)
{
    PodSocketModule *self = POD_SOCKET_MODULE(user_data);
    GInputStream    *stream = G_INPUT_STREAM(source_object);
    PodSocketClient *client = NULL;
    GError          *error = NULL;
    gssize           n;
    GList           *l;

    n = g_input_stream_read_finish(stream, res, &error);

    /* Find the client that owns this stream; stop() may have freed it. */
    for (l = self->clients; l != NULL; l = l->next)
    {
        PodSocketClient *c = l->data;
        if (c->input == stream)
        {
            client = c;
            break;
        }
    }

    if (client == NULL)
    {
        g_clear_error(&error);
        g_object_unref(self);
        return;
    }

    if (n <= 0)
    {
        /* Client disconnected or error */
        g_clear_error(&error);
        remove_client(self, client);
        g_object_unref(self);
        return;
    }

    g_byte_array_append(client->pending, client->chunk, (guint)n);

    if (!drain_lines(self, client))
    {
        g_warning("socket: dropping %s:%u: a line longer than %u bytes",
                  client->remote_address != NULL
                      ? client->remote_address : "?",
                  client->remote_port, (guint)POD_SOCKET_MAX_LINE_BYTES);
        remove_client(self, client);
        g_object_unref(self);
        return;
    }

    if (g_list_find(self->clients, client) != NULL)
        schedule_read(self, client);

    g_object_unref(self);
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
    client->input = raw_input;
    client->pending = g_byte_array_new();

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

    if (self->listening)
        return TRUE;

    /*
     * An address that does not parse used to become a NULL GInetAddress
     * and a cascade of criticals, with start() reporting nothing useful.
     */
    if (self->address != NULL && *self->address != '\0')
    {
        inet_addr = g_inet_address_new_from_string(self->address);
        if (inet_addr == NULL)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "socket: address '%s' is not an IP address",
                        self->address);
            return FALSE;
        }
    }
    else
        inet_addr = g_inet_address_new_any(G_SOCKET_FAMILY_IPV4);

    /*
     * Everything the service and its reads attach goes to @context. A
     * GSocketService starts accepting on the thread-default context as
     * soon as it has an address, and the engine names its context
     * without necessarily pushing it, so the port was bound on a loop
     * nobody ran and connections were never accepted (VENTURE #896).
     */
    g_clear_pointer(&self->context, g_main_context_unref);
    self->context = context != NULL ? g_main_context_ref(context)
                                    : g_main_context_ref_thread_default();
    g_clear_object(&self->cancellable);
    self->cancellable = g_cancellable_new();

    g_main_context_push_thread_default(self->context);

    if (self->service == NULL)
    {
        self->service = g_socket_service_new();
        g_signal_connect(self->service, "incoming",
                         G_CALLBACK(pod_socket_module_incoming_cb), self);
    }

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

    if (ok)
        g_socket_service_start(self->service);

    g_main_context_pop_thread_default(self->context);

    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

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
        /*
         * Stopping does not unbind. Close the listening sockets too, or
         * a later start() adds the address a second time and fails
         * with "address in use" against itself.
         */
        g_socket_listener_close(G_SOCKET_LISTENER(self->service));
        self->listening = FALSE;
    }

    /* Reads in flight finish as cancelled and find no client. */
    if (self->cancellable != NULL)
        g_cancellable_cancel(self->cancellable);

    g_list_free_full(self->clients, (GDestroyNotify)pod_socket_client_free);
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
