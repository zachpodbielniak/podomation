/*
 * pod-email-private.h - Private internals for email module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "pod-email-module.h"

struct _PodEmailModule
{
    PodModule parent_instance;

    /* SMTP */
    gchar    *smtp_server;
    guint     smtp_port;
    gchar    *smtp_protocol;   /* "plain", "starttls", "ssl" */
    gchar    *smtp_user;
    gchar    *smtp_pass;

    /* IMAP source state */
    gchar    *imap_server;
    guint     imap_port;
    gchar    *imap_protocol;   /* "plain", "starttls", "ssl" */
    gchar    *imap_user;
    gchar    *imap_pass;
    gchar    *imap_mailbox;
    guint     imap_poll_interval_ms;
    gboolean  listening;
    GSource    *poll_source;
    guint32   last_uid;        /* highest UID seen so far */
};

/* Whether @protocol is one of plain, starttls and ssl. */
gboolean pod_email_protocol_is_known(const gchar *protocol);

/* Interface inits (defined in source/handler .c files) */
void pod_email_module_event_source_init (PodEventSourceInterface  *iface);
void pod_email_module_event_handler_init(PodEventHandlerInterface *iface);
