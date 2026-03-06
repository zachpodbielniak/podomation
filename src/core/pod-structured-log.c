/*
 * pod-structured-log.c - Structured (JSON) log writer for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>
#include <stdio.h>

#include <glib.h>

#include "pod-structured-log.h"
#include "config/pod-config.h"

/**
 * SECTION:pod-structured-log
 * @title: PodStructuredLog
 * @short_description: JSON structured log writer
 *
 * Installs a custom #GLogWriterFunc that emits each log message
 * as a single-line JSON object to stderr.  This is useful for
 * environments where logs are collected by agents that parse JSON
 * (e.g. fluentd, promtail, journald JSON export).
 */

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

/**
 * level_string:
 *
 * Maps GLib log level flags to a short human-readable string
 * suitable for the "level" field in JSON output.
 */
static const gchar *
level_string(GLogLevelFlags level)
{
    if (level & G_LOG_LEVEL_ERROR)
        return "error";
    if (level & G_LOG_LEVEL_CRITICAL)
        return "critical";
    if (level & G_LOG_LEVEL_WARNING)
        return "warning";
    if (level & G_LOG_LEVEL_MESSAGE)
        return "message";
    if (level & G_LOG_LEVEL_INFO)
        return "info";
    if (level & G_LOG_LEVEL_DEBUG)
        return "debug";

    return "unknown";
}

/**
 * json_escape_string:
 * @s: input string (may contain characters that need escaping)
 *
 * Returns a newly-allocated JSON-safe string with backslash,
 * double-quote, and control characters escaped.  The caller
 * must free the result with g_free().
 */
static gchar *
json_escape_string(const gchar *s)
{
    GString *out;
    const gchar *p;

    if (s == NULL)
        return g_strdup("");

    out = g_string_sized_new(strlen(s) + 16);

    for (p = s; *p != '\0'; p++) {
        switch (*p) {
        case '"':
            g_string_append(out, "\\\"");
            break;
        case '\\':
            g_string_append(out, "\\\\");
            break;
        case '\n':
            g_string_append(out, "\\n");
            break;
        case '\r':
            g_string_append(out, "\\r");
            break;
        case '\t':
            g_string_append(out, "\\t");
            break;
        default:
            if ((guchar)*p < 0x20) {
                g_string_append_printf(out, "\\u%04x",
                                       (guint)(guchar)*p);
            } else {
                g_string_append_c(out, *p);
            }
            break;
        }
    }

    return g_string_free(out, FALSE);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

GLogWriterOutput
pod_structured_log_writer(GLogLevelFlags   log_level,
                          const GLogField *fields,
                          gsize            n_fields,
                          gpointer         user_data)
{
    g_autoptr(GDateTime) now = NULL;
    g_autofree gchar *timestamp = NULL;
    g_autofree gchar *msg_escaped = NULL;
    g_autofree gchar *domain_escaped = NULL;
    const gchar *message = NULL;
    const gchar *domain = NULL;
    gsize i;

    (void)user_data;

    /* Extract MESSAGE and GLIB_DOMAIN from the structured fields */
    for (i = 0; i < n_fields; i++) {
        if (g_strcmp0(fields[i].key, "MESSAGE") == 0) {
            message = (const gchar *)fields[i].value;
        } else if (g_strcmp0(fields[i].key, "GLIB_DOMAIN") == 0) {
            domain = (const gchar *)fields[i].value;
        }
    }

    if (message == NULL)
        message = "";
    if (domain == NULL)
        domain = "unknown";

    /* ISO 8601 UTC timestamp */
    now = g_date_time_new_now_utc();
    timestamp = g_date_time_format_iso8601(now);

    /* JSON-escape the variable-content fields */
    msg_escaped = json_escape_string(message);
    domain_escaped = json_escape_string(domain);

    /* Emit a single-line JSON object to stderr */
    fprintf(stderr,
            "{\"timestamp\":\"%s\",\"level\":\"%s\","
            "\"message\":\"%s\",\"domain\":\"%s\"}\n",
            timestamp,
            level_string(log_level),
            msg_escaped,
            domain_escaped);

    return G_LOG_WRITER_HANDLED;
}

void
pod_structured_log_init(PodConfig *config)
{
    g_return_if_fail(config != NULL);

    if (!pod_config_get_structured_logging_enabled(config))
        return;

    g_log_set_writer_func(pod_structured_log_writer, NULL, NULL);
}
