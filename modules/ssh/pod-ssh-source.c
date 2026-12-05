/*
 * pod-ssh-source.c - SSH PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Runs a remote command over SSH in a background thread and emits events
 * for each line of output (line_mode) or each read chunk. Supports
 * auto-reconnect with configurable interval.
 */

#include <podomation.h>
#include <libssh2.h>
#include <sys/select.h>
#include <unistd.h>
#include <string.h>

#include "pod-ssh-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_line",
    "on_data",
    "on_command_exit",
    "on_connected",
    "on_disconnected",
    "on_error",
    NULL
};

/* --- Cross-thread emission --- */

typedef struct
{
    PodSshModule *module;
    gchar        *event_name;
    GVariant     *event_data;
} EmitData;

static gboolean
emit_in_main_context(gpointer user_data)
{
    EmitData *ed = (EmitData *)user_data;

    g_signal_emit_by_name(ed->module, "event-fired",
                          ed->event_name, ed->event_data);

    g_variant_unref(ed->event_data);
    g_object_unref(ed->module);
    g_free(ed->event_name);
    g_slice_free(EmitData, ed);

    return G_SOURCE_REMOVE;
}

static void
emit_event_from_thread(PodSshModule *self,
                       GMainContext *context,
                       const gchar  *event_name,
                       GVariant     *event_data)
{
    EmitData  *ed;
    GSource   *idle;

    ed             = g_slice_new(EmitData);
    ed->module     = g_object_ref(self);
    ed->event_name = g_strdup(event_name);
    ed->event_data = g_variant_ref(event_data);

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_in_main_context, ed, NULL);
    g_source_attach(idle, context);
    g_source_unref(idle);
}

/* --- Stdout chunk processing --- */

static void
process_stdout_chunk(PodSshModule *self,
                     GMainContext *context,
                     GString      *linebuf,
                     const gchar  *buf,
                     gssize        nread)
{
    GVariantBuilder builder;
    GVariant       *event_data;
    const gchar    *effective_host;

    effective_host = (self->host != NULL) ? self->host : "";

    if (self->line_mode)
    {
        /* Accumulate into line buffer and emit complete lines */
        gchar *newline;

        g_string_append_len(linebuf, buf, nread);

        while ((newline = strchr(linebuf->str, '\n')) != NULL)
        {
            gchar  *line;
            gsize   line_len;

            line_len = (gsize)(newline - linebuf->str);
            line     = g_strndup(linebuf->str, line_len);

            /* Strip trailing \r if present */
            if (line_len > 0 && line[line_len - 1] == '\r')
                line[line_len - 1] = '\0';

            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "line",
                                  pod_variant_new_string_lossy(line));
            g_variant_builder_add(&builder, "{sv}", "host",
                                  pod_variant_new_string_lossy(effective_host));
            event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

            emit_event_from_thread(self, context, "on_line", event_data);
            g_variant_unref(event_data);
            g_free(line);

            /* Remove the consumed line (including the '\n') */
            g_string_erase(linebuf, 0, (gssize)(line_len + 1));
        }
    }
    else
    {
        /* Emit the raw chunk as-is */
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "data",
                              pod_variant_new_string_lossy(buf));
        g_variant_builder_add(&builder, "{sv}", "size",
                              g_variant_new_int64((gint64)nread));
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(effective_host));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

        emit_event_from_thread(self, context, "on_data", event_data);
        g_variant_unref(event_data);
    }
}

/* --- Single connection attempt and read loop --- */

static gboolean
watch_thread_run_once(PodSshModule *self,
                      GMainContext *context)
{
    LIBSSH2_SESSION *session;
    LIBSSH2_CHANNEL *channel;
    GVariantBuilder  builder;
    GVariant        *event_data;
    GString         *linebuf;
    GError          *error;
    char             buf[4096];
    gssize           nread;
    int              sock;
    int              exit_code;
    int              directions;
    fd_set           fds;
    struct timeval   tv;
    const gchar     *effective_host;
    const gchar     *effective_user;

    effective_host = (self->host != NULL) ? self->host : "";
    effective_user = (self->user != NULL && self->user[0] != '\0')
                     ? self->user
                     : g_get_user_name();

    error = NULL;
    sock  = ssh_open_socket(effective_host, self->port, &error);
    if (sock < 0)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "message",
                              pod_variant_new_string_lossy(
                                  error ? error->message : "socket error"));
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(effective_host));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        emit_event_from_thread(self, context, "on_error", event_data);
        g_variant_unref(event_data);
        g_clear_error(&error);
        return self->auto_reconnect;
    }

    session = ssh_new_session(self, sock, &error);
    if (session == NULL)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "message",
                              pod_variant_new_string_lossy(
                                  error ? error->message : "session error"));
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(effective_host));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        emit_event_from_thread(self, context, "on_error", event_data);
        g_variant_unref(event_data);
        g_clear_error(&error);
        close(sock);
        return self->auto_reconnect;
    }

    /* Open an exec channel */
    channel = libssh2_channel_open_session(session);
    if (channel == NULL)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "message",
                              g_variant_new_string("failed to open channel"));
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(effective_host));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        emit_event_from_thread(self, context, "on_error", event_data);
        g_variant_unref(event_data);
        ssh_free_session(session, sock);
        return self->auto_reconnect;
    }

    if (libssh2_channel_exec(channel, self->watch_command) != 0)
    {
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "message",
                              g_variant_new_string("failed to exec command"));
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(effective_host));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        emit_event_from_thread(self, context, "on_error", event_data);
        g_variant_unref(event_data);
        libssh2_channel_free(channel);
        ssh_free_session(session, sock);
        return self->auto_reconnect;
    }

    /* Emit on_connected */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "host",
                          pod_variant_new_string_lossy(effective_host));
    g_variant_builder_add(&builder, "{sv}", "user",
                          pod_variant_new_string_lossy(effective_user));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    emit_event_from_thread(self, context, "on_connected", event_data);
    g_variant_unref(event_data);

    /* Switch to non-blocking for the read loop */
    libssh2_session_set_blocking(session, 0);

    linebuf = self->line_mode ? g_string_new(NULL) : NULL;

    /* --- Main read loop --- */
    for (;;)
    {
        /* Check if stop was requested */
        if (g_atomic_int_get(&self->running) == 0)
            break;

        nread = libssh2_channel_read(channel, buf, sizeof(buf) - 1);

        if (nread == LIBSSH2_ERROR_EAGAIN)
        {
            /* Wait for socket readability with a 200ms timeout */
            directions = libssh2_session_block_directions(session);

            FD_ZERO(&fds);
            FD_SET(sock, &fds);

            tv.tv_sec  = 0;
            tv.tv_usec = 200000;

            select(sock + 1,
                   (directions & LIBSSH2_SESSION_BLOCK_INBOUND)  ? &fds : NULL,
                   (directions & LIBSSH2_SESSION_BLOCK_OUTBOUND) ? &fds : NULL,
                   NULL,
                   &tv);
            continue;
        }

        if (nread > 0)
        {
            buf[nread] = '\0';
            process_stdout_chunk(self, context, linebuf, buf, nread);
            continue;
        }

        /* nread == 0 (EOF) or negative (error) */
        break;
    }

    /* Flush any remaining partial line */
    if (linebuf != NULL && linebuf->len > 0)
    {
        gchar *line;

        /* Strip trailing \r if present */
        if (linebuf->len > 0 && linebuf->str[linebuf->len - 1] == '\r')
            g_string_truncate(linebuf, linebuf->len - 1);

        line = g_strdup(linebuf->str);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "line",
                              pod_variant_new_string_lossy(line));
        g_variant_builder_add(&builder, "{sv}", "host",
                              pod_variant_new_string_lossy(effective_host));
        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        emit_event_from_thread(self, context, "on_line", event_data);
        g_variant_unref(event_data);
        g_free(line);
    }

    if (linebuf != NULL)
        g_string_free(linebuf, TRUE);

    /* Get exit code */
    libssh2_session_set_blocking(session, 1);
    libssh2_channel_send_eof(channel);
    libssh2_channel_wait_eof(channel);
    libssh2_channel_wait_closed(channel);
    exit_code = libssh2_channel_get_exit_status(channel);
    libssh2_channel_free(channel);

    /* Emit on_command_exit */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "exit_code",
                          g_variant_new_int64((gint64)exit_code));
    g_variant_builder_add(&builder, "{sv}", "host",
                          pod_variant_new_string_lossy(effective_host));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    emit_event_from_thread(self, context, "on_command_exit", event_data);
    g_variant_unref(event_data);

    /* Clean up session */
    ssh_free_session(session, sock);

    /* Emit on_disconnected */
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "host",
                          pod_variant_new_string_lossy(effective_host));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    emit_event_from_thread(self, context, "on_disconnected", event_data);
    g_variant_unref(event_data);

    return self->auto_reconnect && (g_atomic_int_get(&self->running) != 0);
}

/* --- Thread data --- */

typedef struct
{
    PodSshModule *module;
    GMainContext *context;
} WatchThreadData;

/* --- Watch thread function --- */

static gpointer
watch_thread_func(gpointer user_data)
{
    WatchThreadData *td = (WatchThreadData *)user_data;
    PodSshModule    *self = td->module;
    GMainContext    *context = td->context;
    gboolean         should_reconnect;
    guint            i;

    g_slice_free(WatchThreadData, td);

    while (g_atomic_int_get(&self->running))
    {
        if (self->watch_command == NULL || self->watch_command[0] == '\0')
        {
            g_usleep(500000);
            continue;
        }

        should_reconnect = watch_thread_run_once(self, context);

        if (!should_reconnect || !g_atomic_int_get(&self->running))
            break;

        /* Sleep reconnect_interval_s in 200ms chunks so stop() is responsive */
        for (i = 0;
             i < self->reconnect_interval_s * 5 && g_atomic_int_get(&self->running);
             i++)
        {
            g_usleep(200000);
        }
    }

    g_main_context_unref(context);
    g_object_unref(self);
    return NULL;
}

/* --- PodEventSource interface --- */

static gboolean
pod_ssh_module_start(PodEventSource  *source,
                     GMainContext    *context,
                     GError         **error)
{
    PodSshModule    *self = POD_SSH_MODULE(source);
    WatchThreadData *td;

    (void)error;

    if (g_atomic_int_get(&self->running) != 0)
        return TRUE;

    g_atomic_int_set(&self->running, 1);
    self->main_context = context;

    td          = g_slice_new(WatchThreadData);
    td->module  = g_object_ref(self);
    td->context = g_main_context_ref(context);

    self->watch_thread = g_thread_new("ssh-watch", watch_thread_func, td);

    return TRUE;
}

static void
pod_ssh_module_stop(PodEventSource *source)
{
    PodSshModule *self = POD_SSH_MODULE(source);

    g_atomic_int_set(&self->running, 0);

    if (self->watch_thread != NULL)
    {
        g_thread_join(self->watch_thread);
        self->watch_thread = NULL;
    }
}

static PodEventKind
pod_ssh_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_ssh_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_ssh_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_ssh_module_start;
    iface->stop                 = pod_ssh_module_stop;
    iface->get_event_kind       = pod_ssh_module_get_event_kind;
    iface->get_supported_events = pod_ssh_module_get_supported_events;
}
