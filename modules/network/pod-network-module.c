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
#include <core/pod-json-private.h>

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
    guint        max_response_bytes;
};

enum
{
    NETWORK_PROP_0,
    NETWORK_PROP_MAX_RESPONSE_BYTES,
    NETWORK_N_PROPS
};

static GParamSpec *network_properties[NETWORK_N_PROPS];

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
 * Headers of a rule no longer than this are parsed without a turn, as the
 * json module parses such a text where it stands.
 */
#define NETWORK_HEADERS_NO_TURN ((gsize)64 * 1024)

/* A tree, and the turn that was taken for it. */
typedef struct
{
    JsonParser   *parser;       /* NULL if the text is no JSON */
    gsize         bytes;        /* of the turn; 0 if none was taken */
    GCancellable *cancellable;
} NetworkTree;

/* The tree goes first, then the turn. */
static void
network_tree_clear(NetworkTree *tree)
{
    g_clear_object(&tree->parser);
    if (tree->bytes > 0)
        pod_json_turn_give(tree->bytes, tree->cancellable);
    tree->bytes = 0;
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(NetworkTree, network_tree_clear)

/*
 * Parses @text into @tree, which is zeroed, taking a turn first if @text is
 * longer than @no_turn bytes. The turn waits with the job's cancellable,
 * which network_job_work() has made the thread's current one: NULL where
 * the work is done in place, and nothing waits there.
 *
 * FALSE, with @error set, only if the wait was cancelled. Whether the text
 * could be read is for tree->parser to say.
 */
static gboolean
network_tree_parse(NetworkTree  *tree,
                   const gchar  *text,
                   gsize         no_turn,
                   GError      **error)
{
    gsize length = strlen(text);

    tree->cancellable = g_cancellable_get_current();
    if (length > no_turn)
    {
        if (!pod_json_turn_take(length, tree->cancellable, error))
            return FALSE;
        tree->bytes = length;
    }
    tree->parser = network_json_parse(text);
    return TRUE;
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
 * Reads the whole number @name of the a{sv} @params into @out, which keeps
 * what it had when there is none. "12abc", "-1" and anything beyond a guint
 * are refused rather than read as something else. The message names the
 * argument and never the value: a misplaced argument may be a credential.
 */
static gboolean
network_read_number(GVariant     *params,
                    const gchar  *name,
                    guint        *out,
                    GError      **error)
{
    g_autoptr(GVariant) value = NULL;
    guint64             number = 0;
    gboolean            ok = FALSE;

    value = g_variant_lookup_value(params, name, NULL);
    if (value == NULL)
        return TRUE;

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
    {
        g_autofree gchar *text = NULL;

        text = g_strstrip(g_variant_dup_string(value, NULL));
        /* "" is how an omitted argument arrives. */
        if (text[0] == '\0')
            return TRUE;
        ok = g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT, &number, NULL);
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32))
    {
        number = g_variant_get_uint32(value);
        ok = TRUE;
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64))
    {
        number = g_variant_get_uint64(value);
        ok = number <= G_MAXUINT;
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
    {
        ok = g_variant_get_int32(value) >= 0;
        number = ok ? (guint64)g_variant_get_int32(value) : 0;
    }
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
    {
        ok = g_variant_get_int64(value) >= 0 &&
             g_variant_get_int64(value) <= G_MAXUINT;
        number = ok ? (guint64)g_variant_get_int64(value) : 0;
    }

    if (!ok)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "'%s' must be a whole number from 0 to %u",
                    name, G_MAXUINT);
        return FALSE;
    }

    *out = (guint)number;
    return TRUE;
}

/* The same for a switch: true/false, yes/no or 1/0, in any case. */
static gboolean
network_read_switch(GVariant     *params,
                    const gchar  *name,
                    gboolean     *out,
                    GError      **error)
{
    g_autoptr(GVariant) value = NULL;

    value = g_variant_lookup_value(params, name, NULL);
    if (value == NULL)
        return TRUE;

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
    {
        *out = g_variant_get_boolean(value);
        return TRUE;
    }
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
    {
        const gchar *text = g_variant_get_string(value, NULL);

        if (text[0] == '\0')
            return TRUE;
        if (g_ascii_strcasecmp(text, "true") == 0 ||
            g_ascii_strcasecmp(text, "yes") == 0 ||
            g_strcmp0(text, "1") == 0)
        {
            *out = TRUE;
            return TRUE;
        }
        if (g_ascii_strcasecmp(text, "false") == 0 ||
            g_ascii_strcasecmp(text, "no") == 0 ||
            g_strcmp0(text, "0") == 0)
        {
            *out = FALSE;
            return TRUE;
        }
    }

    g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                "'%s' must be true/false, yes/no or 1/0", name);
    return FALSE;
}

/*
 * Extract a boolean parameter from an a{sv} dict, which
 * network_check_params() has already accepted.
 */
static gboolean
get_bool_param(GVariant *params, const gchar *key, gboolean default_val)
{
    gboolean value = default_val;

    if (params != NULL)
        network_read_switch(params, key, &value, NULL);
    return value;
}

/*
 * Extract a number from an a{sv} dict, which network_check_params() has
 * already accepted. 0 asks for the default.
 */
static guint
get_uint_param(GVariant *params, const gchar *key, guint default_val)
{
    guint value = 0;

    if (params != NULL)
        network_read_number(params, key, &value, NULL);
    return value > 0 ? value : default_val;
}

/* Whether @name is an HTTP token (RFC 9110), as a method or a header name
 * has to be: anything else can start another line of the request. */
static gboolean
network_is_token(const gchar *name)
{
    const gchar *p;

    if (name == NULL || name[0] == '\0')
        return FALSE;
    for (p = name; *p != '\0'; p++)
    {
        if (!g_ascii_isalnum(*p) && strchr("!#$%&'*+-.^_`|~", *p) == NULL)
            return FALSE;
    }
    return TRUE;
}

static gboolean
network_has_newline(const gchar *text)
{
    return text != NULL && strpbrk(text, "\r\n") != NULL;
}

/*
 * Whether the JSON @text writes a NUL as \u0000. json-glib would hand over
 * the string cut short there, with nothing to tell it by.
 */
static gboolean
network_json_writes_nul(const gchar *text)
{
    const gchar *p;

    for (p = text; *p != '\0'; p++)
    {
        if (*p != '\\' || p[1] == '\0')
            continue;
        if (strncmp(p + 1, "u0000", 5) == 0)
            return TRUE;
        p++;   /* the escaped character starts no escape of its own */
    }
    return FALSE;
}

/*
 * The string argument @name, NULL in @out when it is absent or "". A dict
 * may hold something else, which would be passed over without a word.
 */
static gboolean
network_read_string(GVariant     *params,
                    const gchar  *name,
                    const gchar **out,
                    GError      **error)
{
    g_autoptr(GVariant) value = NULL;

    *out = NULL;
    value = g_variant_lookup_value(params, name, NULL);
    if (value == NULL)
        return TRUE;
    if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "'%s' must be a string", name);
        return FALSE;
    }
    /* Borrowed from @params, which holds the value too. */
    if (g_variant_get_string(value, NULL)[0] != '\0')
        *out = g_variant_get_string(value, NULL);
    return TRUE;
}

/*
 * Whether the header @name says how a request is framed or who it is for,
 * or is about the connection. libsoup sets those itself; one from a rule
 * goes out beside libsoup's own, and with headers taken from an event a
 * stranger would frame the request.
 *
 * Proxy-Authorization is the proxy's credential. Through the tunnel of an
 * https proxy the request's headers reach the server and not the proxy, so
 * it would hand the server the proxy's password.
 */
static gboolean
network_header_is_reserved(const gchar *name)
{
    static const gchar *const reserved[] = {
        "Host", "Content-Length", "Transfer-Encoding", "TE", "Trailer",
        "Connection", "Keep-Alive", "Proxy-Connection", "Upgrade", "Expect",
        "Proxy-Authorization", NULL
    };
    guint i;

    for (i = 0; reserved[i] != NULL; i++)
    {
        if (g_ascii_strcasecmp(name, reserved[i]) == 0)
            return TRUE;
    }
    return FALSE;
}

/*
 * The headers argument, looked at before a request is made of it. What
 * cannot be applied as written fails the call: the request would otherwise
 * go out without what the rule gives it, which may be its credential.
 * So does a name that auth_type sets too, which would replace the credential.
 * Runs on the worker thread, as the parsing of it can take a while.
 * No message repeats anything of a value.
 */
static gboolean
network_check_headers(GVariant  *params,
                      GError   **error)
{
    g_auto(NetworkTree)   tree = { 0 };
    g_autoptr(GList)      members = NULL;
    g_autoptr(GHashTable) seen = NULL;
    const gchar          *text = NULL;
    const gchar          *problem = NULL;
    const gchar          *auth_type = NULL;
    const gchar          *auth_header = NULL;
    const gchar          *auth_name = NULL;
    JsonNode             *root;
    JsonObject           *object;
    GList                *l;

    if (!network_read_string(params, "headers", &text, error) ||
        !network_read_string(params, "auth_type", &auth_type, error) ||
        !network_read_string(params, "auth_header", &auth_header, error))
        return FALSE;
    if (text == NULL)
        return TRUE;

    /* The header that apply_auth_headers() is going to set, if any. */
    if (auth_type != NULL && g_ascii_strcasecmp(auth_type, "api_key") == 0)
        auth_name = auth_header != NULL ? auth_header : "X-API-Key";
    else if (auth_type != NULL)
        auth_name = "Authorization";

    if (network_json_writes_nul(text))
        problem = "has a NUL in it";
    else if (!network_tree_parse(&tree, text, NETWORK_HEADERS_NO_TURN, error))
        return FALSE;
    else if (tree.parser == NULL)
        problem = "is no JSON that can be read";
    else if ((root = json_parser_get_root(tree.parser)) == NULL ||
             !JSON_NODE_HOLDS_OBJECT(root))
        problem = "is no JSON object";

    if (problem != NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "'headers' %s", problem);
        return FALSE;
    }

    object = json_node_get_object(root);
    members = json_object_get_members(object);
    seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (l = members; l != NULL; l = l->next)
    {
        const gchar *name = l->data;
        JsonNode    *node = json_object_get_member(object, name);

        if (!network_is_token(name))
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "'headers' has a name that is no HTTP "
                                "token");
            return FALSE;
        }
        if (network_header_is_reserved(name))
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "'headers' must not set %s", name);
            return FALSE;
        }
        if (auth_name != NULL && g_ascii_strcasecmp(name, auth_name) == 0)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "'headers' sets %s, which auth_type sets too", name);
            return FALSE;
        }
        /* Header names know no case: the one would replace the other. */
        if (!g_hash_table_add(seen, g_ascii_strdown(name, -1)))
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "'headers' names %s twice", name);
            return FALSE;
        }
        if (!JSON_NODE_HOLDS_VALUE(node) ||
            json_node_get_value_type(node) != G_TYPE_STRING ||
            network_has_newline(json_node_get_string(node)))
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "'headers': the value of %s must be a string "
                        "without CR or LF", name);
            return FALSE;
        }
    }
    return TRUE;
}

/*
 * What can be said against a call's arguments without parsing anything
 * large, before any of it is used. The headers are looked at on the worker
 * thread: network_check_headers().
 */
static gboolean
network_check_params(const gchar  *event_name,
                     GVariant     *params,
                     GError      **error)
{
    const gchar *auth_type    = NULL;
    const gchar *auth_value   = NULL;
    const gchar *auth_header  = NULL;
    const gchar *content_type = NULL;
    const gchar *method       = NULL;
    const gchar *field_name   = NULL;
    const gchar *file_path    = NULL;
    const gchar *problem      = NULL;
    guint        number       = 0;
    gboolean     follow       = TRUE;

    if (!network_read_number(params, "timeout", &number, error) ||
        !network_read_number(params, "max_pages", &number, error) ||
        !network_read_switch(params, "follow_redirects", &follow, error) ||
        !network_read_string(params, "auth_type", &auth_type, error) ||
        !network_read_string(params, "auth_value", &auth_value, error) ||
        !network_read_string(params, "auth_header", &auth_header, error) ||
        !network_read_string(params, "content_type", &content_type, error))
        return FALSE;

    /* The message may name it: it is one of the names on the list. */
    if (auth_header != NULL && network_header_is_reserved(auth_header))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "'auth_header' must not be %s", auth_header);
        return FALSE;
    }

    if (auth_type == NULL && auth_value != NULL)
        problem = "'auth_value' is given without 'auth_type'";
    else if (auth_type != NULL && auth_value == NULL)
        problem = "'auth_type' is given without 'auth_value'";
    else if (auth_type != NULL &&
             g_ascii_strcasecmp(auth_type, "bearer") != 0 &&
             g_ascii_strcasecmp(auth_type, "basic") != 0 &&
             g_ascii_strcasecmp(auth_type, "api_key") != 0)
        problem = "'auth_type' must be bearer, basic or api_key";
    /* basic is sent encoded, so whatever is in it stays in it. */
    else if (auth_type != NULL &&
             g_ascii_strcasecmp(auth_type, "basic") != 0 &&
             network_has_newline(auth_value))
        problem = "'auth_value' must not hold CR or LF";
    else if (auth_header != NULL && !network_is_token(auth_header))
        problem = "'auth_header' is no HTTP header name";
    else if (network_has_newline(content_type))
        problem = "'content_type' must not hold CR or LF";
    else if (g_strcmp0(event_name, "http_request") == 0)
    {
        if (!network_read_string(params, "method", &method, error))
            return FALSE;
        if (method != NULL && !network_is_token(method))
            problem = "'method' is no HTTP method";
    }
    else if (g_strcmp0(event_name, "upload") == 0)
    {
        g_autofree gchar *basename = NULL;

        if (!network_read_string(params, "field_name", &field_name, error) ||
            !network_read_string(params, "file_path", &file_path, error))
            return FALSE;
        /* Both are written into the headers of the multipart body. */
        basename = file_path != NULL ? g_path_get_basename(file_path) : NULL;
        if (network_has_newline(field_name))
            problem = "'field_name' must not hold CR or LF";
        else if (network_has_newline(basename))
            problem = "'file_path' must not name a file with CR or LF";
    }

    if (problem != NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            problem);
        return FALSE;
    }
    return TRUE;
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
    g_auto(NetworkTree) tree = { 0 };
    JsonNode   *root;
    JsonObject *obj;
    GList      *members;
    GList      *l;
    SoupMessageHeaders *hdrs;

    if (headers_json == NULL || headers_json[0] == '\0')
        return;

    /* Cancelled: network_job_message() sends nothing then. */
    if (!network_tree_parse(&tree, headers_json, NETWORK_HEADERS_NO_TURN,
                            NULL) ||
        tree.parser == NULL)
        return;

    root = json_parser_get_root(tree.parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        return;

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
}

/*
 * Whether a custom header of this name is known to hold no secret.
 *
 * The headers parameter is free-form JSON and a secret can go by any name
 * (X-Signature, X-Hub-Signature), so the list is of what is harmless and
 * everything else is taken for a credential. That costs a redirect the
 * person can configure around; erring the other way costs the secret.
 * A name is only added with a reason why it cannot hold one.
 */
static gboolean
header_name_is_harmless(const gchar *name)
{
    static const gchar *const harmless[] = {
        "Accept", "Accept-Language", "User-Agent", NULL
    };
    guint i;

    for (i = 0; harmless[i] != NULL; i++)
    {
        if (g_ascii_strcasecmp(name, harmless[i]) == 0)
            return TRUE;
    }

    return FALSE;
}

/*
 * Whether a request built from @url and @params carries a credential:
 * an auth_type/auth_value pair, userinfo in the URL (libsoup answers a
 * 401 challenge with it), or a custom header that is not harmless.  Such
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

    /*
     * With libsoup's flags, so that what it takes this takes too, and a
     * URL that cannot be read counts. A request that is about to be sent is
     * asked once more, as it then is: message_carries_credentials().
     */
    if (url != NULL)
    {
        uri = g_uri_parse(url, SOUP_HTTP_URI_FLAGS, NULL);
        if (uri == NULL || g_uri_get_userinfo(uri) != NULL)
            return TRUE;
    }

    if (headers_json != NULL && headers_json[0] != '\0')
    {
        g_auto(NetworkTree) tree = { 0 };
        JsonNode   *root;
        JsonObject *obj;
        GList      *members;
        GList      *l;
        gboolean    found = FALSE;

        /* Not looked at, because cancelled: taken to carry one. */
        if (!network_tree_parse(&tree, headers_json, NETWORK_HEADERS_NO_TURN,
                                NULL))
            return TRUE;
        /* Unparseable headers are not applied, so they carry nothing. */
        if (tree.parser == NULL)
            return FALSE;

        root = json_parser_get_root(tree.parser);
        if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
            return FALSE;

        obj = json_node_get_object(root);
        members = json_object_get_members(obj);
        for (l = members; l != NULL && !found; l = l->next)
            found = !header_name_is_harmless((const gchar *)l->data);
        g_list_free(members);

        return found;
    }

    return FALSE;
}

/* The headers that never go from one message to the next. */
static const gchar *const credential_headers[] = {
    "Authorization", "Proxy-Authorization", "Cookie", NULL
};

static gboolean
is_credential_header(const gchar *name)
{
    guint i;

    for (i = 0; credential_headers[i] != NULL; i++)
    {
        if (g_ascii_strcasecmp(name, credential_headers[i]) == 0)
            return TRUE;
    }
    return FALSE;
}

/*
 * Whether @msg, as it is about to be sent, has a credential: a user in its
 * URI as libsoup read it, or one of the headers above, however it got
 * there. Ask before network_set_url_credentials(), which takes the user
 * out of the URI.
 */
static gboolean
message_carries_credentials(SoupMessage *msg)
{
    GUri               *uri     = soup_message_get_uri(msg);
    SoupMessageHeaders *headers = soup_message_get_request_headers(msg);
    guint               i;

    if (g_uri_get_user(uri) != NULL)
        return TRUE;
    for (i = 0; credential_headers[i] != NULL; i++)
    {
        if (soup_message_headers_get_one(headers,
                                         credential_headers[i]) != NULL)
            return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* What the answers under way may weigh together                      */
/* ------------------------------------------------------------------ */

/*
 * As many as 64 rules can be waiting for an answer each, so a limit for
 * one is not a limit for the process. This is the one for all of them:
 * what has been read, and not yet been given to the engine.
 */
#define NETWORK_ANSWER_BUDGET ((gsize)128 * 1024 * 1024)

G_LOCK_DEFINE_STATIC(network_held);
static gsize network_held;

/*
 * One handler's share of it. The worker thread that reads and the handler
 * that waits each have a reference, and the share is given back with the
 * last: the answer is on its way to the engine until the handler has it,
 * and a worker nobody waits for still holds what it has read.
 */
typedef struct
{
    gint  references;   /* atomic */
    gsize bytes;        /* under network_held */
} NetworkHold;

static NetworkHold *
network_hold_new(void)
{
    NetworkHold *hold = g_new0(NetworkHold, 1);

    hold->references = 1;
    return hold;
}

static NetworkHold *
network_hold_ref(NetworkHold *hold)
{
    g_atomic_int_inc(&hold->references);
    return hold;
}

static void
network_hold_unref(NetworkHold *hold)
{
    if (!g_atomic_int_dec_and_test(&hold->references))
        return;

    G_LOCK(network_held);
    network_held -= hold->bytes;
    G_UNLOCK(network_held);
    g_free(hold);
}

/* Adds @bytes to what @hold has. It fails, and does not wait, if that is
 * more than there is room for. */
static gboolean
network_hold_take(NetworkHold  *hold,
                  gsize         bytes,
                  GError      **error)
{
    gboolean room;

    G_LOCK(network_held);
    room = bytes <= NETWORK_ANSWER_BUDGET - network_held;
    if (room)
    {
        network_held += bytes;
        hold->bytes  += bytes;
    }
    G_UNLOCK(network_held);

    if (!room)
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                    "the answers under way are together larger than the "
                    "%" G_GSIZE_FORMAT " bytes allowed for all of them",
                    NETWORK_ANSWER_BUDGET);
    return room;
}

/* The error of an answer that is over max_response_bytes. */
static void
network_set_too_large(GError      **error,
                      const gchar  *what,
                      guint         limit)
{
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                "%s larger than the %u bytes allowed (max_response_bytes)",
                what, limit);
}

/*
 * @body as the string that goes into a result, repaired where it is not
 * UTF-8. A repair makes three bytes of one, so the limit is looked at
 * again: @room is what the string may have. What the repair added is taken
 * from the budget. An answer ends at its first NUL.
 */
static gchar *
network_answer_text(GBytes       *body,
                    gsize         room,
                    const gchar  *what,
                    guint         limit,
                    NetworkHold  *hold,
                    GError      **error)
{
    gsize             length = 0;
    const gchar      *data   = g_bytes_get_data(body, &length);
    g_autofree gchar *text   = NULL;
    gsize             made;

    text = length > 0 ? g_strndup(data, length) : g_strdup("");
    if (!g_utf8_validate(text, -1, NULL))
    {
        gchar *valid = g_utf8_make_valid(text, -1);

        g_debug("Network: replaced invalid UTF-8");
        g_free(text);
        text = valid;
    }

    made = strlen(text);
    if (made > room)
    {
        network_set_too_large(error, what, limit);
        return NULL;
    }
    if (made > length && !network_hold_take(hold, made - length, error))
        return NULL;
    return (gchar *)g_steal_pointer(&text);
}

/*
 * Build a standard HTTP response a{sv} dict with status_code,
 * message_body, and response_header. @text is taken.
 */
static GVariant *
build_http_response(SoupMessage *msg, gchar *text)
{
    GVariantBuilder builder;
    GVariantBuilder header_builder;
    SoupMessageHeaders *resp_headers;
    SoupMessageHeadersIter iter;
    const gchar *hdr_name;
    const gchar *hdr_value;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    /* status_code */
    g_variant_builder_add(&builder, "{sv}",
                          "status_code",
                          g_variant_new_uint32(soup_message_get_status(msg)));

    /* message_body */
    g_variant_builder_add(&builder, "{sv}",
                          "message_body",
                          g_variant_new_take_string(text));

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

/* Gives @msg the body that @params name, if they name one. */
static void
apply_request_body(SoupMessage *msg,
                   const gchar *method,
                   GVariant    *params)
{
    const gchar *body_str     = get_string_param(params, "body");
    const gchar *content_type = get_string_param(params, "content_type");
    const gchar *ct;
    GBytes      *request_body;

    if (body_str == NULL || body_str[0] == '\0')
        return;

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
    const gchar *headers_json;

    msg = pod_http_message_new(method, url,
                               request_carries_credentials(url, params)
                                   ? POD_HTTP_CARRIES_CREDENTIALS
                                   : POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
        return NULL;

    headers_json = get_string_param(params, "headers");

    /* Set request body if provided */
    apply_request_body(msg, method, params);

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
    NetworkHold *hold;               /* of the answer budget */
    guint        max_redirects;
    guint        max_response_bytes;
};

static void
network_job_free(gpointer data)
{
    NetworkJob *job = data;

    g_object_unref(job->session);
    g_free(job->method);
    g_free(job->url);
    g_variant_unref(job->params);
    network_hold_unref(job->hold);
    g_free(job);
}

static GVariant *
network_job_work(gpointer       data,
                 GCancellable  *cancellable,
                 GError       **error)
{
    NetworkJob *job = data;
    GVariant   *answer = NULL;

    /* For network_tree_parse(), which is reached from all over. */
    if (cancellable != NULL)
        g_cancellable_push_current(cancellable);
    if (network_check_headers(job->params, error))
        answer = job->work(job, cancellable, error);
    if (cancellable != NULL)
        g_cancellable_pop_current(cancellable);
    /* Put together here, on this thread, so that the engine's has nothing
     * left to do with the text but to take the variant. */
    if (answer != NULL)
        (void)g_variant_get_data(answer);
    return answer;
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
    NetworkHold       *hold;
    g_autofree gchar  *shown = NULL;
    guint              timeout;
    gboolean           answered;

    timeout = get_uint_param(params, "timeout", 0);

    job = g_new0(NetworkJob, 1);
    job->work    = work;
    job->session = network_session_for(self, timeout);
    job->method  = g_strdup(method);
    job->url     = g_strdup(url);
    job->params  = g_variant_ref(params);
    job->max_redirects      = self->max_redirects;
    job->max_response_bytes = self->max_response_bytes;
    hold      = network_hold_new();
    job->hold = network_hold_ref(hold);

    limit_seconds = MAX(limit_seconds, MAX(timeout, self->timeout_seconds));
    limit_seconds = MIN(limit_seconds, G_MAXUINT / 1000);

    answered = pod_pending_run(limit_seconds * 1000, network_job_work, job,
                               network_job_free, &answer, &error);
    /* The answer is the engine's from here on, or there is none. */
    network_hold_unref(hold);
    if (answered)
        return answer;

    /* Given up by the engine: nothing is wrong with the server. */
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        g_debug("Network: %s %s given up", method,
                shown = pod_http_url_for_log(url));
    else
        g_warning("Network: %s %s failed - %s", method,
                  shown = pod_http_url_for_log(url), error->message);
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

    /* Cancelled while the headers waited: they may not be on it. */
    if (g_cancellable_set_error_if_cancelled(g_cancellable_get_current(),
                                             error))
    {
        g_clear_object(&msg);
        return NULL;
    }
    if (msg == NULL)
    {
        g_autofree gchar *shown = pod_http_url_for_log(url);

        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "invalid URL '%s'", shown);
    }
    return msg;
}

/*
 * user:pass@ of the URL, sent as Basic with this message and no other.
 *
 * libsoup would leave that to the session's SoupAuthManager, which waits
 * for a 401, reads all of it without a limit, and keeps the password for
 * whatever is next sent to that server, by any rule.
 */
static void
network_set_url_credentials(SoupMessage *msg)
{
    GUri               *uri     = soup_message_get_uri(msg);
    SoupMessageHeaders *headers = soup_message_get_request_headers(msg);
    const gchar        *user    = g_uri_get_user(uri);
    const gchar        *password;
    g_autoptr(GUri)     bare    = NULL;

    if (user == NULL)
        return;

    password = g_uri_get_password(uri);
    /* What the rule says under auth_type or headers counts. */
    if (soup_message_headers_get_one(headers, "Authorization") == NULL)
    {
        g_autofree gchar *pair  = NULL;
        g_autofree gchar *value = NULL;

        pair  = g_strdup_printf("%s:%s", user,
                                password != NULL ? password : "");
        value = build_auth_header_value("basic", pair);
        soup_message_headers_replace(headers, "Authorization", value);
    }

    bare = soup_uri_copy(uri, SOUP_URI_USER, NULL, SOUP_URI_PASSWORD, NULL,
                         SOUP_URI_NONE);
    soup_message_set_uri(msg, bare);
}

/*
 * A 421 is read whole by libsoup, to send the request again, and nothing
 * on the message says otherwise. Cancelled as soon as the headers are in,
 * it reads none of it.
 */
static void
network_got_headers_cb(SoupMessage *msg,
                       gpointer     data)
{
    if (soup_message_get_status(msg) == SOUP_STATUS_MISDIRECTED_REQUEST)
        g_cancellable_cancel(data);
}

static void
network_cancelled_cb(GCancellable *cancellable,
                     gpointer      data)
{
    (void)cancellable;

    g_cancellable_cancel(data);
}

/*
 * Sends @msg, once, and returns its answer's body unread.
 *
 * soup_session_send() reads all of an answer before it returns wherever it
 * thinks it may have to send the message again: a redirect it follows, a
 * 401 or 407 while there is an auth manager that the message does not turn
 * off, and any 421. None of the three is let happen. The auth manager has
 * to stay in the session for that: without one libsoup still expects to
 * send a 401 again.
 */
static GInputStream *
network_send_once(NetworkJob    *job,
                  SoupMessage   *msg,
                  GCancellable  *cancellable,
                  GError       **error)
{
    g_autoptr(GCancellable) own    = g_cancellable_new();
    g_autoptr(GInputStream) stream = NULL;
    GError                 *failed = NULL;
    gulong                  heard;
    gulong                  linked = 0;

    soup_message_disable_feature(msg, SOUP_TYPE_AUTH_MANAGER);
    network_set_url_credentials(msg);

    heard = g_signal_connect(msg, "got-headers",
                             G_CALLBACK(network_got_headers_cb), own);
    if (cancellable != NULL)
        linked = g_cancellable_connect(cancellable,
                                       G_CALLBACK(network_cancelled_cb),
                                       own, NULL);

    stream = soup_session_send(job->session, msg, own, &failed);

    if (linked != 0)
        g_cancellable_disconnect(cancellable, linked);
    g_signal_handler_disconnect(msg, heard);

    if (soup_message_get_status(msg) == SOUP_STATUS_MISDIRECTED_REQUEST &&
        !g_cancellable_is_cancelled(cancellable))
    {
        g_clear_error(&failed);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "answered 421 Misdirected Request");
        return NULL;
    }
    if (stream == NULL)
    {
        g_propagate_error(error, failed);
        return NULL;
    }
    return (GInputStream *)g_steal_pointer(&stream);
}

/*
 * The method a redirect of @status is followed with, or NULL if it is not
 * followed and the 3xx is the answer. These are libsoup's own rules, which
 * this module had until it followed redirects itself.
 */
static const gchar *
network_redirect_method(guint        status,
                        const gchar *method,
                        gboolean    *drop_body)
{
    gboolean safe;

    *drop_body = FALSE;

    safe = g_strcmp0(method, SOUP_METHOD_GET) == 0 ||
           g_strcmp0(method, SOUP_METHOD_HEAD) == 0 ||
           g_strcmp0(method, SOUP_METHOD_OPTIONS) == 0 ||
           g_strcmp0(method, "PROPFIND") == 0 ||
           g_strcmp0(method, "TRACE") == 0;

    if (status == SOUP_STATUS_SEE_OTHER ||
        (status == SOUP_STATUS_FOUND && !safe) ||
        (status == SOUP_STATUS_MOVED_PERMANENTLY &&
         g_strcmp0(method, SOUP_METHOD_POST) == 0))
    {
        *drop_body = TRUE;
        return g_strcmp0(method, SOUP_METHOD_HEAD) == 0 ? method
                                                        : SOUP_METHOD_GET;
    }

    if (safe &&
        (status == SOUP_STATUS_MOVED_PERMANENTLY ||
         status == SOUP_STATUS_FOUND ||
         status == SOUP_STATUS_TEMPORARY_REDIRECT ||
         status == SOUP_STATUS_PERMANENT_REDIRECT))
        return method;

    return NULL;
}

/*
 * The message that follows @msg's redirect to @location: @method, the same
 * headers but those of a credential, and the body again unless @drop_body.
 */
static SoupMessage *
network_redirect_message(NetworkJob   *job,
                         SoupMessage  *msg,
                         const gchar  *method,
                         const gchar  *location,
                         gboolean      drop_body,
                         GError      **error)
{
    g_autoptr(GUri)         target = NULL;
    g_autofree gchar       *url = NULL;
    SoupMessage            *next;
    SoupMessageHeaders     *headers;
    SoupMessageHeadersIter  iter;
    const gchar            *name;
    const gchar            *value;

    target = g_uri_parse_relative(soup_message_get_uri(msg), location,
                                  G_URI_FLAGS_HAS_PASSWORD |
                                  G_URI_FLAGS_ENCODED_PATH |
                                  G_URI_FLAGS_ENCODED_QUERY |
                                  G_URI_FLAGS_ENCODED_FRAGMENT |
                                  G_URI_FLAGS_SCHEME_NORMALIZE, NULL);
    if (target == NULL || g_uri_get_host(target) == NULL ||
        g_uri_get_host(target)[0] == '\0' ||
        (g_strcmp0(g_uri_get_scheme(target), "http") != 0 &&
         g_strcmp0(g_uri_get_scheme(target), "https") != 0))
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "redirected to what is not an http or https URL");
        return NULL;
    }

    /* A password that a server puts in a Location is not the rule's. */
    if (g_uri_get_user(target) != NULL)
    {
        GUri *bare = soup_uri_copy(target, SOUP_URI_USER, NULL,
                                   SOUP_URI_PASSWORD, NULL, SOUP_URI_NONE);

        g_uri_unref(target);
        target = bare;
    }

    /*
     * CARRIES_CREDENTIALS whatever the request holds: it is what sets
     * NO_REDIRECT, and every hop is ours to follow.
     */
    url = g_uri_to_string(target);
    next = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    if (next == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "redirected to what is not an http or https URL");
        return NULL;
    }

    headers = soup_message_get_request_headers(next);
    soup_message_headers_iter_init(&iter,
                                   soup_message_get_request_headers(msg));
    while (soup_message_headers_iter_next(&iter, &name, &value))
    {
        /* Of the old address, or of a body that is set again if at all. */
        if (g_ascii_strcasecmp(name, "Host") == 0 ||
            g_ascii_strcasecmp(name, "Content-Type") == 0 ||
            g_ascii_strcasecmp(name, "Content-Length") == 0 ||
            g_ascii_strcasecmp(name, "Transfer-Encoding") == 0 ||
            g_ascii_strcasecmp(name, "Expect") == 0 ||
            g_ascii_strcasecmp(name, "Connection") == 0)
            continue;
        /* Never, whatever was decided about following. */
        if (is_credential_header(name))
            continue;
        soup_message_headers_replace(headers, name, value);
    }

    if (!drop_body)
        apply_request_body(next, method, job->params);
    return next;
}

/*
 * Sends *@message and returns its answer's body, which is the caller's to
 * read. One that is let go of before its end closes the connection.
 *
 * Redirects are followed here and not by libsoup, which would read each of
 * their bodies whole: they are dropped unread. *@message is then the last
 * message that was sent.
 */
static GInputStream *
network_job_open(NetworkJob    *job,
                 SoupMessage  **message,
                 GCancellable  *cancellable,
                 GError       **error)
{
    gboolean follow;
    gboolean credentialed;
    guint    hops;

    /* A credentialed request refuses a redirect there; one that is not to
     * follow any asks for the 3xx itself. */
    follow       = get_bool_param(job->params, "follow_redirects", TRUE);
    credentialed = (soup_message_get_flags(*message) &
                    SOUP_MESSAGE_NO_REDIRECT) != 0 ||
                   message_carries_credentials(*message);
    soup_message_add_flags(*message, SOUP_MESSAGE_NO_REDIRECT);

    for (hops = 0;; hops++)
    {
        g_autoptr(GInputStream)  stream = NULL;
        const gchar             *location;
        const gchar             *method;
        SoupMessage             *next;
        gboolean                 drop_body;

        stream = network_send_once(job, *message, cancellable, error);
        if (stream == NULL)
            return NULL;
        if (!follow)
            return (GInputStream *)g_steal_pointer(&stream);
        if (credentialed)
        {
            if (!pod_http_check_redirect(*message, error))
                return NULL;
            return (GInputStream *)g_steal_pointer(&stream);
        }

        method = network_redirect_method(soup_message_get_status(*message),
                                         soup_message_get_method(*message),
                                         &drop_body);
        location = soup_message_headers_get_one(
            soup_message_get_response_headers(*message), "Location");
        if (method == NULL || location == NULL || location[0] == '\0')
            return (GInputStream *)g_steal_pointer(&stream);

        if (hops >= job->max_redirects)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                        "redirected more than %u times (max_redirects)",
                        job->max_redirects);
            return NULL;
        }

        next = network_redirect_message(job, *message, method, location,
                                        drop_body, error);
        if (next == NULL)
            return NULL;
        g_clear_object(&stream);
        g_object_unref(*message);
        *message = next;
    }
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

#define NETWORK_READ_CHUNK (64 * 1024)

/*
 * Sends *@message and reads its answer, which may have @max_bytes after
 * decompression. A longer one is an error and not a short answer. What is
 * read counts against the budget of all answers.
 */
static GBytes *
network_job_send(NetworkJob    *job,
                 SoupMessage  **message,
                 gsize          max_bytes,
                 GCancellable  *cancellable,
                 GError       **error)
{
    g_autoptr(GInputStream) stream = NULL;
    g_autoptr(GByteArray)   body   = NULL;

    stream = network_job_open(job, message, cancellable, error);
    if (stream == NULL)
        return NULL;

    body = g_byte_array_new();
    for (;;)
    {
        g_autoptr(GBytes) chunk  = NULL;
        gconstpointer     data;
        gsize             length = 0;

        chunk = g_input_stream_read_bytes(stream, NETWORK_READ_CHUNK,
                                          cancellable, error);
        if (chunk == NULL)
            return NULL;
        data = g_bytes_get_data(chunk, &length);
        if (length == 0)
            break;
        if (length > max_bytes - body->len)
        {
            network_set_too_large(error, "the answer is",
                                  job->max_response_bytes);
            return NULL;
        }
        if (!network_hold_take(job->hold, length, error))
            return NULL;
        g_byte_array_append(body, data, (guint)length);
    }

    if (!network_answer_whole(*message, body->len, error))
        return NULL;
    return g_byte_array_free_to_bytes((GByteArray *)g_steal_pointer(&body));
}

/* The simple HTTP method handlers. */
static GVariant *
http_request_work(NetworkJob    *job,
                  GCancellable  *cancellable,
                  GError       **error)
{
    g_autoptr(SoupMessage) msg  = NULL;
    g_autoptr(GBytes)      body = NULL;
    gchar                 *text;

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
    body = network_job_send(job, &msg, job->max_response_bytes, cancellable,
                            error);
    if (body == NULL)
        return NULL;
    text = network_answer_text(body, job->max_response_bytes,
                               "the answer is", job->max_response_bytes,
                               job->hold, error);
    if (text == NULL)
        return NULL;

    {
        g_autofree gchar *shown = pod_http_url_for_log(job->url);

        g_debug("Network: %s %s -> %u", job->method, shown,
                soup_message_get_status(msg));
    }
    return build_http_response(msg, text);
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

    stream = network_job_open(job, &msg, cancellable, error);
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

#define NETWORK_UPLOAD_MAX ((gsize)64 * 1024 * 1024)

/*
 * The contents of the file at @path, which has to be a regular file of no
 * more than NETWORK_UPLOAD_MAX bytes. It is opened without waiting, since
 * opening a FIFO that nobody writes to would wait for good.
 */
static GBytes *
upload_read_file(const gchar  *path,
                 GCancellable *cancellable,
                 GError      **error)
{
    g_autoptr(GByteArray) data = NULL;
    struct stat           there;
    guint8                chunk[NETWORK_DOWNLOAD_CHUNK];
    gint                  fd;

    fd = g_open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY, 0);
    if (fd < 0)
    {
        download_set_errno(error, "open", path);
        return NULL;
    }
    if (fstat(fd, &there) != 0)
    {
        download_set_errno(error, "look at", path);
        goto fail;
    }
    if (!S_ISREG(there.st_mode))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_REGULAR_FILE,
                    "'%s' is not a regular file, and only one is uploaded",
                    path);
        goto fail;
    }

    data = g_byte_array_new();
    for (;;)
    {
        gssize got;

        if (there.st_size > (off_t)NETWORK_UPLOAD_MAX ||
            data->len > NETWORK_UPLOAD_MAX)
        {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                        "'%s' is larger than the %" G_GSIZE_FORMAT
                        " bytes that can be uploaded", path,
                        NETWORK_UPLOAD_MAX);
            goto fail;
        }
        if (g_cancellable_set_error_if_cancelled(cancellable, error))
            goto fail;

        got = read(fd, chunk, sizeof(chunk));
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
        {
            download_set_errno(error, "read", path);
            goto fail;
        }
        if (got == 0)
            break;
        g_byte_array_append(data, chunk, (guint)got);
    }

    g_close(fd, NULL);
    return g_byte_array_free_to_bytes((GByteArray *)g_steal_pointer(&data));

fail:
    g_close(fd, NULL);
    return NULL;
}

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
    gchar                    *text;

    file_path  = get_string_param(job->params, "file_path");
    field_name = get_string_param(job->params, "field_name");
    if (field_name == NULL || field_name[0] == '\0')
        field_name = "file";

    file = upload_read_file(file_path, cancellable, error);
    if (file == NULL)
        return NULL;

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
        g_autofree gchar *shown = pod_http_url_for_log(job->url);

        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "invalid URL '%s'", shown);
        return NULL;
    }
    apply_auth_headers(msg, job->params);

    body = network_job_send(job, &msg, job->max_response_bytes, cancellable,
                            error);
    if (body == NULL)
        return NULL;
    text = network_answer_text(body, job->max_response_bytes,
                               "the answer is", job->max_response_bytes,
                               job->hold, error);
    if (text == NULL)
        return NULL;

    {
        g_autofree gchar *shown = pod_http_url_for_log(job->url);

        g_debug("Network: UPLOAD %s -> %u", shown,
                soup_message_get_status(msg));
    }
    return build_http_response(msg, text);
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

/*
 * Appends "&@name=value" to a form body. Every byte of the value that is not
 * unreserved is escaped, so an & or = in a secret starts no other field.
 */
static void
form_append(GString     *body,
            const gchar *name,
            const gchar *value)
{
    g_autofree gchar *escaped = g_uri_escape_string(value, NULL, FALSE);

    g_string_append_printf(body, "&%s=%s", name, escaped);
}

static GVariant *
oauth2_refresh_work(NetworkJob    *job,
                    GCancellable  *cancellable,
                    GError       **error)
{
    const gchar            *scope = get_string_param(job->params, "scope");
    g_autoptr(SoupMessage)  msg     = NULL;
    g_autoptr(GBytes)       request = NULL;
    g_autoptr(GBytes)       answer  = NULL;
    g_auto(NetworkTree)     tree    = { 0 };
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
                    "invalid token_url");
        return NULL;
    }

    /* Build form-encoded body */
    body = g_string_new("grant_type=refresh_token");
    form_append(body, "client_id",
                get_string_param(job->params, "client_id"));
    form_append(body, "client_secret",
                get_string_param(job->params, "client_secret"));
    form_append(body, "refresh_token",
                get_string_param(job->params, "refresh_token"));
    if (scope != NULL && scope[0] != '\0')
        form_append(body, "scope", scope);
    request = g_string_free_to_bytes(body);
    soup_message_set_request_body_from_bytes(
        msg, "application/x-www-form-urlencoded", request);

    answer = network_job_send(job, &msg, job->max_response_bytes,
                              cancellable, error);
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
        if (!network_tree_parse(&tree, text, 0, error))
        {
            g_variant_builder_clear(&builder);
            return NULL;
        }
    }
    if (tree.parser != NULL)
        root = json_parser_get_root(tree.parser);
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
 * Extract a cursor value from a page's tree using a dot-separated path
 * (e.g. "meta.next_cursor").
 */
static gchar *
extract_json_cursor(JsonNode *root, const gchar *cursor_path)
{
    JsonObject *obj;
    gchar     **parts;
    guint       i;
    gchar      *cursor_val = NULL;

    if (root == NULL || cursor_path == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        return NULL;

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

/* @url with one more parameter in its query, name and value escaped. */
static gchar *
url_with_param(const gchar *url,
               const gchar *name,
               const gchar *value)
{
    g_autofree gchar *key = g_uri_escape_string(name, NULL, FALSE);
    g_autofree gchar *escaped = g_uri_escape_string(value, NULL, FALSE);

    return g_strdup_printf("%s%s%s=%s", url,
                           strchr(url, '?') != NULL ? "&" : "?", key,
                           escaped);
}

/* The port of @uri, the scheme's own if it names none. */
static gint
uri_port(GUri *uri)
{
    if (g_uri_get_port(uri) != -1)
        return g_uri_get_port(uri);
    return g_ascii_strcasecmp(g_uri_get_scheme(uri), "https") == 0 ? 443 : 80;
}

/* Whether @uri is of a scheme that an origin is known for. The two compared
 * have the same one, so one of them is asked. */
static gboolean
uri_is_web(GUri *uri)
{
    return g_ascii_strcasecmp(g_uri_get_scheme(uri), "http") == 0 ||
           g_ascii_strcasecmp(g_uri_get_scheme(uri), "https") == 0;
}

/*
 * Whether @one and @other have the same scheme, host and port. Only http and
 * https have an origin here: uri_port() knows no other scheme's port.
 */
static gboolean
same_origin(const gchar *one,
            const gchar *other)
{
    g_autoptr(GUri) a = g_uri_parse(one, G_URI_FLAGS_NONE, NULL);
    g_autoptr(GUri) b = g_uri_parse(other, G_URI_FLAGS_NONE, NULL);

    return a != NULL && b != NULL && uri_is_web(a) &&
           g_uri_get_host(a) != NULL && g_uri_get_host(b) != NULL &&
           g_ascii_strcasecmp(g_uri_get_scheme(a), g_uri_get_scheme(b)) == 0 &&
           g_ascii_strcasecmp(g_uri_get_host(a), g_uri_get_host(b)) == 0 &&
           uri_port(a) == uri_port(b);
}

/*
 * The URL of the page that @link, found on the page at @base, names. It is
 * resolved against @base (RFC 8288), and gets the user and password of
 * @first, the URL that the rule gave, if it is of the same origin as that.
 * The result is for the request only: it may hold the password.
 *
 * Returns: (transfer full) (nullable): that, %NULL if @link cannot be read
 */
static gchar *
paginate_link_url(const gchar *first,
                  GUri        *base,
                  const gchar *link)
{
    g_autoptr(GUri)   next  = NULL;
    g_autoptr(GUri)   start = NULL;
    g_autoptr(GUri)   carried = NULL;
    g_autofree gchar *url   = NULL;

    next = g_uri_parse_relative(base, link, SOUP_HTTP_URI_FLAGS, NULL);
    if (next == NULL)
        return NULL;
    url = g_uri_to_string(next);

    start = g_uri_parse(first, SOUP_HTTP_URI_FLAGS, NULL);
    if (start == NULL || g_uri_get_user(start) == NULL ||
        !same_origin(first, url))
        return (gchar *)g_steal_pointer(&url);

    carried = soup_uri_copy(next,
                            SOUP_URI_USER, g_uri_get_user(start),
                            SOUP_URI_PASSWORD, g_uri_get_password(start),
                            SOUP_URI_NONE);
    return g_uri_to_string(carried);
}

/*
 * Where the page after the one that @msg was answered with is: @next is
 * NULL if there is none. @offset is that of this page, and is then the next
 * one's.
 *
 * FALSE if @body cannot tell: "there is no next page" is the only good end,
 * and a page that cannot be read does not say it.
 */
static gboolean
paginate_next_url(NetworkJob   *job,
                  SoupMessage  *msg,
                  const gchar  *body,
                  guint        *offset,
                  gchar       **next,
                  GError      **error)
{
    const gchar          *strategy = get_string_param(job->params, "strategy");
    const gchar          *name     = get_string_param(job->params,
                                                      "cursor_param");
    g_auto(NetworkTree)   tree     = { 0 };
    JsonNode             *root;

    *next = NULL;
    if (g_strcmp0(strategy, "link_header") == 0)
    {
        g_autofree gchar *link = extract_link_header_next(msg);

        if (link != NULL)
        {
            gchar *resolved = paginate_link_url(job->url,
                                                soup_message_get_uri(msg),
                                                link);

            /* One that cannot be read is left to fail as it is. */
            if (resolved != NULL)
            {
                g_free(link);
                link = resolved;
            }
        }

        /*
         * The server names the next page, and it is asked for with the
         * same credential: only where that came from in the first place,
         * for the reason a redirect is not followed.
         */
        if (link != NULL &&
            request_carries_credentials(job->url, job->params) &&
            !same_origin(job->url, link))
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "the next page is on another server; a request "
                                "with a credential does not go there");
            return FALSE;
        }
        *next = (gchar *)g_steal_pointer(&link);
        return TRUE;
    }

    /* Once for all that is wanted of the page. */
    if (!network_tree_parse(&tree, body, 0, error))
        return FALSE;
    root = tree.parser != NULL ? json_parser_get_root(tree.parser) : NULL;

    if (g_strcmp0(strategy, "cursor") == 0)
    {
        g_autofree gchar *cursor = NULL;

        if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                "a page is not a JSON object");
            return FALSE;
        }
        cursor = extract_json_cursor(
            root, get_string_param(job->params, "cursor_path"));
        if (cursor != NULL && cursor[0] != '\0')
            *next = url_with_param(job->url,
                                   name != NULL ? name : "cursor", cursor);
    }
    else
    {
        /* Simple offset-based: increment by response item count */
        guint             items;
        g_autofree gchar *value = NULL;

        if (root == NULL || !JSON_NODE_HOLDS_ARRAY(root))
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                "a page is not a JSON array");
            return FALSE;
        }
        items = json_array_get_length(json_node_get_array(root));
        if (items > 0)
        {
            *offset += items;
            value = g_strdup_printf("%u", *offset);
            *next = url_with_param(job->url,
                                   name != NULL ? name : "offset", value);
        }
    }
    return TRUE;
}

/*
 * All the pages, or a failure: a rule would decide on some of them as if
 * they were all. The two good ends are a page with no next one, and
 * max_pages, which the result says with "complete".
 */
static GVariant *
paginate_work(NetworkJob    *job,
              GCancellable  *cancellable,
              GError       **error)
{
    guint             max_pages = get_uint_param(job->params, "max_pages",
                                                 10);
    const gchar      *strategy  = get_string_param(job->params, "strategy");
    g_autofree gchar *current_url = g_strdup(job->url);
    const gchar      *together = "the pages together are";
    guint             offset = 0;
    guint             page;
    gsize             used = 0;
    GVariantBuilder   pages;
    GVariantBuilder   builder;

    if (g_strcmp0(strategy, "link_header") != 0 &&
        g_strcmp0(strategy, "cursor") != 0 &&
        g_strcmp0(strategy, "offset") != 0)
    {
        /* Not the value: it may be a credential in the wrong place. */
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "unknown strategy");
        return NULL;
    }

    g_variant_builder_init(&pages, G_VARIANT_TYPE("as"));

    for (page = 0; page < max_pages && current_url != NULL; page++)
    {
        g_autoptr(SoupMessage) msg    = NULL;
        g_autoptr(GBytes)      answer = NULL;
        GError                *failed = NULL;
        gchar                 *body   = NULL;
        gchar                 *next   = NULL;
        guint                  status;

        msg = network_job_message(job, SOUP_METHOD_GET, current_url, &failed);
        if (msg != NULL)
            answer = network_job_send(job, &msg,
                                      job->max_response_bytes - used,
                                      cancellable, &failed);
        if (answer != NULL)
        {
            status = soup_message_get_status(msg);
            if (!SOUP_STATUS_IS_SUCCESSFUL(status))
                g_set_error(&failed, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "answered %u", status);
            else
                body = network_answer_text(answer,
                                           job->max_response_bytes - used,
                                           together, job->max_response_bytes,
                                           job->hold, &failed);
        }
        if (body != NULL)
        {
            used += strlen(body);
            if (!paginate_next_url(job, msg, body, &offset, &next, &failed))
                g_clear_pointer(&body, g_free);
        }
        if (body == NULL)
        {
            /* The limit is on all of them, not on the page it ran out on. */
            if (g_error_matches(failed, G_IO_ERROR,
                                G_IO_ERROR_MESSAGE_TOO_LARGE))
            {
                g_clear_error(&failed);
                network_set_too_large(&failed, together,
                                      job->max_response_bytes);
            }
            g_propagate_prefixed_error(error, failed, "page %u: ", page);
            g_variant_builder_clear(&pages);
            return NULL;
        }

        g_variant_builder_add(&pages, "@s",
                              g_variant_new_take_string(body));

        g_free(current_url);
        current_url = next;
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "pages",
                          g_variant_builder_end(&pages));
    g_variant_builder_add(&builder, "{sv}", "complete",
                          g_variant_new_boolean(current_url == NULL));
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

static const PodHandlerParamInfo *
pod_network_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params);

/*
 * Accepts params as either a{sv} dict, or the tuple the engine makes of a
 * rule's arguments, or a lone string, and normalizes to a{sv}.
 *
 * The tuple is in the order of the handler's declared parameters, for a
 * named call as much as for a positional one, so child i is parameter i of
 * that declaration. "" is how an argument that was left out arrives.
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

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        const PodHandlerParamInfo *declared;
        GVariantBuilder            builder;
        guint                      n_declared = 0;
        guint                      i;

        /* The declaration is the same for every instance. */
        declared = pod_network_module_get_handler_params(NULL, event_name,
                                                         &n_declared);
        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

        for (i = 0; i < n_declared && i < g_variant_n_children(params); i++)
        {
            /*
             * A "v" in g_variant_builder_add() takes its own reference to
             * a value that is not floating, so the child is released here
             * whether or not it was added (VENTURE #732).
             */
            g_autoptr(GVariant) child = g_variant_get_child_value(params, i);

            if (!g_variant_is_of_type(child, G_VARIANT_TYPE_STRING) ||
                g_variant_get_string(child, NULL)[0] == '\0')
                continue;

            /*
             * http_get has never sent a body from a rule, and a rule that
             * has a second word there must not start to.
             */
            if (g_strcmp0(event_name, "http_get") == 0 &&
                g_strcmp0(declared[i].name, "body") == 0)
            {
                g_warning("Network: http_get does not send 'body'; use "
                          "http_request(method: \"GET\") for that");
                continue;
            }

            g_variant_builder_add(&builder, "{sv}", declared[i].name, child);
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

    {
        g_autoptr(GError) refused = NULL;

        if (!network_check_params(event_name, norm_params, &refused))
        {
            g_warning("Network: %s: %s", event_name, refused->message);
            if (result != NULL) *result = NULL;
            g_variant_unref(norm_params);
            return FALSE;
        }
    }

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
        "    max_redirects: 5\n"
        "    max_response_bytes: 2097152\n";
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
        "    max_response_bytes: 2097152  # largest answer taken, 1 KiB\n"
        "                                 # to 64 MiB; download has none\n"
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
        "  follow_redirects (string, optional)  true/false, yes/no, 1/0\n"
        "                                       (default true)\n"
        "\n"
        "  Positional arguments are taken in the order above. http_get does\n"
        "  not send a body. A value that cannot be read fails the call.\n"
        "  JSON cannot be written in a rule; give headers as \"${VAR}\".\n"
        "  Neither headers nor auth_header may set Host, Content-Length,\n"
        "  Transfer-Encoding, TE, Trailer, Connection, Keep-Alive,\n"
        "  Proxy-Connection, Upgrade, Expect or Proxy-Authorization.\n"
        "  With auth_type, headers must not name the header it sets:\n"
        "  Authorization (bearer, basic), or auth_header (api_key).\n"
        "\n"
        "REDIRECTS\n"
        "  A request carrying a credential -- auth_type/auth_value, user:pass@\n"
        "  in the URL, or any custom header other than Accept,\n"
        "  Accept-Language and User-Agent -- never follows a redirect; a 3xx\n"
        "  fails naming the address to configure instead.  oauth2_refresh is\n"
        "  always such a request.  follow_redirects: false still returns the\n"
        "  3xx itself (status_code and Location) without following it.\n"
        "  Others are followed at most max_redirects times, to http and\n"
        "  https only.  user:pass@ in a URL is sent as Basic with that\n"
        "  request, without waiting to be asked.\n"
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
        "    auth_type: \"bearer\", auth_value: \"${API_TOKEN}\");\n"
        "\n"
        "  # PUT JSON data\n"
        "  pod fw = inotify_event->new(\"/tmp/data\");\n"
        "  fw->on_create => network->http_put(\n"
        "    url: \"https://api.example.com/resource\",\n"
        "    body: \"${RESOURCE_JSON}\",\n"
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
        "  - Pagination strategies: link_header, cursor, offset.  paginate\n"
        "    fails if any page does; complete is false if max_pages ended it.\n"
        "  - upload takes regular files of at most 64 MiB.\n";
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

    /* A setting of this module's own, which the configuration sets after
     * this if it says anything; one that no longer does has the default. */
    self->max_response_bytes = POD_HTTP_BODY_DEFAULT;

    if (config == NULL)
        return;

    cfg        = POD_CONFIG(config);
    net_config = &cfg->modules.network;
    self->timeout_seconds = net_config->timeout_seconds;

    g_free(self->default_user_agent);
    self->default_user_agent = g_strdup(net_config->default_user_agent);

    /* libsoup's own limit is the most. */
    self->max_redirects = MIN(net_config->max_redirects, 20u);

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
pod_network_module_get_property(GObject    *object,
                                guint       property_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(object);

    if (property_id == NETWORK_PROP_MAX_RESPONSE_BYTES)
        g_value_set_uint(value, self->max_response_bytes);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
}

static void
pod_network_module_set_property(GObject      *object,
                                guint         property_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodNetworkModule *self = POD_NETWORK_MODULE(object);

    if (property_id == NETWORK_PROP_MAX_RESPONSE_BYTES)
        self->max_response_bytes = g_value_get_uint(value);
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
}

static void
pod_network_module_class_init(PodNetworkModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_network_module_dispose;
    object_class->finalize = pod_network_module_finalize;
    object_class->get_property = pod_network_module_get_property;
    object_class->set_property = pod_network_module_set_property;

    network_properties[NETWORK_PROP_MAX_RESPONSE_BYTES] = g_param_spec_uint(
        "max-response-bytes", "Maximum Response Bytes",
        "The largest answer that becomes the result of a rule",
        POD_HTTP_BODY_MIN, POD_HTTP_BODY_MAX, POD_HTTP_BODY_DEFAULT,
        G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, NETWORK_N_PROPS, network_properties);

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
