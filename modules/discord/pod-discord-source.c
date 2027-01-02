/*
 * pod-discord-source.c - Discord interaction webhook HTTP server event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Runs an embedded SoupServer that receives Discord interaction POST requests,
 * verifies Ed25519 signatures (via GnuTLS if available), handles PING
 * interactions, parses slash commands and button clicks, and emits events.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-discord-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_interaction",
    "on_slash_command",
    "on_button_click",
    "on_webhook_error",
    NULL
};

/* --- Hex decode helper --- */

/*
 * Only the GnuTLS build has a caller.  Both uses are inside the
 * #ifdef HAVE_GNUTLS in discord_verify_signature() below, so without
 * GnuTLS this is a static function nothing references and -Wunused-
 * function is right about it.  Guarding the definition rather than
 * deleting it: it is live code in the configuration that ships wherever
 * GnuTLS is installed, and deleting it would take Discord's signature
 * verification with it.
 *
 * It surfaced in tests/test-discord-module.c, which #includes this file
 * and is built by the generic test rule -- so the test TU never gets
 * the -DHAVE_GNUTLS the module's own Makefile adds.
 */
#ifdef HAVE_GNUTLS

static gboolean
hex_decode(const gchar *hex,
           guchar      *out,
           gsize        out_len)
{
    gsize  i;
    gsize  hex_len;
    guint  hi;
    guint  lo;

    if (hex == NULL)
        return FALSE;

    hex_len = strlen(hex);
    if (hex_len != out_len * 2)
        return FALSE;

    for (i = 0; i < out_len; i++)
    {
        if (!g_ascii_isxdigit(hex[i * 2]) ||
            !g_ascii_isxdigit(hex[i * 2 + 1]))
            return FALSE;

        hi = g_ascii_xdigit_value(hex[i * 2]);
        lo = g_ascii_xdigit_value(hex[i * 2 + 1]);
        out[i] = (guchar)((hi << 4) | lo);
    }

    return TRUE;
}

#endif /* HAVE_GNUTLS */

#ifdef HAVE_GNUTLS
/*
 * Same window as slack_verify_signature(): 300 seconds either side of
 * now, and the boundary itself is still inside. A timestamp that is not
 * a whole number is refused. Discord sends the digits alone.
 */
static gboolean
discord_timestamp_fresh(const gchar *ts_header)
{
    gchar *end = NULL;
    gint64 ts;
    gint64 now;

    if (ts_header == NULL || ts_header[0] == '\0')
        return FALSE;

    ts = g_ascii_strtoll(ts_header, &end, 10);
    if (end == ts_header || *end != '\0')
        return FALSE;

    now = (gint64)g_get_real_time() / G_USEC_PER_SEC;
    if (ts <= 0 || (now - ts) > 300 || (ts - now) > 300)
        return FALSE;

    return TRUE;
}
#endif /* HAVE_GNUTLS */

/* --- Ed25519 signature verification --- */

/*
 * Discord uses Ed25519 signatures.
 * Signed message = timestamp_bytes + body_bytes
 * Public key and signature are hex-encoded.
 * The timestamp is the same window as Slack: 300 seconds either way.
 * One that is not a number is refused.
 *
 * Requires GnuTLS for actual Ed25519 verification.
 * If GnuTLS is not available (HAVE_GNUTLS not defined), a call that should
 * be checked is refused; start() refuses such a configuration first.
 * If public_key_hex is NULL or empty there is nothing to check against and
 * every call passes; start() warns about that once.
 */
gboolean
discord_verify_signature(const gchar *public_key_hex,
                         const gchar *sig_header,
                         const gchar *ts_header,
                         const gchar *body,
                         gsize        body_len)
{
#ifdef HAVE_GNUTLS
    guchar              pubkey_bytes[32];
    guchar              sig_bytes[64];
    gboolean            decoded_ok;
    gnutls_pubkey_t     pubkey;
    gnutls_datum_t      pubkey_datum;
    gnutls_datum_t      message_datum;
    gnutls_datum_t      sig_datum;
    guchar             *message_buf;
    gsize               ts_len;
    gsize               message_len;
    int                 ret;

    if (public_key_hex == NULL || public_key_hex[0] == '\0')
        return TRUE;

    if (sig_header == NULL || sig_header[0] == '\0')
        return FALSE;

    if (ts_header == NULL || ts_header[0] == '\0')
        return FALSE;

    if (!discord_timestamp_fresh(ts_header))
        return FALSE;

    /* Decode hex public key (32 bytes for Ed25519) */
    decoded_ok = hex_decode(public_key_hex, pubkey_bytes,
                            sizeof(pubkey_bytes));
    if (!decoded_ok)
    {
        g_warning("discord: invalid public_key hex (expected 64 hex chars)");
        return FALSE;
    }

    /* Decode hex signature (64 bytes for Ed25519) */
    decoded_ok = hex_decode(sig_header, sig_bytes, sizeof(sig_bytes));
    if (!decoded_ok)
    {
        g_warning("discord: invalid X-Signature-Ed25519 header "
                  "(expected 128 hex chars)");
        return FALSE;
    }

    /* Build signed message: timestamp + body */
    ts_len = strlen(ts_header);
    message_len = ts_len + body_len;
    message_buf = g_malloc(message_len);
    memcpy(message_buf, ts_header, ts_len);
    memcpy(message_buf + ts_len, body, body_len);

    /* Import Ed25519 public key into GnuTLS */
    ret = gnutls_pubkey_init(&pubkey);
    if (ret != GNUTLS_E_SUCCESS)
    {
        g_warning("discord: gnutls_pubkey_init failed: %s",
                  gnutls_strerror(ret));
        g_free(message_buf);
        return FALSE;
    }

    pubkey_datum.data = pubkey_bytes;
    pubkey_datum.size = sizeof(pubkey_bytes);

    ret = gnutls_pubkey_import_ecc_raw(pubkey,
                                       GNUTLS_ECC_CURVE_ED25519,
                                       &pubkey_datum,
                                       NULL);
    if (ret != GNUTLS_E_SUCCESS)
    {
        g_warning("discord: failed to import Ed25519 public key: %s",
                  gnutls_strerror(ret));
        gnutls_pubkey_deinit(pubkey);
        g_free(message_buf);
        return FALSE;
    }

    /* Verify the signature */
    sig_datum.data = sig_bytes;
    sig_datum.size = sizeof(sig_bytes);

    message_datum.data = message_buf;
    message_datum.size = (unsigned int)message_len;

    ret = gnutls_pubkey_verify_data2(pubkey,
                                     GNUTLS_SIGN_EDDSA_ED25519,
                                     0,
                                     &message_datum,
                                     &sig_datum);

    gnutls_pubkey_deinit(pubkey);
    g_free(message_buf);

    if (ret != GNUTLS_E_SUCCESS)
    {
        g_debug("discord: Ed25519 signature verification failed: %s",
                gnutls_strerror(ret));
        return FALSE;
    }

    return TRUE;

#else /* !HAVE_GNUTLS */

    (void)public_key_hex;
    (void)sig_header;
    (void)ts_header;
    (void)body;
    (void)body_len;

    if (public_key_hex != NULL && public_key_hex[0] != '\0')
    {
        g_warning("discord: checking a signature requires GnuTLS, which "
                  "this build does not have; refused");
        return FALSE;
    }

    return TRUE;

#endif /* HAVE_GNUTLS */
}

/* --- Parse interaction user info --- */

static void
extract_interaction_user(JsonObject      *root,
                         GVariantBuilder *builder)
{
    JsonObject  *member_obj;
    JsonObject  *user_obj;
    JsonObject  *direct_user;
    const gchar *user_id;
    const gchar *username;

    user_id  = "";
    username = "";

    /* Interaction in a guild: root.member.user */
    if (json_object_has_member(root, "member"))
    {
        member_obj = json_object_get_object_member(root, "member");
        if (member_obj != NULL && json_object_has_member(member_obj, "user"))
        {
            user_obj = json_object_get_object_member(member_obj, "user");
            if (user_obj != NULL)
            {
                user_id = json_object_get_string_member_with_default(
                    user_obj, "id", "");
                username = json_object_get_string_member_with_default(
                    user_obj, "username", "");
            }
        }
    }

    /* DM interaction: root.user */
    if ((user_id == NULL || user_id[0] == '\0') &&
        json_object_has_member(root, "user"))
    {
        direct_user = json_object_get_object_member(root, "user");
        if (direct_user != NULL)
        {
            user_id = json_object_get_string_member_with_default(
                direct_user, "id", "");
            username = json_object_get_string_member_with_default(
                direct_user, "username", "");
        }
    }

    g_variant_builder_add(builder, "{sv}", "user_id",
                          pod_variant_new_string_lossy(user_id));
    g_variant_builder_add(builder, "{sv}", "username",
                          pod_variant_new_string_lossy(username));
}

/* --- Parse APPLICATION_COMMAND (slash command) interaction --- */

static GVariant *
parse_slash_command(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *id;
    const gchar    *application_id;
    const gchar    *guild_id;
    const gchar    *channel_id;
    const gchar    *command_name;
    const gchar    *token;
    gint64          itype;
    JsonObject     *data_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    itype = json_object_get_int_member_with_default(root, "type", 0);
    g_variant_builder_add(&builder, "{sv}", "type",
                          g_variant_new_int64(itype));

    id = json_object_get_string_member_with_default(root, "id", "");
    g_variant_builder_add(&builder, "{sv}", "id",
                          pod_variant_new_string_lossy(id));

    token = json_object_get_string_member_with_default(root, "token", "");
    g_variant_builder_add(&builder, "{sv}", "token",
                          pod_variant_new_string_lossy(token));

    application_id = json_object_get_string_member_with_default(
        root, "application_id", "");
    g_variant_builder_add(&builder, "{sv}", "application_id",
                          pod_variant_new_string_lossy(application_id));

    guild_id = json_object_get_string_member_with_default(
        root, "guild_id", "");
    g_variant_builder_add(&builder, "{sv}", "guild_id",
                          pod_variant_new_string_lossy(guild_id));

    channel_id = json_object_get_string_member_with_default(
        root, "channel_id", "");
    g_variant_builder_add(&builder, "{sv}", "channel_id",
                          pod_variant_new_string_lossy(channel_id));

    extract_interaction_user(root, &builder);

    /* data object: name and options */
    command_name = "";
    data_obj = NULL;

    if (json_object_has_member(root, "data"))
    {
        data_obj = json_object_get_object_member(root, "data");
        if (data_obj != NULL)
        {
            command_name = json_object_get_string_member_with_default(
                data_obj, "name", "");

            /* Serialize options array to JSON string for downstream use */
            if (json_object_has_member(data_obj, "options"))
            {
                JsonNode      *opts_node;
                JsonGenerator *gen;
                gchar         *opts_json;

                opts_node = json_object_get_member(data_obj, "options");
                gen = json_generator_new();
                json_generator_set_root(gen, opts_node);
                opts_json = json_generator_to_data(gen, NULL);
                g_object_unref(gen);

                g_variant_builder_add(&builder, "{sv}", "options",
                                      pod_variant_new_string_lossy(opts_json));
                g_free(opts_json);
            }
            else
            {
                g_variant_builder_add(&builder, "{sv}", "options",
                                      g_variant_new_string("[]"));
            }
        }
    }

    g_variant_builder_add(&builder, "{sv}", "command_name",
                          pod_variant_new_string_lossy(command_name));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse MESSAGE_COMPONENT button click interaction --- */

static GVariant *
parse_button_click(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *channel_id;
    const gchar    *custom_id;
    const gchar    *message_id;
    const gchar    *id;
    const gchar    *token;
    JsonObject     *data_obj;
    JsonObject     *message_obj;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    id = json_object_get_string_member_with_default(root, "id", "");
    g_variant_builder_add(&builder, "{sv}", "id",
                          pod_variant_new_string_lossy(id));

    token = json_object_get_string_member_with_default(root, "token", "");
    g_variant_builder_add(&builder, "{sv}", "token",
                          pod_variant_new_string_lossy(token));

    channel_id = json_object_get_string_member_with_default(
        root, "channel_id", "");
    g_variant_builder_add(&builder, "{sv}", "channel_id",
                          pod_variant_new_string_lossy(channel_id));

    extract_interaction_user(root, &builder);

    /* custom_id from data object */
    custom_id = "";
    if (json_object_has_member(root, "data"))
    {
        data_obj = json_object_get_object_member(root, "data");
        if (data_obj != NULL)
        {
            custom_id = json_object_get_string_member_with_default(
                data_obj, "custom_id", "");
        }
    }
    g_variant_builder_add(&builder, "{sv}", "custom_id",
                          pod_variant_new_string_lossy(custom_id));

    /* message_id from message object */
    message_id = "";
    if (json_object_has_member(root, "message"))
    {
        message_obj = json_object_get_object_member(root, "message");
        if (message_obj != NULL)
        {
            message_id = json_object_get_string_member_with_default(
                message_obj, "id", "");
        }
    }
    g_variant_builder_add(&builder, "{sv}", "message_id",
                          pod_variant_new_string_lossy(message_id));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse generic interaction (for on_interaction catch-all) --- */

static GVariant *
parse_generic_interaction(JsonObject *root)
{
    GVariantBuilder builder;
    const gchar    *id;
    const gchar    *application_id;
    const gchar    *guild_id;
    const gchar    *channel_id;
    const gchar    *token;
    gint64          itype;
    JsonObject     *data_obj;
    const gchar    *command_name;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    itype = json_object_get_int_member_with_default(root, "type", 0);
    g_variant_builder_add(&builder, "{sv}", "type",
                          g_variant_new_int64(itype));

    id = json_object_get_string_member_with_default(root, "id", "");
    g_variant_builder_add(&builder, "{sv}", "id",
                          pod_variant_new_string_lossy(id));

    token = json_object_get_string_member_with_default(root, "token", "");
    g_variant_builder_add(&builder, "{sv}", "token",
                          pod_variant_new_string_lossy(token));

    application_id = json_object_get_string_member_with_default(
        root, "application_id", "");
    g_variant_builder_add(&builder, "{sv}", "application_id",
                          pod_variant_new_string_lossy(application_id));

    guild_id = json_object_get_string_member_with_default(
        root, "guild_id", "");
    g_variant_builder_add(&builder, "{sv}", "guild_id",
                          pod_variant_new_string_lossy(guild_id));

    channel_id = json_object_get_string_member_with_default(
        root, "channel_id", "");
    g_variant_builder_add(&builder, "{sv}", "channel_id",
                          pod_variant_new_string_lossy(channel_id));

    extract_interaction_user(root, &builder);

    command_name = "";
    if (json_object_has_member(root, "data"))
    {
        data_obj = json_object_get_object_member(root, "data");
        if (data_obj != NULL)
        {
            command_name = json_object_get_string_member_with_default(
                data_obj, "name", "");

            if (json_object_has_member(data_obj, "options"))
            {
                JsonNode      *opts_node;
                JsonGenerator *gen;
                gchar         *opts_json;

                opts_node = json_object_get_member(data_obj, "options");
                gen = json_generator_new();
                json_generator_set_root(gen, opts_node);
                opts_json = json_generator_to_data(gen, NULL);
                g_object_unref(gen);

                g_variant_builder_add(&builder, "{sv}", "options",
                                      pod_variant_new_string_lossy(opts_json));
                g_free(opts_json);
            }
            else
            {
                g_variant_builder_add(&builder, "{sv}", "options",
                                      g_variant_new_string("[]"));
            }
        }
    }

    g_variant_builder_add(&builder, "{sv}", "command_name",
                          pod_variant_new_string_lossy(command_name));

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Soup request handler for Discord interactions --- */

static void
pod_discord_webhook_handler(SoupServer        *server,
                            SoupServerMessage *msg,
                            const char        *path,
                            GHashTable        *query,
                            gpointer           user_data)
{
    PodDiscordModule   *self = POD_DISCORD_MODULE(user_data);
    SoupMessageHeaders *req_headers;
    SoupMessageBody    *req_body;
    GBytes             *body_bytes;
    const gchar        *body_str;
    gsize               body_len;
    const gchar        *sig_header;
    const gchar        *ts_header;
    g_autoptr(JsonNode) node = NULL;
    g_autoptr(GError)   parse_error = NULL;
    JsonObject         *root;
    gint64              itype;
    gint64              component_type;
    gboolean            verified;

    (void)server;
    (void)path;
    (void)query;

    /* Only accept POST */
    if (g_strcmp0(soup_server_message_get_method(msg), "POST") != 0)
    {
        soup_server_message_set_status(msg, 405, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Method Not Allowed", 18);
        return;
    }

    req_headers = soup_server_message_get_request_headers(msg);

    /* Read body */
    req_body = soup_server_message_get_request_body(msg);
    body_bytes = (req_body != NULL)
        ? soup_message_body_flatten(req_body)
        : NULL;

    if (body_bytes == NULL)
    {
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Empty body", 10);
        return;
    }

    body_str = g_bytes_get_data(body_bytes, &body_len);

    /*
     * An empty public_key is no check: discord_verify_signature()
     * returns TRUE in that case. A set key that fails is 401 and
     * on_webhook_error with verified FALSE: that event's fields come
     * from whoever sent the request. PING below is unchanged.
     */
    sig_header = soup_message_headers_get_one(
        req_headers, "X-Signature-Ed25519");
    ts_header = soup_message_headers_get_one(
        req_headers, "X-Signature-Timestamp");

    verified = self->public_key != NULL && self->public_key[0] != '\0';
    if (!discord_verify_signature(self->public_key,
                                  sig_header, ts_header,
                                  body_str, body_len))
    {
        GVariantBuilder eb;
        GVariant       *err_data;

        g_warning("discord: invalid Ed25519 signature");
        soup_server_message_set_status(msg, 401, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid request signature", 24);

        g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&eb, "{sv}", "error",
                              g_variant_new_string(
                                  "Invalid request signature"));
        err_data = g_variant_ref_sink(g_variant_builder_end(&eb));
        err_data = pod_http_event_set_verified(err_data, FALSE);
        g_signal_emit_by_name(self, "event-fired",
                              "on_webhook_error", err_data);
        g_variant_unref(err_data);

        g_bytes_unref(body_bytes);
        return;
    }

    /* Parse JSON */
    node = pod_json_parse(body_str, body_len, self->max_body_bytes,
                          &parse_error);
    if (node == NULL)
    {
        g_warning("discord: failed to parse interaction JSON body: %s",
                  parse_error->message);
        pod_http_message_refuse_json(msg, parse_error, NULL);
        g_bytes_unref(body_bytes);
        return;
    }

    root = JSON_NODE_HOLDS_OBJECT(node)
        ? json_node_get_object(node) : NULL;
    if (root == NULL)
    {
        g_warning("discord: interaction JSON root is not an object");
        soup_server_message_set_status(msg, 400, NULL);
        soup_server_message_set_response(msg, "text/plain",
                                         SOUP_MEMORY_STATIC,
                                         "Invalid JSON root", 17);
        g_bytes_unref(body_bytes);
        return;
    }

    itype = json_object_get_int_member_with_default(root, "type", 0);

    /* PING (type=1): respond immediately with {"type":1} — no event emitted */
    if (itype == 1)
    {
        soup_server_message_set_status(msg, 200, NULL);
        soup_server_message_set_response(msg, "application/json",
                                         SOUP_MEMORY_STATIC,
                                         "{\"type\":1}", 10);
        g_bytes_unref(body_bytes);
        return;
    }

    /*
     * One stamp after the builder, before every emit. A "verified"
     * member of the interaction JSON cannot set this field.
     */
    {
        GVariant    *event_data = NULL;
        const gchar *named = NULL;

        if (itype == 2)
        {
            event_data = parse_slash_command(root);
            named = "on_slash_command";
        }
        else if (itype == 3)
        {
            component_type = 0;

            if (json_object_has_member(root, "data"))
            {
                JsonObject *data_obj;

                data_obj = json_object_get_object_member(root, "data");
                if (data_obj != NULL)
                {
                    component_type = json_object_get_int_member_with_default(
                        data_obj, "component_type", 0);
                }
            }

            /* component_type=2 is a button */
            if (component_type == 2)
            {
                event_data = parse_button_click(root);
                named = "on_button_click";
            }
            else
                event_data = parse_generic_interaction(root);
        }
        else
        {
            /* Other types (autocomplete) are a generic interaction. */
            event_data = parse_generic_interaction(root);
        }

        if (event_data != NULL)
            event_data = pod_http_event_set_verified(event_data, verified);

        if (named != NULL)
            g_signal_emit_by_name(self, "event-fired", named, event_data);
        if (event_data != NULL)
        {
            g_signal_emit_by_name(self, "event-fired",
                                  "on_interaction", event_data);
            g_variant_unref(event_data);
        }
    }

    /* Respond 200 OK with deferred message response type */
    soup_server_message_set_status(msg, 200, NULL);
    soup_server_message_set_response(msg, "application/json",
                                     SOUP_MEMORY_STATIC,
                                     "{\"type\":5}", 10);

    g_bytes_unref(body_bytes);
}

/* --- PodEventSource interface --- */

static gboolean
pod_discord_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(source);
    GError           *local_error = NULL;
    gboolean          ok;


    if (self->listening)
        return TRUE;

    if (self->listen_port == 0)
    {
        g_message("discord: listen_port is 0, webhook listener disabled");
        return TRUE;
    }

    if (self->public_key != NULL && self->public_key[0] != '\0')
    {
        /* A key that cannot be used must not become no key at all. */
        if (strlen(self->public_key) != 64 ||
            strspn(self->public_key, "0123456789abcdefABCDEF") != 64)
        {
            g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                                "discord: public_key is not 64 hex digits; "
                                "not listening");
            return FALSE;
        }
#ifndef HAVE_GNUTLS
        g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                            "discord: public_key is set and this build has "
                            "no GnuTLS to check signatures with; not "
                            "listening");
        return FALSE;
#endif
    }

    if (self->server == NULL)
        self->server = soup_server_new(NULL, NULL);

    soup_server_add_handler(self->server, self->webhook_path,
                            pod_discord_webhook_handler, self, NULL);

    /* Before anything is listened for: see max_body_bytes. */
    pod_http_server_limit_body(self->server, G_OBJECT(self), "discord");

    /* bind_address and the engine's context: see pod_http_server_listen() */
    {
        g_autofree gchar *listen_address = NULL;
        gboolean          senders_verified;

        senders_verified = self->public_key != NULL &&
                           self->public_key[0] != '\0';
        listen_address = pod_http_listen_address("discord",
                                                 self->bind_address,
                                                 senders_verified,
                                                 "public_key");
        ok = pod_http_server_listen(self->server, listen_address,
                                    self->listen_port, context, &local_error);
    }
    if (!ok)
    {
        g_propagate_error(error, local_error);
        return FALSE;
    }

    self->listening = TRUE;
    g_message("discord: webhook listener started on port %u path %s",
              self->listen_port, self->webhook_path);
    return TRUE;
}

static void
pod_discord_module_stop(PodEventSource *source)
{
    PodDiscordModule *self = POD_DISCORD_MODULE(source);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
        g_message("discord: webhook listener stopped");
    }
}

static PodEventKind
pod_discord_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_discord_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_discord_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_discord_module_start;
    iface->stop                 = pod_discord_module_stop;
    iface->get_event_kind       = pod_discord_module_get_event_kind;
    iface->get_supported_events = pod_discord_module_get_supported_events;
}
