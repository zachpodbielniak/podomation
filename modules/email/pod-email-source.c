/*
 * pod-email-source.c - IMAP polling event source for email
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls an IMAP mailbox at a configurable interval using libetpan.
 * On each tick: connects, SELECT mailbox, FETCH UIDs > last_uid,
 * emits on_new_message events, then disconnects cleanly.
 */

#include <podomation.h>
#include <string.h>
#include <libetpan/libetpan.h>

#include "pod-email-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_new_message",   /* new email received */
    "on_error",         /* IMAP connection or fetch error */
    NULL
};

/* --- Header parsing helpers --- */

/*
 * extract_header_value:
 * @headers: raw RFC 2822 header block (may not be NUL-terminated)
 * @len: length of @headers
 * @field: header field name without colon, e.g. "From"
 *
 * Returns a newly-allocated string with the unfolded value, or NULL.
 */
static gchar *
extract_header_value(const gchar *headers,
                     gsize        len,
                     const gchar *field)
{
    gchar       *haystack;
    gchar       *needle;
    gchar       *start;
    gchar       *end;
    gchar       *result;
    gsize        field_len;

    /* Work on a NUL-terminated copy */
    haystack  = g_strndup(headers, len);
    field_len = strlen(field);

    /* Build "Field:" pattern — case-insensitive search */
    needle = g_strdup_printf("%s:", field);

    start = strcasestr(haystack, needle);
    g_free(needle);

    if (start == NULL)
    {
        g_free(haystack);
        return NULL;
    }

    /* Move past "Field:" */
    start += field_len + 1;

    /* Skip leading whitespace on first line */
    while (*start == ' ' || *start == '\t')
        start++;

    /* Find end of (possibly folded) value: stop at bare \n not followed by SP/TAB */
    end = start;
    while (*end != '\0')
    {
        if (*end == '\r' && *(end + 1) == '\n')
        {
            /* Check for folding: next line starts with SP or TAB */
            if (*(end + 2) == ' ' || *(end + 2) == '\t')
            {
                end += 2;
                continue;
            }
            break;
        }
        if (*end == '\n')
        {
            if (*(end + 1) == ' ' || *(end + 1) == '\t')
            {
                end++;
                continue;
            }
            break;
        }
        end++;
    }

    result = g_strndup(start, (gsize)(end - start));
    g_strchomp(result);
    g_free(haystack);
    return result;
}

/* --- Emit helper: emit on_error event --- */

static void
emit_error(PodEmailModule *self,
           const gchar    *message)
{
    GVariantBuilder builder;
    GVariant        *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "error",
                          pod_variant_new_string_lossy(message));
    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));

    g_signal_emit_by_name(self, "event-fired", "on_error", event_data);
    g_variant_unref(event_data);
}

gboolean
pod_email_protocol_is_known(const gchar *protocol)
{
    static const gchar *const known[] = { "plain", "starttls", "ssl", NULL };

    return protocol != NULL && g_strv_contains(known, protocol);
}

/*
 * Whether the server at the other end of @imap is the one configured. When
 * it is not, the source says so and @imap is gone: closed, not logged out
 * of, with nothing more said to it.
 */
static gboolean
email_imap_server_is_right(PodEmailModule *self,
                           mailimap       *imap)
{
    g_autoptr(GError) error = NULL;

    if (pod_email_check_server(imap->imap_stream, self->imap_server,
                               self->imap_port, self->tls_ca_file, &error))
        return TRUE;

    g_prefix_error(&error, "IMAP: ");
    g_warning("email: %s", error->message);
    emit_error(self, error->message);
    if (imap->imap_stream != NULL)
    {
        mailstream_close(imap->imap_stream);
        imap->imap_stream = NULL;
    }
    mailimap_free(imap);
    return FALSE;
}

/* --- Core IMAP poll --- */

static void
email_imap_poll(PodEmailModule *self)
{
    mailimap              *imap;
    int                    r;
    gboolean               first;
    struct mailimap_set   *fetch_set;
    struct mailimap_fetch_type *fetch_type;
    struct mailimap_fetch_att  *att_body;
    struct mailimap_fetch_att  *att_uid;
    clist                 *fetch_result;
    clistiter             *iter;
    guint32                max_uid;

    if (self->imap_server == NULL || self->imap_server[0] == '\0')
    {
        g_warning("email: imap_server not configured, skipping poll");
        return;
    }

    /* A misspelt protocol was a plain connection, password and all. */
    if (!pod_email_protocol_is_known(self->imap_protocol))
    {
        g_autofree gchar *said = NULL;

        said = g_strdup_printf("imap_protocol '%s' is none of plain, "
                               "starttls and ssl",
                               self->imap_protocol != NULL
                               ? self->imap_protocol : "");
        g_warning("email: %s", said);
        emit_error(self, said);
        return;
    }

    /* --- Create IMAP session --- */
    imap = mailimap_new(0, NULL);
    if (imap == NULL)
    {
        emit_error(self, "failed to allocate IMAP session");
        return;
    }

    /* --- Connect --- */
    if (g_strcmp0(self->imap_protocol, "ssl") == 0)
    {
        r = mailimap_ssl_connect_with_callback(imap, self->imap_server,
                                               self->imap_port,
                                               pod_email_name_server,
                                               self->imap_server);
    }
    else
    {
        r = mailimap_socket_connect(imap, self->imap_server, self->imap_port);
    }

    /*
     * "* OK", what every server that wants a login greets with, is
     * NON_AUTHENTICATED, and it was taken for a failure: the source never
     * read a message from any of them.
     */
    if (r != MAILIMAP_NO_ERROR && r != MAILIMAP_NO_ERROR_AUTHENTICATED &&
        r != MAILIMAP_NO_ERROR_NON_AUTHENTICATED)
    {
        gchar *msg;

        msg = g_strdup_printf("IMAP connect failed (server=%s port=%u): error %d",
                              self->imap_server, self->imap_port, r);
        g_warning("email: %s", msg);
        emit_error(self, msg);
        g_free(msg);
        mailimap_free(imap);
        return;
    }

    if (g_strcmp0(self->imap_protocol, "ssl") == 0 &&
        !email_imap_server_is_right(self, imap))
        return;

    /* --- STARTTLS upgrade if requested --- */
    if (g_strcmp0(self->imap_protocol, "starttls") == 0)
    {
        r = mailimap_socket_starttls_with_callback(imap,
                                                   pod_email_name_server,
                                                   self->imap_server);
        if (r != MAILIMAP_NO_ERROR)
        {
            gchar *msg;

            msg = g_strdup_printf("IMAP STARTTLS failed: error %d", r);
            g_warning("email: %s", msg);
            emit_error(self, msg);
            g_free(msg);
            mailimap_free(imap);
            return;
        }

        if (!email_imap_server_is_right(self, imap))
            return;
    }

    /* --- Authenticate --- */
    r = mailimap_login(imap, self->imap_user, self->imap_pass);
    if (r != MAILIMAP_NO_ERROR)
    {
        gchar *msg;

        msg = g_strdup_printf("IMAP login failed (user=%s): error %d",
                              self->imap_user ? self->imap_user : "(null)", r);
        g_warning("email: %s", msg);
        emit_error(self, msg);
        g_free(msg);
        mailimap_free(imap);
        return;
    }

    /* --- SELECT mailbox --- */
    {
        const gchar *mailbox;

        mailbox = (self->imap_mailbox != NULL && self->imap_mailbox[0] != '\0')
                  ? self->imap_mailbox
                  : "INBOX";

        r = mailimap_select(imap, mailbox);
        if (r != MAILIMAP_NO_ERROR)
        {
            gchar *msg;

            msg = g_strdup_printf("IMAP SELECT %s failed: error %d", mailbox, r);
            g_warning("email: %s", msg);
            emit_error(self, msg);
            g_free(msg);
            mailimap_logout(imap);
            mailimap_free(imap);
            return;
        }
    }

    /*
     * The first look at a mailbox only finds where new mail begins: what
     * was there before is not new, and a mailbox of years would be fetched
     * whole and reported, on every start. A mailbox made again counts its
     * messages from the start, which UIDVALIDITY says, so that is a first
     * look too.
     */
    first = (self->uid_validity == 0);
    if (imap->imap_selection_info != NULL)
    {
        guint32 validity = MAX(imap->imap_selection_info->sel_uidvalidity, 1);
        guint32 next     = imap->imap_selection_info->sel_uidnext;

        if (self->uid_validity != validity)
        {
            first              = TRUE;
            self->uid_validity = validity;
            self->last_uid     = 0;
        }

        if (first && next > 0)
        {
            self->last_uid = next - 1;
            mailimap_logout(imap);
            mailimap_free(imap);
            return;
        }
    }

    /* --- Build UID fetch range: last_uid+1:* --- */
    fetch_set = mailimap_set_new_interval(self->last_uid + 1, 0);

    if (fetch_set == NULL)
    {
        emit_error(self, "failed to build IMAP fetch set");
        mailimap_logout(imap);
        mailimap_free(imap);
        return;
    }

    /* --- Build FETCH attributes: UID + BODY[] --- */
    fetch_type = mailimap_fetch_type_new_fetch_att_list_empty();
    if (fetch_type == NULL)
    {
        mailimap_set_free(fetch_set);
        emit_error(self, "failed to build IMAP fetch type");
        mailimap_logout(imap);
        mailimap_free(imap);
        return;
    }

    att_uid  = mailimap_fetch_att_new_uid();
    mailimap_fetch_type_new_fetch_att_list_add(fetch_type, att_uid);

    /* A server that gave no UIDNEXT is asked for the numbers alone. */
    if (!first)
    {
        att_body = mailimap_fetch_att_new_rfc822();  /* the full message */
        mailimap_fetch_type_new_fetch_att_list_add(fetch_type, att_body);
    }

    /* --- UID FETCH --- */
    fetch_result = NULL;
    r = mailimap_uid_fetch(imap, fetch_set, fetch_type, &fetch_result);

    mailimap_set_free(fetch_set);
    mailimap_fetch_type_free(fetch_type);

    if (r != MAILIMAP_NO_ERROR)
    {
        /* NO response with empty result is normal when no new messages */
        if (r == MAILIMAP_ERROR_FETCH)
        {
            /* No new messages — not an error */
        }
        else
        {
            gchar *msg;

            /* Not known where new mail begins, so asked again. */
            if (first)
                self->uid_validity = 0;

            msg = g_strdup_printf("IMAP UID FETCH failed: error %d", r);
            g_warning("email: %s", msg);
            emit_error(self, msg);
            g_free(msg);
        }

        mailimap_logout(imap);
        mailimap_free(imap);
        return;
    }

    /* --- Process fetched messages --- */
    max_uid = self->last_uid;

    for (iter = clist_begin(fetch_result);
         iter != NULL;
         iter = clist_next(iter))
    {
        struct mailimap_msg_att  *msg_att;
        clistiter                *att_iter;
        guint32                   uid          = 0;
        const gchar              *raw_message  = NULL;
        gsize                     raw_len      = 0;

        msg_att = (struct mailimap_msg_att *)clist_content(iter);

        /* Pull UID and RFC822 body from this message's attribute list */
        for (att_iter = clist_begin(msg_att->att_list);
             att_iter != NULL;
             att_iter = clist_next(att_iter))
        {
            struct mailimap_msg_att_item *item;

            item = (struct mailimap_msg_att_item *)clist_content(att_iter);

            if (item->att_type == MAILIMAP_MSG_ATT_ITEM_STATIC)
            {
                struct mailimap_msg_att_static *att_static;

                att_static = item->att_data.att_static;

                switch (att_static->att_type)
                {
                case MAILIMAP_MSG_ATT_UID:
                    uid = att_static->att_data.att_uid;
                    break;
                case MAILIMAP_MSG_ATT_RFC822:
                    raw_message = att_static->att_data.att_rfc822.att_content;
                    raw_len     = att_static->att_data.att_rfc822.att_length;
                    break;
                default:
                    break;
                }
            }
        }

        /* Skip if UID not newer than what we've seen */
        if (uid == 0 || uid <= self->last_uid)
            continue;

        if (uid > max_uid)
            max_uid = uid;

        /* --- Emit on_new_message event --- */
        if (raw_message != NULL && raw_len > 0)
        {
            GVariantBuilder  builder;
            GVariant        *event_data;
            gchar           *from;
            gchar           *to;
            gchar           *subject;
            gchar           *date;
            gchar           *message_id;
            gchar           *body;
            gchar           *uid_str;

            from       = extract_header_value(raw_message, raw_len, "From");
            to         = extract_header_value(raw_message, raw_len, "To");
            subject    = extract_header_value(raw_message, raw_len, "Subject");
            date       = extract_header_value(raw_message, raw_len, "Date");
            message_id = extract_header_value(raw_message, raw_len, "Message-ID");

            /*
             * Body: everything after the first blank line (CRLF CRLF or LF LF).
             * We do a simple search — good enough for plain text messages.
             */
            body = NULL;
            {
                const gchar *p;

                /* Try CRLFCRLF first */
                p = g_strstr_len(raw_message, (gssize)raw_len, "\r\n\r\n");
                if (p != NULL)
                    body = g_strndup(p + 4, raw_len - (gsize)(p + 4 - raw_message));
                else
                {
                    /* Fall back to LFLF */
                    p = g_strstr_len(raw_message, (gssize)raw_len, "\n\n");
                    if (p != NULL)
                        body = g_strndup(p + 2, raw_len - (gsize)(p + 2 - raw_message));
                }

                if (body == NULL)
                    body = g_strdup("");
            }

            uid_str = g_strdup_printf("%u", uid);

            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "from",
                                  pod_variant_new_string_lossy(from       ? from       : ""));
            g_variant_builder_add(&builder, "{sv}", "to",
                                  pod_variant_new_string_lossy(to         ? to         : ""));
            g_variant_builder_add(&builder, "{sv}", "subject",
                                  pod_variant_new_string_lossy(subject    ? subject    : ""));
            g_variant_builder_add(&builder, "{sv}", "body",
                                  pod_variant_new_string_lossy(body));
            g_variant_builder_add(&builder, "{sv}", "uid",
                                  g_variant_new_uint32(uid));
            g_variant_builder_add(&builder, "{sv}", "date",
                                  pod_variant_new_string_lossy(date       ? date       : ""));
            g_variant_builder_add(&builder, "{sv}", "message_id",
                                  pod_variant_new_string_lossy(message_id ? message_id : ""));

            event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
            g_signal_emit_by_name(self, "event-fired", "on_new_message", event_data);
            g_variant_unref(event_data);

            g_free(from);
            g_free(to);
            g_free(subject);
            g_free(date);
            g_free(message_id);
            g_free(body);
            g_free(uid_str);
        }
    }

    /* Update last_uid to the highest seen */
    self->last_uid = max_uid;

    /* Free fetch results */
    if (fetch_result != NULL)
        mailimap_fetch_list_free(fetch_result);

    /* --- Logout and disconnect --- */
    mailimap_logout(imap);
    mailimap_free(imap);
}

/* --- GLib timer callback --- */

static gboolean
email_poll_timer_cb(gpointer user_data)
{
    PodEmailModule *self = POD_EMAIL_MODULE(user_data);

    if (!self->listening)
        return G_SOURCE_REMOVE;

    email_imap_poll(self);
    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_email_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodEmailModule *self = POD_EMAIL_MODULE(source);

    (void)error;

    if (self->listening)
        return TRUE;

    self->listening = TRUE;

    if (self->imap_server == NULL || self->imap_server[0] == '\0')
    {
        g_warning("email: imap_server not configured, source will not poll");
        return TRUE;
    }

    g_message("email: IMAP event source started (poll every %u ms)",
              self->imap_poll_interval_ms);

    /* Run an immediate first poll, then schedule repeating timer */
    email_imap_poll(self);

    /*
     * The context this source was handed, and the GSource rather than
     * its id.
     *
     * g_timeout_add() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine --
     * where start() is given the context the application pushed -- this
     * timer was attached to a loop nobody runs and the poll never
     * happened at all -- and the start function said so itself, by
     * discarding the context it was handed. g_source_remove() searches
     * that same default context, so the stop path could not have
     * removed it either.
     */
    self->poll_source = pod_timeout_source_attach(
        context, self->imap_poll_interval_ms, email_poll_timer_cb, self);

    return TRUE;
}

static void
pod_email_module_stop(PodEventSource *source)
{
    PodEmailModule *self = POD_EMAIL_MODULE(source);

    self->listening = FALSE;

    pod_source_clear(&self->poll_source);

    g_message("email: IMAP event source stopped");
}

static PodEventKind
pod_email_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_email_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_email_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_email_module_start;
    iface->stop                 = pod_email_module_stop;
    iface->get_event_kind       = pod_email_module_get_event_kind;
    iface->get_supported_events = pod_email_module_get_supported_events;
}
