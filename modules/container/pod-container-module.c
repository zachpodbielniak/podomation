/*
 * pod-container-module.c - Container lifecycle event source and management handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Watches container runtime events via the Podman/Docker REST API and
 * emits source events. Handles container lifecycle management commands.
 *
 * Connection types (per-pod override via constructor arg):
 *   NULL / ""        -> use module default (socket_path)
 *   "/path"          -> Unix socket
 *   "ssh://..."      -> SSH tunnel (spawns ssh -N -L ...)
 *   "tcp://host:port"-> TCP direct
 *   other            -> Podman named connection name
 */

#include <podomation.h>

#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>

#include "pod-container-module.h"

/* ------------------------------------------------------------------ */
/* Connection type enum                                               */
/* ------------------------------------------------------------------ */

typedef enum {
    CONTAINER_CONN_UNIX = 0,
    CONTAINER_CONN_TCP,
    CONTAINER_CONN_SSH,
    CONTAINER_CONN_NAMED
} ContainerConnType;

/*
 * Sixty seconds with nothing arriving on the API socket.
 *
 * Long enough that no working podman trips it: the clock restarts on
 * every byte, so an image pull streams progress and stays alive however
 * long it takes.  Short enough that a socket which accepted the
 * connection and then went silent is an error somebody can act on rather
 * than a process that has to be killed.
 *
 * The value is a bound on *silence*, not on work, which is why one
 * number can serve a create and a pull alike.
 */
#define CONTAINER_DEFAULT_REQUEST_TIMEOUT (60)

/*
 * How long an SSH tunnel has to start accepting connections: ssh's own
 * ConnectTimeout of ten seconds, and the handshake after it.
 */
#define CONTAINER_TUNNEL_READY_TIMEOUT_MS (15000)

/* ------------------------------------------------------------------ */
/* PodContainerModule instance                                        */
/* ------------------------------------------------------------------ */

struct _PodContainerModule
{
    PodModule       parent_instance;

    /*
     * Where requests go.  Everything from here to ssh_tunnel_socket is
     * guarded by endpoint_lock (VENTURE #820): the event-stream thread
     * and every handler call read it, the first request on a named
     * connection rewrites it, and that rewrite used to g_free() a
     * socket_path another thread was in the middle of connecting to.
     * Readers take a copy under the lock (container_endpoint_snapshot())
     * and connect to the copy.
     */
    GMutex          endpoint_lock;

    /* Connection config */
    gchar          *connection_uri;      /* resolved/effective URI */
    gchar          *socket_path;         /* unix socket path (default or resolved) */
    gchar          *named_connection;    /* podman connection name, until resolved */
    gchar          *tcp_host;            /* TCP host */
    guint16         tcp_port;            /* TCP port */
    ContainerConnType conn_type;

    /* SSH tunnel state */
    GSubprocess    *ssh_proc;            /* ssh -N -L process */
    gchar          *ssh_tunnel_socket;   /* <private 0700 dir>/podman.sock */
    gchar          *ssh_uri;             /* what ssh_proc is a tunnel to */
    guint           tunnel_ready_timeout_ms;
    gint64          endpoint_failed_at;  /* monotonic, 0 for never */
    GError         *endpoint_error;      /* what it failed with then */

    /* Reconnect config */
    guint           reconnect_delay_ms;
    guint           max_reconnects;

    /*
     * How long a single read from the API socket may take before it is
     * an error rather than a wait.
     *
     * Per read, not per request: GSocket restarts the clock every time
     * bytes arrive, so a pull that streams progress for ten minutes is
     * never cut off while a socket that has gone quiet is.  Which is the
     * distinction that matters -- the timeout exists for a peer that
     * accepted the connection and then said nothing, and that peer is
     * indistinguishable from a slow one until you stop waiting.
     */
    guint           request_timeout;

    /* Event stream state */
    GThread        *stream_thread;
    GMainContext   *stream_context;
    GMainLoop      *stream_loop;
    gboolean        streaming;

    /*
     * What wakes the streaming thread.
     *
     * `streaming` alone cannot: the thread spends almost all of its life
     * parked inside g_data_input_stream_read_line() on the podman event
     * socket, and the flag is only looked at between reads. On an idle
     * host no event ever arrives to return that read, so clearing the
     * flag and joining waited on a thread nothing could wake.
     */
    GCancellable   *stream_cancel;
    guint           reconnect_count;

    /* State */
    gboolean        connected;
};

/* ------------------------------------------------------------------ */
/* Forward declarations                                               */
/* ------------------------------------------------------------------ */

static void pod_container_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_container_module_event_handler_init(PodEventHandlerInterface *iface);
static gpointer container_stream_thread_func(gpointer user_data);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodContainerModule, pod_container_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_container_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_container_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* GObject properties                                                 */
/* ------------------------------------------------------------------ */

enum
{
    PROP_0,
    PROP_CONNECTION_URI,
    PROP_RECONNECT_DELAY_MS,
    PROP_MAX_RECONNECTS,
    N_PROPERTIES
};

static GParamSpec *container_properties[N_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* Supported events and handlers                                      */
/* ------------------------------------------------------------------ */

static const gchar *source_events[] = {
    "on_start",
    "on_stop",
    "on_die",
    "on_health",
    "on_create",
    "on_destroy",
    "on_health_healthy",
    "on_health_unhealthy",
    "on_oom",
    "on_image_pull",
    "on_image_delete",
    "on_network_connect",
    "on_network_disconnect",
    NULL
};

static const gchar *handler_events[] = {
    "start",
    "stop",
    "restart",
    "list",
    "inspect",
    "logs",
    "stats",
    "exec",
    "create",
    "kill",
    "pause",
    "unpause",
    "pull",
    "remove",
    NULL
};

/* ------------------------------------------------------------------ */
/* HTTP over Unix socket / TCP helpers                                */
/* ------------------------------------------------------------------ */

/*
 * Build raw HTTP/1.1 request string.
 * Returns newly-allocated string; caller must g_free().
 */
static gchar *
container_build_request(const gchar *method,
                         const gchar *path,
                         const gchar *host,
                         const gchar *body)
{
    GString *req;
    gsize    body_len = (body != NULL) ? strlen(body) : 0;

    /*
     * The backstop under container_encode_part(): anything reaching here
     * with a CR or LF -- a TCP host from the config, a path some future
     * handler forgot to encode -- is refused rather than written to the
     * socket as a split line (VENTURE #819).
     */
    if (strpbrk(method, "\r\n") != NULL || strpbrk(path, "\r\n") != NULL ||
        strpbrk(host, "\r\n") != NULL)
        return NULL;

    req = g_string_new(NULL);

    g_string_append_printf(req, "%s %s HTTP/1.1\r\n", method, path);
    g_string_append_printf(req, "Host: %s\r\n", host);
    g_string_append(req, "Accept: application/json\r\n");
    g_string_append(req, "Connection: close\r\n");

    if (body != NULL && body_len > 0)
    {
        g_string_append(req, "Content-Type: application/json\r\n");
        g_string_append_printf(req, "Content-Length: %" G_GSIZE_FORMAT "\r\n",
                               body_len);
    }

    g_string_append(req, "\r\n");

    if (body != NULL && body_len > 0)
        g_string_append(req, body);

    return g_string_free(req, FALSE);
}

/*
 * One value a caller supplied, made safe to put in a request line.
 *
 * Targets, signals, image references and exec ids were printed into the
 * path as they came (VENTURE #819).  A CR/LF in a container name ended
 * the request line and let the rest of the string write headers -- or a
 * second request -- onto podman's socket; an '&' or '?' added query
 * parameters the caller never chose; a '/' or "../" walked to a
 * different endpoint; and the fixed 512-byte buffer they were printed
 * into silently dropped whatever came after a long name, "?force=true"
 * included.
 *
 * A control character is refused rather than escaped: no container,
 * image or signal is named with one, so it can only be a mistake or an
 * attack, and either deserves to be heard about.  Everything else is
 * percent-encoded, '/' and ':' too -- podman decodes a path segment and
 * a query value before it looks either up.
 *
 * Returns: (transfer full) (nullable): the encoded value, or NULL with
 * @error set.
 */
static gchar *
container_encode_part(const gchar  *what,
                      const gchar  *value,
                      GError      **error)
{
    const gchar *p;

    if (value == NULL || value[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "container: the %s is empty", what);
        return NULL;
    }

    for (p = value; *p != '\0'; p++)
    {
        guchar c = (guchar)*p;

        if (c < 0x20 || c == 0x7f)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "container: the %s holds a control character "
                        "(0x%02x); no container, image or signal is named "
                        "with one", what, (guint)c);
            return NULL;
        }
    }

    return g_uri_escape_string(value, NULL, FALSE);
}

static gboolean container_resolve_named_connection(PodContainerModule *self,
                                                   const gchar        *name,
                                                   GCancellable       *cancel,
                                                   GError            **error);
static gboolean container_start_ssh_tunnel(PodContainerModule *self,
                                           const gchar        *ssh_uri,
                                           GCancellable       *cancel,
                                           GError            **error);

/*
 * Where one request goes, copied out from under endpoint_lock.
 */
typedef struct
{
    ContainerConnType  conn_type;
    gchar             *tcp_host;
    guint16            tcp_port;
    gchar             *sock_path;
} ContainerEndpoint;

static void
container_endpoint_clear(ContainerEndpoint *ep)
{
    g_clear_pointer(&ep->tcp_host, g_free);
    g_clear_pointer(&ep->sock_path, g_free);
}

/*
 * Resolves a named connection if that is still outstanding, then copies
 * the endpoint out.
 *
 * Both under endpoint_lock.  The name used to be stored in socket_path
 * and resolved only by the event-stream thread, so a handler called
 * before -- or without -- a running stream connected to the connection
 * *name* as if it were a relative socket path, and the stream thread's
 * resolve freed socket_path while handlers on other threads were reading
 * it (VENTURE #820).  Now the first request of any kind resolves it,
 * once, and a failed resolve fails the request instead of falling back
 * to the name.
 *
 * The same goes for the SSH tunnel: its ssh exits when the network drops
 * or the machine sleeps, and the socket left behind refused every request
 * from then on. A request that finds no ssh running starts another.
 *
 * Either can take many seconds to fail, with the lock held. A request that
 * was waiting for it meanwhile has its answer from that attempt; each used
 * to make an attempt of its own, one after the other.
 */
static gboolean
container_endpoint_snapshot(PodContainerModule  *self,
                            GCancellable        *cancel,
                            ContainerEndpoint   *ep,
                            GError             **error)
{
    gint64   asked_at = g_get_monotonic_time();
    GError  *failure = NULL;
    gboolean ok = TRUE;

    memset(ep, 0, sizeof(*ep));

    g_mutex_lock(&self->endpoint_lock);

    if (self->endpoint_error != NULL && self->endpoint_failed_at >= asked_at)
    {
        g_propagate_error(error, g_error_copy(self->endpoint_error));
        g_mutex_unlock(&self->endpoint_lock);
        return FALSE;
    }

    if (self->conn_type == CONTAINER_CONN_NAMED)
    {
        g_autofree gchar *name = g_strdup(self->named_connection);

        ok = container_resolve_named_connection(self, name, cancel, &failure);
    }

    /* The identifier is NULL once the child has exited and been reaped. */
    if (ok && self->ssh_uri != NULL &&
        (self->ssh_proc == NULL ||
         g_subprocess_get_identifier(self->ssh_proc) == NULL))
    {
        g_autofree gchar *uri = g_strdup(self->ssh_uri);

        ok = container_start_ssh_tunnel(self, uri, cancel, &failure);
        if (!ok)
            g_prefix_error(&failure, "container: the SSH tunnel is not "
                           "running: ");
    }

    /* A cancelled attempt says nothing about the far end. */
    g_clear_error(&self->endpoint_error);
    if (failure != NULL &&
        !g_error_matches(failure, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    {
        self->endpoint_error     = g_error_copy(failure);
        self->endpoint_failed_at = g_get_monotonic_time();
    }
    if (failure != NULL)
        g_propagate_error(error, failure);

    if (ok)
    {
        ep->conn_type = self->conn_type;
        ep->tcp_host  = g_strdup(self->tcp_host);
        ep->tcp_port  = self->tcp_port;
        ep->sock_path = g_strdup(self->ssh_tunnel_socket != NULL
                                 ? self->ssh_tunnel_socket
                                 : self->socket_path);
    }

    g_mutex_unlock(&self->endpoint_lock);

    return ok;
}

/*
 * Open a GIOStream to the container API endpoint.
 * For unix sockets uses GUnixSocketAddress; for TCP uses GSocketClient.
 * @host_out receives the Host header the request should carry.
 * Returns (transfer full) IOStream on success, NULL on error.
 */
static GIOStream *
container_open_stream(PodContainerModule *self,
                      GCancellable       *cancellable,
                      guint               io_timeout,
                      gchar             **host_out,
                      GError            **error)
{
    GSocketClient *client;
    GSocketConnection *conn = NULL;
    ContainerEndpoint  ep;

    if (!container_endpoint_snapshot(self, cancellable, &ep, error))
        return NULL;

    client = g_socket_client_new();

    /*
     * The connect is bounded for every caller, the event stream
     * included: a socket nobody is accepting on must not park a thread
     * for the life of the process.
     */
    if (self->request_timeout > 0)
    {
        g_socket_client_set_timeout(client, self->request_timeout);
    }

    if (ep.conn_type == CONTAINER_CONN_TCP)
    {
        conn = g_socket_client_connect_to_host(client,
                                               ep.tcp_host,
                                               ep.tcp_port,
                                               cancellable, error);
    }
    else
    {
        /* Unix socket — ssh_tunnel_socket or socket_path */
        GSocketAddress *addr;

        if (ep.sock_path == NULL || ep.sock_path[0] == '\0')
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "container: no socket path configured");
            g_object_unref(client);
            container_endpoint_clear(&ep);
            return NULL;
        }

        addr = g_unix_socket_address_new(ep.sock_path);
        conn = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(addr),
                                       cancellable, error);
        g_object_unref(addr);
    }

    g_object_unref(client);

    if (conn == NULL)
    {
        container_endpoint_clear(&ep);
        return NULL;
    }

    *host_out = g_strdup((ep.conn_type == CONTAINER_CONN_TCP &&
                          ep.tcp_host != NULL)
                         ? ep.tcp_host : "localhost");
    container_endpoint_clear(&ep);

    /*
     * Said again on the socket itself, because the two kinds of caller
     * want opposite things and GSocketClient has one knob for both.  A
     * request/response wants reads bounded; the event stream is idle by
     * design between events and would be torn down every @io_timeout
     * seconds on a quiet host, so it asks for 0 and stops instead on its
     * GCancellable.
     */
    g_socket_set_timeout(g_socket_connection_get_socket(conn), io_timeout);

    return G_IO_STREAM(conn);
}

/*
 * The most a single answer from the API socket may hold.
 *
 * The reader used to believe the peer: a Content-Length or a chunk size
 * went straight into g_new0(), so a header of 99999999999999999999 (atol
 * clamps it) asked for an allocation GLib aborts the process over, and a
 * chunk size of ffffffffffffffff wrapped "size + 1" to zero and read into
 * NULL (VENTURE #832).  Bodies are now read in pieces into a buffer that
 * grows with what actually arrives, and the total is capped here.  An
 * exec's whole output or a log of this size is already far past anything
 * a caller can use as a string.
 */
#define CONTAINER_MAX_RESPONSE_BYTES ((gsize)256 * 1024 * 1024)

/* Hex digits a chunk size may have: enough for the cap, and no more. */
#define CONTAINER_MAX_CHUNK_DIGITS (8)

/*
 * Reads exactly @count bytes onto @body, in pieces.
 *
 * Nothing is allocated up front for @count: the peer's number decides how
 * long we read, never how much memory we ask for.  Fewer bytes than
 * promised is an error -- read_all() reports end-of-stream as success
 * with a short count (VENTURE #764).
 */
static gboolean
container_read_exact(GInputStream  *in,
                     GString       *body,
                     gsize          count,
                     GError       **error)
{
    gchar tmp[16384];

    if (count > CONTAINER_MAX_RESPONSE_BYTES - body->len)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                    "container: the API answer is larger than %"
                    G_GSIZE_FORMAT " bytes", CONTAINER_MAX_RESPONSE_BYTES);
        return FALSE;
    }

    while (count > 0)
    {
        gsize want = MIN(count, sizeof(tmp));
        gsize got  = 0;

        if (!g_input_stream_read_all(in, tmp, want, &got, NULL, error))
            return FALSE;

        g_string_append_len(body, tmp, (gssize)got);
        count -= got;

        if (got < want)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT,
                        "container: the API socket closed %" G_GSIZE_FORMAT
                        " bytes short of the length it promised", count);
            return FALSE;
        }
    }

    return TRUE;
}

/*
 * A Content-Length value: decimal digits only, within the cap.
 *
 * atol() took "-1" as a huge gsize and "12abc" as 12; either way the
 * peer, not the response, decided how much we read.
 */
static gboolean
container_parse_content_length(const gchar  *value,
                               gsize        *length_out,
                               GError      **error)
{
    g_autofree gchar *trimmed = g_strstrip(g_strdup(value));
    guint64           parsed = 0;
    const gchar      *p;

    for (p = trimmed; *p != '\0'; p++)
    {
        if (!g_ascii_isdigit(*p))
            break;
    }

    if (trimmed[0] == '\0' || *p != '\0' ||
        !g_ascii_string_to_unsigned(trimmed, 10, 0,
                                    CONTAINER_MAX_RESPONSE_BYTES,
                                    &parsed, NULL))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "container: the API sent an unusable Content-Length "
                    "\"%s\" (at most %" G_GSIZE_FORMAT " bytes)",
                    trimmed, CONTAINER_MAX_RESPONSE_BYTES);
        return FALSE;
    }

    *length_out = (gsize)parsed;
    return TRUE;
}

/*
 * A chunk-size line: hex digits, optionally followed by ";extension".
 *
 * strtoul() accepted anything, including a size whose "+ 1" wraps.  At
 * most CONTAINER_MAX_CHUNK_DIGITS digits, so the value cannot overflow
 * before the cap is checked.
 */
static gboolean
container_parse_chunk_size(const gchar  *line,
                           gsize        *size_out,
                           GError      **error)
{
    const gchar *p = line;
    gsize        size = 0;
    guint        digits = 0;

    while (g_ascii_isxdigit(*p))
    {
        if (++digits > CONTAINER_MAX_CHUNK_DIGITS)
            break;
        size = (size << 4) | (gsize)g_ascii_xdigit_value(*p);
        p++;
    }

    while (*p == ' ' || *p == '\t')
        p++;

    if (digits == 0 || digits > CONTAINER_MAX_CHUNK_DIGITS ||
        (*p != '\0' && *p != ';') || size > CONTAINER_MAX_RESPONSE_BYTES)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "container: the API sent an unusable chunk size \"%s\"",
                    line);
        return FALSE;
    }

    *size_out = size;
    return TRUE;
}

/*
 * Parse HTTP response from a GDataInputStream.
 * Reads status line, headers, then body.
 * Returns the HTTP status code, or -1 on error.
 * *body_out is set to a newly-allocated string with the response body.
 */
static gint
container_read_http_response_full(GDataInputStream  *din,
                                   gchar            **body_out,
                                   gsize             *length_out,
                                   GError           **error)
{
    gchar  *line    = NULL;
    gsize   len     = 0;
    gint    status  = -1;
    gsize   content_length = 0;
    gboolean have_length = FALSE;
    gboolean chunked = FALSE;
    GString *body;

    /* Status line */
    line = g_data_input_stream_read_line(din, &len, NULL, error);
    if (line == NULL)
    {
        /*
         * A clean close reads as end-of-stream, which returns NULL with
         * no GError -- so the caller reported a failure it could not
         * describe, and whoever saw it went looking for a bug in their
         * own error handling.  A peer that hung up before answering is a
         * fact worth stating.
         */
        if (error != NULL && *error == NULL)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED,
                                "container: the API socket closed before "
                                "answering");
        }

        return -1;
    }

    /* HTTP/1.x STATUS_CODE REASON */
    {
        const gchar *p = line;
        while (*p && *p != ' ') p++;
        if (*p == ' ')
        {
            p++;
            status = atoi(p);
        }
    }
    g_free(line);

    /* Headers */
    for (;;)
    {
        line = g_data_input_stream_read_line(din, &len, NULL, error);
        if (line == NULL)
        {
            if (error != NULL && *error == NULL)
            {
                g_set_error_literal(error, G_IO_ERROR,
                                    G_IO_ERROR_CONNECTION_CLOSED,
                                    "container: the API socket closed "
                                    "inside the response headers");
            }
            return -1;
        }
        if (line[0] == '\0')
        {
            g_free(line);
            break;
        }
        if (g_ascii_strncasecmp(line, "Content-Length:", 15) == 0)
        {
            gsize value = 0;

            /*
             * Two lengths that disagree are two answers; picking one is
             * how a response gets smuggled past whoever picked the other.
             */
            if (!container_parse_content_length(line + 15, &value, error) ||
                (have_length && value != content_length))
            {
                if (error != NULL && *error == NULL)
                {
                    g_set_error_literal(error, G_IO_ERROR,
                                        G_IO_ERROR_INVALID_DATA,
                                        "container: the API sent two "
                                        "different Content-Lengths");
                }
                g_free(line);
                return -1;
            }
            content_length = value;
            have_length    = TRUE;
        }
        if (g_ascii_strncasecmp(line, "Transfer-Encoding:", 18) == 0 &&
            strstr(line + 18, "chunked") != NULL)
            chunked = TRUE;
        g_free(line);
    }

    body = g_string_new(NULL);

    if (chunked)
    {
        /* Read chunked body */
        for (;;)
        {
            gsize chunk_size = 0;

            line = g_data_input_stream_read_line(din, &len, NULL, error);
            if (line == NULL)
            {
                if (error != NULL && *error == NULL)
                {
                    g_set_error_literal(error, G_IO_ERROR,
                                        G_IO_ERROR_CONNECTION_CLOSED,
                                        "container: the API socket closed "
                                        "inside a chunked response");
                }
                g_string_free(body, TRUE);
                return -1;
            }

            if (!container_parse_chunk_size(line, &chunk_size, error))
            {
                g_free(line);
                g_string_free(body, TRUE);
                return -1;
            }
            g_free(line);

            if (chunk_size == 0)
                break;

            if (!container_read_exact(G_INPUT_STREAM(din), body, chunk_size,
                                      error))
            {
                g_string_free(body, TRUE);
                return -1;
            }

            /*
             * Read trailing CRLF.  Its failure used to be ignored, which
             * left *error set and went round again: the next read either
             * set it a second time over the first (GLib's "GError set
             * over the top of a previous GError" warning), or succeeded
             * and handed the caller a success with *error still set --
             * which a caller that only frees on failure leaks.  A chunk
             * that does not end where it says it does is a broken
             * response.
             */
            line = g_data_input_stream_read_line(din, &len, NULL, error);
            if (line == NULL)
            {
                if (error != NULL && *error == NULL)
                {
                    g_set_error_literal(error, G_IO_ERROR,
                                        G_IO_ERROR_CONNECTION_CLOSED,
                                        "container: the API socket closed "
                                        "inside a chunked response");
                }

                g_string_free(body, TRUE);
                return -1;
            }
            g_free(line);
        }
    }
    else if (have_length)
    {
        if (!container_read_exact(G_INPUT_STREAM(din), body, content_length,
                                  error))
        {
            g_string_free(body, TRUE);
            return -1;
        }
    }
    else
    {
        /*
         * Read until EOF -- and only EOF.
         *
         * This loop used to stop on n <= 0, which made a failed read and
         * the end of the body the same thing.  The read that fails in
         * practice is the request timeout: a hijacked exec stream whose
         * command wrote nothing for request_timeout seconds came back as
         * a complete, successful answer holding whatever it had printed
         * so far, and the exit code read next was from a command that
         * was still running.  clawtilla's computer_exec reported that as
         * success (VENTURE #764).  A read error is an error; only a read
         * of zero bytes ends the body.  Bounded like the framed bodies.
         */
        for (;;)
        {
            gchar tmp[16384];
            gssize n;

            n = g_input_stream_read(G_INPUT_STREAM(din), tmp, sizeof(tmp),
                                    NULL, error);
            if (n < 0)
            {
                g_string_free(body, TRUE);
                return -1;
            }
            if (n == 0)
                break;
            if ((gsize)n > CONTAINER_MAX_RESPONSE_BYTES - body->len)
            {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                            "container: the API answer is larger than %"
                            G_GSIZE_FORMAT " bytes",
                            CONTAINER_MAX_RESPONSE_BYTES);
                g_string_free(body, TRUE);
                return -1;
            }
            g_string_append_len(body, tmp, n);
        }
    }

    if (length_out != NULL)
        *length_out = body->len;

    if (body_out != NULL)
        *body_out = g_string_free(body, FALSE);
    else
        g_string_free(body, TRUE);

    return status;
}

/*
 * Perform an HTTP request and parse the JSON response body into a GVariant.
 * method: "GET", "POST", "DELETE"
 * path: API path e.g. "/v4.0.0/libpod/containers/json"
 * body: (nullable) JSON body for POST requests
 * Returns (transfer full) GVariant or NULL on error.
 */
/*
 * One request, one raw body.
 *
 * Split out of container_http_request() because an exec's output is not
 * JSON: podman hijacks the connection and streams Docker frames down it,
 * and feeding those to a JSON parser threw the output away -- which is
 * why exec reported an exit code and never any output at all.
 *
 * Returns the HTTP status, or -1 on a transport failure.
 */
static gint
container_http_exchange(PodContainerModule *self,
                         const gchar        *method,
                         const gchar        *path,
                         const gchar        *body,
                         gchar             **body_out,
                         gsize              *length_out,
                         GError            **error)
{
    GIOStream        *stream;
    GOutputStream    *out;
    GInputStream     *in;
    GDataInputStream *din;
    gchar            *req_str;
    g_autofree gchar *host = NULL;
    gsize             written;
    gint              status;

    if (body_out != NULL)
    {
        *body_out = NULL;
    }

    if (length_out != NULL)
    {
        *length_out = 0;
    }

    stream = container_open_stream(self, NULL, self->request_timeout,
                                   &host, error);
    if (stream == NULL)
    {
        return -1;
    }

    out = g_io_stream_get_output_stream(stream);
    in  = g_io_stream_get_input_stream(stream);


    req_str = container_build_request(method, path, host, body);
    if (req_str == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "container: refusing a request line with a "
                            "CR or LF in it");
        g_io_stream_close(stream, NULL, NULL);
        g_object_unref(stream);
        return -1;
    }

    if (!g_output_stream_write_all(out, req_str, strlen(req_str),
                                   &written, NULL, error))
    {
        g_free(req_str);
        g_io_stream_close(stream, NULL, NULL);
        g_object_unref(stream);
        return -1;
    }
    g_free(req_str);

    din = g_data_input_stream_new(in);
    g_data_input_stream_set_newline_type(din, G_DATA_STREAM_NEWLINE_TYPE_ANY);
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(din),
                                                FALSE);

    status = container_read_http_response_full(din, body_out, length_out,
                                                error);

    g_object_unref(din);
    g_io_stream_close(stream, NULL, NULL);
    g_object_unref(stream);

    return status;
}

/*
 * Turns a podman 4xx/5xx answer into a GError.
 *
 * podman's error bodies are {"cause":…,"message":…,"response":…}, so the
 * message is lifted out where there is one.  Shared by the JSON path and
 * the raw one (logs), so a log request for a container that does not
 * exist says so instead of returning an empty log.
 */
static void
container_set_http_error(const gchar  *method,
                         const gchar  *path,
                         gint          status,
                         const gchar  *resp_body,
                         GError      **error)
{
    const gchar *detail = NULL;
    JsonParser  *err_parser = json_parser_new();

    if (resp_body != NULL &&
        json_parser_load_from_data(err_parser, resp_body, -1, NULL))
    {
        JsonNode *root = json_parser_get_root(err_parser);

        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *obj = json_node_get_object(root);

            if (json_object_has_member(obj, "message"))
                detail = json_object_get_string_member(obj, "message");
            else if (json_object_has_member(obj, "cause"))
                detail = json_object_get_string_member(obj, "cause");
        }
    }

    /*
     * The reason leads and the transport follows.  These messages
     * end up in one-line surfaces -- a toast, a status row -- that
     * clip the tail, and with the URL first the clipped part was
     * exactly the reason: a start refused over an unrelabelable
     * mount reached the operator as a container id and an ellipsis.
     */
    if (detail != NULL)
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "container: %s (%s %s answered HTTP %d)",
                    detail, method, path, status);
    else
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "container: %s %s returned HTTP %d",
                    method, path, status);

    g_object_unref(err_parser);
}

/*
 * container_http_request_text:
 * @out_body: (out) (transfer full) (nullable): the body, decoded from
 *   chunked framing; may be %NULL or empty
 *
 * One request and its answer, with a status of 400 or above turned into
 * @error. The body is handed back as text, for a caller whose endpoint
 * does not answer with a single JSON document (the image pull streams
 * one object per line).
 *
 * Returns: %TRUE when podman answered below 400
 */
static gboolean
container_http_request_text(PodContainerModule *self,
                            const gchar        *method,
                            const gchar        *path,
                            const gchar        *body,
                            gchar             **out_body,
                            GError            **error)
{
    GIOStream        *stream;
    GOutputStream    *out;
    GInputStream     *in;
    GDataInputStream *din;
    gchar            *req_str;
    g_autofree gchar *host = NULL;
    gsize             written;
    gint              status;
    gchar            *resp_body = NULL;

    *out_body = NULL;

    stream = container_open_stream(self, NULL, self->request_timeout,
                                   &host, error);
    if (stream == NULL)
        return FALSE;

    out = g_io_stream_get_output_stream(stream);
    in  = g_io_stream_get_input_stream(stream);


    req_str = container_build_request(method, path, host, body);
    if (req_str == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "container: refusing a request line with a "
                            "CR or LF in it");
        g_io_stream_close(stream, NULL, NULL);
        g_object_unref(stream);
        return FALSE;
    }

    if (!g_output_stream_write_all(out, req_str, strlen(req_str),
                                   &written, NULL, error))
    {
        g_free(req_str);
        g_io_stream_close(stream, NULL, NULL);
        g_object_unref(stream);
        return FALSE;
    }
    g_free(req_str);

    din = g_data_input_stream_new(in);
    g_data_input_stream_set_newline_type(din, G_DATA_STREAM_NEWLINE_TYPE_ANY);
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(din), FALSE);

    status = container_read_http_response_full(din, &resp_body, NULL, error);
    g_object_unref(din);
    g_io_stream_close(stream, NULL, NULL);
    g_object_unref(stream);

    if (status < 0)
    {
        g_free(resp_body);
        return FALSE;
    }

    /*
     * The status code was read and thrown away, so every 4xx and 5xx from
     * podman came back as a successful call with whatever body the error
     * happened to carry.  A create against an image that is not pulled
     * answered 404, and the caller was told the container had been made.
     */
    if (status >= 400)
    {
        container_set_http_error(method, path, status, resp_body, error);
        g_free(resp_body);
        return FALSE;
    }

    *out_body = resp_body;
    return TRUE;
}

static GVariant *
container_http_request(PodContainerModule *self,
                        const gchar        *method,
                        const gchar        *path,
                        const gchar        *body,
                        GError            **error)
{
    gchar      *resp_body = NULL;
    GVariant   *result    = NULL;
    JsonParser *parser;

    if (!container_http_request_text(self, method, path, body, &resp_body,
                                     error))
        return NULL;

    if (resp_body == NULL || resp_body[0] == '\0')
    {
        /* Empty body — return empty dict */
        g_free(resp_body);
        return g_variant_new_parsed("@a{sv} {}");
    }

    /*
     * Try to deserialize the JSON body.
     * json_gvariant_deserialize with NULL signature infers the type.
     * For a JSON object this gives a{sv}; for array, av.
     * Wrap in a ref_sink to take ownership.
     */
    parser = json_parser_new();
    if (json_parser_load_from_data(parser, resp_body, -1, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root != NULL)
            result = json_gvariant_deserialize(root, NULL, NULL);
    }
    g_object_unref(parser);
    g_free(resp_body);

    if (result != NULL)
        g_variant_ref_sink(result);
    else
        result = g_variant_ref_sink(g_variant_new_parsed("@a{sv} {}"));

    return result;
}

static GVariant *
container_http_get(PodContainerModule *self,
                    const gchar        *path,
                    GError            **error)
{
    return container_http_request(self, "GET", path, NULL, error);
}

static GVariant *
container_http_post(PodContainerModule *self,
                     const gchar        *path,
                     const gchar        *json_body,
                     GError            **error)
{
    return container_http_request(self, "POST", path, json_body, error);
}

static GVariant *
container_http_delete(PodContainerModule *self,
                       const gchar        *path,
                       GError            **error)
{
    return container_http_request(self, "DELETE", path, NULL, error);
}

/*
 * ContainerEventStream:
 *
 * The event stream's connection and the reader its body comes from.
 *
 * The headers used to be read through a GDataInputStream that was then
 * thrown away, and the body read through a fresh one on the raw stream.
 * A data stream reads ahead -- up to 4 KiB -- so whatever podman sent in
 * the same flush as its headers, typically the first event, was in the
 * discarded buffer and lost, on every connect and reconnect. And the
 * body is chunked (HTTP/1.1, no length): the chunk-size lines were
 * dropped only because they failed to parse as JSON, and an event split
 * across two chunks was two broken lines (VENTURE #899). The one data
 * stream now reads both, and the body is de-chunked before it is split
 * into lines.
 */
typedef struct {
    GIOStream        *stream;
    GDataInputStream *din;      /* the one reader, headers and body */
    gboolean          chunked;
    gboolean          eof;
    GString          *pending;  /* de-chunked bytes not yet a line */
} ContainerEventStream;

/* The most one event line may hold before the stream is dropped. */
#define CONTAINER_EVENT_LINE_MAX (1024 * 1024)

static void
container_event_stream_free(ContainerEventStream *es)
{
    if (es == NULL)
        return;

    g_clear_object(&es->din);
    if (es->stream != NULL)
    {
        g_io_stream_close(es->stream, NULL, NULL);
        g_object_unref(es->stream);
    }
    g_string_free(es->pending, TRUE);
    g_free(es);
}

/*
 * Reads the status line and headers from @din, which then holds the
 * start of the body. Returns the status, or -1 with @error set.
 */
static gint
container_event_stream_read_head(GDataInputStream *din,
                                 gboolean         *chunked,
                                 GCancellable     *cancellable,
                                 GError          **error)
{
    gchar *line;
    gsize  len;
    gint   status = -1;

    *chunked = FALSE;

    for (;;)
    {
        line = g_data_input_stream_read_line(din, &len, cancellable, error);
        if (line == NULL)
        {
            if (error != NULL && *error == NULL)
                g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_CLOSED,
                                    "container: event stream closed "
                                    "before its headers ended");
            return -1;
        }
        if (len > 0 && line[len - 1] == '\r')
            line[len - 1] = '\0';

        if (status < 0)
        {
            /* "HTTP/1.1 200 OK" */
            const gchar *sp = strchr(line, ' ');

            status = (sp != NULL) ? (gint)g_ascii_strtoll(sp + 1, NULL, 10)
                                  : 0;
        }
        else if (line[0] == '\0')
        {
            g_free(line);
            break;
        }
        else if (g_ascii_strncasecmp(line, "Transfer-Encoding:", 18) == 0 &&
                 strstr(line + 18, "chunked") != NULL)
        {
            *chunked = TRUE;
        }
        g_free(line);
    }

    return status;
}

/*
 * Adds the next chunk of a chunked body to es->pending. Sets es->eof at
 * the last chunk. Returns FALSE with @error set on a read failure.
 */
static gboolean
container_event_stream_read_chunk(ContainerEventStream *es,
                                  GCancellable         *cancellable,
                                  GError              **error)
{
    gchar  *line;
    gsize   len;
    guint64 size;
    gchar  *buf;
    gsize   got = 0;

    /* The size line; a blank line here is the CRLF ending the last chunk. */
    do
    {
        line = g_data_input_stream_read_line(es->din, &len, cancellable,
                                             error);
        if (line == NULL)
        {
            es->eof = TRUE;
            return error == NULL || *error == NULL;
        }
        g_strstrip(line);
        if (line[0] != '\0')
            break;
        g_free(line);
    } while (TRUE);

    size = g_ascii_strtoull(line, NULL, 16);
    g_free(line);

    if (size == 0)
    {
        es->eof = TRUE;
        return TRUE;
    }

    if (size > CONTAINER_EVENT_LINE_MAX ||
        es->pending->len + size > CONTAINER_EVENT_LINE_MAX)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                    "container: event stream line over %u bytes",
                    (guint)CONTAINER_EVENT_LINE_MAX);
        return FALSE;
    }

    buf = g_malloc((gsize)size);
    if (!g_input_stream_read_all(G_INPUT_STREAM(es->din), buf, (gsize)size,
                                 &got, cancellable, error) ||
        got != (gsize)size)
    {
        g_free(buf);
        if (error != NULL && *error == NULL)
            es->eof = TRUE;
        return error == NULL || *error == NULL;
    }
    g_string_append_len(es->pending, buf, (gssize)size);
    g_free(buf);

    return TRUE;
}

/*
 * Returns the next non-empty line of the event body, or NULL at the end
 * of the stream or on an error (set in @error).
 */
static gchar *
container_event_stream_next_line(ContainerEventStream *es,
                                 GCancellable         *cancellable,
                                 GError              **error)
{
    for (;;)
    {
        gchar *nl;

        if (!es->chunked)
        {
            gchar *line;
            gsize  len;

            line = g_data_input_stream_read_line(es->din, &len,
                                                 cancellable, error);
            if (line == NULL)
                return NULL;
            g_strstrip(line);
            if (line[0] != '\0')
                return line;
            g_free(line);
            continue;
        }

        nl = memchr(es->pending->str, '\n', es->pending->len);
        if (nl != NULL)
        {
            gsize  n = (gsize)(nl - es->pending->str);
            gchar *line = g_strndup(es->pending->str, n);

            g_string_erase(es->pending, 0, (gssize)n + 1);
            g_strstrip(line);
            if (line[0] != '\0')
                return line;
            g_free(line);
            continue;
        }

        if (es->eof)
        {
            /* A last event with no newline after it is still an event. */
            if (es->pending->len > 0)
            {
                gchar *line = g_strstrip(g_string_free(es->pending, FALSE));

                es->pending = g_string_new(NULL);
                if (line[0] != '\0')
                    return line;
                g_free(line);
            }
            return NULL;
        }

        if (!container_event_stream_read_chunk(es, cancellable, error))
            return NULL;
    }
}

/*
 * Open the event stream: send the request and read the headers.
 * Returns (transfer full) the stream positioned at its body, or NULL
 * with @error set -- including for an HTTP error status, whose body is
 * not events.
 */
static ContainerEventStream *
container_http_stream(PodContainerModule *self,
                       const gchar        *path,
                       GError            **error)
{
    ContainerEventStream *es;
    GIOStream     *stream;
    GOutputStream *out;
    GInputStream  *in;
    gchar         *req_str;
    g_autofree gchar *host = NULL;
    gsize          written;
    gint           status;

    stream = container_open_stream(self, self->stream_cancel, 0, &host,
                                   error);
    if (stream == NULL)
        return NULL;

    out  = g_io_stream_get_output_stream(stream);
    in   = g_io_stream_get_input_stream(stream);

    req_str = container_build_request("GET", path, host, NULL);
    if (req_str == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "container: refusing a request line with a "
                            "CR or LF in it");
        g_io_stream_close(stream, NULL, NULL);
        g_object_unref(stream);
        return NULL;
    }

    if (!g_output_stream_write_all(out, req_str, strlen(req_str),
                                   &written, NULL, error))
    {
        g_free(req_str);
        g_io_stream_close(stream, NULL, NULL);
        g_object_unref(stream);
        return NULL;
    }
    g_free(req_str);

    es = g_new0(ContainerEventStream, 1);
    es->stream  = stream;
    es->pending = g_string_new(NULL);
    es->din     = g_data_input_stream_new(in);
    g_data_input_stream_set_newline_type(es->din,
                                         G_DATA_STREAM_NEWLINE_TYPE_LF);
    g_filter_input_stream_set_close_base_stream(
        G_FILTER_INPUT_STREAM(es->din), FALSE);

    status = container_event_stream_read_head(es->din, &es->chunked,
                                              self->stream_cancel, error);
    if (status < 0)
    {
        container_event_stream_free(es);
        return NULL;
    }
    if (status >= 400)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "container: GET %s returned HTTP %d", path, status);
        container_event_stream_free(es);
        return NULL;
    }

    /* es->din now holds the start of the ndjson body */
    return es;
}

/* ------------------------------------------------------------------ */
/* Event JSON parsing                                                 */
/* ------------------------------------------------------------------ */

/*
 * Build event data GVariant dict from parsed fields.
 */
static GVariant *
build_event_data(const gchar *container_id,
                 const gchar *container_name,
                 const gchar *image,
                 const gchar *action,
                 const gchar *status,
                 const gchar *message)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "container_id",
                          pod_variant_new_string_lossy(container_id   != NULL ? container_id   : ""));
    g_variant_builder_add(&builder, "{sv}", "container_name",
                          pod_variant_new_string_lossy(container_name != NULL ? container_name : ""));
    g_variant_builder_add(&builder, "{sv}", "image",
                          pod_variant_new_string_lossy(image          != NULL ? image          : ""));
    g_variant_builder_add(&builder, "{sv}", "action",
                          pod_variant_new_string_lossy(action         != NULL ? action         : ""));
    g_variant_builder_add(&builder, "{sv}", "status",
                          pod_variant_new_string_lossy(status         != NULL ? status         : ""));
    g_variant_builder_add(&builder, "{sv}", "message",
                          pod_variant_new_string_lossy(message        != NULL ? message        : ""));
    return g_variant_builder_end(&builder);
}

/*
 * Determine the signal name(s) to emit for a given event type/action.
 * The API event JSON has fields: Type, Action, Actor{ID, Attributes{name,image,...}}.
 *
 * Fills event_names[0..1] (at most two signals per event).
 * Returns the number of events to emit.
 */
static guint
map_event_to_signals(const gchar  *type,
                     const gchar  *action,
                     const gchar  *status,
                     const gchar **event_names)
{
    guint count = 0;

    if (type == NULL || action == NULL)
        return 0;

    if (g_strcmp0(type, "container") == 0)
    {
        if (g_strcmp0(action, "start") == 0)
        {
            event_names[count++] = "on_start";
        }
        else if (g_strcmp0(action, "stop") == 0 ||
                 g_strcmp0(action, "kill") == 0)
        {
            event_names[count++] = "on_stop";
        }
        else if (g_strcmp0(action, "died") == 0 ||
                 g_strcmp0(action, "die") == 0)
        {
            event_names[count++] = "on_die";
        }
        else if (g_strcmp0(action, "create") == 0)
        {
            event_names[count++] = "on_create";
        }
        else if (g_strcmp0(action, "remove") == 0 ||
                 g_strcmp0(action, "destroy") == 0)
        {
            event_names[count++] = "on_destroy";
        }
        else if (g_strcmp0(action, "oom") == 0)
        {
            event_names[count++] = "on_oom";
        }
        else if (g_strcmp0(action, "health_status") == 0)
        {
            event_names[count++] = "on_health";
            /* Also emit specific healthy/unhealthy */
            if (status != NULL && strstr(status, "unhealthy") != NULL)
                event_names[count++] = "on_health_unhealthy";
            else if (status != NULL && strstr(status, "healthy") != NULL)
                event_names[count++] = "on_health_healthy";
        }
    }
    else if (g_strcmp0(type, "image") == 0)
    {
        if (g_strcmp0(action, "pull") == 0)
            event_names[count++] = "on_image_pull";
        else if (g_strcmp0(action, "remove") == 0 ||
                 g_strcmp0(action, "delete") == 0)
            event_names[count++] = "on_image_delete";
    }
    else if (g_strcmp0(type, "network") == 0)
    {
        if (g_strcmp0(action, "connect") == 0)
            event_names[count++] = "on_network_connect";
        else if (g_strcmp0(action, "disconnect") == 0)
            event_names[count++] = "on_network_disconnect";
    }

    return count;
}

/*
 * Parse a single ndjson event line and emit signal(s) on self.
 */
static void
parse_and_emit_event(PodContainerModule *self,
                     const gchar        *json_line)
{
    JsonParser   *parser;
    JsonNode     *root;
    JsonObject   *obj;
    const gchar  *type           = NULL;
    const gchar  *action         = NULL;
    const gchar  *container_id   = NULL;
    const gchar  *container_name = NULL;
    const gchar  *image          = NULL;
    const gchar  *status_str     = NULL;
    const gchar  *message        = NULL;
    const gchar  *event_names[2];
    guint         n_events;
    guint         i;
    GVariant     *event_data;

    if (json_line == NULL || json_line[0] == '\0')
        return;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, json_line, -1, NULL))
    {
        g_object_unref(parser);
        return;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        return;
    }

    obj = json_node_get_object(root);

    /* Type field: "container", "image", "network" */
    if (json_object_has_member(obj, "Type"))
        type = json_object_get_string_member(obj, "Type");

    /* Action field */
    if (json_object_has_member(obj, "Action"))
        action = json_object_get_string_member(obj, "Action");
    else if (json_object_has_member(obj, "status"))
        action = json_object_get_string_member(obj, "status");

    /* ID / Actor */
    if (json_object_has_member(obj, "id"))
        container_id = json_object_get_string_member(obj, "id");
    else if (json_object_has_member(obj, "ID"))
        container_id = json_object_get_string_member(obj, "ID");

    if (json_object_has_member(obj, "Actor"))
    {
        JsonObject *actor = json_object_get_object_member(obj, "Actor");
        if (actor != NULL)
        {
            if (container_id == NULL && json_object_has_member(actor, "ID"))
                container_id = json_object_get_string_member(actor, "ID");

            if (json_object_has_member(actor, "Attributes"))
            {
                JsonObject *attrs = json_object_get_object_member(actor, "Attributes");
                if (attrs != NULL)
                {
                    if (json_object_has_member(attrs, "name"))
                        container_name = json_object_get_string_member(attrs, "name");
                    if (json_object_has_member(attrs, "image"))
                        image = json_object_get_string_member(attrs, "image");
                    /* libpod's name for it, then the Docker API's. */
                    if (json_object_has_member(attrs, "containerExitCode"))
                        message = json_object_get_string_member(attrs, "containerExitCode");
                    if (message == NULL && json_object_has_member(attrs, "exitCode"))
                        message = json_object_get_string_member(attrs, "exitCode");
                    if (message == NULL && json_object_has_member(attrs, "healthStatus"))
                        message = json_object_get_string_member(attrs, "healthStatus");
                }
            }
        }
    }

    if (image == NULL && json_object_has_member(obj, "from"))
        image = json_object_get_string_member(obj, "from");

    if (json_object_has_member(obj, "status"))
        status_str = json_object_get_string_member(obj, "status");

    /*
     * What a health check found. The libpod endpoint puts it in a member
     * of its own, and `status` says only "health_status"; Docker's writes
     * it after the action, "health_status: healthy". Either way it goes
     * where status is read, by the rules and by the mapping below.
     */
    if (action != NULL && g_str_has_prefix(action, "health_status"))
    {
        const gchar *found = json_object_get_string_member_with_default(
            obj, "HealthStatus", NULL);

        if (found == NULL || found[0] == '\0')
            found = message;
        if ((found == NULL || found[0] == '\0') &&
            g_str_has_prefix(action, "health_status: "))
            found = action + strlen("health_status: ");
        if (found != NULL && found[0] != '\0')
        {
            status_str = found;
            message    = found;
        }
        action = "health_status";
    }

    /* Default type to "container" when not present (older API) */
    if (type == NULL)
        type = "container";

    n_events = map_event_to_signals(type, action, status_str, event_names);
    if (n_events == 0)
    {
        g_object_unref(parser);
        return;
    }

    event_data = g_variant_ref_sink(
        build_event_data(container_id, container_name, image,
                         action, status_str, message));

    for (i = 0; i < n_events; i++)
        g_signal_emit_by_name(self, "event-fired", event_names[i], event_data);

    g_variant_unref(event_data);
    g_object_unref(parser);
}

/* ------------------------------------------------------------------ */
/* Connection URI parsing and SSH tunnel setup                         */
/* ------------------------------------------------------------------ */

/*
 * Parse an ssh:// URI into user, host, port, remote_socket components.
 * ssh://[user@]host[:port][/remote/socket/path]
 * Returns TRUE on success.
 */
static gboolean
parse_ssh_uri(const gchar *uri,
              gchar      **user_out,
              gchar      **host_out,
              guint16     *port_out,
              gchar      **remote_sock_out)
{
    const gchar *p = uri + 6; /* skip "ssh://" */
    const gchar *at;
    const gchar *colon;
    const gchar *slash;
    gchar       *host_part;

    *user_out        = NULL;
    *host_out        = NULL;
    *port_out        = 22;
    *remote_sock_out = NULL;

    /* Check for user@ */
    at = strchr(p, '@');
    slash = strchr(p, '/');

    if (at != NULL && (slash == NULL || at < slash))
    {
        *user_out = g_strndup(p, (gsize)(at - p));
        p = at + 1;
    }

    /* Remaining: host[:port][/path] */
    slash = strchr(p, '/');
    if (slash != NULL)
    {
        host_part = g_strndup(p, (gsize)(slash - p));
        *remote_sock_out = g_strdup(slash);
    }
    else
    {
        host_part = g_strdup(p);
    }

    /* host:port */
    colon = strchr(host_part, ':');
    if (colon != NULL)
    {
        *host_out = g_strndup(host_part, (gsize)(colon - host_part));
        *port_out = (guint16)atoi(colon + 1);
    }
    else
    {
        *host_out = host_part;
        host_part = NULL;
    }
    g_free(host_part);

    return (*host_out != NULL && (*host_out)[0] != '\0');
}

/*
 * The local socket the tunnel listens on, in a directory made for it.
 *
 * It used to be /tmp/podman-HASH.sock, a name anyone could compute from
 * the URI (VENTURE #821).  Another user could create it first -- a socket
 * of their own that every request then went to, or a plain file -- and
 * a socket left behind by a crashed run was just as fatal: ssh could not
 * bind over it, kept running without the forward, and every request hit
 * the dead socket.  A directory from mkdtemp() is 0700, ours, and new,
 * so nothing can be waiting in it, and two tunnels -- two URIs, or the
 * same one twice -- never share a socket.  It goes under
 * XDG_RUNTIME_DIR when there is one (per-user and cleared at logout),
 * else the temporary directory.
 *
 * @ssh_uri is not part of the name any more; it is only what the warning
 * names when the directory cannot be made.
 *
 * Returns: (transfer full) (nullable): the socket path, or NULL.
 */
static gchar *
container_ssh_tunnel_socket_path(const gchar *ssh_uri)
{
    const gchar      *base = g_get_user_runtime_dir();
    g_autofree gchar *tmpl = NULL;
    gchar            *dir;

    if (base == NULL || !g_file_test(base, G_FILE_TEST_IS_DIR))
        base = g_get_tmp_dir();

    tmpl = g_build_filename(base, "podomation-ssh-XXXXXX", NULL);
    dir  = g_mkdtemp_full(tmpl, 0700);
    if (dir == NULL)
    {
        g_warning("ContainerModule: cannot make a private directory for the "
                  "SSH tunnel to %s under %s: %s", ssh_uri, base,
                  g_strerror(errno));
        return NULL;
    }

    return g_build_filename(dir, "podman.sock", NULL);
}

/*
 * Removes a tunnel's socket and the private directory around it.
 */
static void
container_ssh_tunnel_remove_socket(const gchar *tunnel_sock)
{
    g_autofree gchar *dir = NULL;

    if (tunnel_sock == NULL)
        return;

    dir = g_path_get_dirname(tunnel_sock);
    g_unlink(tunnel_sock);
    g_rmdir(dir);
}

/*
 * Build the tunnel's command line:
 *
 *   ssh -N -o BatchMode=yes -o ConnectTimeout=10
 *       -o ExitOnForwardFailure=yes -o StreamLocalBindUnlink=yes
 *       -L $RUNTIME/podomation-ssh-XXXXXX/podman.sock:remote_sock
 *       -p port -- [user@]host
 *
 * Split out of container_start_ssh_tunnel() and kept pure so the command
 * line can be asserted on with no ssh anywhere.  The test that covered
 * this path used to spawn a real one at 127.0.0.1, and OpenSSH answers a
 * host whose key it does not know by running SSH_ASKPASS -- here
 * gnome-ssh-askpass -- and waiting for a person for ever.  The dialog
 * outlives the SIGKILL dispose() sends the ssh and keeps the stdout it
 * inherited from `make test` open, so the whole suite stops with no
 * output and no failure until somebody clicks it.
 *
 * BatchMode=yes is what makes that impossible rather than merely
 * unlikely, and it belongs in production as much as in a test: nobody is
 * watching a tunnel an automation engine starts, so a prompt there can
 * only ever wedge the engine.  Measured against this machine's own sshd,
 * with 127.0.0.1 absent from known_hosts: without it the askpass helper
 * is invoked and ssh never returns; with it ssh exits in 30ms saying
 * "Host key verification failed".  Host key checking itself is left at
 * whatever the operator has configured -- refusing an unknown host is
 * the safe half of this, and trusting one is not ours to decide.
 *
 * ConnectTimeout bounds the other way this hangs: a host that accepts
 * nothing, where ssh would otherwise sit out the kernel's TCP timeout.
 *
 * ExitOnForwardFailure makes a forward that cannot be set up an exit
 * rather than an ssh that stays up forwarding nothing, which is what lets
 * container_wait_for_tunnel() tell the two apart (VENTURE #821).
 * ServerAliveInterval makes a connection the network has dropped an exit
 * within a minute, where ssh would otherwise hold a dead tunnel open for
 * hours; the next request then starts another.
 * StreamLocalBindUnlink lets it bind in its own fresh directory even if
 * something was put there.  "--" ends the options, so a host or user from
 * the URI that begins with '-' is a name, never an option.
 *
 * Returns: (transfer full) (nullable) a NULL-terminated argv, or NULL
 * when the URI names no host.
 */
static gchar **
container_build_ssh_tunnel_argv(const gchar *ssh_uri,
                                const gchar *tunnel_socket)
{
    gchar     *user        = NULL;
    gchar     *host        = NULL;
    guint16    port        = 22;
    gchar     *remote_sock = NULL;
    GPtrArray *argv;

    if (!parse_ssh_uri(ssh_uri, &user, &host, &port, &remote_sock))
    {
        g_free(user);
        g_free(host);
        g_free(remote_sock);
        return NULL;
    }

    /* No path in the URI means podman's own default socket. */
    if (remote_sock == NULL || remote_sock[0] == '\0')
    {
        g_free(remote_sock);
        remote_sock = g_strdup("/run/podman/podman.sock");
    }

    argv = g_ptr_array_new();
    g_ptr_array_add(argv, g_strdup("ssh"));
    g_ptr_array_add(argv, g_strdup("-N"));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("BatchMode=yes"));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("ConnectTimeout=10"));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("ExitOnForwardFailure=yes"));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("StreamLocalBindUnlink=yes"));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("ServerAliveInterval=15"));
    g_ptr_array_add(argv, g_strdup("-o"));
    g_ptr_array_add(argv, g_strdup("ServerAliveCountMax=3"));
    g_ptr_array_add(argv, g_strdup("-L"));
    g_ptr_array_add(argv, g_strdup_printf("%s:%s", tunnel_socket, remote_sock));
    g_ptr_array_add(argv, g_strdup("-p"));
    g_ptr_array_add(argv, g_strdup_printf("%u", (guint)port));
    g_ptr_array_add(argv, g_strdup("--"));

    if (user != NULL && user[0] != '\0')
        g_ptr_array_add(argv, g_strdup_printf("%s@%s", user, host));
    else
        g_ptr_array_add(argv, g_strdup(host));

    g_ptr_array_add(argv, NULL);

    g_free(user);
    g_free(host);
    g_free(remote_sock);

    return (gchar **)g_ptr_array_free(argv, FALSE);
}

/*
 * Stops the tunnel, if there is one, and removes its socket.
 *
 * Waits for the ssh to be reaped: force_exit() only sends the signal, and
 * the socket must not be removed while a process could still bind it.
 */
static void
container_stop_ssh_tunnel(PodContainerModule *self)
{
    if (self->ssh_proc != NULL)
    {
        g_subprocess_force_exit(self->ssh_proc);
        g_subprocess_wait(self->ssh_proc, NULL, NULL);
        g_clear_object(&self->ssh_proc);
    }

    container_ssh_tunnel_remove_socket(self->ssh_tunnel_socket);
    g_clear_pointer(&self->ssh_tunnel_socket, g_free);
}

/*
 * Waits until the tunnel's socket accepts a connection.
 *
 * The tunnel used to be given half a second and then trusted.  An ssh
 * that had already exited -- a refused key, an unknown host, a forward
 * it could not bind -- was reported as a working tunnel, and the failure
 * surfaced later as every request failing to connect, with nothing
 * naming ssh.  A slow handshake failed the same way the other way round
 * (VENTURE #821).  Now: ready when a connect succeeds; failed, with the
 * exit status, when ssh exits first; failed when @timeout_ms passes.
 * Polled at 50 ms -- ssh offers nothing to wait on, and this runs once
 * per tunnel.
 */
static gboolean
container_wait_for_tunnel(GSubprocess  *proc,
                          const gchar  *tunnel_sock,
                          guint         timeout_ms,
                          GCancellable *cancel,
                          GError      **error)
{
    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;

    for (;;)
    {
        GSocketAddress    *addr;
        GSocketClient     *client;
        GSocketConnection *conn;

        /* A pod being stopped does not wait for a host that is away. */
        if (g_cancellable_set_error_if_cancelled(cancel, error))
            return FALSE;

        /* NULL once the child has been reaped: ssh has given up. */
        if (g_subprocess_get_identifier(proc) == NULL)
        {
            g_subprocess_wait(proc, NULL, NULL);
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED,
                        "container: ssh exited (status %d) before the "
                        "tunnel was up",
                        g_subprocess_get_if_exited(proc)
                        ? g_subprocess_get_exit_status(proc) : -1);
            return FALSE;
        }

        if (g_file_test(tunnel_sock, G_FILE_TEST_EXISTS))
        {
            client = g_socket_client_new();
            addr   = g_unix_socket_address_new(tunnel_sock);
            conn   = g_socket_client_connect(client,
                                             G_SOCKET_CONNECTABLE(addr),
                                             NULL, NULL);
            g_object_unref(addr);
            g_object_unref(client);

            if (conn != NULL)
            {
                g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
                g_object_unref(conn);
                return TRUE;
            }
        }

        if (g_get_monotonic_time() >= deadline)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                        "container: the SSH tunnel was not up after %u ms",
                        timeout_ms);
            return FALSE;
        }

        g_usleep(50 * 1000);
    }
}

/*
 * Spawn the SSH tunnel built above and wait for it to be usable.
 * Sets self->ssh_proc and self->ssh_tunnel_socket.
 * Returns TRUE on success; on failure nothing is left running or on disk.
 */
static gboolean
container_start_ssh_tunnel(PodContainerModule *self,
                             const gchar        *ssh_uri,
                             GCancellable       *cancel,
                             GError            **error)
{
    gchar       *tunnel_sock;
    gchar      **argv;
    GSubprocess *proc;

    /* A second URI replaces the first tunnel rather than leaking it. */
    container_stop_ssh_tunnel(self);

    tunnel_sock = container_ssh_tunnel_socket_path(ssh_uri);
    if (tunnel_sock == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "container: cannot make a private directory "
                            "for the SSH tunnel");
        return FALSE;
    }

    argv = container_build_ssh_tunnel_argv(ssh_uri, tunnel_sock);
    if (argv == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "container: cannot parse SSH URI: %s", ssh_uri);
        container_ssh_tunnel_remove_socket(tunnel_sock);
        g_free(tunnel_sock);
        return FALSE;
    }

    proc = g_subprocess_newv((const gchar *const *)argv,
                             G_SUBPROCESS_FLAGS_NONE, error);
    g_strfreev(argv);

    if (proc == NULL)
    {
        container_ssh_tunnel_remove_socket(tunnel_sock);
        g_free(tunnel_sock);
        return FALSE;
    }

    if (!container_wait_for_tunnel(proc, tunnel_sock,
                                   self->tunnel_ready_timeout_ms, cancel,
                                   error))
    {
        g_subprocess_force_exit(proc);
        g_subprocess_wait(proc, NULL, NULL);
        g_object_unref(proc);
        container_ssh_tunnel_remove_socket(tunnel_sock);
        g_free(tunnel_sock);
        return FALSE;
    }

    self->ssh_proc          = proc;
    self->ssh_tunnel_socket = tunnel_sock;
    self->conn_type         = CONTAINER_CONN_UNIX;
    g_free(self->ssh_uri);
    self->ssh_uri           = g_strdup(ssh_uri);

    return TRUE;
}

/*
 * Resolve a Podman named connection to a URI by running:
 *   podman system connection inspect NAME --format json
 * Then sets up self->socket_path or SSH tunnel accordingly.
 *
 * Called with endpoint_lock held, by container_endpoint_snapshot().  On
 * failure the connection stays NAMED, so the next request asks again
 * rather than using anything left over.
 */
static gboolean
container_resolve_named_connection(PodContainerModule *self,
                                    const gchar        *name,
                                    GCancellable       *cancel,
                                    GError            **error)
{
    const gchar *argv[] = {
        "podman", "system", "connection", "inspect",
        NULL, "--format", "json", NULL
    };
    gchar       *stdout_buf = NULL;
    gint         exit_status = 0;
    gboolean     ok;
    JsonParser  *parser;
    gchar       *resolved_uri = NULL;

    argv[4] = name;

    /* Bounded: podman can block on an unreachable remote connection. */
    ok = pod_subprocess_run_sync(argv, NULL,
                                 POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                                 &stdout_buf, NULL, &exit_status, error);

    if (!ok)
    {
        g_free(stdout_buf);
        return FALSE;
    }

    /*
     * A podman that ran and refused (no such connection) used to return
     * FALSE here with no error set, so the failure had no words.
     */
    if (exit_status != 0 || stdout_buf == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "container: podman could not resolve the named "
                    "connection '%s' (exit status %d)", name, exit_status);
        g_free(stdout_buf);
        return FALSE;
    }

    parser = json_parser_new();
    if (json_parser_load_from_data(parser, stdout_buf, -1, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root != NULL && JSON_NODE_HOLDS_ARRAY(root))
        {
            JsonArray *arr = json_node_get_array(root);
            if (json_array_get_length(arr) > 0)
            {
                JsonNode   *elem = json_array_get_element(arr, 0);
                JsonObject *obj  = json_node_get_object(elem);
                if (obj != NULL && json_object_has_member(obj, "URI"))
                    resolved_uri = g_strdup(json_object_get_string_member(obj, "URI"));
            }
        }
    }
    g_object_unref(parser);
    g_free(stdout_buf);

    if (resolved_uri == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                    "container: named connection '%s' not found", name);
        return FALSE;
    }

    /* Resolve the URI */
    if (g_str_has_prefix(resolved_uri, "ssh://"))
    {
        ok = container_start_ssh_tunnel(self, resolved_uri, cancel, error);
        if (!ok)
            self->conn_type = CONTAINER_CONN_NAMED;
    }
    else if (g_str_has_prefix(resolved_uri, "unix://"))
    {
        /*
         * What `podman system connection list` prints for a local
         * connection.  Rejecting it meant a rootless machine -- where
         * that is the only connection there is -- could not use a named
         * connection at all.
         */
        g_free(self->socket_path);
        self->socket_path = g_strdup(resolved_uri + strlen("unix://"));
        self->conn_type   = CONTAINER_CONN_UNIX;
        ok = TRUE;
    }
    else if (g_str_has_prefix(resolved_uri, "/"))
    {
        g_free(self->socket_path);
        self->socket_path = resolved_uri;
        resolved_uri      = NULL;
        self->conn_type   = CONTAINER_CONN_UNIX;
        ok = TRUE;
    }
    else
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "container: unsupported connection URI from named connection: %s",
                    resolved_uri);
        ok = FALSE;
    }

    g_free(resolved_uri);
    return ok;
}

/*
 * Classify a connection URI and apply everything about it that is only a
 * matter of parsing -- the socket path, the TCP host and port, the name
 * of a podman connection.
 *
 * Starting the SSH tunnel is deliberately not here.  It was, and because
 * it was there was no way to check that "ssh://..." is even recognised
 * without spawning an ssh: the test for that classification spawned one
 * at 127.0.0.1 on every `make test`, with the results described above
 * container_build_ssh_tunnel_argv().  A function that classifies and
 * also starts a process can only be tested by starting the process.
 *
 * Returns: the connection type the URI names.
 */
static ContainerConnType
container_classify_connection_uri(PodContainerModule *self,
                                  const gchar        *uri)
{
    if (uri == NULL || uri[0] == '\0')
    {
        /* Use the default — conn_type stays UNIX, socket_path already set */
        return CONTAINER_CONN_UNIX;
    }

    if (uri[0] == '/')
    {
        /* Unix socket path */
        g_free(self->socket_path);
        self->socket_path = g_strdup(uri);
        return CONTAINER_CONN_UNIX;
    }

    if (g_str_has_prefix(uri, "unix://"))
    {
        /*
         * Documented in three places in this file and implemented in
         * none of them: a unix:// URI fell through to the named-connection
         * branch below, which then looked for a podman connection whose
         * name was a socket path and reported "No such file or
         * directory" about something else entirely.
         */
        g_free(self->socket_path);
        self->socket_path = g_strdup(uri + strlen("unix://"));
        return CONTAINER_CONN_UNIX;
    }

    if (g_str_has_prefix(uri, "tcp://"))
    {
        /* tcp://host:port */
        const gchar *p = uri + 6;
        const gchar *colon = strchr(p, ':');

        g_free(self->tcp_host);
        if (colon != NULL)
        {
            self->tcp_host = g_strndup(p, (gsize)(colon - p));
            self->tcp_port = (guint16)atoi(colon + 1);
        }
        else
        {
            self->tcp_host = g_strdup(p);
            self->tcp_port = 2375;
        }
        return CONTAINER_CONN_TCP;
    }

    if (g_str_has_prefix(uri, "ssh://"))
        return CONTAINER_CONN_SSH;

    /*
     * Anything else: a Podman named connection, resolved by the first
     * request.  Kept apart from socket_path: stored there, it was used
     * as a relative socket path by every request made before the
     * event-stream thread got round to resolving it (VENTURE #820).
     */
    g_free(self->named_connection);
    self->named_connection = g_strdup(uri);
    return CONTAINER_CONN_NAMED;
}

/*
 * Apply a connection_uri to self, setting up socket_path / tcp_host / ssh_proc.
 * NULL or "" → use current socket_path (already set from config).
 */
static void
container_apply_connection_uri(PodContainerModule *self,
                                 const gchar        *uri)
{
    g_mutex_lock(&self->endpoint_lock);

    /* A URI replaces whatever tunnel the last one had, or failure. */
    container_stop_ssh_tunnel(self);
    g_clear_pointer(&self->ssh_uri, g_free);
    g_clear_error(&self->endpoint_error);

    self->conn_type = container_classify_connection_uri(self, uri);

    if (self->conn_type == CONTAINER_CONN_SSH)
    {
        GError *ssh_error = NULL;

        /* Kept whatever happens now: the next request tries again. */
        self->ssh_uri = g_strdup(uri);

        /* A successful tunnel leaves conn_type UNIX: it is a local socket now. */
        if (!container_start_ssh_tunnel(self, uri, NULL, &ssh_error))
        {
            g_info("ContainerModule: SSH tunnel failed: %s", ssh_error->message);
            g_error_free(ssh_error);
        }
    }

    g_mutex_unlock(&self->endpoint_lock);
}

/* ------------------------------------------------------------------ */
/* Event streaming thread                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    PodContainerModule *self;  /* not ref'd; thread lifetime == stream lifetime */
} StreamData;

static gpointer
container_stream_thread_func(gpointer user_data)
{
    PodContainerModule *self = (PodContainerModule *)user_data;
    GError             *error = NULL;

    while (g_atomic_int_get(&self->streaming))
    {
        ContainerEventStream *stream;
        gchar                *line;
        const gchar      *events_path =
            "/v4.0.0/libpod/events?stream=true"
            "&filters=%7B%22type%22%3A%5B%22container%22%2C%22image%22%2C%22network%22%5D%7D";

        /*
         * A named connection is resolved inside container_open_stream(),
         * under the endpoint lock, by whichever request comes first --
         * this thread's or a handler's.  Resolving it here, unlocked,
         * freed socket_path under the handlers' feet (VENTURE #820).
         */

        stream = container_http_stream(self, events_path, &error);
        if (stream == NULL)
        {
            /*
             * The connect or the header read failed -- and when the
             * module is stopping, failing is exactly what they do: stop()
             * cancels stream_cancel, so the read comes back NULL with a
             * G_IO_ERROR_CANCELLED set.  Leaving here without releasing
             * it leaked one GError on every shutdown that caught the
             * thread before the body, which is any podman slow to answer.
             */
            if (!g_atomic_int_get(&self->streaming))
            {
                g_clear_error(&error);
                break;
            }
            g_info("ContainerModule: stream connect failed: %s",
                   error != NULL ? error->message : "unknown");
            g_clear_error(&error);
            goto reconnect;
        }

        g_atomic_int_set(&self->connected, TRUE);
        self->reconnect_count = 0;

        for (;;)
        {
            if (!g_atomic_int_get(&self->streaming))
                break;

            line = container_event_stream_next_line(stream,
                                                    self->stream_cancel,
                                                    &error);
            if (line == NULL)
                break;

            parse_and_emit_event(self, line);
            g_free(line);
        }

        g_clear_error(&error);
        container_event_stream_free(stream);
        g_atomic_int_set(&self->connected, FALSE);

        if (!g_atomic_int_get(&self->streaming))
            break;

reconnect:
        self->reconnect_count++;

        if (self->max_reconnects > 0 &&
            self->reconnect_count > self->max_reconnects)
        {
            g_info("ContainerModule: max reconnects reached (%u), stopping",
                   self->max_reconnects);
            g_atomic_int_set(&self->streaming, FALSE);
            break;
        }

        /*
         * Interruptible, which g_usleep() is not.
         *
         * stop() cancels and then joins -- the comment there already
         * records that the thread parks in a read nothing else can
         * interrupt -- but the backoff between reconnects was a plain
         * sleep, so a cancel arriving during it was not noticed until it
         * had run out.  Stopping the module therefore cost the full
         * reconnect_delay_ms (5 seconds by default), every time, and it
         * is reached by the most ordinary path there is: any podman that
         * closes the event stream sends this thread straight here.
         *
         * Measured against a socket that answers once and hangs up:
         * 5.00s to dispose the module before, and it is the daemon's own
         * shutdown that pays it, per container connection.
         */
        {
            GPollFD cancel_fd;

            if (g_cancellable_make_pollfd(self->stream_cancel, &cancel_fd))
            {
                g_poll(&cancel_fd, 1, (gint)self->reconnect_delay_ms);
                g_cancellable_release_fd(self->stream_cancel);
            }
            else
            {
                /*
                 * Out of file descriptors, which is the only way that
                 * fails.  Sleeping is worse than not waiting at all --
                 * a reconnect storm against a podman that is down.
                 */
                g_usleep((gulong)self->reconnect_delay_ms * 1000);
            }
        }
    }

    /*
     * Every exit above already releases what it was handed; this is the
     * backstop, so that the next exit somebody adds cannot leak one.
     */
    g_clear_error(&error);

    return NULL;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_container_module_start(PodEventSource  *source,
                            GMainContext    *context,
                            GError         **error)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(source);

    (void)context;
    (void)error;

    if (g_atomic_int_get(&self->streaming))
        return TRUE;

    /*
     * A thread that gave up reconnecting cleared `streaming` and exited,
     * and nothing joined it: stop() returned early on the flag, and this
     * start overwrote the pointer, leaking the GThread (VENTURE #910).
     */
    if (self->stream_thread != NULL)
    {
        g_thread_join(self->stream_thread);
        self->stream_thread = NULL;
    }

    g_atomic_int_set(&self->streaming, TRUE);
    self->reconnect_count = 0;

    /*
     * Fresh each time. A GCancellable stays cancelled once it has been,
     * so reusing the one that stopped the last run would abort the first
     * read of this one.
     */
    g_clear_object(&self->stream_cancel);
    self->stream_cancel = g_cancellable_new();

    self->stream_thread = g_thread_new("container-events",
                                        container_stream_thread_func,
                                        self);
    return TRUE;
}

static void
pod_container_module_stop(PodEventSource *source)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(source);

    /*
     * Keyed on the thread, as dispose() is: the thread clears
     * `streaming` itself when it gives up reconnecting, and returning on
     * the flag left it unjoined (VENTURE #910).
     */
    if (self->stream_thread == NULL)
    {
        g_atomic_int_set(&self->streaming, FALSE);
        return;
    }

    g_atomic_int_set(&self->streaming, FALSE);

    /*
     * Cancel first, then join. The other order is the bug: the thread is
     * parked in a read nothing else can interrupt, so joining before
     * cancelling waits for a wake-up that has not been asked for yet.
     */
    if (self->stream_cancel != NULL)
        g_cancellable_cancel(self->stream_cancel);

    if (self->stream_thread != NULL)
    {
        g_thread_join(self->stream_thread);
        self->stream_thread = NULL;
    }

    g_clear_object(&self->stream_cancel);
}

static PodEventKind
pod_container_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CONTAINER;
}

static const gchar *const *
pod_container_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

/* All container events share the same data fields */
static const PodEventDataFieldInfo container_event_fields[] = {
    { "container_id",   "string", "Container ID (short hash)" },
    { "container_name", "string", "Container name" },
    { "image",          "string", "Container image name" },
    { "action",         "string", "Event action (start, stop, die, etc.)" },
    { "status",         "string", "Container status string" },
    { "message",        "string", "Event message or description" }
};

static const PodEventDataFieldInfo *
pod_container_module_get_event_data_fields(PodEventSource *source,
                                            const gchar    *event_name,
                                            guint          *n_fields)
{
    (void)source;
    (void)event_name;

    /* All container events carry the same fields */
    *n_fields = G_N_ELEMENTS(container_event_fields);
    return container_event_fields;
}

static void
pod_container_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                  = pod_container_module_start;
    iface->stop                   = pod_container_module_stop;
    iface->get_event_kind         = pod_container_module_get_event_kind;
    iface->get_supported_events   = pod_container_module_get_supported_events;
    iface->get_event_data_fields  = pod_container_module_get_event_data_fields;
}

/* ------------------------------------------------------------------ */
/* Handler helpers                                                    */
/* ------------------------------------------------------------------ */

/*
 * Extract the "target" (first positional param) from a handler params variant.
 * The variant may be a tuple or an a{sv} dict.
 */
static const gchar *
handler_get_param_target(GVariant *params)
{
    const gchar *target = NULL;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        g_variant_lookup(params, "target", "&s", &target);
        return target;
    }

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) >= 1)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            target = g_variant_get_string(v0, NULL);
        g_variant_unref(v0);
    }

    return target;
}

/*
 * Extract an optional string param by key from a{sv} or positional index.
 */
static const gchar *
handler_get_param_string(GVariant    *params,
                          const gchar *key,
                          guint        positional_idx)
{
    const gchar *val = NULL;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        g_variant_lookup(params, key, "&s", &val);
        return val;
    }

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > positional_idx)
    {
        GVariant *v = g_variant_get_child_value(params, positional_idx);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            val = g_variant_get_string(v, NULL);
        g_variant_unref(v);
    }

    return val;
}

/*
 * Build a simple result dict with a boolean success flag and container_id.
 */
static GVariant *
build_simple_result(const gchar *key_name,
                     gboolean     success,
                     const gchar *container_id)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    if (container_id != NULL)
        g_variant_builder_add(&rb, "{sv}", "container_id",
                              pod_variant_new_string_lossy(container_id));
    g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key_name),
                          pod_variant_new_string_lossy(success ? "true" : "false"));
    return g_variant_builder_end(&rb);
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                    */
/* ------------------------------------------------------------------ */

static gboolean
handle_start(PodContainerModule *self,
              const gchar        *target,
              GVariant          **result,
              GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  success;
    const gchar *id_str = NULL;

    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("started", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/start", id);

    resp = container_http_post(self, path, NULL, error);
    success = (resp != NULL);

    if (resp != NULL && g_variant_is_of_type(resp, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(resp, "Id", "&s", &id_str);

    if (result != NULL)
        *result = build_simple_result("started", success,
                                      id_str != NULL ? id_str : target);

    if (resp != NULL)
        g_variant_unref(resp);

    return success;
}

static gboolean
handle_stop(PodContainerModule *self,
             const gchar        *target,
             GVariant          **result,
             GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  success;

    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("stopped", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/stop", id);

    resp    = container_http_post(self, path, NULL, error);
    success = (resp != NULL);

    if (result != NULL)
        *result = build_simple_result("stopped", success, target);

    if (resp != NULL)
        g_variant_unref(resp);

    return success;
}

static gboolean
handle_restart(PodContainerModule *self,
                const gchar        *target,
                GVariant          **result,
                GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  success;

    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("restarted", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/restart", id);

    resp    = container_http_post(self, path, NULL, error);
    success = (resp != NULL);

    if (result != NULL)
        *result = build_simple_result("restarted", success, target);

    if (resp != NULL)
        g_variant_unref(resp);

    return success;
}

static gboolean
handle_list(PodContainerModule *self,
             GVariant          **result,
             GError            **error)
{
    GVariant *resp;
    gboolean  ok = FALSE;

    resp = container_http_get(self,
                               "/v4.0.0/libpod/containers/json",
                               error);
    if (resp != NULL)
    {
        GVariantBuilder rb;
        guint           count = 0;
        GString        *names = g_string_new(NULL);
        GString        *ids   = g_string_new(NULL);

        if (g_variant_is_of_type(resp, G_VARIANT_TYPE("av")))
        {
            GVariantIter iter;
            GVariant    *item;

            g_variant_iter_init(&iter, resp);
            while ((item = g_variant_iter_next_value(&iter)) != NULL)
            {
                const gchar *name = NULL;
                const gchar *id   = NULL;

                if (g_variant_is_of_type(item, G_VARIANT_TYPE("v")))
                {
                    GVariant *inner = g_variant_get_variant(item);
                    if (g_variant_is_of_type(inner, G_VARIANT_TYPE("a{sv}")))
                    {
                        g_variant_lookup(inner, "Id", "&s", &id);
                        g_variant_lookup(inner, "Names", "&s", &name);
                    }
                    g_variant_unref(inner);
                }

                if (count > 0)
                {
                    g_string_append_c(names, ',');
                    g_string_append_c(ids, ',');
                }
                g_string_append(names, name != NULL ? name : "");
                g_string_append(ids, id != NULL ? id : "");
                count++;

                g_variant_unref(item);
            }
        }

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        /* _take_: the printf'd string was never freed under _new_. */
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_take_string(
                                  g_strdup_printf("%u", count)));
        g_variant_builder_add(&rb, "{sv}", "names",
                              pod_variant_new_string_lossy(names->str));
        g_variant_builder_add(&rb, "{sv}", "ids",
                              pod_variant_new_string_lossy(ids->str));

        if (result != NULL)
            *result = g_variant_builder_end(&rb);
        else
            g_variant_builder_clear(&rb);

        g_string_free(names, TRUE);
        g_string_free(ids, TRUE);
        g_variant_unref(resp);
        ok = TRUE;
    }
    else if (result != NULL)
    {
        *result = NULL;
    }

    return ok;
}

static gboolean
handle_inspect(PodContainerModule *self,
                const gchar        *target,
                GVariant          **result,
                GError            **error)
{
    GVariant *resp;
    g_autofree gchar *target_part = NULL;
    g_autofree gchar *path = NULL;
    gboolean  ok = FALSE;

    target_part = container_encode_part("target", target, error);
    if (target_part == NULL)
    {
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/json",
                           target_part);

    resp = container_http_get(self, path, error);
    if (resp != NULL)
    {
        GVariantBuilder rb;
        const gchar *id      = NULL;
        const gchar *name    = NULL;
        const gchar *image   = NULL;
        const gchar *status  = NULL;
        const gchar *created = NULL;
        const gchar *finished = NULL;
        GVariant    *state   = NULL;
        gint64       pid     = 0;
        gint64       exit_code = 0;
        gboolean     oom_killed = FALSE;
        g_autofree gchar *pid_str = NULL;
        g_autofree gchar *exit_code_str = NULL;

        if (g_variant_is_of_type(resp, G_VARIANT_TYPE("a{sv}")))
        {
            g_variant_lookup(resp, "Id",      "&s", &id);
            g_variant_lookup(resp, "Name",    "&s", &name);
            g_variant_lookup(resp, "Image",   "&s", &image);
            g_variant_lookup(resp, "Created", "&s", &created);
            g_variant_lookup(resp, "State",   "@a{sv}", &state);
        }

        /*
         * The state lives one level down, in State.Status ("running",
         * "exited", "created", ...).  status was declared, documented
         * and always sent empty, so nothing could ask inspect whether a
         * container was up; callers listed the running containers and
         * looked for the id instead.  state is the same word: the
         * metadata has always advertised both.
         */
        if (state != NULL)
        {
            GVariant *pid_value;
            GVariant *code_value;
            GVariant *oom_value;

            g_variant_lookup(state, "Status", "&s", &status);
            g_variant_lookup(state, "FinishedAt", "&s", &finished);

            /* json-glib deserialises a JSON integer as an int64. */
            pid_value = g_variant_lookup_value(state, "Pid", NULL);
            if (pid_value != NULL)
            {
                if (g_variant_is_of_type(pid_value, G_VARIANT_TYPE_INT64))
                    pid = g_variant_get_int64(pid_value);
                g_variant_unref(pid_value);
            }

            /*
             * State.ExitCode is the main process's last exit status, and
             * State.OOMKilled says the kernel killed it for memory.
             * Without them a caller could see that a container had
             * stopped but not whether it had failed, so a supervisor
             * could not tell a clean exit from a crash.  Both are only
             * meaningful once the container has exited; a running or
             * never-started container reports 0 and false.
             */
            code_value = g_variant_lookup_value(state, "ExitCode", NULL);
            if (code_value != NULL)
            {
                if (g_variant_is_of_type(code_value, G_VARIANT_TYPE_INT64))
                    exit_code = g_variant_get_int64(code_value);
                g_variant_unref(code_value);
            }

            /* json-glib deserialises a JSON boolean as a boolean. */
            oom_value = g_variant_lookup_value(state, "OOMKilled", NULL);
            if (oom_value != NULL)
            {
                if (g_variant_is_of_type(oom_value, G_VARIANT_TYPE_BOOLEAN))
                    oom_killed = g_variant_get_boolean(oom_value);
                g_variant_unref(oom_value);
            }
        }

        /* Strings, as exec's exit_code is: every value here is one. */
        pid_str = g_strdup_printf("%" G_GINT64_FORMAT, pid);
        exit_code_str = g_strdup_printf("%" G_GINT64_FORMAT, exit_code);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "container_id",
                              pod_variant_new_string_lossy(id      != NULL ? id      : target));
        g_variant_builder_add(&rb, "{sv}", "name",
                              pod_variant_new_string_lossy(name    != NULL ? name    : ""));
        g_variant_builder_add(&rb, "{sv}", "image",
                              pod_variant_new_string_lossy(image   != NULL ? image   : ""));
        g_variant_builder_add(&rb, "{sv}", "state",
                              pod_variant_new_string_lossy(status  != NULL ? status  : ""));
        g_variant_builder_add(&rb, "{sv}", "status",
                              pod_variant_new_string_lossy(status  != NULL ? status  : ""));
        g_variant_builder_add(&rb, "{sv}", "pid",
                              pod_variant_new_string_lossy(pid_str));
        g_variant_builder_add(&rb, "{sv}", "created",
                              pod_variant_new_string_lossy(created != NULL ? created : ""));
        g_variant_builder_add(&rb, "{sv}", "exit_code",
                              pod_variant_new_string_lossy(exit_code_str));
        g_variant_builder_add(&rb, "{sv}", "oom_killed",
                              pod_variant_new_string_lossy(oom_killed ? "true" : "false"));
        g_variant_builder_add(&rb, "{sv}", "finished_at",
                              pod_variant_new_string_lossy(finished != NULL ? finished : ""));

        if (result != NULL)
            *result = g_variant_builder_end(&rb);
        else
            g_variant_builder_clear(&rb);

        if (state != NULL)
            g_variant_unref(state);
        g_variant_unref(resp);
        ok = TRUE;
    }
    else if (result != NULL)
    {
        *result = NULL;
    }

    return ok;
}

/*
 * Fetches a container's log.
 *
 * /containers/{id}/logs is not JSON.  It is the same multiplexed stream
 * an exec writes -- an 8-byte frame header per line naming stdout or
 * stderr -- and this handler used to feed it to the JSON parser, which
 * produced an empty dictionary: every container, running or not, had an
 * empty log.  It is read raw now and split the way exec's output is, so
 * the result has exec's shape.  A container started with a TTY writes
 * an unframed log; that lands in stdout whole.
 *
 * @tail is how many lines from the end ("all" for every line; empty or
 * NULL means 100, which is what this always fetched).  @since limits the
 * log to lines written after it, in any form podman's API accepts: an
 * RFC 3339 time, a Unix timestamp or a duration such as "10m".
 */
static gboolean
handle_logs(PodContainerModule *self,
             const gchar        *target,
             const gchar        *tail,
             const gchar        *since,
             GVariant          **result,
             GError            **error)
{
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    g_autofree gchar *since_query = NULL;
    g_autofree gchar *body = NULL;
    gsize       length = 0;
    gint        status;
    GString    *out;
    GString    *err;

    if (result != NULL)
        *result = NULL;

    if (tail == NULL || tail[0] == '\0')
        tail = "100";

    /*
     * Checked rather than escaped: a tail that is not a count is a
     * mistake the caller should hear about, not a query podman answers
     * with a parse error naming its own internals.
     */
    if (g_strcmp0(tail, "all") != 0)
    {
        const gchar *p;

        for (p = tail; *p != '\0'; p++)
        {
            if (!g_ascii_isdigit(*p))
            {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "container: logs tail must be a line count or "
                            "\"all\", not \"%s\"", tail);
                return FALSE;
            }
        }
    }

    if (since != NULL && since[0] != '\0')
    {
        g_autofree gchar *escaped = g_uri_escape_string(since, NULL, TRUE);

        since_query = g_strdup_printf("&since=%s", escaped);
    }

    id = container_encode_part("target", target, error);
    if (id == NULL)
        return FALSE;

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/logs"
                           "?stdout=true&stderr=true&tail=%s%s",
                           id, tail,
                           since_query != NULL ? since_query : "");

    status = container_http_exchange(self, "GET", path, NULL,
                                     &body, &length, error);
    if (status < 0)
        return FALSE;

    if (status >= 400)
    {
        container_set_http_error("GET", path, status, body, error);
        return FALSE;
    }

    out = g_string_new(NULL);
    err = g_string_new(NULL);

    if (body != NULL)
        pod_container_module_demux_stream(body, length, out, err);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "container_id",
                              pod_variant_new_string_lossy(target));
        g_variant_builder_add(&rb, "{sv}", "stdout",
                              pod_variant_new_string_lossy_len(out->str, out->len));
        g_variant_builder_add(&rb, "{sv}", "stderr",
                              pod_variant_new_string_lossy_len(err->str, err->len));
        *result = g_variant_builder_end(&rb);
    }

    g_string_free(out, TRUE);
    g_string_free(err, TRUE);

    return TRUE;
}

/*
 * stats_number:
 * @path: member names, from the outside in, separated by '/'
 *
 * Returns: the number at @path in @stats, or 0 when there is none there
 */
static gdouble
stats_number(GVariant    *stats,
             const gchar *path)
{
    g_auto(GStrv)       names = g_strsplit(path, "/", -1);
    g_autoptr(GVariant) at = g_variant_ref(stats);
    guint               i;

    for (i = 0; names[i] != NULL; i++)
    {
        GVariant *next;

        if (!g_variant_is_of_type(at, G_VARIANT_TYPE_VARDICT))
            return 0.0;
        next = g_variant_lookup_value(at, names[i], NULL);
        if (next == NULL)
            return 0.0;
        g_variant_unref(at);
        at = next;
    }

    /* json-glib deserialises a JSON number as one of these two. */
    if (g_variant_is_of_type(at, G_VARIANT_TYPE_INT64))
        return (gdouble)g_variant_get_int64(at);
    if (g_variant_is_of_type(at, G_VARIANT_TYPE_DOUBLE))
        return g_variant_get_double(at);
    return 0.0;
}

static void
stats_add_number(GVariantBuilder *rb,
                 const gchar     *key,
                 gdouble          value,
                 const gchar     *format)
{
    gchar text[G_ASCII_DTOSTR_BUF_SIZE];

    g_ascii_formatd(text, sizeof(text), format, value);
    g_variant_builder_add(rb, "{sv}", key, g_variant_new_string(text));
}

/*
 * stats_add_fields:
 *
 * podman answers in the Docker API's shape: counters, nested by kind, with
 * the reading before beside them. cpu_percent and memory_percent were
 * looked for as strings at the top, where nothing puts them, so both read
 * "0" for every container and an alert on either never fired; the other
 * documented fields were not sent at all.
 */
static void
stats_add_fields(GVariantBuilder *rb,
                 GVariant        *stats)
{
    g_autoptr(GVariant) networks = NULL;
    g_autoptr(GVariant) blkio = NULL;
    g_autoptr(GVariant) blocks = NULL;
    gdouble cpu;
    gdouble system;
    gdouble before;
    gdouble cpu_percent;
    gdouble usage;
    gdouble limit;
    gdouble rx = 0;
    gdouble tx = 0;
    gdouble read = 0;
    gdouble written = 0;

    if (!g_variant_is_of_type(stats, G_VARIANT_TYPE_VARDICT))
        return;

    /*
     * The share of the machine's CPU time between the two readings, times
     * the CPUs, as `docker stats` counts it: 100 is one CPU busy. Without
     * an earlier reading, podman's own figure.
     */
    cpu    = stats_number(stats, "cpu_stats/cpu_usage/total_usage") -
             stats_number(stats, "precpu_stats/cpu_usage/total_usage");
    before = stats_number(stats, "precpu_stats/system_cpu_usage");
    system = stats_number(stats, "cpu_stats/system_cpu_usage") - before;
    if (before > 0 && system > 0 && cpu >= 0)
        cpu_percent = cpu / system * 100.0 *
                      MAX(stats_number(stats, "cpu_stats/online_cpus"), 1.0);
    else
        cpu_percent = stats_number(stats, "cpu_stats/cpu");

    usage = stats_number(stats, "memory_stats/usage");
    limit = stats_number(stats, "memory_stats/limit");

    networks = g_variant_lookup_value(stats, "networks",
                                      G_VARIANT_TYPE_VARDICT);
    if (networks != NULL)
    {
        GVariantIter  iter;
        const gchar  *name;
        GVariant     *one;

        g_variant_iter_init(&iter, networks);
        while (g_variant_iter_loop(&iter, "{&sv}", &name, &one))
        {
            rx += stats_number(one, "rx_bytes");
            tx += stats_number(one, "tx_bytes");
        }
    }

    /* [{"op": "read", "value": N}, ...]; the case of op has varied. */
    blkio = g_variant_lookup_value(stats, "blkio_stats",
                                   G_VARIANT_TYPE_VARDICT);
    if (blkio != NULL)
        blocks = g_variant_lookup_value(blkio, "io_service_bytes_recursive",
                                        G_VARIANT_TYPE("av"));
    if (blocks != NULL)
    {
        GVariantIter  iter;
        GVariant     *one;

        g_variant_iter_init(&iter, blocks);
        while (g_variant_iter_loop(&iter, "v", &one))
        {
            const gchar *op = NULL;

            if (!g_variant_is_of_type(one, G_VARIANT_TYPE_VARDICT) ||
                !g_variant_lookup(one, "op", "&s", &op))
                continue;
            if (g_ascii_strcasecmp(op, "read") == 0)
                read += stats_number(one, "value");
            else if (g_ascii_strcasecmp(op, "write") == 0)
                written += stats_number(one, "value");
        }
    }

    stats_add_number(rb, "cpu_percent", cpu_percent, "%.2f");
    stats_add_number(rb, "memory_percent",
                     limit > 0 ? usage / limit * 100.0 : 0.0, "%.2f");
    stats_add_number(rb, "memory_usage", usage, "%.0f");
    stats_add_number(rb, "memory_limit", limit, "%.0f");
    stats_add_number(rb, "net_input", rx, "%.0f");
    stats_add_number(rb, "net_output", tx, "%.0f");
    stats_add_number(rb, "block_input", read, "%.0f");
    stats_add_number(rb, "block_output", written, "%.0f");
    stats_add_number(rb, "pids", stats_number(stats, "pids_stats/current"),
                     "%.0f");
}

static gboolean
handle_stats(PodContainerModule *self,
              const gchar        *target,
              GVariant          **result,
              GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  ok = FALSE;

    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/stats?stream=false",
                           id);

    resp = container_http_get(self, path, error);
    if (resp != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        stats_add_fields(&rb, resp);

        if (result != NULL)
            *result = g_variant_builder_end(&rb);
        else
            g_variant_builder_clear(&rb);

        g_variant_unref(resp);
        ok = TRUE;
    }
    else if (result != NULL)
    {
        *result = NULL;
    }

    return ok;
}

/*
 * Splits a Docker multiplexed stream into stdout and stderr.
 *
 * An exec created without a TTY -- which is every exec here -- has its
 * output framed: one byte of stream id, three of padding, four of
 * big-endian length, then the payload.  Handing those bytes to a JSON
 * parser, as this used to, produced nothing at all.
 *
 * A stream that does not look framed is treated as raw and appended to
 * stdout, because an exec against a TTY container is not framed and
 * losing the output again would be the worse failure.
 */
void
pod_container_module_demux_stream(const gchar *data,
                                   gsize        length,
                                   GString     *out,
                                   GString     *err)
{
    gsize offset = 0;

    while (offset + 8 <= length)
    {
        guchar  kind = (guchar)data[offset];
        gsize   size;

        if (kind > 2)
        {
            break;
        }

        size = ((gsize)(guchar)data[offset + 4] << 24) |
               ((gsize)(guchar)data[offset + 5] << 16) |
               ((gsize)(guchar)data[offset + 6] << 8)  |
               ((gsize)(guchar)data[offset + 7]);

        if (offset + 8 + size > length)
        {
            /*
             * A trailing partial frame -- the output was cut, by the
             * size cap or by the stream ending. Its header is whole, so
             * keep the payload that did arrive, on the stream it names.
             * This used to be dropped whenever a complete frame came
             * before it, despite the comment below (VENTURE #910).
             */
            g_string_append_len(kind == 2 ? err : out, data + offset + 8,
                                (gssize)(length - offset - 8));
            return;
        }

        g_string_append_len(kind == 2 ? err : out, data + offset + 8,
                            (gssize)size);
        offset += 8 + size;
    }

    /*
     * Not framed: keep whatever is left as raw stdout. Fewer than eight
     * bytes after complete frames are a header cut short, with no
     * payload to keep.
     */
    if (offset < length && (offset == 0 || length - offset >= 8))
    {
        g_string_append_len(out, data + offset, (gssize)(length - offset));
    }
}

/* How often, and how far apart, a still-running exec is asked again. */
#define CONTAINER_EXEC_SETTLE_TRIES    (10)
#define CONTAINER_EXEC_SETTLE_DELAY_MS (100)

/*
 * One inspect of the exec: whether podman still calls it running and,
 * if it said, the exit code. FALSE with @error set when podman did not
 * answer usably.
 */
static gboolean
container_exec_inspect(PodContainerModule *self,
                       const gchar        *path,
                       gboolean           *running,
                       gboolean           *found,
                       gint               *code_out,
                       GError            **error)
{
    g_autofree gchar *body = NULL;
    JsonParser  *parser;
    gint         status;

    *running = FALSE;
    *found   = FALSE;

    status = container_http_exchange(self, "GET", path, NULL, &body, NULL,
                                     error);
    if (status < 0)
    {
        g_prefix_error(error, "container: could not read the exec's exit "
                       "code: ");
        return FALSE;
    }

    if (status < 200 || status >= 300 || body == NULL)
    {
        container_set_http_error("GET", path, status, body, error);
        return FALSE;
    }

    parser = json_parser_new();

    if (json_parser_load_from_data(parser, body, -1, NULL))
    {
        JsonNode *root = json_parser_get_root(parser);

        if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
        {
            JsonObject *obj = json_node_get_object(root);

            if (json_object_has_member(obj, "Running"))
            {
                *running = json_object_get_boolean_member(obj, "Running");
            }

            if (json_object_has_member(obj, "ExitCode"))
            {
                *code_out = (gint)json_object_get_int_member(obj, "ExitCode");
                *found = TRUE;
            }
        }
    }

    g_object_unref(parser);

    return TRUE;
}

/*
 * Asks podman what an exec actually exited with.
 *
 * The exit code used to be "0" whenever the HTTP call succeeded, which
 * made every failing command look successful -- the one thing a caller
 * runs a command to find out.
 *
 * And then it was whatever ExitCode said, which for an exec that is
 * still running is a 0 nobody has earned: podman reports Running true
 * and ExitCode 0 until the command ends.  The stream read before this
 * now fails rather than ending early, so a running exec should not reach
 * here; this is the second wall, because "it exited 0" is the claim a
 * caller acts on (VENTURE #764).
 *
 * Returns: TRUE with *code_out set when the exec has ended and said how;
 * FALSE with @error set when it has not, or podman would not say.
 */
static gboolean
container_exec_exit_code(PodContainerModule *self,
                          const gchar        *exec_id,
                          gint               *code_out,
                          GError            **error)
{
    g_autofree gchar *path = NULL;
    g_autofree gchar *escaped = NULL;
    gboolean     found = FALSE;
    gboolean     running = FALSE;
    guint        attempt;

    *code_out = -1;

    escaped = container_encode_part("exec id", exec_id, error);
    if (escaped == NULL)
        return FALSE;
    path = g_strdup_printf("/v4.0.0/libpod/exec/%s/json", escaped);

    /*
     * The attach stream closing and podman recording the exit are two
     * events, and an inspect made between them says Running true. That
     * is a command that has finished, failed as "still running" -- so
     * a running answer is asked again, a few times over about a second,
     * before it is believed (VENTURE #910 item 7). A command that really
     * is still running is still refused, just a second later.
     */
    for (attempt = 0; attempt < CONTAINER_EXEC_SETTLE_TRIES; attempt++)
    {
        if (attempt > 0)
            g_usleep(CONTAINER_EXEC_SETTLE_DELAY_MS * 1000);

        *code_out = -1;
        if (!container_exec_inspect(self, path, &running, &found, code_out,
                                    error))
            return FALSE;

        if (!running)
            break;
    }

    if (running)
    {
        *code_out = -1;
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_PENDING,
                            "container: the exec is still running; its "
                            "output so far is not its result");
        return FALSE;
    }

    if (!found)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "container: podman did not say what the exec "
                            "exited with");
        return FALSE;
    }

    return TRUE;
}

static gboolean
handle_exec(PodContainerModule *self,
             const gchar        *target,
             const gchar        *command,
             GVariant          **result,
             GError            **error)
{
    GVariant   *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *create_path = NULL;
    g_autofree gchar *start_path = NULL;
    g_autofree gchar *body = NULL;
    g_autofree gchar *stream_body = NULL;
    g_autoptr(JsonBuilder) builder = json_builder_new();
    g_autoptr(JsonGenerator) generator = json_generator_new();
    g_autoptr(JsonNode) root = NULL;
    GString    *out;
    GString    *err;
    gsize       stream_length = 0;
    g_autofree gchar *exec_id = NULL;
    const gchar *exec_id_ref = NULL;
    gint        status;
    gint        code = -1;
    gboolean    exited;

    /* Step 1: create the exec instance. */
    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("exit_code", FALSE, target);
        return FALSE;
    }

    create_path = g_strdup_printf("/v4.0.0/libpod/containers/%s/exec", id);

    /*
     * Built with json-glib rather than printf.  The command was
     * interpolated straight into a JSON string literal, so a quote or a
     * backslash anywhere in it produced a malformed request that podman
     * rejected with a parse error naming a line nobody wrote.
     */
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "Cmd");
    json_builder_begin_array(builder);
    json_builder_add_string_value(builder, "/bin/sh");
    json_builder_add_string_value(builder, "-c");
    json_builder_add_string_value(builder, command != NULL ? command : "");
    json_builder_end_array(builder);
    json_builder_set_member_name(builder, "AttachStdout");
    json_builder_add_boolean_value(builder, TRUE);
    json_builder_set_member_name(builder, "AttachStderr");
    json_builder_add_boolean_value(builder, TRUE);
    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    body = json_generator_to_data(generator, NULL);

    resp = container_http_post(self, create_path, body, error);

    if (resp != NULL && g_variant_is_of_type(resp, G_VARIANT_TYPE("a{sv}")))
    {
        /*
         * Copied, not borrowed.  "&s" points into the variant, and the
         * variant is released before the exit code is fetched -- reading
         * it there produced a garbage path and a 400 from podman, which
         * looked like the API had changed.
         */
        g_variant_lookup(resp, "Id", "&s", &exec_id_ref);
        exec_id = g_strdup(exec_id_ref);
    }

    if (exec_id == NULL || exec_id[0] == '\0')
    {
        if (resp != NULL)
        {
            g_variant_unref(resp);
        }

        if (result != NULL)
        {
            *result = build_simple_result("exit_code", FALSE, target);
        }

        return FALSE;
    }

    {
        /* podman's own id, but still a string read off a socket. */
        g_autofree gchar *eid = container_encode_part("exec id", exec_id,
                                                      error);

        if (eid == NULL)
        {
            g_variant_unref(resp);
            if (result != NULL)
                *result = build_simple_result("exit_code", FALSE, target);
            return FALSE;
        }

        start_path = g_strdup_printf("/v4.0.0/libpod/exec/%s/start", eid);
    }

    /*
     * Read raw.  podman hijacks the connection for a non-detached exec
     * and streams the output down it; the JSON path would parse it into
     * an empty dictionary and drop every byte.
     */
    status = container_http_exchange(self, "POST", start_path,
                                     "{\"Detach\":false}",
                                     &stream_body, &stream_length, error);

    g_variant_unref(resp);

    if (status < 0)
    {
        /*
         * Most often the request timeout: the command wrote nothing for
         * that long.  Said in those words, because "Socket I/O timed
         * out" reads like podman being down.
         */
        if (error != NULL && *error != NULL &&
            g_error_matches(*error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT))
        {
            g_prefix_error(error, "container: the exec wrote nothing for %u "
                           "seconds (request_timeout_seconds) and may still "
                           "be running: ", self->request_timeout);
        }

        if (result != NULL)
        {
            *result = build_simple_result("exit_code", FALSE, target);
        }

        return FALSE;
    }

    if (status >= 400)
    {
        container_set_http_error("POST", start_path, status, stream_body,
                                 error);

        if (result != NULL)
        {
            *result = build_simple_result("exit_code", FALSE, target);
        }

        return FALSE;
    }

    out = g_string_new(NULL);
    err = g_string_new(NULL);

    if (stream_body != NULL)
    {
        pod_container_module_demux_stream(stream_body, stream_length,
                                          out, err);
    }

    exited = container_exec_exit_code(self, exec_id, &code, error);

    if (result != NULL)
    {
        GVariantBuilder rb;
        g_autofree gchar *code_str = g_strdup_printf("%d", code);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "container_id",
                              pod_variant_new_string_lossy(target));
        g_variant_builder_add(&rb, "{sv}", "exit_code",
                              pod_variant_new_string_lossy(code_str));
        g_variant_builder_add(&rb, "{sv}", "stdout",
                              pod_variant_new_string_lossy_len(out->str, out->len));
        g_variant_builder_add(&rb, "{sv}", "stderr",
                              pod_variant_new_string_lossy_len(err->str, err->len));
        *result = g_variant_builder_end(&rb);
    }

    g_string_free(out, TRUE);
    g_string_free(err, TRUE);

    /*
     * The call succeeded; whether the command did is the exit code's job
     * to say.  Reporting a non-zero exit as a handler failure would make
     * `grep` finding nothing indistinguishable from podman being down.
     * Not knowing the exit code is a different thing: the output is kept
     * in the result, and the failure says why there is no code.
     */
    return exited;
}

/*
 * Checks an SELinux MCS level: exactly "s0:cN" or "s0:cN,cM".
 *
 * N and M are decimal in 0..1023 with no leading zeros ("c0" is the only
 * zero form), and N < M when two categories are given.  Nothing else is
 * accepted -- no sensitivity other than s0, no "disable", no "type:" or
 * "user:" label options -- because the parameter sets the level and
 * nothing else.
 */
static gboolean
container_selinux_level_valid(const gchar *level)
{
    const gchar *p;
    gint         cat[2];
    gint         n_cat = 0;

    if (level == NULL || !g_str_has_prefix(level, "s0:"))
        return FALSE;

    p = level + 3;

    while (TRUE)
    {
        gint value = 0;
        gint digits = 0;

        if (*p != 'c')
            return FALSE;
        p++;

        /* No leading zeros: "c0" is fine, "c01" is not. */
        if (*p == '0' && g_ascii_isdigit(p[1]))
            return FALSE;

        while (g_ascii_isdigit(*p))
        {
            value = value * 10 + (*p - '0');
            digits++;
            p++;
            if (digits > 4 || value > 1023)
                return FALSE;
        }

        if (digits == 0)
            return FALSE;

        cat[n_cat++] = value;

        if (*p == '\0')
            break;

        /* A comma may follow only the first category. */
        if (*p != ',' || n_cat >= 2)
            return FALSE;
        p++;
    }

    if (n_cat == 2 && cat[0] >= cat[1])
        return FALSE;

    return TRUE;
}

/*
 * Builds the libpod SpecGenerator JSON for a container create.
 *
 * The env, ports and mounts parameters used to be declared and then thrown
 * away -- handle_create() read them into locals and cast them to void.  The
 * introspection metadata advertised them, so anything generating tool
 * schemas from this module (an MCP server, an AI tool definition) offered
 * three parameters that silently did nothing.
 *
 * @env, @ports and @mounts are JSON, because that is what the declared
 * parameter type says and because a container can want an arbitrary number
 * of each:
 *
 *   env:    {"KEY": "value", ...}
 *   ports:  [{"container_port": 8080, "host_port": 18080,
 *             "protocol": "tcp", "host_ip": "127.0.0.1"}, ...]
 *   mounts: [{"source": "/host/path", "destination": "/in/container",
 *             "type": "bind", "read_only": false, "relabel": "shared"},
 *            {"type": "tmpfs", "destination": "/scratch", "size": "512M"},
 *            {"type": "volume", "source": "myvol", "destination": "/data"}]
 *
 * relabel is "shared" or "private", becoming the SELinux mount options z
 * and Z.  It matters on Fedora Silverblue and friends, where an unlabelled
 * bind mount is visible inside the container but every access is denied --
 * which reads like a permissions bug rather than a labelling one.
 */
static void
spec_add_mount(JsonBuilder *builder, JsonObject *mount)
{
    const gchar *type = json_object_has_member(mount, "type")
                        ? json_object_get_string_member(mount, "type")
                        : "bind";
    const gchar *source = json_object_has_member(mount, "source")
                          ? json_object_get_string_member(mount, "source")
                          : NULL;
    const gchar *destination = json_object_has_member(mount, "destination")
                               ? json_object_get_string_member(mount, "destination")
                               : NULL;
    gboolean read_only = json_object_has_member(mount, "read_only")
                         ? json_object_get_boolean_member(mount, "read_only")
                         : FALSE;
    const gchar *relabel = json_object_has_member(mount, "relabel")
                           ? json_object_get_string_member(mount, "relabel")
                           : NULL;

    if (destination == NULL)
        return;

    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "destination");
    json_builder_add_string_value(builder, destination);

    json_builder_set_member_name(builder, "type");
    json_builder_add_string_value(builder, type);

    if (source != NULL)
    {
        json_builder_set_member_name(builder, "source");
        json_builder_add_string_value(builder, source);
    }

    json_builder_set_member_name(builder, "options");
    json_builder_begin_array(builder);

    json_builder_add_string_value(builder, read_only ? "ro" : "rw");

    if (g_strcmp0(relabel, "shared") == 0)
        json_builder_add_string_value(builder, "z");
    else if (g_strcmp0(relabel, "private") == 0)
        json_builder_add_string_value(builder, "Z");

    if (g_strcmp0(type, "tmpfs") == 0 &&
        json_object_has_member(mount, "size"))
    {
        g_autofree gchar *size_opt =
            g_strdup_printf("size=%s",
                            json_object_get_string_member(mount, "size"));
        json_builder_add_string_value(builder, size_opt);
    }

    json_builder_end_array(builder);
    json_builder_end_object(builder);
}

/*
 * @volumes_json, a JSON array of {source, destination, read_only}, as the
 * create spec's "volumes": podman's named volumes, which it creates when
 * they do not exist yet. They are a list of their own there, beside
 * "mounts".
 */
static gboolean
spec_add_volumes(JsonBuilder  *builder,
                 const gchar  *volumes_json,
                 GError      **error)
{
    g_autoptr(JsonParser) parser = json_parser_new();
    JsonNode  *node;
    JsonArray *array;
    guint      i;

    if (!json_parser_load_from_data(parser, volumes_json, -1, error))
    {
        g_prefix_error(error, "container create: volumes is not valid JSON: ");
        return FALSE;
    }

    node = json_parser_get_root(parser);
    if (node == NULL || !JSON_NODE_HOLDS_ARRAY(node))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                    "container create: volumes must be a JSON array");
        return FALSE;
    }

    array = json_node_get_array(node);
    json_builder_set_member_name(builder, "volumes");
    json_builder_begin_array(builder);

    for (i = 0; i < json_array_get_length(array); i++)
    {
        JsonNode    *element = json_array_get_element(array, i);
        JsonObject  *volume = JSON_NODE_HOLDS_OBJECT(element)
                              ? json_node_get_object(element) : NULL;
        const gchar *source = NULL;
        const gchar *destination = NULL;

        if (volume != NULL)
        {
            source = json_object_get_string_member_with_default(
                volume, "source", NULL);
            destination = json_object_get_string_member_with_default(
                volume, "destination", NULL);
        }
        if (source == NULL || destination == NULL)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                        "container create: volume %u needs a source (the "
                        "volume's name) and a destination", i);
            return FALSE;
        }

        json_builder_begin_object(builder);
        json_builder_set_member_name(builder, "Name");
        json_builder_add_string_value(builder, source);
        json_builder_set_member_name(builder, "Dest");
        json_builder_add_string_value(builder, destination);
        json_builder_set_member_name(builder, "Options");
        json_builder_begin_array(builder);
        json_builder_add_string_value(
            builder,
            json_object_get_boolean_member_with_default(volume, "read_only",
                                                        FALSE)
            ? "ro" : "rw");
        json_builder_end_array(builder);
        json_builder_end_object(builder);
    }

    json_builder_end_array(builder);
    return TRUE;
}

static gchar *
container_build_create_spec(const gchar  *image,
                            const gchar  *name,
                            const gchar  *env_json,
                            const gchar  *ports_json,
                            const gchar  *volumes_json,
                            const gchar  *mounts_json,
                            const gchar  *command_json,
                            const gchar  *selinux_level,
                            gboolean      init,
                            const gchar  *seccomp_profile,
                            GError      **error)
{
    g_autoptr(JsonBuilder) builder = NULL;
    g_autoptr(JsonGenerator) generator = NULL;
    g_autoptr(JsonNode) root = NULL;

    /*
     * Validate the SELinux level before anything is built.  Empty is the
     * same as unset: podman picks a random MCS pair.
     */
    if (selinux_level != NULL && selinux_level[0] != '\0' &&
        !container_selinux_level_valid(selinux_level))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "container create: selinux_level '%s' is not an MCS "
                    "level like s0:c100,c200", selinux_level);
        return NULL;
    }

    /* podman's service opens it, from a directory that is not ours. */
    if (seccomp_profile != NULL && seccomp_profile[0] != '\0' &&
        !g_path_is_absolute(seccomp_profile))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "container create: seccomp_profile '%s' is not an "
                    "absolute path", seccomp_profile);
        return NULL;
    }

    builder = json_builder_new();

    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "image");
    json_builder_add_string_value(builder, image != NULL ? image : "");

    if (name != NULL && name[0] != '\0')
    {
        json_builder_set_member_name(builder, "name");
        json_builder_add_string_value(builder, name);
    }

    /*
     * The command the container runs.
     *
     * Without one the image's own entrypoint runs, and for a plain base
     * image that means the container exits the moment it starts -- which
     * is fine for a batch job and useless for anything that wants to exec
     * into it later.
     */
    if (command_json != NULL && command_json[0] != '\0')
    {
        g_autoptr(JsonParser) parser = json_parser_new();

        if (!json_parser_load_from_data(parser, command_json, -1, error))
        {
            g_prefix_error(error,
                           "container create: command is not valid JSON: ");
            return NULL;
        }

        json_builder_set_member_name(builder, "command");
        json_builder_add_value(builder,
                               json_node_copy(json_parser_get_root(parser)));
    }

    if (env_json != NULL && env_json[0] != '\0')
    {
        g_autoptr(JsonParser) parser = json_parser_new();

        if (!json_parser_load_from_data(parser, env_json, -1, error))
        {
            g_prefix_error(error, "container create: env is not valid JSON: ");
            return NULL;
        }

        json_builder_set_member_name(builder, "env");
        json_builder_add_value(builder,
                               json_node_copy(json_parser_get_root(parser)));
    }

    if (ports_json != NULL && ports_json[0] != '\0')
    {
        g_autoptr(JsonParser) parser = json_parser_new();

        if (!json_parser_load_from_data(parser, ports_json, -1, error))
        {
            g_prefix_error(error, "container create: ports is not valid JSON: ");
            return NULL;
        }

        json_builder_set_member_name(builder, "portmappings");
        json_builder_add_value(builder,
                               json_node_copy(json_parser_get_root(parser)));
    }

    if (volumes_json != NULL && volumes_json[0] != '\0' &&
        !spec_add_volumes(builder, volumes_json, error))
        return NULL;

    if (mounts_json != NULL && mounts_json[0] != '\0')
    {
        g_autoptr(JsonParser) parser = json_parser_new();
        JsonNode *node;
        JsonArray *array;
        guint i;

        if (!json_parser_load_from_data(parser, mounts_json, -1, error))
        {
            g_prefix_error(error, "container create: mounts is not valid JSON: ");
            return NULL;
        }

        node = json_parser_get_root(parser);
        if (node == NULL || !JSON_NODE_HOLDS_ARRAY(node))
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                        "container create: mounts must be a JSON array");
            return NULL;
        }

        array = json_node_get_array(node);

        json_builder_set_member_name(builder, "mounts");
        json_builder_begin_array(builder);

        for (i = 0; i < json_array_get_length(array); i++)
        {
            JsonObject *mount = json_array_get_object_element(array, i);

            if (mount != NULL)
                spec_add_mount(builder, mount);
        }

        json_builder_end_array(builder);
    }

    /*
     * Pin the SELinux MCS level so containers sharing a writable bind
     * mount can read each other's files.  Only "level:" is ever emitted.
     */
    if (selinux_level != NULL && selinux_level[0] != '\0')
    {
        g_autofree gchar *opt = g_strdup_printf("level:%s", selinux_level);

        json_builder_set_member_name(builder, "selinux_opts");
        json_builder_begin_array(builder);
        json_builder_add_string_value(builder, opt);
        json_builder_end_array(builder);
    }

    /*
     * Run podman's init (catatonit) as PID 1 so orphaned children are
     * reaped.  False is the same as unset: the key is left out, which
     * is the spec a create without init already produced.
     */
    if (init)
    {
        json_builder_set_member_name(builder, "init");
        json_builder_add_boolean_value(builder, TRUE);
    }

    /* The system calls it may make; unset is podman's own filter. */
    if (seccomp_profile != NULL && seccomp_profile[0] != '\0')
    {
        json_builder_set_member_name(builder, "seccomp_profile_path");
        json_builder_add_string_value(builder, seccomp_profile);
    }

    json_builder_end_object(builder);

    root = json_builder_get_root(builder);
    generator = json_generator_new();
    json_generator_set_root(generator, root);

    return json_generator_to_data(generator, NULL);
}

gchar *
pod_container_module_build_create_spec(const gchar  *image,
                                       const gchar  *name,
                                       const gchar  *env_json,
                                       const gchar  *ports_json,
                                       const gchar  *mounts_json,
                                       const gchar  *command_json,
                                       const gchar  *selinux_level,
                                       gboolean      init,
                                       GError      **error)
{
    return container_build_create_spec(image, name, env_json, ports_json,
                                       NULL, mounts_json, command_json,
                                       selinux_level, init, NULL, error);
}

static gboolean
handle_create(PodContainerModule *self,
               const gchar        *image,
               GVariant           *params,
               GVariant          **result,
               GError            **error)
{
    GVariant  *resp;
    g_autofree gchar *body = NULL;
    /* Positions as create_params declares them: named DSL arguments are
     * put in that order too, so one that is off by one is off for both. */
    const gchar *name   = handler_get_param_string(params, "name",    1);
    const gchar *env    = handler_get_param_string(params, "env",    2);
    const gchar *ports  = handler_get_param_string(params, "ports",    3);
    const gchar *volumes = handler_get_param_string(params, "volumes", 4);
    const gchar *mounts = handler_get_param_string(params, "mounts",  5);
    const gchar *command = handler_get_param_string(params, "command", 6);
    const gchar *selinux_level =
        handler_get_param_string(params, "selinux_level", 7);
    /*
     * Same reader the rest of the engine uses for a boolean handler
     * param: a real boolean, or the strings "true"/"false", "yes"/"no"
     * and "1"/"0".  Absent stays false, and false emits no key.
     */
    gboolean    init = pod_params_get_boolean(params, "init", 8, FALSE);
    const gchar *seccomp_profile =
        handler_get_param_string(params, "seccomp_profile", 9);
    gboolean    ok;
    const gchar *id_str = NULL;

    body = container_build_create_spec(image, name, env, ports, volumes,
                                       mounts, command, selinux_level, init,
                                       seccomp_profile, error);
    if (body == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("created", FALSE, "");
        return FALSE;
    }

    resp = container_http_post(self,
                                "/v4.0.0/libpod/containers/create",
                                body, error);

    ok = (resp != NULL);

    if (resp != NULL && g_variant_is_of_type(resp, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(resp, "Id", "&s", &id_str);

    if (result != NULL)
        *result = build_simple_result("created", ok,
                                      id_str != NULL ? id_str : "");

    if (resp != NULL)
        g_variant_unref(resp);

    return ok;
}

static gboolean
handle_kill(PodContainerModule *self,
             const gchar        *target,
             const gchar        *signal,
             GVariant          **result,
             GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  ok;

    g_autofree gchar *sig = NULL;

    id  = container_encode_part("target", target, error);
    sig = (id != NULL)
          ? container_encode_part("signal",
                                  (signal != NULL && signal[0] != '\0')
                                  ? signal : "SIGKILL",
                                  error)
          : NULL;
    if (sig == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("killed", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/kill?signal=%s",
                           id, sig);

    resp = container_http_post(self, path, NULL, error);
    ok   = (resp != NULL);

    if (result != NULL)
        *result = build_simple_result("killed", ok, target);

    if (resp != NULL)
        g_variant_unref(resp);

    return ok;
}

static gboolean
handle_pause(PodContainerModule *self,
              const gchar        *target,
              GVariant          **result,
              GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  ok;

    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("paused", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/pause", id);

    resp = container_http_post(self, path, NULL, error);
    ok   = (resp != NULL);

    if (result != NULL)
        *result = build_simple_result("paused", ok, target);

    if (resp != NULL)
        g_variant_unref(resp);

    return ok;
}

static gboolean
handle_unpause(PodContainerModule *self,
                const gchar        *target,
                GVariant          **result,
                GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  ok;

    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("unpaused", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s/unpause", id);

    resp = container_http_post(self, path, NULL, error);
    ok   = (resp != NULL);

    if (result != NULL)
        *result = build_simple_result("unpaused", ok, target);

    if (resp != NULL)
        g_variant_unref(resp);

    return ok;
}

/*
 * container_pull_outcome:
 * @body: (nullable): what /libpod/images/pull answered with HTTP 200
 * @out_id: (out) (optional) (transfer full): the pulled image's id
 * @error: set when the pull failed
 *
 * The pull endpoint answers 200 before it knows how the pull will go and
 * then streams one JSON object per line: progress, then either the
 * image's id or {"error": "..."}. The body went to the single-document
 * JSON reader, failed to parse (several objects), and the failure became
 * an empty dictionary and "pulled": a pull refused for an unknown
 * manifest, a missing credential or an unreachable registry was
 * reported as a success, and the create that followed said "no such
 * image" instead (VENTURE #895).
 *
 * Each line is read on its own. Any object with a non-empty "error" is
 * a failure carrying that text; a line that is not a JSON object is a
 * failure too (an unreadable answer is not a yes); so is an answer with
 * no objects at all, or none naming an image.
 *
 * Returns: %TRUE when the pull reported an image and no error
 */
static gboolean
container_pull_outcome(const gchar  *body,
                       gchar       **out_id,
                       GError      **error)
{
    g_auto(GStrv)     lines = NULL;
    g_autofree gchar *id = NULL;
    gboolean          named = FALSE;
    guint             i;

    if (out_id != NULL)
        *out_id = NULL;

    lines = g_strsplit(body != NULL ? body : "", "\n", -1);

    for (i = 0; lines[i] != NULL; i++)
    {
        g_autoptr(JsonParser) parser = NULL;
        gchar      *line = g_strstrip(lines[i]);
        JsonNode   *root;
        JsonObject *obj;

        if (line[0] == '\0')
            continue;

        parser = json_parser_new();
        if (!json_parser_load_from_data(parser, line, -1, NULL) ||
            (root = json_parser_get_root(parser)) == NULL ||
            !JSON_NODE_HOLDS_OBJECT(root) ||
            (obj = json_node_get_object(root)) == NULL)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                        "container: pull answered with something that is "
                        "not a JSON object: %.200s", line);
            return FALSE;
        }

        if (json_object_has_member(obj, "error"))
        {
            JsonNode    *err = json_object_get_member(obj, "error");
            const gchar *text = NULL;

            if (JSON_NODE_HOLDS_VALUE(err) &&
                json_node_get_value_type(err) == G_TYPE_STRING)
                text = json_node_get_string(err);

            if (text != NULL && text[0] != '\0')
            {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "container: pull failed: %s", text);
                return FALSE;
            }
        }

        if (json_object_has_member(obj, "id"))
        {
            JsonNode *idn = json_object_get_member(obj, "id");

            if (JSON_NODE_HOLDS_VALUE(idn) &&
                json_node_get_value_type(idn) == G_TYPE_STRING &&
                json_node_get_string(idn)[0] != '\0')
            {
                g_free(id);
                id = g_strdup(json_node_get_string(idn));
                named = TRUE;
            }
        }
        if (json_object_has_member(obj, "images"))
            named = TRUE;
    }

    if (!named)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "container: pull ended without naming an image");
        return FALSE;
    }

    if (out_id != NULL)
        *out_id = g_steal_pointer(&id);

    return TRUE;
}

static gboolean
handle_pull(PodContainerModule *self,
             const gchar        *image,
             GVariant          **result,
             GError            **error)
{
    GVariant *resp;
    gchar    *path;
    g_autofree gchar *ref = NULL;
    gboolean  ok;

    ref = container_encode_part("image", image, error);
    if (ref == NULL)
    {
        resp = NULL;
        ok   = FALSE;
    }
    else
    {
        g_autofree gchar *body = NULL;

        path = g_strdup_printf("/v4.0.0/libpod/images/pull?reference=%s",
                               ref);
        ok = container_http_request_text(self, "POST", path, NULL, &body,
                                         error) &&
             container_pull_outcome(body, NULL, error);
        g_free(path);
        resp = NULL;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "image",
                              pod_variant_new_string_lossy(image != NULL ? image : ""));
        g_variant_builder_add(&rb, "{sv}", "pulled",
                              pod_variant_new_string_lossy(ok ? "true" : "false"));
        *result = g_variant_builder_end(&rb);
    }

    if (resp != NULL)
        g_variant_unref(resp);

    return ok;
}

static gboolean
handle_remove(PodContainerModule *self,
               const gchar        *target,
               gboolean            force,
               GVariant          **result,
               GError            **error)
{
    GVariant *resp;
    g_autofree gchar *id = NULL;
    g_autofree gchar *path = NULL;
    gboolean  ok;

    /*
     * force is passed on rather than dropped.  podman refuses to remove
     * a running container without it, so remove was usable only on one
     * that had already been stopped -- and a caller that wanted the
     * container gone had no way to say so.
     */
    id = container_encode_part("target", target, error);
    if (id == NULL)
    {
        if (result != NULL)
            *result = build_simple_result("removed", FALSE, target);
        return FALSE;
    }

    path = g_strdup_printf("/v4.0.0/libpod/containers/%s%s", id,
                           force ? "?force=true" : "");

    resp = container_http_delete(self, path, error);
    ok   = (resp != NULL);

    if (result != NULL)
        *result = build_simple_result("removed", ok, target);

    if (resp != NULL)
        g_variant_unref(resp);

    return ok;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

/*
 * Folds a failure's reason into the result the caller reads.
 *
 * Every handler here takes a GError and fills it in, and handle_event()
 * used to end with g_clear_error() -- so a caller could tell that a
 * create had failed but never why, which is the only part worth knowing.
 * "container create failed: no reason given" was a real message a real
 * user saw.
 *
 * The result dictionary is rebuilt rather than appended to because a
 * GVariant is immutable; any keys the handler already set are kept.
 */
static void
result_add_error(
    GVariant     **result,
    const gchar   *message
){
    GVariantBuilder rb;

    if (result == NULL || message == NULL)
    {
        return;
    }

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

    if (*result != NULL)
    {
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *value;

        g_variant_iter_init(&iter, *result);

        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            if (g_strcmp0(key, "error") != 0)
            {
                g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key), value);
            }

            g_variant_unref(value);
        }

        g_variant_unref(*result);
    }

    g_variant_builder_add(&rb, "{sv}", "error",
                          pod_variant_new_string_lossy(message));

    *result = g_variant_builder_end(&rb);
}

/*
 * The single exit for handle_event: report the reason, then release it.
 */
static gboolean
handler_finish(
    gboolean    ok,
    GError    **error,
    GVariant  **result
){
    if (!ok)
    {
        result_add_error(result,
                         (error != NULL && *error != NULL)
                         ? (*error)->message
                         : "the container backend gave no reason");
    }

    g_clear_error(error);

    return ok;
}

static gboolean
pod_container_module_handle_event(PodEventHandler  *handler,
                                   const gchar      *event_name,
                                   GVariant         *event_data,
                                   GVariant         *params,
                                   GVariant        **result)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(handler);
    GError             *error = NULL;
    const gchar        *target;
    gboolean            ok = FALSE;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    /* "list" and "pull" and "create" don't need a target */
    if (g_strcmp0(event_name, "list") == 0)
    {
        return handler_finish(handle_list(self, result, &error),
                              &error, result);
    }

    if (g_strcmp0(event_name, "pull") == 0)
    {
        const gchar *image = handler_get_param_target(params);
        if (image == NULL || image[0] == '\0')
        {
            if (result != NULL)
                *result = NULL;
            result_add_error(result, "pull needs an image to pull");
            return FALSE;
        }
        return handler_finish(handle_pull(self, image, result, &error),
                              &error, result);
    }

    if (g_strcmp0(event_name, "create") == 0)
    {
        const gchar *image = handler_get_param_target(params);
        if (image == NULL || image[0] == '\0')
        {
            if (result != NULL)
                *result = NULL;
            result_add_error(result, "create needs an image to create from");
            return FALSE;
        }
        return handler_finish(
            handle_create(self, image, params, result, &error),
            &error, result);
    }

    /* All other handlers require a target */
    target = handler_get_param_target(params);
    if (target == NULL || target[0] == '\0')
    {
        g_info("ContainerModule: %s requires a target parameter", event_name);
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing target parameter"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (g_strcmp0(event_name, "start") == 0)
        ok = handle_start(self, target, result, &error);
    else if (g_strcmp0(event_name, "stop") == 0)
        ok = handle_stop(self, target, result, &error);
    else if (g_strcmp0(event_name, "restart") == 0)
        ok = handle_restart(self, target, result, &error);
    else if (g_strcmp0(event_name, "inspect") == 0)
        ok = handle_inspect(self, target, result, &error);
    else if (g_strcmp0(event_name, "logs") == 0)
    {
        const gchar *tail  = handler_get_param_string(params, "tail", 1);
        const gchar *since = handler_get_param_string(params, "since", 2);

        ok = handle_logs(self, target, tail, since, result, &error);
    }
    else if (g_strcmp0(event_name, "stats") == 0)
        ok = handle_stats(self, target, result, &error);
    else if (g_strcmp0(event_name, "exec") == 0)
    {
        const gchar *command = handler_get_param_string(params, "command", 1);
        ok = handle_exec(self, target, command, result, &error);
    }
    else if (g_strcmp0(event_name, "kill") == 0)
    {
        const gchar *signal = handler_get_param_string(params, "signal", 1);
        ok = handle_kill(self, target, signal, result, &error);
    }
    else if (g_strcmp0(event_name, "pause") == 0)
        ok = handle_pause(self, target, result, &error);
    else if (g_strcmp0(event_name, "unpause") == 0)
        ok = handle_unpause(self, target, result, &error);
    else if (g_strcmp0(event_name, "remove") == 0)
    {
        const gchar *force = handler_get_param_string(params, "force", 1);

        ok = handle_remove(self, target,
                            force != NULL &&
                            (g_ascii_strcasecmp(force, "true") == 0 ||
                             g_strcmp0(force, "1") == 0),
                            result, &error);
    }
    else
    {
        g_info("ContainerModule: unsupported handler '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        g_set_error(&error, POD_ERROR, POD_ERROR_DSL_UNKNOWN_EVENT,
                    "the container module has no '%s' action", event_name);
    }

    return handler_finish(ok, &error, result);
}

static const gchar *const *
pod_container_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_container_module_get_handler_params(PodEventHandler *self,
                                         const gchar     *handler_name,
                                         guint           *n_params)
{
    static const PodHandlerParamInfo start_params[] = {
        { "target", "string", "Container name or ID to start", TRUE }
    };
    static const PodHandlerParamInfo stop_params[] = {
        { "target", "string", "Container name or ID to stop", TRUE }
    };
    static const PodHandlerParamInfo restart_params[] = {
        { "target", "string", "Container name or ID to restart", TRUE }
    };
    static const PodHandlerParamInfo list_params[] = {
        { "filters", "string", "JSON filters (optional)", FALSE }
    };
    static const PodHandlerParamInfo inspect_params[] = {
        { "target", "string", "Container name or ID to inspect", TRUE }
    };
    static const PodHandlerParamInfo logs_params[] = {
        { "target", "string", "Container name or ID", TRUE  },
        { "tail",   "string", "Lines from the end: a count or \"all\" "
                              "(default 100)",                  FALSE },
        { "since",  "string", "Only lines after this: RFC 3339 time, "
                              "Unix timestamp or duration (\"10m\")",
                                                                FALSE }
    };
    static const PodHandlerParamInfo stats_params[] = {
        { "target", "string", "Container name or ID", TRUE }
    };
    static const PodHandlerParamInfo exec_params[] = {
        { "target",  "string", "Container name or ID",         TRUE  },
        { "command", "string", "Shell command to execute",      TRUE  }
    };
    static const PodHandlerParamInfo create_params[] = {
        { "image",   "string", "Image name to create from",    TRUE  },
        { "name",    "string", "Container name",               FALSE },
        { "env",     "string", "Environment variables (JSON)", FALSE },
        { "ports",   "string", "Port mappings (JSON)",         FALSE },
        { "volumes", "string", "Named volumes (JSON array of "
                               "{source,destination,read_only})",
                                                                FALSE },
        { "mounts",  "string", "Mounts (JSON array of "
                               "{source,destination,type,read_only,relabel,size})",
                                                                FALSE },
        { "command", "string", "Command to run (JSON array of strings); "
                               "the image entrypoint runs when omitted",
                                                                FALSE },
        { "selinux_level", "string", "SELinux MCS level such as "
                               "s0:c100,c200, so containers sharing a "
                               "writable mount can read each other's files; "
                               "podman picks a random pair when omitted",
                                                                FALSE },
        { "init", "boolean", "Run podman's init (catatonit) as PID 1 so "
                              "orphaned children are reaped; omitted or "
                              "false leaves the key out of the create spec. "
                              "Needs catatonit on the host",
                                                                FALSE },
        { "seccomp_profile", "string", "Path of a seccomp profile (JSON) on "
                              "the machine podman runs on; podman's own is "
                              "used when omitted",
                                                                FALSE }
    };
    static const PodHandlerParamInfo kill_params[] = {
        { "target", "string", "Container name or ID",          TRUE  },
        { "signal", "string", "Signal name (default SIGKILL)", FALSE }
    };
    static const PodHandlerParamInfo pause_params[] = {
        { "target", "string", "Container name or ID to pause", TRUE }
    };
    static const PodHandlerParamInfo unpause_params[] = {
        { "target", "string", "Container name or ID to unpause", TRUE }
    };
    static const PodHandlerParamInfo pull_params[] = {
        { "image", "string", "Image reference to pull", TRUE }
    };
    static const PodHandlerParamInfo remove_params[] = {
        { "target", "string", "Container name or ID to remove", TRUE },
        { "force",  "string", "\"true\" to remove a running container; "
                              "podman refuses without it", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "start") == 0)
    {
        *n_params = G_N_ELEMENTS(start_params);
        return start_params;
    }
    if (g_strcmp0(handler_name, "stop") == 0)
    {
        *n_params = G_N_ELEMENTS(stop_params);
        return stop_params;
    }
    if (g_strcmp0(handler_name, "restart") == 0)
    {
        *n_params = G_N_ELEMENTS(restart_params);
        return restart_params;
    }
    if (g_strcmp0(handler_name, "list") == 0)
    {
        *n_params = G_N_ELEMENTS(list_params);
        return list_params;
    }
    if (g_strcmp0(handler_name, "inspect") == 0)
    {
        *n_params = G_N_ELEMENTS(inspect_params);
        return inspect_params;
    }
    if (g_strcmp0(handler_name, "logs") == 0)
    {
        *n_params = G_N_ELEMENTS(logs_params);
        return logs_params;
    }
    if (g_strcmp0(handler_name, "stats") == 0)
    {
        *n_params = G_N_ELEMENTS(stats_params);
        return stats_params;
    }
    if (g_strcmp0(handler_name, "exec") == 0)
    {
        *n_params = G_N_ELEMENTS(exec_params);
        return exec_params;
    }
    if (g_strcmp0(handler_name, "create") == 0)
    {
        *n_params = G_N_ELEMENTS(create_params);
        return create_params;
    }
    if (g_strcmp0(handler_name, "kill") == 0)
    {
        *n_params = G_N_ELEMENTS(kill_params);
        return kill_params;
    }
    if (g_strcmp0(handler_name, "pause") == 0)
    {
        *n_params = G_N_ELEMENTS(pause_params);
        return pause_params;
    }
    if (g_strcmp0(handler_name, "unpause") == 0)
    {
        *n_params = G_N_ELEMENTS(unpause_params);
        return unpause_params;
    }
    if (g_strcmp0(handler_name, "pull") == 0)
    {
        *n_params = G_N_ELEMENTS(pull_params);
        return pull_params;
    }
    if (g_strcmp0(handler_name, "remove") == 0)
    {
        *n_params = G_N_ELEMENTS(remove_params);
        return remove_params;
    }

    *n_params = 0;
    return NULL;
}

/* Handler return field definitions */
static const PodHandlerReturnInfo start_return_fields[] = {
    { "container_id", "string", "Container ID" },
    { "started",      "boolean", "Whether start succeeded" }
};
static const PodHandlerReturnInfo stop_return_fields[] = {
    { "container_id", "string", "Container ID" },
    { "stopped",      "boolean", "Whether stop succeeded" }
};
static const PodHandlerReturnInfo restart_return_fields[] = {
    { "container_id", "string", "Container ID" },
    { "restarted",    "boolean", "Whether restart succeeded" }
};
static const PodHandlerReturnInfo list_return_fields[] = {
    { "count", "integer", "Number of containers" },
    { "names", "string",  "Comma-separated container names" },
    { "ids",   "string",  "Comma-separated container IDs" }
};
static const PodHandlerReturnInfo inspect_return_fields[] = {
    { "container_id", "string",  "Container ID" },
    { "name",         "string",  "Container name" },
    { "image",        "string",  "Image name" },
    { "state",        "string",  "Container state (running, exited, etc.)" },
    { "status",       "string",  "Human-readable status" },
    { "pid",          "integer", "Container PID" },
    { "created",      "string",  "Creation timestamp" },
    { "exit_code",    "integer", "Last exit status of the main process "
                                 "(0 while running or never started)" },
    { "oom_killed",   "boolean", "Whether the kernel OOM-killed the "
                                 "main process" },
    { "finished_at",  "string",  "When the main process last exited" }
};
static const PodHandlerReturnInfo logs_return_fields[] = {
    { "container_id", "string", "Container name or ID asked for" },
    { "stdout",       "string", "Standard output lines of the log" },
    { "stderr",       "string", "Standard error lines of the log" }
};
static const PodHandlerReturnInfo stats_return_fields[] = {
    { "cpu_percent",    "string",  "CPU usage percentage" },
    { "memory_percent", "string",  "Memory usage percentage" },
    { "memory_usage",   "string",  "Memory usage (bytes)" },
    { "memory_limit",   "string",  "Memory limit (bytes)" },
    { "net_input",      "string",  "Network input (bytes)" },
    { "net_output",     "string",  "Network output (bytes)" },
    { "block_input",    "string",  "Block I/O input (bytes)" },
    { "block_output",   "string",  "Block I/O output (bytes)" },
    { "pids",           "integer", "Number of PIDs" }
};
static const PodHandlerReturnInfo exec_return_fields[] = {
    { "exit_code", "integer", "Command exit code" },
    { "stdout",    "string",  "Command standard output" },
    { "stderr",    "string",  "Command standard error" }
};
static const PodHandlerReturnInfo create_return_fields[] = {
    { "container_id", "string",  "Created container ID" },
    { "created",      "boolean", "Whether creation succeeded" }
};
static const PodHandlerReturnInfo kill_return_fields[] = {
    { "container_id", "string",  "Container ID" },
    { "killed",       "boolean", "Whether kill succeeded" }
};
static const PodHandlerReturnInfo pause_return_fields[] = {
    { "container_id", "string",  "Container ID" },
    { "paused",       "boolean", "Whether pause succeeded" }
};
static const PodHandlerReturnInfo unpause_return_fields[] = {
    { "container_id", "string",  "Container ID" },
    { "unpaused",     "boolean", "Whether unpause succeeded" }
};
static const PodHandlerReturnInfo pull_return_fields[] = {
    { "image",  "string",  "Pulled image name" },
    { "pulled", "boolean", "Whether pull succeeded" }
};
static const PodHandlerReturnInfo remove_return_fields[] = {
    { "container_id", "string",  "Container ID" },
    { "removed",      "boolean", "Whether removal succeeded" }
};

#define RETURN_FIELDS_CASE(name, arr) \
    if (g_strcmp0(handler_name, #name) == 0) { \
        *n_fields = G_N_ELEMENTS(arr); \
        return arr; \
    }

static const PodHandlerReturnInfo *
pod_container_module_get_handler_return_fields(PodEventHandler *handler,
                                                const gchar     *handler_name,
                                                guint           *n_fields)
{
    (void)handler;

    RETURN_FIELDS_CASE(start,   start_return_fields);
    RETURN_FIELDS_CASE(stop,    stop_return_fields);
    RETURN_FIELDS_CASE(restart, restart_return_fields);
    RETURN_FIELDS_CASE(list,    list_return_fields);
    RETURN_FIELDS_CASE(inspect, inspect_return_fields);
    RETURN_FIELDS_CASE(logs,    logs_return_fields);
    RETURN_FIELDS_CASE(stats,   stats_return_fields);
    RETURN_FIELDS_CASE(exec,    exec_return_fields);
    RETURN_FIELDS_CASE(create,  create_return_fields);
    RETURN_FIELDS_CASE(kill,    kill_return_fields);
    RETURN_FIELDS_CASE(pause,   pause_return_fields);
    RETURN_FIELDS_CASE(unpause, unpause_return_fields);
    RETURN_FIELDS_CASE(pull,    pull_return_fields);
    RETURN_FIELDS_CASE(remove,  remove_return_fields);

    *n_fields = 0;
    return NULL;
}

static void
pod_container_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_container_module_handle_event;
    iface->get_supported_handlers    = pod_container_module_get_supported_handlers;
    iface->get_handler_params        = pod_container_module_get_handler_params;
    iface->get_handler_return_fields = pod_container_module_get_handler_return_fields;
}

/* ------------------------------------------------------------------ */
/* Constructor parameter introspection                                */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo container_constructor_params[] = {
    {
        "connection_uri",
        "string",
        "Docker/Podman connection URI. Supported schemes: unix:// (socket path), "
        "ssh://user@host:port/socket, tcp://host:port, or a Podman named connection. "
        "Defaults to the module-level socket_path when omitted.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_container_module_get_constructor_params(PodModule *self,
                                             guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(container_constructor_params);
    return container_constructor_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_container_module_get_name(PodModule *module)
{
    (void)module;
    return "container";
}

static const gchar *
pod_container_module_get_description(PodModule *module)
{
    (void)module;
    return "Container lifecycle event source and REST API management handler";
}

static const gchar *
pod_container_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  container:\n"
        "    enabled: true\n"
        "    socket_path: \"/run/podman/podman.sock\"\n"
        "    default_connection: \"\"   # Podman named connection (overrides socket_path)\n"
        "    reconnect_delay_ms: 5000\n"
        "    max_reconnects: 0         # 0 = unlimited\n"
        "\n"
        "# Per-pod connection override:\n"
        "#   pod local = container->new();                     # default socket\n"
        "#   pod remote = container->new(\"/run/podman.sock\"); # custom unix socket\n"
        "#   pod ssh = container->new(\"ssh://user@host:22/run/podman/podman.sock\");\n"
        "#   pod tcp = container->new(\"tcp://host:2375\");\n"
        "#   pod named = container->new(\"myconn\");           # Podman named connection\n";
}

static const gchar *
pod_container_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  container:\n"
        "    enabled: true\n"
        "    socket_path: \"/run/podman/podman.sock\"  # default unix socket\n"
        "    default_connection: \"\"                  # Podman named connection\n"
        "    reconnect_delay_ms: 5000                 # event stream reconnect delay\n"
        "    max_reconnects: 0                        # 0 = unlimited\n"
        "\n"
        "  DSL:\n"
        "    container->config(connection_uri: \"unix:///run/podman/podman.sock\");\n"
        "    container->config_from_file(\"/etc/podomation/container.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([connection_uri])   Create a container event source instance\n"
        "    connection_uri (string, optional): Docker/Podman connection URI\n"
        "      Schemes: unix:// (socket path), ssh://user@host:port/socket,\n"
        "               tcp://host:port, or a Podman named connection name.\n"
        "      Default: module-level socket_path config.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_start          Container started\n"
        "  on_stop           Container stopped\n"
        "  on_die            Container died (exited)\n"
        "  on_create         Container created\n"
        "  on_destroy        Container removed\n"
        "  on_health         Health check status changed\n"
        "  on_health_healthy Health check became healthy\n"
        "  on_health_unhealthy Health check became unhealthy\n"
        "  on_oom            Container OOM killed\n"
        "  on_image_pull     Image pulled\n"
        "  on_image_delete   Image deleted\n"
        "  on_network_connect    Network connected\n"
        "  on_network_disconnect Network disconnected\n"
        "\n"
        "  Event data (a{sv}):\n"
        "    container_id (s), container_name (s), image (s),\n"
        "    action (s), status (s), message (s)\n"
        "\n"
        "HANDLERS\n"
        "  start(target)        Start a container\n"
        "  stop(target)         Stop a container\n"
        "  restart(target)      Restart a container\n"
        "  list([filters])      List running containers -> {count, names, ids}\n"
        "  inspect(target)      Inspect container -> {container_id, state, exit_code, ...}\n"
        "  logs(target, tail?, since?)\n"
        "                       Fetch container logs -> {stdout, stderr}\n"
        "  stats(target)        Container stats -> {cpu_percent, memory_percent, ...}\n"
        "  exec(target, cmd)    Execute command -> {exit_code, stdout, stderr}\n"
        "  create(image, ..., selinux_level?, init?, seccomp_profile?)\n"
        "                       Create container -> {container_id, created}\n"
        "                       init: true runs podman's catatonit as PID 1\n"
        "  kill(target, sig)    Send signal (default SIGKILL) -> {container_id, killed}\n"
        "  pause(target)        Pause container -> {container_id, paused}\n"
        "  unpause(target)      Unpause container -> {container_id, unpaused}\n"
        "  pull(image)          Pull image -> {image, pulled}\n"
        "  remove(target)       Remove container -> {container_id, removed}\n"
        "\n"
        "EXAMPLES\n"
        "  pod containers = container->new();\n"
        "  containers->on_start => log->write_info(\"started: {container_name}\");\n"
        "  containers->on_die => container->restart(\"{container_id}\");\n"
        "\n"
        "  # Remote Podman via SSH tunnel\n"
        "  pod remote = container->new(\"ssh://admin@server:22/run/podman/podman.sock\");\n"
        "  remote->on_health_unhealthy => gotify->send_message(\"{container_name}\", \"title: Unhealthy\");\n"
        "\n"
        "NOTES\n"
        "  - Uses Podman/Docker REST API (not subprocess).\n"
        "  - SSH tunnels are spawned automatically for ssh:// URIs.\n"
        "  - Event streaming auto-reconnects on disconnect.\n";
}

static gboolean
pod_container_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_container_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_container_module_configure_impl(PodModule *module,
                                      gpointer   config)
{
    PodContainerModule *self;
    PodConfig          *cfg;
    PodContainerConfig *cc;

    if (config == NULL)
        return;

    self = POD_CONTAINER_MODULE(module);
    cfg  = POD_CONFIG(config);
    cc   = &cfg->modules.container;

    if (cc->socket_path != NULL)
    {
        g_mutex_lock(&self->endpoint_lock);
        g_free(self->socket_path);
        self->socket_path = g_strdup(cc->socket_path);
        g_mutex_unlock(&self->endpoint_lock);
    }

    if (cc->reconnect_delay_ms > 0)
        self->reconnect_delay_ms = (guint)cc->reconnect_delay_ms;

    self->max_reconnects = (guint)cc->max_reconnects;

    if (cc->request_timeout_seconds >= 0)
        self->request_timeout = (guint)cc->request_timeout_seconds;

    /* If a named connection is configured at module level, apply it */
    if (cc->default_connection != NULL && cc->default_connection[0] != '\0')
    {
        g_free(self->connection_uri);
        self->connection_uri = g_strdup(cc->default_connection);
        container_apply_connection_uri(self, cc->default_connection);
    }
}

static PodModule *
pod_container_module_create_instance(PodModule   *self,
                                       const gchar *constructor_name,
                                       GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "connection-uri",
                                     constructor_args, 0);

    return instance;
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_container_module_get_property(GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    switch (prop_id)
    {
    case PROP_CONNECTION_URI:
        g_value_set_string(value, self->connection_uri);
        break;
    case PROP_RECONNECT_DELAY_MS:
        g_value_set_uint(value, self->reconnect_delay_ms);
        break;
    case PROP_MAX_RECONNECTS:
        g_value_set_uint(value, self->max_reconnects);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_container_module_set_property(GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    switch (prop_id)
    {
    case PROP_CONNECTION_URI:
        g_free(self->connection_uri);
        self->connection_uri = g_value_dup_string(value);
        container_apply_connection_uri(self, self->connection_uri);
        break;
    case PROP_RECONNECT_DELAY_MS:
        self->reconnect_delay_ms = g_value_get_uint(value);
        break;
    case PROP_MAX_RECONNECTS:
        self->max_reconnects = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_container_module_dispose(GObject *object)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    /*
     * Stop event streaming.
     *
     * Keyed on the thread, not on `streaming`.  The stream thread clears
     * that flag itself when it gives up reconnecting, so a module whose
     * thread had already stopped skipped the join entirely and leaked
     * the GThread -- the same mistake as the hang this whole path was
     * fixed for, one flag along: acting on a remembered state instead of
     * on the thing itself.
     */
    g_atomic_int_set(&self->streaming, FALSE);

    if (self->stream_cancel != NULL)
        g_cancellable_cancel(self->stream_cancel);

    if (self->stream_thread != NULL)
    {
        g_thread_join(self->stream_thread);
        self->stream_thread = NULL;
    }

    g_clear_object(&self->stream_cancel);

    /* Terminate SSH tunnel if running, and take its socket with it */
    container_stop_ssh_tunnel(self);

    G_OBJECT_CLASS(pod_container_module_parent_class)->dispose(object);
}

static void
pod_container_module_finalize(GObject *object)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    g_free(self->connection_uri);
    g_free(self->socket_path);
    g_free(self->named_connection);
    g_free(self->tcp_host);
    g_free(self->ssh_tunnel_socket);
    g_free(self->ssh_uri);
    g_clear_error(&self->endpoint_error);
    g_mutex_clear(&self->endpoint_lock);

    G_OBJECT_CLASS(pod_container_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_container_module_class_init(PodContainerModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_container_module_get_property;
    object_class->set_property = pod_container_module_set_property;
    object_class->dispose      = pod_container_module_dispose;
    object_class->finalize     = pod_container_module_finalize;

    module_class->get_name                = pod_container_module_get_name;
    module_class->get_description         = pod_container_module_get_description;
    module_class->get_config_example      = pod_container_module_get_config_example;
    module_class->get_help                = pod_container_module_get_help;
    module_class->activate                = pod_container_module_activate;
    module_class->deactivate              = pod_container_module_deactivate;
    module_class->configure               = pod_container_module_configure_impl;
    module_class->create_instance         = pod_container_module_create_instance;
    module_class->get_constructor_params  = pod_container_module_get_constructor_params;

    /**
     * PodContainerModule:connection-uri:
     *
     * The connection URI for this module instance.
     * NULL means use the module-level default socket.
     */
    container_properties[PROP_CONNECTION_URI] =
        g_param_spec_string("connection-uri",
                            "Connection URI",
                            "Connection URI for this container module instance",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodContainerModule:reconnect-delay-ms:
     *
     * Milliseconds to wait between event stream reconnect attempts.
     */
    container_properties[PROP_RECONNECT_DELAY_MS] =
        g_param_spec_uint("reconnect-delay-ms",
                          "Reconnect Delay (ms)",
                          "Delay in milliseconds between event stream reconnects",
                          0, G_MAXUINT,
                          5000,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT |
                          G_PARAM_STATIC_STRINGS);

    /**
     * PodContainerModule:max-reconnects:
     *
     * Maximum number of reconnect attempts (0 = unlimited).
     */
    container_properties[PROP_MAX_RECONNECTS] =
        g_param_spec_uint("max-reconnects",
                          "Max Reconnects",
                          "Maximum reconnect attempts (0 = unlimited)",
                          0, G_MAXUINT,
                          0,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      container_properties);
}

static void
pod_container_module_init(PodContainerModule *self)
{
    g_mutex_init(&self->endpoint_lock);
    self->connection_uri     = NULL;
    self->socket_path        = g_strdup("/run/podman/podman.sock");
    self->named_connection   = NULL;
    self->tcp_host           = NULL;
    self->tcp_port           = 2375;
    self->conn_type          = CONTAINER_CONN_UNIX;
    self->ssh_proc           = NULL;
    self->ssh_tunnel_socket  = NULL;
    self->tunnel_ready_timeout_ms = CONTAINER_TUNNEL_READY_TIMEOUT_MS;
    self->reconnect_delay_ms = 5000;
    self->max_reconnects     = 0;
    self->request_timeout    = CONTAINER_DEFAULT_REQUEST_TIMEOUT;
    self->stream_thread      = NULL;
    self->stream_context     = NULL;
    self->stream_loop        = NULL;
    self->streaming          = FALSE;
    self->stream_cancel      = NULL;
    self->reconnect_count    = 0;
    self->connected          = FALSE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodContainerModule *
pod_container_module_new(void)
{
    return g_object_new(POD_TYPE_CONTAINER_MODULE, NULL);
}

PodContainerModule *
pod_container_module_new_with_connection(const gchar *connection_uri)
{
    PodContainerModule *self;

    self = g_object_new(POD_TYPE_CONTAINER_MODULE, NULL);

    if (connection_uri != NULL && connection_uri[0] != '\0')
    {
        g_free(self->connection_uri);
        self->connection_uri = g_strdup(connection_uri);
        container_apply_connection_uri(self, connection_uri);
    }

    return self;
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CONTAINER_MODULE;
}
