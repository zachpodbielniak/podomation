/*
 * pod-network-module.c - HTTP client handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles HTTP method handlers (GET, POST, PUT, DELETE, PATCH, HEAD,
 * OPTIONS), generic requests, file download/upload, OAuth2 token
 * refresh, and paginated fetches using libsoup-3.0.
 *
 * All handlers accept params as a{sv} dicts and return a{sv} results.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <glib/gstdio.h>

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* libsoup < 3.6 (e.g. Ubuntu 24.04 noble ships 3.4) does not define
   SOUP_METHOD_PATCH.  The macro is just a string constant; provide a
   local fallback so the module builds against older libsoup. */
#ifndef SOUP_METHOD_PATCH
#define SOUP_METHOD_PATCH "PATCH"
#endif

#include "pod-network-module.h"

/* ------------------------------------------------------------------ */
/* PodNetworkModule instance                                          */
/* ------------------------------------------------------------------ */

struct _PodNetworkModule
{
    PodModule    parent_instance;

    SoupSession *session;
    guint        timeout_seconds;
    gchar       *default_user_agent;
    guint        max_redirects;
};

/* Forward declaration for interface init */
static void pod_network_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodNetworkModule, pod_network_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_network_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "http_get",
    "http_post",
    "http_put",
    "http_delete",
    "http_patch",
    "http_head",
    "http_options",
    "http_request",
    "download",
    "upload",
    "oauth2_refresh",
    "paginate",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * As many as can wait at once: 64 filters, and an ordinary event. libsoup's
 * own limits are 2 for a host and 10 for all, and one request more than that
 * would wait behind the others, for as long as a dead server keeps those.
 */
#define NETWORK_MAX_CONNECTIONS (65)

static SoupSession *
network_session_new(PodNetworkModule *self,
                    guint             timeout_seconds)
{
    SoupSession *session;

    session = g_object_new(SOUP_TYPE_SESSION,
                           "max-conns", NETWORK_MAX_CONNECTIONS,
                           "max-conns-per-host", NETWORK_MAX_CONNECTIONS,
                           NULL);
    if (timeout_seconds > 0)
        g_object_set(session, "timeout", timeout_seconds, NULL);
    if (self->default_user_agent != NULL)
        g_object_set(session, "user-agent", self->default_user_agent, NULL);
    return session;
}

/*
 * The session to send a request with, which is @self's own unless the
 * request asks for another timeout (0 if not). libsoup knows one timeout
 * for all of a session, and there can be other requests on their way.
 */
static SoupSession *
network_session_for(PodNetworkModule *self,
                    guint             timeout_seconds)
{
    if (timeout_seconds > 0 && timeout_seconds != self->timeout_seconds)
        return network_session_new(self, timeout_seconds);

    if (self->session == NULL)
        self->session = network_session_new(self, self->timeout_seconds);
    return g_object_ref(self->session);
}

/*
 * JSON from outside: @text goes to json-glib only if that will get through
 * it in good time. NULL if it does not, or if it is no JSON.
 */
static JsonParser *
network_json_parse(const gchar *text)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autoptr(GError)     error  = NULL;

    if (!pod_json_check(text, &error))
    {
        g_warning("Network: %s", error->message);
        return NULL;
    }
    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, text, -1, NULL))
        return NULL;
    return (JsonParser *)g_steal_pointer(&parser);
}

/*
 * Extract a string parameter from an a{sv} dict.
 * Returns NULL if not found.
 */
static const gchar *
get_string_param(GVariant *params, const gchar *key)
{
    const gchar *val = NULL;

    if (params == NULL)
        return NULL;

    g_variant_lookup(params, key, "&s", &val);
    return val;
}

/*
 * Extract a boolean parameter from an a{sv} dict.
 * Returns default_val if not found.
 */
static gboolean
get_bool_param(GVariant *params, const gchar *key, gboolean default_val)
{
    const gchar *str_val = NULL;

    if (params == NULL)
        return default_val;

    /* Try boolean first */
    {
        gboolean bval = default_val;
        if (g_variant_lookup(params, key, "b", &bval))
            return bval;
    }

    /* Try string "true"/"false" */
    if (g_variant_lookup(params, key, "&s", &str_val))
    {
        if (g_ascii_strcasecmp(str_val, "true") == 0)
            return TRUE;
        if (g_ascii_strcasecmp(str_val, "false") == 0)
            return FALSE;
    }

    return default_val;
}

/*
 * Extract a uint parameter from an a{sv} dict.
 * Returns default_val if not found.
 */
static guint
get_uint_param(GVariant *params, const gchar *key, guint default_val)
{
    guint32 uval = 0;
    gint64  ival = 0;
    const gchar *str_val = NULL;

    if (params == NULL)
        return default_val;

    if (g_variant_lookup(params, key, "u", &uval))
        return uval;
    if (g_variant_lookup(params, key, "x", &ival))
        return (guint)ival;
    if (g_variant_lookup(params, key, "&s", &str_val))
    {
        gint64 parsed = g_ascii_strtoll(str_val, NULL, 10);
        if (parsed > 0)
            return (guint)parsed;
    }

    return default_val;
}

/*
 * Build the Authorization header value for the given auth type.
 * Returns a newly-allocated string, or NULL if no auth requested.
 */
static gchar *
build_auth_header_value(const gchar *auth_type,
                        const gchar *auth_value)
{
    if (auth_type == NULL || auth_value == NULL)
        return NULL;

    if (g_ascii_strcasecmp(auth_type, "bearer") == 0)
    {
        return g_strdup_printf("Bearer %s", auth_value);
    }
    else if (g_ascii_strcasecmp(auth_type, "basic") == 0)
    {
        gchar *encoded = g_base64_encode((const guchar *)auth_value,
                                         strlen(auth_value));
        gchar *header_val = g_strdup_printf("Basic %s", encoded);
        g_free(encoded);
        return header_val;
    }

    return NULL;
}

/*
 * Apply auth headers to a SoupMessage based on params.
 */
static void
apply_auth_headers(SoupMessage *msg, GVariant *params)
{
    const gchar *auth_type   = get_string_param(params, "auth_type");
    const gchar *auth_value  = get_string_param(params, "auth_value");
    const gchar *auth_header = get_string_param(params, "auth_header");
    SoupMessageHeaders *hdrs = soup_message_get_request_headers(msg);

    if (auth_type == NULL || auth_value == NULL)
        return;

    if (g_ascii_strcasecmp(auth_type, "api_key") == 0)
    {
        const gchar *hdr_name = (auth_header != NULL && auth_header[0] != '\0')
            ? auth_header
            : "X-API-Key";
        soup_message_headers_replace(hdrs, hdr_name, auth_value);
    }
    else
    {
        gchar *hdr_val = build_auth_header_value(auth_type, auth_value);
        if (hdr_val != NULL)
        {
            soup_message_headers_replace(hdrs, "Authorization", hdr_val);
            g_free(hdr_val);
        }
    }
}

/*
 * Apply custom headers from a JSON string of key:value pairs.
 */
static void
apply_custom_headers(SoupMessage *msg, const gchar *headers_json)
{
    JsonParser *parser;
    JsonNode   *root;
    JsonObject *obj;
    GList      *members;
    GList      *l;
    SoupMessageHeaders *hdrs;

    if (headers_json == NULL || headers_json[0] == '\0')
        return;

    parser = network_json_parse(headers_json);
    if (parser == NULL)
        return;

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        return;
    }

    obj = json_node_get_object(root);
    members = json_object_get_members(obj);
    hdrs = soup_message_get_request_headers(msg);

    for (l = members; l != NULL; l = l->next)
    {
        const gchar *key = (const gchar *)l->data;
        const gchar *val = json_object_get_string_member(obj, key);
        if (val != NULL)
            soup_message_headers_replace(hdrs, key, val);
    }

    g_list_free(members);
    g_object_unref(parser);
}

/*
 * Whether a custom header's name says it carries a secret.
 *
 * The headers parameter is free-form JSON, so this is a reading of the
 * name, not a guarantee: Authorization, Proxy-Authorization and Cookie
 * by name, and anything mentioning a token, key, secret, password,
 * session or auth -- X-Vault-Token, PRIVATE-TOKEN, X-Api-Key,
 * X-Gotify-Key, X-Auth-Token.  Erring towards "secret" costs a
 * redirect the person can configure around; erring the other way
 * costs the secret.
 */
static gboolean
header_name_is_credential(const gchar *name)
{
    static const gchar *const fragments[] = {
        "token", "key", "secret", "password", "session", "auth", NULL
    };
    g_autofree gchar *lower = NULL;
    guint i;

    if (name == NULL)
        return FALSE;

    if (g_ascii_strcasecmp(name, "Cookie") == 0)
        return TRUE;

    lower = g_ascii_strdown(name, -1);
    for (i = 0; fragments[i] != NULL; i++)
    {
        if (strstr(lower, fragments[i]) != NULL)
            return TRUE;
    }

    return FALSE;
}

/*
 * Whether a request built from @url and @params carries a credential:
 * an auth_type/auth_value pair, userinfo in the URL (libsoup answers a
 * 401 challenge with it), or a custom header whose name says so.  Such
 * a request is created with POD_HTTP_CARRIES_CREDENTIALS and never
 * follows a redirect -- see pod-http.h.
 */
static gboolean
request_carries_credentials(const gchar *url,
                            GVariant    *params)
{
    const gchar *auth_type    = get_string_param(params, "auth_type");
    const gchar *auth_value   = get_string_param(params, "auth_value");
    const gchar *headers_json = get_string_param(params, "headers");
    g_autoptr(GUri) uri = NULL;

    if (auth_type != NULL && auth_value != NULL)
        return TRUE;

    if (url != NULL)
        uri = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
    if (uri != NULL && g_uri_get_userinfo(uri) != NULL)
        return TRUE;

    if (headers_json != NULL && headers_json[0] != '\0')
    {
        g_autoptr(JsonParser) parser = network_json_parse(headers_json);
        JsonNode   *root;
        JsonObject *obj;
        GList      *members;
        GList      *l;
        gboolean    found = FALSE;

        /* Unparseable headers are not applied, so they carry nothing. */
        if (parser == NULL)
            return FALSE;

        root = json_parser_get_root(parser);
        if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
            return FALSE;

        obj = json_node_get_object(root);
        members = json_object_get_members(obj);
        for (l = members; l != NULL && !found; l = l->next)
            found = header_name_is_credential((const gchar *)l->data);
        g_list_free(members);

        return found;
    }

    return FALSE;
}

/*
 * Build a standard HTTP response a{sv} dict with status_code,
 * message_body, and response_header.
 */
static GVariant *
build_http_response(SoupMessage *msg, GBytes *response_body)
{
    GVariantBuilder builder;
    GVariantBuilder header_builder;
    SoupMessageHeaders *resp_headers;
    SoupMessageHeadersIter iter;
    const gchar *hdr_name;
    const gchar *hdr_value;
    guint status_code;
    gsize body_len = 0;
    const gchar *body_data = NULL;
    gchar *body_copy;

    status_code = soup_message_get_status(msg);

    if (response_body != NULL)
        body_data = g_bytes_get_data(response_body, &body_len);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    /* status_code */
    g_variant_builder_add(&builder, "{sv}",
                          "status_code",
                          g_variant_new_uint32(status_code));

    /* message_body */
    body_copy = (body_data != NULL && body_len > 0)
        ? g_strndup(body_data, body_len)
        : g_strdup("");
    g_variant_builder_add(&builder, "{sv}",
                          "message_body",
                          pod_variant_new_string_lossy(body_copy));
    g_free(body_copy);

    /* response_header as a{ss} */
    g_variant_builder_init(&header_builder, G_VARIANT_TYPE("a{ss}"));

    resp_headers = soup_message_get_response_headers(msg);
    soup_message_headers_iter_init(&iter, resp_headers);
    while (soup_message_headers_iter_next(&iter, &hdr_name, &hdr_value))
    {
        g_variant_builder_add(&header_builder, "{@s@s}",
                              pod_variant_new_string_lossy(hdr_name),
                              pod_variant_new_string_lossy(hdr_value));
    }

    g_variant_builder_add(&builder, "{sv}",
                          "response_header",
                          g_variant_builder_end(&header_builder));

    return g_variant_builder_end(&builder);
}

/*
 * Create a SoupMessage for the given HTTP method and URL,
 * applying body, content_type, auth, and custom headers.
 */
static SoupMessage *
create_http_message(const gchar *method,
                    const gchar *url,
                    GVariant    *params)
{
    SoupMessage *msg;
    const gchar *body_str;
    const gchar *content_type;
    const gchar *headers_json;

    msg = pod_http_message_new(method, url,
                               request_carries_credentials(url, params)
                                   ? POD_HTTP_CARRIES_CREDENTIALS
                                   : POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
        return NULL;

    body_str     = get_string_param(params, "body");
    content_type = get_string_param(params, "content_type");
    headers_json = get_string_param(params, "headers");

    /* Set request body if provided */
    if (body_str != NULL && body_str[0] != '\0')
    {
        GBytes *request_body;
        const gchar *ct;

        if (content_type != NULL && content_type[0] != '\0')
            ct = content_type;
        else if (g_strcmp0(method, SOUP_METHOD_POST) == 0)
            ct = "application/x-www-form-urlencoded";
        else
            ct = "application/json";

        request_body = g_bytes_new(body_str, strlen(body_str));
        soup_message_set_request_body_from_bytes(msg, ct, request_body);
        g_bytes_unref(request_body);
    }

    /* Apply auth headers */
    apply_auth_headers(msg, params);

    /* Apply custom headers */
    if (headers_json != NULL)
        apply_custom_headers(msg, headers_json);

    return msg;
}

/* ------------------------------------------------------------------ */
/* Requests                                                           */
/* ------------------------------------------------------------------ */

/*
 * How long a parked handler waits at the very most, in seconds. The
 * module's timeout_seconds and a call's timeout are for a server that says
 * nothing; one that goes on sending a byte now and then is never silent.
 * Where such a timeout is longer than this, it counts instead.
 */
#ifndef NETWORK_REQUEST_LIMIT   /* a test cannot wait that long */
#define NETWORK_REQUEST_LIMIT  (600)
#endif
#define NETWORK_TRANSFER_LIMIT (3600)   /* download, upload, paginate */

typedef struct _NetworkJob NetworkJob;

/*
 * One handler's work, which blocks. It is done on a worker thread while the
 * pipe is parked, and may still be going on when the module has gone, so it
 * has all that it needs in the job. @cancellable is NULL where the pipe
 * could not park.
 */
typedef GVariant *(*NetworkWork)(NetworkJob    *job,
                                 GCancellable  *cancellable,
                                 GError       **error);

struct _NetworkJob
{
    NetworkWork  work;
    SoupSession *session;
    gchar       *method;
    gchar       *url;
    GVariant    *params;
};

static void
network_job_free(gpointer data)
{
    NetworkJob *job = data;

    g_object_unref(job->session);
    g_free(job->method);
    g_free(job->url);
    g_variant_unref(job->params);
    g_free(job);
}

static GVariant *
network_job_work(gpointer       data,
                 GCancellable  *cancellable,
                 GError       **error)
{
    NetworkJob *job = data;

    return job->work(job, cancellable, error);
}

/*
 * Has @work done for a handler, and says in the log why it failed. @params
 * is an a{sv}. Returns the handler's answer (transfer full), or NULL if it
 * failed.
 */
static GVariant *
network_run(PodNetworkModule *self,
            NetworkWork       work,
            const gchar      *method,
            const gchar      *url,
            GVariant         *params,
            guint             limit_seconds)
{
    g_autoptr(GError)  error  = NULL;
    GVariant          *answer = NULL;
    NetworkJob        *job;
    guint              timeout;

    timeout = get_uint_param(params, "timeout", 0);

    job = g_new0(NetworkJob, 1);
    job->work    = work;
    job->session = network_session_for(self, timeout);
    job->method  = g_strdup(method);
    job->url     = g_strdup(url);
    job->params  = g_variant_ref(params);

    limit_seconds = MAX(limit_seconds, MAX(timeout, self->timeout_seconds));
    limit_seconds = MIN(limit_seconds, G_MAXUINT / 1000);

    if (pod_pending_run(limit_seconds * 1000, network_job_work, job,
                        network_job_free, &answer, &error))
        return answer;

    /* Given up by the engine: nothing is wrong with the server. */
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        g_debug("Network: %s %s given up", method, url);
    else
        g_warning("Network: %s %s failed - %s", method, url, error->message);
    return NULL;
}

/* A request with @job's parameters; an error if @url is none. */
static SoupMessage *
network_job_message(NetworkJob   *job,
                    const gchar  *method,
                    const gchar  *url,
                    GError      **error)
{
    SoupMessage *msg = create_http_message(method, url, job->params);

    if (msg == NULL)
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "invalid URL '%s'", url);
    return msg;
}

/*
 * Sends @msg and returns its answer's body, which is the caller's to read.
 * One that is let go of before its end closes the connection.
 */
static GInputStream *
network_job_open(NetworkJob    *job,
                 SoupMessage   *msg,
                 GCancellable  *cancellable,
                 GError       **error)
{
    g_autoptr(GInputStream) stream = NULL;
    gboolean                follow;

    /* A credentialed request refuses a redirect there; one that is not to
     * follow any asks for the 3xx itself. */
    follow = get_bool_param(job->params, "follow_redirects", TRUE);
    if (!follow)
        soup_message_add_flags(msg, SOUP_MESSAGE_NO_REDIRECT);

    stream = soup_session_send(job->session, msg, cancellable, error);
    if (stream == NULL)
        return NULL;
    if (follow && !pod_http_check_redirect(msg, error))
        return NULL;
    return (GInputStream *)g_steal_pointer(&stream);
}

/*
 * libsoup takes an answer that ends before its Content-Length for finished,
 * and half an answer is none: a rule would decide on it. What has been
 * decompressed on the way has another length. @length is what was read.
 */
static gboolean
network_answer_whole(SoupMessage  *msg,
                     guint64       length,
                     GError      **error)
{
    SoupMessageHeaders *headers = soup_message_get_response_headers(msg);

    if (soup_message_headers_get_encoding(headers) ==
            SOUP_ENCODING_CONTENT_LENGTH &&
        soup_message_headers_get_one(headers, "Content-Encoding") == NULL &&
        soup_message_get_method(msg) != SOUP_METHOD_HEAD &&
        soup_message_get_status(msg) != SOUP_STATUS_NOT_MODIFIED &&
        (goffset)length < soup_message_headers_get_content_length(headers))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT,
                    "the connection was closed after %" G_GUINT64_FORMAT
                    " of %" G_GOFFSET_FORMAT " bytes", length,
                    soup_message_headers_get_content_length(headers));
        return FALSE;
    }
    return TRUE;
}

/*
 * Sends @msg and reads its answer, which may have @max_bytes after
 * decompression. A longer one is an error and not a short answer.
 */
static GBytes *
network_job_send(NetworkJob    *job,
                 SoupMessage   *msg,
                 gsize          max_bytes,
                 GCancellable  *cancellable,
                 GError       **error)
{
    g_autoptr(GInputStream) stream = NULL;
    g_autoptr(GBytes)       body   = NULL;

    stream = network_job_open(job, msg, cancellable, error);
    if (stream == NULL)
        return NULL;

    body = pod_http_read_bounded(stream, max_bytes, NULL, cancellable, error);
    if (body == NULL)
        return NULL;
    if (!network_answer_whole(msg, g_bytes_get_size(body), error))
        return NULL;
    return (GBytes *)g_steal_pointer(&body);
}

/* The simple HTTP method handlers. */
static GVariant *
http_request_work(NetworkJob    *job,
                  GCancellable  *cancellable,
                  GError       **error)
{
    g_autoptr(SoupMessage) msg  = NULL;
    g_autoptr(GBytes)      body = NULL;

    msg = network_job_message(job, job->method, job->url, error);
    if (msg == NULL)
        return NULL;

    /*
     * follow_redirects: false asks for the 3xx itself -- status_code and
     * Location come back in the result, and nothing is followed, so
     * there is nothing to refuse.  Otherwise a credentialed request
     * (create_http_message() decided) has NO_REDIRECT already, and a
     * redirect it is answered with becomes an error naming where it
     * pointed.
     */
    body = network_job_send(job, msg, POD_OUTPUT_MAX, cancellable, error);
    if (body == NULL)
        return NULL;

    g_debug("Network: %s %s -> %u", job->method, job->url,
            soup_message_get_status(msg));
    return build_http_response(msg, body);
}

static gboolean
execute_http_request(PodNetworkModule  *self,
                     const gchar       *method,
                     const gchar       *url,
                     GVariant          *params,
                     GVariant         **result)
{
    g_autoptr(GVariant) answer = NULL;

    answer = network_run(self, http_request_work, method, url, params,
                         NETWORK_REQUEST_LIMIT);
    if (result != NULL)
        *result = answer != NULL ? g_variant_ref(answer) : NULL;
    return answer != NULL;
}

/* ------------------------------------------------------------------ */
/* Handler: download                                                  */
/* ------------------------------------------------------------------ */

#define NETWORK_DOWNLOAD_CHUNK (64 * 1024)

/* Why the file at @path cannot be written. */
static void
download_set_errno(GError      **error,
                   const gchar  *what,
                   const gchar  *path)
{
    gint saved = errno;

    g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(saved),
                "Failed to %s '%s': %s", what, path, g_strerror(saved));
}

static gboolean
download_write(gint          fd,
               const gchar  *data,
               gsize         length)
{
    while (length > 0)
    {
        gssize written = write(fd, data, length);

        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            return FALSE;
        }
        data += written;
        length -= (gsize)written;
    }
    return TRUE;
}

/*
 * Writes @msg's answer to a file beside @path as it arrives, and gives it
 * that name once it is all there, so what is at @path stays until then. As
 * g_file_set_contents() does it: the mode is 0666 less the umask, what
 * replaces a file with contents is synced first, and an empty answer writes
 * nothing.
 *
 * Returns FALSE with @error set if there is no whole answer. Returns TRUE
 * otherwise, with @refused set if the file could not be written.
 */
static gboolean
download_to_file(SoupMessage   *msg,
                 GInputStream  *stream,
                 const gchar   *path,
                 guint64       *length,
                 GCancellable  *cancellable,
                 GError       **refused,
                 GError       **error)
{
    g_autofree gchar *chunk     = g_malloc(NETWORK_DOWNLOAD_CHUNK);
    g_autofree gchar *temporary = NULL;
    struct stat       there;
    gssize            got;
    gint              fd        = -1;
    gboolean          whole     = FALSE;

    *length = 0;
    for (;;)
    {
        got = g_input_stream_read(stream, chunk, NETWORK_DOWNLOAD_CHUNK,
                                  cancellable, error);
        if (got < 0)
            goto out;
        if (got == 0)
            break;

        if (fd < 0)
        {
            temporary = g_strdup_printf("%s.XXXXXX", path);
            fd = g_mkstemp_full(temporary, O_RDWR | O_CLOEXEC, 0666);
            if (fd < 0)
            {
                download_set_errno(refused, "create", temporary);
                g_clear_pointer(&temporary, g_free);
                whole = TRUE;
                goto out;
            }
        }
        if (!download_write(fd, chunk, (gsize)got))
        {
            download_set_errno(refused, "write", temporary);
            whole = TRUE;
            goto out;
        }
        *length += (guint64)got;
    }

    /* Nobody wants the file any more. */
    if (!network_answer_whole(msg, *length, error) ||
        g_cancellable_set_error_if_cancelled(cancellable, error))
        goto out;

    whole = TRUE;
    if (fd < 0)
        goto out;
    if ((stat(path, &there) == 0 && there.st_size > 0 && fsync(fd) != 0) ||
        !g_close(g_steal_fd(&fd), NULL))
        download_set_errno(refused, "write", temporary);
    else if (g_rename(temporary, path) != 0)
        download_set_errno(refused, "rename to", path);
    else
        g_clear_pointer(&temporary, g_free);

out:
    if (fd >= 0)
        g_close(fd, NULL);
    if (temporary != NULL)
        g_unlink(temporary);
    return whole;
}

static GVariant *
download_work(NetworkJob    *job,
              GCancellable  *cancellable,
              GError       **error)
{
    const gchar             *output_path;
    g_autoptr(SoupMessage)   msg     = NULL;
    g_autoptr(GInputStream)  stream  = NULL;
    g_autoptr(GError)        refused = NULL;
    const gchar             *type;
    guint64                  length  = 0;
    gboolean                 success;
    GVariantBuilder          builder;

    output_path = get_string_param(job->params, "output_path");
    msg = network_job_message(job, SOUP_METHOD_GET, job->url, error);
    if (msg == NULL)
        return NULL;

    stream = network_job_open(job, msg, cancellable, error);
    if (stream == NULL)
        return NULL;

    if (!download_to_file(msg, stream, output_path, &length, cancellable,
                          &refused, error))
        return NULL;
    if (refused != NULL)
        g_warning("Network: failed to write to '%s' - %s", output_path,
                  refused->message);
    success = refused == NULL && length > 0;

    type = soup_message_headers_get_content_type(
        soup_message_get_response_headers(msg), NULL);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "success",
                          g_variant_new_boolean(success));
    g_variant_builder_add(&builder, "{sv}", "bytes_written",
                          g_variant_new_uint64(success ? length : 0));
    g_variant_builder_add(&builder, "{sv}", "content_type",
                          pod_variant_new_string_lossy(type != NULL ? type
                                                                    : ""));
    return g_variant_builder_end(&builder);
}

static gboolean
handle_download(PodNetworkModule  *self,
                GVariant          *params,
                GVariant         **result)
{
    const gchar         *url     = get_string_param(params, "url");
    g_autoptr(GVariant)  answer  = NULL;
    gboolean             success = FALSE;

    if (result != NULL)
        *result = NULL;
    if (url == NULL || get_string_param(params, "output_path") == NULL)
    {
        g_warning("Network: download requires 'url' and 'output_path' params");
        return FALSE;
    }

    answer = network_run(self, download_work, "download", url, params,
                         NETWORK_TRANSFER_LIMIT);
    if (answer == NULL)
        return FALSE;

    g_variant_lookup(answer, "success", "b", &success);
    if (result != NULL)
        *result = (GVariant *)g_steal_pointer(&answer);
    return success;
}

/* ------------------------------------------------------------------ */
/* Handler: upload                                                    */
/* ------------------------------------------------------------------ */

static GVariant *
upload_work(NetworkJob    *job,
            GCancellable  *cancellable,
            GError       **error)
{
    const gchar              *file_path;
    const gchar              *field_name;
    g_autoptr(SoupMultipart)  multipart = NULL;
    g_autoptr(SoupMessage)    msg       = NULL;
    g_autoptr(GBytes)         file      = NULL;
    g_autoptr(GBytes)         body      = NULL;
    g_autofree gchar         *basename  = NULL;
    gchar                    *data      = NULL;
    gsize                     length    = 0;

    file_path  = get_string_param(job->params, "file_path");
    field_name = get_string_param(job->params, "field_name");
    if (field_name == NULL || field_name[0] == '\0')
        field_name = "file";

    if (!g_file_get_contents(file_path, &data, &length, error))
        return NULL;
    file = g_bytes_new_take(data, length);

    /* Build multipart/form-data */
    multipart = soup_multipart_new("multipart/form-data");
    basename  = g_path_get_basename(file_path);
    soup_multipart_append_form_file(multipart, field_name, basename,
                                    "application/octet-stream", file);

    msg = pod_http_message_new_from_multipart(
        job->url, multipart,
        request_carries_credentials(job->url, job->params)
            ? POD_HTTP_CARRIES_CREDENTIALS
            : POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "invalid URL '%s'", job->url);
        return NULL;
    }
    apply_auth_headers(msg, job->params);

    body = network_job_send(job, msg, POD_OUTPUT_MAX, cancellable, error);
    if (body == NULL)
        return NULL;

    g_debug("Network: UPLOAD %s -> %u", job->url,
            soup_message_get_status(msg));
    return build_http_response(msg, body);
}

static gboolean
handle_upload(PodNetworkModule  *self,
              GVariant          *params,
              GVariant         **result)
{
    const gchar         *url    = get_string_param(params, "url");
    g_autoptr(GVariant)  answer = NULL;

    if (result != NULL)
        *result = NULL;
    if (url == NULL || get_string_param(params, "file_path") == NULL)
    {
        g_warning("Network: upload requires 'url' and 'file_path' params");
        return FALSE;
    }

    answer = network_run(self, upload_work, "upload to", url, params,
                         NETWORK_TRANSFER_LIMIT);
    if (answer == NULL)
        return FALSE;
    if (result != NULL)
        *result = (GVariant *)g_steal_pointer(&answer);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: oauth2_refresh                                            */
/* ------------------------------------------------------------------ */

static GVariant *
oauth2_refresh_work(NetworkJob    *job,
                    GCancellable  *cancellable,
                    GError       **error)
{
    const gchar            *scope = get_string_param(job->params, "scope");
    g_autoptr(SoupMessage)  msg     = NULL;
    g_autoptr(GBytes)       request = NULL;
    g_autoptr(GBytes)       answer  = NULL;
    g_autoptr(JsonParser)   parser  = NULL;
    g_autofree gchar       *text    = NULL;
    GString                *body;
    JsonNode               *root    = NULL;
    GVariantBuilder         builder;

    /* client_secret and refresh_token ride in the body: never redirected. */
    msg = pod_http_message_new(SOUP_METHOD_POST, job->url,
                               POD_HTTP_CARRIES_CREDENTIALS);
    if (msg == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "invalid token_url '%s'", job->url);
        return NULL;
    }

    /* Build form-encoded body */
    body = g_string_new(NULL);
    g_string_append_printf(body, "grant_type=refresh_token"
                           "&client_id=%s"
                           "&client_secret=%s"
                           "&refresh_token=%s",
                           get_string_param(job->params, "client_id"),
                           get_string_param(job->params, "client_secret"),
                           get_string_param(job->params, "refresh_token"));
    if (scope != NULL && scope[0] != '\0')
        g_string_append_printf(body, "&scope=%s", scope);
    request = g_string_free_to_bytes(body);
    soup_message_set_request_body_from_bytes(
        msg, "application/x-www-form-urlencoded", request);

    answer = network_job_send(job, msg, POD_OUTPUT_MAX, cancellable, error);
    if (answer == NULL)
        return NULL;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "status_code",
                          g_variant_new_uint32(soup_message_get_status(msg)));

    /* Parse JSON response for access_token, expires_in, token_type */
    if (g_bytes_get_size(answer) > 0)
    {
        text   = g_strndup(g_bytes_get_data(answer, NULL),
                           g_bytes_get_size(answer));
        parser = network_json_parse(text);
    }
    if (parser != NULL)
        root = json_parser_get_root(parser);
    if (root != NULL && JSON_NODE_HOLDS_OBJECT(root))
    {
        JsonObject *obj = json_node_get_object(root);

        if (json_object_has_member(obj, "access_token"))
            g_variant_builder_add(&builder, "{sv}", "access_token",
                pod_variant_new_string_lossy(
                    json_object_get_string_member(obj, "access_token")));
        if (json_object_has_member(obj, "expires_in"))
            g_variant_builder_add(&builder, "{sv}", "expires_in",
                g_variant_new_int64(
                    json_object_get_int_member(obj, "expires_in")));
        if (json_object_has_member(obj, "token_type"))
            g_variant_builder_add(&builder, "{sv}", "token_type",
                pod_variant_new_string_lossy(
                    json_object_get_string_member(obj, "token_type")));
    }

    return g_variant_builder_end(&builder);
}

static gboolean
handle_oauth2_refresh(PodNetworkModule  *self,
                      GVariant          *params,
                      GVariant         **result)
{
    const gchar         *token_url = get_string_param(params, "token_url");
    g_autoptr(GVariant)  answer    = NULL;

    if (result != NULL)
        *result = NULL;
    if (token_url == NULL ||
        get_string_param(params, "client_id") == NULL ||
        get_string_param(params, "client_secret") == NULL ||
        get_string_param(params, "refresh_token") == NULL)
    {
        g_warning("Network: oauth2_refresh requires token_url, client_id, "
                  "client_secret, and refresh_token");
        return FALSE;
    }

    answer = network_run(self, oauth2_refresh_work, "oauth2_refresh",
                         token_url, params, NETWORK_REQUEST_LIMIT);
    if (answer == NULL)
        return FALSE;
    if (result != NULL)
        *result = (GVariant *)g_steal_pointer(&answer);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Handler: paginate                                                  */
/* ------------------------------------------------------------------ */

/*
 * Extract a cursor value from a JSON response body using a dot-separated
 * path (e.g. "meta.next_cursor").
 */
static gchar *
extract_json_cursor(const gchar *body, const gchar *cursor_path)
{
    JsonParser *parser;
    JsonNode   *root;
    JsonObject *obj;
    gchar     **parts;
    guint       i;
    gchar      *cursor_val = NULL;

    if (body == NULL || cursor_path == NULL)
        return NULL;

    parser = network_json_parse(body);
    if (parser == NULL)
        return NULL;

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        return NULL;
    }

    obj = json_node_get_object(root);
    parts = g_strsplit(cursor_path, ".", -1);

    for (i = 0; parts[i] != NULL; i++)
    {
        if (parts[i + 1] == NULL)
        {
            /* Last element — get the value */
            if (json_object_has_member(obj, parts[i]))
            {
                JsonNode *vnode = json_object_get_member(obj, parts[i]);
                if (JSON_NODE_HOLDS_VALUE(vnode))
                {
                    if (json_node_get_value_type(vnode) == G_TYPE_STRING)
                        cursor_val = g_strdup(json_node_get_string(vnode));
                    else if (json_node_get_value_type(vnode) == G_TYPE_INT64)
                        cursor_val = g_strdup_printf(
                            "%" G_GINT64_FORMAT,
                            json_node_get_int(vnode));
                }
            }
            break;
        }
        else
        {
            /* Intermediate — descend into object */
            if (!json_object_has_member(obj, parts[i]))
                break;
            {
                JsonNode *child = json_object_get_member(obj, parts[i]);
                if (!JSON_NODE_HOLDS_OBJECT(child))
                    break;
                obj = json_node_get_object(child);
            }
        }
    }

    g_strfreev(parts);
    g_object_unref(parser);
    return cursor_val;
}

/*
 * Extract the "next" Link header URL from the response.
 * RFC 8288 format: <url>; rel="next"
 */
static gchar *
extract_link_header_next(SoupMessage *msg)
{
    SoupMessageHeaders *hdrs = soup_message_get_response_headers(msg);
    const gchar *link_hdr = soup_message_headers_get_one(hdrs, "Link");
    gchar *next_url = NULL;

    if (link_hdr == NULL)
        return NULL;

    /* Simple parsing: find <url>; rel="next" */
    {
        gchar **parts = g_strsplit(link_hdr, ",", -1);
        guint i;

        for (i = 0; parts[i] != NULL; i++)
        {
            gchar *part = g_strstrip(parts[i]);
            if (strstr(part, "rel=\"next\"") != NULL ||
                strstr(part, "rel=next") != NULL)
            {
                gchar *start = strchr(part, '<');
                gchar *end = strchr(part, '>');
                if (start != NULL && end != NULL && end > start)
                {
                    next_url = g_strndup(start + 1,
                                         (gsize)(end - start - 1));
                }
                break;
            }
        }
        g_strfreev(parts);
    }

    return next_url;
}

/* @url with one more parameter in its query. */
static gchar *
url_with_param(const gchar *url,
               const gchar *name,
               const gchar *value)
{
    return g_strdup_printf("%s%s%s=%s", url,
                           strchr(url, '?') != NULL ? "&" : "?", name, value);
}

/* How many items there are in @body, if that is a JSON array. */
static guint
count_json_items(const gchar *body)
{
    g_autoptr(JsonParser) parser = network_json_parse(body);
    JsonNode             *root;

    if (parser == NULL)
        return 0;
    root = json_parser_get_root(parser);
    return root != NULL && JSON_NODE_HOLDS_ARRAY(root)
           ? json_array_get_length(json_node_get_array(root)) : 0;
}

/* Where the page after the one that @msg was answered with is, if there is
 * one. @offset is that of this page, and is then the next one's. */
static gchar *
paginate_next_url(NetworkJob  *job,
                  SoupMessage *msg,
                  const gchar *body,
                  guint       *offset)
{
    const gchar *strategy = get_string_param(job->params, "strategy");
    const gchar *name     = get_string_param(job->params, "cursor_param");

    if (g_strcmp0(strategy, "link_header") == 0)
        return extract_link_header_next(msg);

    if (g_strcmp0(strategy, "cursor") == 0)
    {
        g_autofree gchar *cursor = NULL;

        cursor = extract_json_cursor(
            body, get_string_param(job->params, "cursor_path"));
        if (cursor != NULL && cursor[0] != '\0')
            return url_with_param(job->url, name != NULL ? name : "cursor",
                                  cursor);
    }
    else if (g_strcmp0(strategy, "offset") == 0)
    {
        /* Simple offset-based: increment by response item count */
        guint             items = count_json_items(body);
        g_autofree gchar *value = NULL;

        if (items > 0)
        {
            *offset += items;
            value = g_strdup_printf("%u", *offset);
            return url_with_param(job->url, name != NULL ? name : "offset",
                                  value);
        }
    }
    return NULL;
}

/*
 * A page that cannot be had ends it; the ones before it are the answer. Not
 * so when the pages are too much together: that is a failure, since a rule
 * would decide on some of them.
 */
static GVariant *
paginate_work(NetworkJob    *job,
              GCancellable  *cancellable,
              GError       **error)
{
    guint             max_pages = get_uint_param(job->params, "max_pages",
                                                 10);
    g_autofree gchar *current_url = g_strdup(job->url);
    guint             offset = 0;
    guint             page;
    gsize             room = POD_OUTPUT_MAX;
    GVariantBuilder   pages;
    GVariantBuilder   builder;

    g_variant_builder_init(&pages, G_VARIANT_TYPE("as"));

    for (page = 0; page < max_pages && current_url != NULL; page++)
    {
        g_autoptr(SoupMessage) msg    = NULL;
        g_autoptr(GBytes)      answer = NULL;
        g_autoptr(GError)      failed = NULL;
        g_autofree gchar      *body   = NULL;

        msg = network_job_message(job, SOUP_METHOD_GET, current_url, &failed);
        if (msg != NULL)
            answer = network_job_send(job, msg, room, cancellable, &failed);
        if (g_cancellable_set_error_if_cancelled(cancellable, error))
        {
            g_variant_builder_clear(&pages);
            return NULL;
        }
        if (g_error_matches(failed, G_IO_ERROR,
                            G_IO_ERROR_MESSAGE_TOO_LARGE))
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                        "the pages together are larger than the %d bytes "
                        "allowed", POD_OUTPUT_MAX);
            g_variant_builder_clear(&pages);
            return NULL;
        }
        if (answer == NULL)
        {
            g_warning("Network: paginate page %u failed - %s", page,
                      failed->message);
            break;
        }

        room -= g_bytes_get_size(answer);
        body = g_bytes_get_size(answer) > 0
               ? g_strndup(g_bytes_get_data(answer, NULL),
                           g_bytes_get_size(answer))
               : g_strdup("");
        g_variant_builder_add(&pages, "@s",
                              pod_variant_new_string_lossy(body));

        g_free(current_url);
        current_url = paginate_next_url(job, msg, body, &offset);
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pages",
                          g_variant_builder_end(&pages));
    return g_variant_builder_end(&builder);
}

static gboolean
handle_paginate(PodNetworkModule  *self,
                GVariant          *params,
                GVariant         **result)
{
    const gchar         *url    = get_string_param(params, "url");
    g_autoptr(GVariant)  answer = NULL;

    if (result != NULL)
        *result = NULL;
    if (url == NULL || get_string_param(params, "strategy") == NULL)
    {
        g_warning("Network: paginate requires 'url' and 'strategy' params");
        return FALSE;
    }

    answer = network_run(self, paginate_work, "paginate", url, params,
                         NETWORK_TRANSFER_LIMIT);
    if (answer == NULL)
        return FALSE;
    if (result != NULL)
        *result = (GVariant *)g_steal_pointer(&answer);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Method-to-soup-method mapping                                      */
/* ------------------------------------------------------------------ */

static const gchar *
handler_name_to_method(const gchar *handler_name)
{
    if (g_strcmp0(handler_name, "http_get") == 0)
        return SOUP_METHOD_GET;
    if (g_strcmp0(handler_name, "http_post") == 0)
        return SOUP_METHOD_POST;
    if (g_strcmp0(handler_name, "http_put") == 0)
        return SOUP_METHOD_PUT;
    if (g_strcmp0(handler_name, "http_delete") == 0)
        return SOUP_METHOD_DELETE;
    if (g_strcmp0(handler_name, "http_patch") == 0)
        return SOUP_METHOD_PATCH;
    if (g_strcmp0(handler_name, "http_head") == 0)
        return SOUP_METHOD_HEAD;
    if (g_strcmp0(handler_name, "http_options") == 0)
        return SOUP_METHOD_OPTIONS;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

/*
 * Compatibility shim: accept params as either a{sv} dict or
 * old-style tuple/string and normalize to a{sv}.
 */
static GVariant *
normalize_params(const gchar *event_name,
                 GVariant    *params)
{
    /* Already a dict — use directly */
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        return g_variant_ref(params);
    }

    /* Legacy: tuple of strings for http_get / http_post */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        GVariantBuilder builder;
        gsize n = g_variant_n_children(params);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

        /*
         * A "v" in g_variant_builder_add() takes its own reference to a
         * value that is not floating, and a child from
         * g_variant_get_child_value() is not, so each child is released
         * here whether or not it was added. Releasing it only when it
         * was not added leaked the url and the body of every legacy
         * tuple call (VENTURE #732, found by LeakSanitizer).
         */
        if (n > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                g_variant_builder_add(&builder, "{sv}", "url", v0);
            g_variant_unref(v0);
        }
        if (n > 1 && g_strcmp0(event_name, "http_get") != 0)
        {
            GVariant *v1 = g_variant_get_child_value(params, 1);
            if (g_variant_is_of_type(v1, G_VARIANT_TYPE_STRING))
                g_variant_builder_add(&builder, "{sv}", "body", v1);
            g_variant_unref(v1);
        }
        return g_variant_builder_end(&builder);
    }

    /* Legacy: single string is the URL */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        GVariantBuilder builder;
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "url",
                              pod_variant_new_string_lossy(
                                  g_variant_get_string(params, NULL)));
        return g_variant_builder_end(&builder);
    }

    /* NULL or unknown — return empty dict */
    {
        GVariantBuilder builder;
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        return g_variant_builder_end(&builder);
    }
}

static gboolean
pod_network_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(handler);
    const gchar      *method;
    const gchar      *url;
    GVariant         *norm_params;
    gboolean          ret;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    /* Normalize params to a{sv} */
    norm_params = g_variant_take_ref(normalize_params(event_name, params));

    /* Special handlers */
    if (g_strcmp0(event_name, "download") == 0)
    {
        ret = handle_download(self, norm_params, result);
        g_variant_unref(norm_params);
        return ret;
    }
    if (g_strcmp0(event_name, "upload") == 0)
    {
        ret = handle_upload(self, norm_params, result);
        g_variant_unref(norm_params);
        return ret;
    }
    if (g_strcmp0(event_name, "oauth2_refresh") == 0)
    {
        ret = handle_oauth2_refresh(self, norm_params, result);
        g_variant_unref(norm_params);
        return ret;
    }
    if (g_strcmp0(event_name, "paginate") == 0)
    {
        ret = handle_paginate(self, norm_params, result);
        g_variant_unref(norm_params);
        return ret;
    }

    /* Generic http_request handler */
    if (g_strcmp0(event_name, "http_request") == 0)
    {
        const gchar *method_str = get_string_param(norm_params, "method");
        if (method_str == NULL)
        {
            g_warning("Network: http_request requires 'method' param");
            if (result != NULL) *result = NULL;
            g_variant_unref(norm_params);
            return FALSE;
        }
        url = get_string_param(norm_params, "url");
        if (url == NULL)
        {
            g_warning("Network: http_request requires 'url' param");
            if (result != NULL) *result = NULL;
            g_variant_unref(norm_params);
            return FALSE;
        }
        ret = execute_http_request(self, method_str, url, norm_params, result);
        g_variant_unref(norm_params);
        return ret;
    }

    /* Standard HTTP method handlers */
    method = handler_name_to_method(event_name);
    if (method == NULL)
    {
        g_warning("Network: unsupported event '%s'", event_name);
        if (result != NULL) *result = NULL;
        g_variant_unref(norm_params);
        return FALSE;
    }

    url = get_string_param(norm_params, "url");
    if (url == NULL)
    {
        g_warning("Network: %s requires a 'url' parameter", event_name);
        if (result != NULL) *result = NULL;
        g_variant_unref(norm_params);
        return FALSE;
    }

    ret = execute_http_request(self, method, url, norm_params, result);
    g_variant_unref(norm_params);
    return ret;
}

static const gchar *const *
pod_network_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

/* ------------------------------------------------------------------ */
/* Handler parameter introspection                                    */
/* ------------------------------------------------------------------ */

/* Common params shared by all HTTP method handlers */
static const PodHandlerParamInfo http_common_params[] = {
    { "url",              "string",  "Target URL",                             TRUE  },
    { "body",             "string",  "Request body content",                   FALSE },
    { "content_type",     "string",  "Content-Type header",                    FALSE },
    { "headers",          "string",  "JSON string of key:value header pairs",  FALSE },
    { "auth_type",        "string",  "Auth type: bearer, basic, or api_key",   FALSE },
    { "auth_value",       "string",  "Token, credentials, or API key value",   FALSE },
    { "auth_header",      "string",  "Custom header name for api_key auth",    FALSE },
    { "timeout",          "integer", "Per-request timeout in seconds",         FALSE },
    { "follow_redirects", "string",  "Follow redirects (true/false)",          FALSE }
};

static const PodHandlerParamInfo http_request_params[] = {
    { "method",           "string",  "HTTP method (GET, POST, etc.)",          TRUE  },
    { "url",              "string",  "Target URL",                             TRUE  },
    { "body",             "string",  "Request body content",                   FALSE },
    { "content_type",     "string",  "Content-Type header",                    FALSE },
    { "headers",          "string",  "JSON string of key:value header pairs",  FALSE },
    { "auth_type",        "string",  "Auth type: bearer, basic, or api_key",   FALSE },
    { "auth_value",       "string",  "Token, credentials, or API key value",   FALSE },
    { "auth_header",      "string",  "Custom header name for api_key auth",    FALSE },
    { "timeout",          "integer", "Per-request timeout in seconds",         FALSE },
    { "follow_redirects", "string",  "Follow redirects (true/false)",          FALSE }
};

static const PodHandlerParamInfo download_params[] = {
    { "url",              "string",  "URL to download from",                   TRUE  },
    { "output_path",      "string",  "Local file path to write to",            TRUE  },
    { "auth_type",        "string",  "Auth type: bearer, basic, or api_key",   FALSE },
    { "auth_value",       "string",  "Token, credentials, or API key value",   FALSE },
    { "auth_header",      "string",  "Custom header name for api_key auth",    FALSE }
};

static const PodHandlerParamInfo upload_params[] = {
    { "url",              "string",  "URL to upload to",                       TRUE  },
    { "file_path",        "string",  "Local file path to upload",              TRUE  },
    { "field_name",       "string",  "Form field name (default: file)",        FALSE },
    { "auth_type",        "string",  "Auth type: bearer, basic, or api_key",   FALSE },
    { "auth_value",       "string",  "Token, credentials, or API key value",   FALSE },
    { "auth_header",      "string",  "Custom header name for api_key auth",    FALSE }
};

static const PodHandlerParamInfo oauth2_refresh_params[] = {
    { "token_url",        "string",  "OAuth2 token endpoint URL",              TRUE  },
    { "client_id",        "string",  "OAuth2 client ID",                       TRUE  },
    { "client_secret",    "string",  "OAuth2 client secret",                   TRUE  },
    { "refresh_token",    "string",  "OAuth2 refresh token",                   TRUE  },
    { "scope",            "string",  "OAuth2 scope (space-delimited)",         FALSE }
};

static const PodHandlerParamInfo paginate_params[] = {
    { "url",              "string",  "Base URL to paginate",                   TRUE  },
    { "strategy",         "string",  "Pagination strategy: link_header, cursor, offset", TRUE },
    { "max_pages",        "integer", "Maximum pages to fetch (default 10)",    FALSE },
    { "cursor_param",     "string",  "Query param name for cursor/offset",     FALSE },
    { "cursor_path",      "string",  "JSON path to cursor in response",        FALSE },
    { "auth_type",        "string",  "Auth type: bearer, basic, or api_key",   FALSE },
    { "auth_value",       "string",  "Token, credentials, or API key value",   FALSE },
    { "auth_header",      "string",  "Custom header name for api_key auth",    FALSE }
};

static const PodHandlerParamInfo *
pod_network_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "http_get") == 0 ||
        g_strcmp0(handler_name, "http_post") == 0 ||
        g_strcmp0(handler_name, "http_put") == 0 ||
        g_strcmp0(handler_name, "http_delete") == 0 ||
        g_strcmp0(handler_name, "http_patch") == 0 ||
        g_strcmp0(handler_name, "http_head") == 0 ||
        g_strcmp0(handler_name, "http_options") == 0)
    {
        *n_params = G_N_ELEMENTS(http_common_params);
        return http_common_params;
    }
    else if (g_strcmp0(handler_name, "http_request") == 0)
    {
        *n_params = G_N_ELEMENTS(http_request_params);
        return http_request_params;
    }
    else if (g_strcmp0(handler_name, "download") == 0)
    {
        *n_params = G_N_ELEMENTS(download_params);
        return download_params;
    }
    else if (g_strcmp0(handler_name, "upload") == 0)
    {
        *n_params = G_N_ELEMENTS(upload_params);
        return upload_params;
    }
    else if (g_strcmp0(handler_name, "oauth2_refresh") == 0)
    {
        *n_params = G_N_ELEMENTS(oauth2_refresh_params);
        return oauth2_refresh_params;
    }
    else if (g_strcmp0(handler_name, "paginate") == 0)
    {
        *n_params = G_N_ELEMENTS(paginate_params);
        return paginate_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_network_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_network_module_handle_event;
    iface->get_supported_handlers = pod_network_module_get_supported_handlers;
    iface->get_handler_params     = pod_network_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_network_module_get_name(PodModule *module)
{
    (void)module;
    return "network";
}

static const gchar *
pod_network_module_get_description(PodModule *module)
{
    (void)module;
    return "HTTP client handler using libsoup for GET, POST, PUT, DELETE, "
           "PATCH, HEAD, OPTIONS, file download/upload, OAuth2, and pagination";
}

static const gchar *
pod_network_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  network:\n"
        "    enabled: true\n"
        "    timeout_seconds: 30\n"
        "    default_user_agent: \"Podomation/1.0\"\n"
        "    max_redirects: 5\n";
}

static const gchar *
pod_network_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  network:\n"
        "    enabled: true\n"
        "    timeout_seconds: 30        # default HTTP request timeout\n"
        "    default_user_agent: \"Podomation/1.0\"  # User-Agent header\n"
        "    max_redirects: 5           # maximum redirect hops\n"
        "\n"
        "HANDLERS\n"
        "  http_get       Perform an HTTP GET request\n"
        "  http_post      Perform an HTTP POST request\n"
        "  http_put       Perform an HTTP PUT request\n"
        "  http_delete    Perform an HTTP DELETE request\n"
        "  http_patch     Perform an HTTP PATCH request\n"
        "  http_head      Perform an HTTP HEAD request\n"
        "  http_options   Perform an HTTP OPTIONS request\n"
        "  http_request   Generic HTTP request (method as param)\n"
        "  download       Download response body to a file\n"
        "  upload         Upload a file as multipart/form-data\n"
        "  oauth2_refresh Refresh an OAuth2 access token\n"
        "  paginate       Fetch multiple pages from a paginated API\n"
        "\n"
        "COMMON PARAMS (all HTTP method handlers)\n"
        "  url              (string, required)  Target URL\n"
        "  body             (string, optional)  Request body content\n"
        "  content_type     (string, optional)  Content-Type header\n"
        "  headers          (string, optional)  JSON key:value header pairs\n"
        "  auth_type        (string, optional)  bearer, basic, or api_key\n"
        "  auth_value       (string, optional)  Token/credentials/key value\n"
        "  auth_header      (string, optional)  Header name for api_key auth\n"
        "  timeout          (integer, optional) Per-request timeout (seconds)\n"
        "  follow_redirects (string, optional)  true/false (default true)\n"
        "\n"
        "REDIRECTS\n"
        "  A request carrying a credential -- auth_type/auth_value, user:pass@\n"
        "  in the URL, or a custom header named like Authorization, Cookie or\n"
        "  *token*/*key*/*secret*/*auth* -- never follows a redirect; a 3xx\n"
        "  fails naming the address to configure instead.  oauth2_refresh is\n"
        "  always such a request.  follow_redirects: false still returns the\n"
        "  3xx itself (status_code and Location) without following it.\n"
        "\n"
        "RETURNS (HTTP method handlers)\n"
        "  {status_code (uint32), message_body (string),\n"
        "   response_header (dict of string->string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Health check with bearer auth\n"
        "  pod hc = timer_event->new(30000);\n"
        "  hc->on_tick => network->http_get(\n"
        "    url: \"https://api.example.com/health\",\n"
        "    auth_type: \"bearer\", auth_value: \"my-token\");\n"
        "\n"
        "  # PUT JSON data\n"
        "  pod fw = inotify_event->new(\"/tmp/data\");\n"
        "  fw->on_create => network->http_put(\n"
        "    url: \"https://api.example.com/resource\",\n"
        "    body: '{\"key\": \"value\"}',\n"
        "    content_type: \"application/json\");\n"
        "\n"
        "  # Download a file\n"
        "  network->download(url: \"https://example.com/file.zip\",\n"
        "                    output_path: \"/tmp/file.zip\");\n"
        "\n"
        "  # Upload a file\n"
        "  network->upload(url: \"https://api.example.com/upload\",\n"
        "                  file_path: \"/tmp/report.csv\",\n"
        "                  auth_type: \"bearer\", auth_value: \"token\");\n"
        "\n"
        "  # OAuth2 token refresh\n"
        "  network->oauth2_refresh(\n"
        "    token_url: \"https://auth.example.com/token\",\n"
        "    client_id: \"id\", client_secret: \"secret\",\n"
        "    refresh_token: \"rt\");\n"
        "\n"
        "  # Paginated API fetch\n"
        "  network->paginate(\n"
        "    url: \"https://api.example.com/items\",\n"
        "    strategy: \"link_header\", max_pages: 5);\n"
        "\n"
        "NOTES\n"
        "  - Uses libsoup-3.0 for HTTP. While a request is on its way the\n"
        "    engine goes on with other things (see \"Pending answers\" in\n"
        "    docs/engine-features.org).\n"
        "  - timeout_seconds and timeout are for a server that is silent. One\n"
        "    that is not, and never finishes, is given up after 10 minutes, or\n"
        "    an hour for download, upload and paginate.\n"
        "  - POST body defaults to application/x-www-form-urlencoded.\n"
        "  - PUT/PATCH/DELETE body defaults to application/json.\n"
        "  - The session is lazily created and reused across requests.\n"
        "  - Basic auth value should be 'user:password' format.\n"
        "  - Pagination strategies: link_header, cursor, offset.\n";
}

static gboolean
pod_network_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_network_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_network_module_configure(PodModule *module,
                             gpointer   config)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(module);
    PodConfig        *cfg;
    PodNetworkConfig *net_config;

    if (config == NULL)
        return;

    cfg        = POD_CONFIG(config);
    net_config = &cfg->modules.network;
    self->timeout_seconds = net_config->timeout_seconds;

    g_free(self->default_user_agent);
    self->default_user_agent = g_strdup(net_config->default_user_agent);

    self->max_redirects = net_config->max_redirects;

    /* Re-create session if already initialised so new config applies */
    if (self->session != NULL)
    {
        g_object_unref(self->session);
        self->session = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_network_module_dispose(GObject *object)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(object);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_network_module_parent_class)->dispose(object);
}

static void
pod_network_module_finalize(GObject *object)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(object);

    g_free(self->default_user_agent);

    G_OBJECT_CLASS(pod_network_module_parent_class)->finalize(object);
}

static void
pod_network_module_class_init(PodNetworkModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_network_module_dispose;
    object_class->finalize = pod_network_module_finalize;

    module_class->get_name           = pod_network_module_get_name;
    module_class->get_description    = pod_network_module_get_description;
    module_class->get_config_example = pod_network_module_get_config_example;
    module_class->get_help           = pod_network_module_get_help;
    module_class->activate           = pod_network_module_activate;
    module_class->deactivate         = pod_network_module_deactivate;
    module_class->configure          = pod_network_module_configure;
}

static void
pod_network_module_init(PodNetworkModule *self)
{
    self->session            = NULL;
    self->timeout_seconds    = 30;
    self->default_user_agent = g_strdup("Podomation/1.0");
    self->max_redirects      = 5;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_NETWORK_MODULE;
}
