/*
 * pod-http.h - Outbound HTTP requests, and where they may be redirected
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * libsoup follows 301/302/303/307/308 by default and copies the request
 * headers onto the redirected message.  Releases before 3.6.6 kept
 * Authorization even when Location named another host, and every
 * release still copies the rest -- PRIVATE-TOKEN, X-Vault-Token,
 * X-Gotify-Key, X-Api-Key, a session cookie -- so a forge, a vault or a
 * chat server that answered a redirect sent the module's credential
 * wherever it pointed.  A POST answered 301/302 is re-sent as a GET
 * with the same headers, which is how a password-bearing login form
 * becomes a credential-bearing GET to somebody else.
 *
 * So every outbound request says whether it carries a credential, at
 * the moment it is created: pod_http_message_new().  One that does is
 * never redirected, and a 3xx it is answered with becomes
 * %POD_ERROR_HTTP_REDIRECT_REFUSED naming the origin to configure
 * instead.  Read the response through pod_http_send_and_read() (or the
 * _finish() variant, or pod_http_check_redirect() after a streaming
 * send) and a refused redirect can never be mistaken for a success.
 */

#pragma once

/*
 * Not part of <podomation.h>: it pulls in <libsoup/soup.h>, which no
 * other public header does and podomation-1.0.pc does not require, and
 * g-ir-scanner is not given Soup-3.0.  Modules and tests include it by
 * name; the Makefile keeps it out of the GIR scan.
 */
#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "<core/pod-http.h> is for libpodomation and its modules (POD_COMPILATION)."
#endif

#include <glib.h>
#include <gio/gio.h>
#include <libsoup/soup.h>

G_BEGIN_DECLS

/**
 * PodHttpCredentials:
 * @POD_HTTP_CARRIES_CREDENTIALS: the request carries a token, a key, a
 *   password or a session cookie -- in a header, its body or its URL --
 *   and must never be redirected
 * @POD_HTTP_NO_CREDENTIALS: nothing in the request is secret; libsoup
 *   may follow redirects as it always has
 *
 * Whether a request may follow a redirect.  The credentialed value is 0
 * so a zero-initialised field, or a guess, errs on the safe side.
 */
typedef enum {
    POD_HTTP_CARRIES_CREDENTIALS = 0,
    POD_HTTP_NO_CREDENTIALS
} PodHttpCredentials;

/**
 * pod_http_message_new: (skip)
 * @method: the HTTP method
 * @url: the URL to request
 * @credentials: whether the request will carry a credential
 *
 * soup_message_new(), with %SOUP_MESSAGE_NO_REDIRECT set before any
 * header can be added when @credentials is
 * %POD_HTTP_CARRIES_CREDENTIALS -- so no caller can add the credential
 * first and forget the flag.
 *
 * Returns: (transfer full) (nullable): the message, or %NULL if @url
 *   does not parse
 */
SoupMessage *pod_http_message_new(const gchar        *method,
                                  const gchar        *url,
                                  PodHttpCredentials  credentials);

/**
 * pod_http_message_new_from_multipart: (skip)
 * @url: the URL to POST to
 * @multipart: the form
 * @credentials: whether the request will carry a credential
 *
 * soup_message_new_from_multipart(), with the same guarantee as
 * pod_http_message_new().
 *
 * Returns: (transfer full) (nullable): the message, or %NULL if @url
 *   does not parse
 */
SoupMessage *pod_http_message_new_from_multipart(const gchar        *url,
                                                 SoupMultipart      *multipart,
                                                 PodHttpCredentials  credentials);

/**
 * pod_http_redirect_status_is_followable:
 * @status: an HTTP status code
 *
 * Exactly the set libsoup's own redirect handler follows.  A 304 is a
 * cache answer and a 300 is never followed automatically, so neither is
 * a redirect a credential could ride.
 *
 * Returns: %TRUE if libsoup would have followed @status
 */
gboolean pod_http_redirect_status_is_followable(guint status);

/**
 * pod_http_url_origin:
 * @url: (nullable): a URL
 *
 * scheme://host[:port], and nothing after it.  The path and query are
 * left out on purpose: an ntfy topic is a capability, a Telegram path
 * holds the bot token, and a redirect target's query may carry a code.
 * This is the form of a URL that is safe to put in a log line.
 *
 * Returns: (transfer full) (nullable): the origin, or %NULL if @url
 *   is %NULL or does not parse
 */
gchar *pod_http_url_origin(const gchar *url);

/**
 * pod_http_url_for_log: (skip)
 * @url: (nullable): a URL, or a relative reference
 *
 * @url as it may be written to a log, an error or a trace: without user and
 * password, and without query and fragment, either of which is shown as
 * "?..." so that it can be seen there was one. The path is kept; where that
 * holds a secret, use pod_http_url_origin().
 *
 * Returns: (transfer full) (nullable): that, %NULL if @url is %NULL; a fixed
 *   text in parentheses if @url cannot be read well enough to tell
 */
gchar *pod_http_url_for_log(const gchar *url);

/**
 * pod_http_redirect_refusal:
 * @requested_url: (nullable): the URL the request went to
 * @status: the status it was answered with
 * @location: (nullable): the response's Location header
 *
 * Decides whether a credentialed request's answer is a redirect it was
 * refused, and if so says what to configure instead: the target's
 * origin when it is another server, the path when it is the same one.
 * Another server's path and query are never repeated.
 *
 * Returns: (transfer full) (nullable): a %POD_ERROR_HTTP_REDIRECT_REFUSED,
 *   or %NULL when @status is not a redirect libsoup would follow
 */
GError *pod_http_redirect_refusal(const gchar *requested_url,
                                  guint        status,
                                  const gchar *location);

/**
 * pod_http_check_redirect: (skip)
 * @message: a message that has been answered
 * @error: return location for a #GError
 *
 * Fails with %POD_ERROR_HTTP_REDIRECT_REFUSED if @message was sent with
 * %SOUP_MESSAGE_NO_REDIRECT and answered with a redirect.  A message
 * allowed to follow redirects already has, so it always passes.  Call it
 * after a streaming send (soup_session_send(), soup_session_send_finish())
 * or a WebSocket handshake; the pod_http_send_and_read() pair calls it
 * for you.
 *
 * Returns: %TRUE if the answer may be used
 */
gboolean pod_http_check_redirect(SoupMessage  *message,
                                 GError      **error);

/**
 * pod_http_send_and_read: (skip)
 * @session: the session
 * @message: the message, from pod_http_message_new()
 * @cancellable: (nullable): a #GCancellable
 * @error: return location for a #GError
 *
 * soup_session_send_and_read(), then pod_http_check_redirect().
 *
 * Returns: (transfer full) (nullable): the body, or %NULL with @error set
 */
GBytes *pod_http_send_and_read(SoupSession   *session,
                               SoupMessage   *message,
                               GCancellable  *cancellable,
                               GError       **error);

/**
 * pod_http_send_and_read_finish: (skip)
 * @session: the session
 * @result: the result handed to the soup_session_send_and_read_async()
 *   callback
 * @error: return location for a #GError
 *
 * soup_session_send_and_read_finish(), then pod_http_check_redirect() on
 * the message @result belongs to -- which an async callback is never
 * handed directly.
 *
 * Returns: (transfer full) (nullable): the body, or %NULL with @error set
 */
GBytes *pod_http_send_and_read_finish(SoupSession   *session,
                                      GAsyncResult  *result,
                                      GError       **error);

/**
 * pod_http_read_bounded: (skip)
 * @stream: what to read, to its end
 * @max_bytes: the most to keep
 * @truncated: (out) (nullable): set when there was more than @max_bytes;
 *   %NULL to have that be an error
 * @cancellable: (nullable): a #GCancellable
 * @error: return location for a #GError
 *
 * Reads @stream without holding more than @max_bytes of it. How much a
 * server sends is the server's to say, and an answer read to its end
 * whatever its length is memory the server spends.
 *
 * Returns: (transfer full) (nullable): what was read; %NULL with @error
 *   set to %G_IO_ERROR_MESSAGE_TOO_LARGE when there was more and
 *   @truncated is %NULL
 */
GBytes *pod_http_read_bounded(GInputStream  *stream,
                              gsize          max_bytes,
                              gboolean      *truncated,
                              GCancellable  *cancellable,
                              GError       **error);

/**
 * pod_http_send_and_read_bounded: (skip)
 * @session: the session
 * @message: the message, from pod_http_message_new()
 * @max_bytes: the most of the body to read, as it is after decompression
 * @truncated: (out) (nullable): as for pod_http_read_bounded()
 * @cancellable: (nullable): a #GCancellable
 * @error: return location for a #GError
 *
 * pod_http_send_and_read() for an answer that should be of a sensible
 * size: see pod_http_read_bounded().
 *
 * Returns: (transfer full) (nullable): the body, or %NULL with @error set
 */
GBytes *pod_http_send_and_read_bounded(SoupSession   *session,
                                       SoupMessage   *message,
                                       gsize          max_bytes,
                                       gboolean      *truncated,
                                       GCancellable  *cancellable,
                                       GError       **error);

/**
 * pod_http_send_and_read_bounded_async: (skip)
 * @session: the session
 * @message: the message, from pod_http_message_new()
 * @max_bytes: the most the body may be, as it is after decompression
 * @cancellable: (nullable): a #GCancellable
 * @callback: called on the thread-default context when it is done
 * @user_data: data for @callback
 *
 * Sends @message and reads its answer, giving up on one longer than
 * @max_bytes.
 */
void pod_http_send_and_read_bounded_async(SoupSession         *session,
                                          SoupMessage         *message,
                                          gsize                max_bytes,
                                          GCancellable        *cancellable,
                                          GAsyncReadyCallback  callback,
                                          gpointer             user_data);

/**
 * pod_http_send_and_read_bounded_finish: (skip)
 * @session: the session
 * @result: the result handed to the callback
 * @error: return location for a #GError
 *
 * The answer to pod_http_send_and_read_bounded_async(). A redirect that
 * was refused is an error, as in pod_http_send_and_read().
 *
 * Returns: (transfer full) (nullable): the body, or %NULL with @error set;
 *   %G_IO_ERROR_MESSAGE_TOO_LARGE when it was longer than allowed
 */
GBytes *pod_http_send_and_read_bounded_finish(SoupSession   *session,
                                              GAsyncResult  *result,
                                              GError       **error);

/* The range of a listener's max_body_bytes, and what it is if nobody says. */
#define POD_HTTP_BODY_MIN     (1024u)
#define POD_HTTP_BODY_DEFAULT (2u * 1024u * 1024u)
#define POD_HTTP_BODY_MAX     (64u * 1024u * 1024u)

/**
 * pod_http_param_spec_max_body_bytes: (skip)
 *
 * The `max-body-bytes` property, which every listener has alike.
 *
 * Returns: (transfer floating): a new #GParamSpec, with
 *   %G_PARAM_CONSTRUCT
 *
 * Since: 1.11.0
 */
GParamSpec *pod_http_param_spec_max_body_bytes(void);

/**
 * pod_http_server_limit_body: (skip)
 * @server: a listener's server
 * @module: the listener, which has a `max-body-bytes` property
 * @module_name: for what is logged
 *
 * libsoup reads the whole body of a request into memory before a handler
 * sees it, and has no limit of its own. With this, a request whose
 * Content-Length is over @module's limit is answered 413 as soon as its
 * headers are in, and one without a length as soon as what has arrived is
 * over it. The connection is taken from libsoup then: the answer is written,
 * what is still on the way is read and thrown away for a short while so that
 * the client gets to see it, and the connection is closed.
 *
 * It applies to every path and method of @server. The property is read for
 * each request. Calling this again for the same @server does nothing.
 *
 * Since: 1.11.0
 */
void pod_http_server_limit_body(SoupServer  *server,
                                GObject     *module,
                                const gchar *module_name);

/**
 * pod_http_message_refuse_json: (skip)
 * @message: a request whose body pod_json_parse() would not have
 * @error: why
 * @text: (nullable): what to answer with a 400; "Invalid JSON" if %NULL
 *
 * Answers 413 for %G_IO_ERROR_MESSAGE_TOO_LARGE and 400 otherwise.
 *
 * Since: 1.11.0
 */
void pod_http_message_refuse_json(SoupServerMessage *message,
                                  const GError      *error,
                                  const gchar       *text);

/**
 * pod_http_send_and_read_prefix_async: (skip)
 *
 * pod_http_send_and_read_bounded_async() that does not give up on a longer
 * answer: it keeps the first @max_bytes of it. Finish it with
 * pod_http_send_and_read_prefix_finish().
 *
 * Since: 1.11.0
 */
void pod_http_send_and_read_prefix_async(SoupSession         *session,
                                         SoupMessage         *message,
                                         gsize                max_bytes,
                                         GCancellable        *cancellable,
                                         GAsyncReadyCallback  callback,
                                         gpointer             user_data);

/**
 * pod_http_send_and_read_prefix_finish: (skip)
 * @truncated: (out): whether the answer was longer than what is returned
 *
 * Returns: (transfer full) (nullable): the body or the beginning of it, or
 *   %NULL with @error set
 *
 * Since: 1.11.0
 */
GBytes *pod_http_send_and_read_prefix_finish(SoupSession   *session,
                                             GAsyncResult  *result,
                                             gboolean      *truncated,
                                             GError       **error);

/**
 * pod_http_listen_address:
 * @module_name: the listener, for the warning
 * @bind_address: (nullable): the address the operator set, or %NULL when
 *   the setting was left unset
 * @senders_verified: %TRUE when this listener checks a secret, token,
 *   key or user on every request
 * @verify_option: the setting that turns that check on
 *   (`webhook_secret`, `signing_secret`, `public_key`, `auth_user`)
 *
 * The address to give pod_http_server_listen(). One place, so the nine
 * webhook listeners share one policy.
 *
 * An address the operator set is returned as given. %NULL and `""` are
 * both unset: an empty string in the same file means there is none
 * (`webhook_secret: ""`), and emptying this field must not open the
 * port. `0.0.0.0` and `::` are what listens on every interface.
 *
 * When senders are not verified and a set address is not a loopback
 * address, one warning says anybody who can reach the port can make up
 * events, and names @verify_option. Loopback is #GInetAddress, not a
 * string compare.
 *
 * With nothing set and senders verified, the return is %NULL: every
 * interface, as before. With nothing set and senders not verified, the
 * return is `127.0.0.1` and one warning says callers are not checked,
 * that this is so since 1.11.0, and what to write: @verify_option, or
 * `bind_address: "0.0.0.0"`. Loopback is not the end of it: every local
 * user can still make up events. For http and alertmanager,
 * @senders_verified is pod_http_basic_auth_complete(): a name with no
 * password is not a checked sender, and @verify_option is then
 * `auth_pass`.
 *
 * Returns: (transfer full) (nullable): the address, or %NULL for every
 *   interface
 *
 * Since: 1.11.0
 */
gchar *pod_http_listen_address(const gchar *module_name,
                               const gchar *bind_address,
                               gboolean     senders_verified,
                               const gchar *verify_option);

/**
 * pod_http_event_set_verified:
 * @event: (transfer full): the event dictionary (`a{sv}`)
 * @verified: %TRUE only when this request's signature, token or
 *   password was checked and was right
 *
 * Sets the boolean `verified` on @event, replacing any value already
 * under that name. A field of the request cannot set it.
 *
 * Returns: (transfer full): the same dictionary with `verified` set
 *
 * Since: 1.11.0
 */
GVariant *pod_http_event_set_verified(GVariant *event,
                                      gboolean  verified);

/**
 * pod_http_server_listen:
 * @server: the server
 * @bind_address: (nullable): the address to listen on
 * @port: the port, or 0 for any
 * @context: (nullable): the context the listener's sources belong to;
 *   %NULL for the thread-default
 * @error: return location for a #GError
 *
 * Starts @server listening the way every event source's `bind_address`
 * says it does. Nine webhook sources accepted, documented and stored a
 * bind_address and then called soup_server_listen_all(), so a listener
 * an operator had pinned to 127.0.0.1 answered on every interface
 * (VENTURE #891).
 *
 * %NULL, the empty string and the wildcards `0.0.0.0` and `::` listen on
 * every interface, IPv4 and IPv6, as before. Any other value must be a
 * literal IP address and is bound exactly; a host name is refused rather
 * than resolved, so the answer cannot depend on DNS.
 *
 * The listen happens with @context pushed. A #SoupServer attaches its
 * accept sources to the thread-default context, and the engine starts a
 * source with its context named but not necessarily pushed, so a
 * listener whose start ignored @context bound the port on a loop nobody
 * ran and never answered (VENTURE #896).
 *
 * Returns: %TRUE when listening
 */
gboolean pod_http_server_listen(SoupServer    *server,
                                const gchar   *bind_address,
                                guint          port,
                                GMainContext  *context,
                                GError       **error);

/**
 * pod_http_check_basic_auth:
 * @module_name: the listener, for what is said about it
 * @auth_user: (nullable): the name its callers have to give
 * @auth_pass: (nullable): the password that goes with it
 * @error: return location for a #GError
 *
 * Says, before a listener opens, what its HTTP Basic authentication
 * settings let in. Without a name nobody is asked for anything, which is
 * allowed; pod_http_listen_address() is the one warning about that, so
 * this function stays quiet and the listener is not warned twice. A name
 * with no password is allowed here: the name is still asked for, and
 * pod_http_listen_address() is the one warning, naming `auth_pass`,
 * because that pair is not a checked sender (see
 * pod_http_basic_auth_complete()). A password with no name would not be
 * asked for either, and somebody who set one did not mean that, so it
 * is refused.
 *
 * Returns: %FALSE with @error set when the listener should not open
 */
gboolean pod_http_check_basic_auth(const gchar  *module_name,
                                   const gchar  *auth_user,
                                   const gchar  *auth_pass,
                                   GError      **error);

/**
 * pod_http_basic_auth_complete:
 * @auth_user: (nullable): the name callers have to give
 * @auth_pass: (nullable): the password that goes with it
 *
 * Whether both are set and not empty. A name alone is still asked for,
 * and it is not a checked sender: the listener stays on loopback unless
 * `bind_address` says otherwise, and `verified` on the event is %FALSE.
 * White space alone is not empty; pod_module_check_credentials() refuses
 * that before the listener opens.
 *
 * Returns: %TRUE when name and password are both there
 *
 * Since: 1.11.0
 */
gboolean pod_http_basic_auth_complete(const gchar *auth_user,
                                      const gchar *auth_pass);

G_END_DECLS
