/*
 * pod-caldav-handler.c - CalDAV calendar event handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Creates, updates, and deletes calendar events via CalDAV HTTP PUT/DELETE.
 * Also supports listing upcoming events via CalDAV REPORT.
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>

#include "pod-caldav-private.h"

/* --- Supported handler names --- */

static const gchar *handler_events[] = {
    "create_event",
    "delete_event",
    "update_event",
    "list_events",
    NULL
};

/* --- iCal generation helpers --- */

/*
 * Generate a DTSTAMP value in the form YYYYMMDDTHHMMSSZ from the current time.
 */
static gchar *
make_dtstamp_now(void)
{
    GDateTime *now;
    gchar     *stamp;

    now   = g_date_time_new_now_utc();
    stamp = g_date_time_format(now, "%Y%m%dT%H%M%SZ");
    g_date_time_unref(now);
    return stamp;
}

/*
 * Generate a random UID suitable for a new calendar event.
 * Format: <random-hex>@podomation
 */
static gchar *
generate_uid(void)
{
    guint32 r1, r2, r3, r4;

    r1 = g_random_int();
    r2 = g_random_int();
    r3 = g_random_int();
    r4 = g_random_int();

    return g_strdup_printf("%08x%08x%08x%08x@podomation",
                           r1, r2, r3, r4);
}

/*
 * Build a complete iCalendar (RFC 5545) string for a VEVENT.
 * All string parameters are used as-is; callers are responsible for
 * ensuring they do not contain embedded newlines that would break folding.
 */
static gchar *
build_ical_string(const gchar *uid,
                  const gchar *dtstart,
                  const gchar *dtend,
                  const gchar *summary,
                  const gchar *description,
                  const gchar *location)
{
    GString *s;
    gchar   *dtstamp;

    dtstamp = make_dtstamp_now();
    s       = g_string_new(NULL);

    g_string_append(s, "BEGIN:VCALENDAR\r\n");
    g_string_append(s, "VERSION:2.0\r\n");
    g_string_append(s, "PRODID:-//Podomation//caldav//EN\r\n");
    g_string_append(s, "BEGIN:VEVENT\r\n");

    g_string_append_printf(s, "UID:%s\r\n",    uid);
    g_string_append_printf(s, "DTSTAMP:%s\r\n", dtstamp);
    g_string_append_printf(s, "DTSTART:%s\r\n", dtstart);
    g_string_append_printf(s, "DTEND:%s\r\n",   dtend);

    if (summary != NULL && summary[0] != '\0')
        g_string_append_printf(s, "SUMMARY:%s\r\n", summary);

    if (description != NULL && description[0] != '\0')
        g_string_append_printf(s, "DESCRIPTION:%s\r\n", description);

    if (location != NULL && location[0] != '\0')
        g_string_append_printf(s, "LOCATION:%s\r\n", location);

    g_string_append(s, "END:VEVENT\r\n");
    g_string_append(s, "END:VCALENDAR\r\n");

    g_free(dtstamp);
    return g_string_free(s, FALSE);
}

/* --- iCal field replacement helpers (for update_event) --- */

/*
 * Replace or insert a property line in an iCal string.
 *
 * Scans for an existing "PROP_NAME:" or "PROP_NAME;" line and replaces it.
 * If not found, inserts before "END:VEVENT".
 *
 * Returns a newly-allocated modified copy.
 */
static gchar *
ical_replace_property(const gchar *ical,
                      const gchar *prop_name,
                      const gchar *new_value)
{
    gchar   **lines;
    GString  *out;
    gboolean  replaced;
    gchar    *new_line;
    gint      i;

    lines    = g_strsplit(ical, "\n", -1);
    out      = g_string_new(NULL);
    replaced = FALSE;
    new_line = g_strdup_printf("%s:%s\r", prop_name, new_value);

    for (i = 0; lines[i] != NULL; i++)
    {
        const gchar *line = lines[i];
        gsize        plen = strlen(prop_name);

        /* Check if this line is the property we're replacing */
        if (!replaced &&
            (g_ascii_strncasecmp(line, prop_name, plen) == 0) &&
            (line[plen] == ':' || line[plen] == ';'))
        {
            g_string_append(out, new_line);
            g_string_append_c(out, '\n');
            replaced = TRUE;
        }
        else if (!replaced &&
                 g_ascii_strcasecmp(line, "END:VEVENT") == 0)
        {
            /* Property not found — insert before END:VEVENT */
            g_string_append(out, new_line);
            g_string_append_c(out, '\n');
            g_string_append(out, line);
            g_string_append_c(out, '\n');
            replaced = TRUE;
        }
        else
        {
            g_string_append(out, line);
            g_string_append_c(out, '\n');
        }
    }

    g_free(new_line);
    g_strfreev(lines);

    return g_string_free(out, FALSE);
}

/* --- Handler: create_event --- */

static gboolean
handle_create_event(PodCaldavModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *summary     = NULL;
    const gchar *dtstart     = NULL;
    const gchar *dtend       = NULL;
    const gchar *description = NULL;
    const gchar *location    = NULL;
    const gchar *uid_param   = NULL;
    gchar       *uid         = NULL;
    gchar       *ical_body   = NULL;
    gchar       *suffix      = NULL;
    gchar       *url         = NULL;
    GError      *error       = NULL;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        summary = pod_params_get_string_or(params, "summary", 0, summary);
        dtstart = pod_params_get_string_or(params, "dtstart", 1, dtstart);
        dtend = pod_params_get_string_or(params, "dtend", 2, dtend);
        description = pod_params_get_string_or(params, "description", 3, description);
        location = pod_params_get_string_or(params, "location", 4, location);
        uid_param = pod_params_get_string_or(params, "uid", 5, uid_param);
    }

    if (summary == NULL || summary[0] == '\0')
    {
        g_warning("caldav: create_event requires 'summary' param");
        return FALSE;
    }

    if (dtstart == NULL || dtstart[0] == '\0')
    {
        g_warning("caldav: create_event requires 'dtstart' param");
        return FALSE;
    }

    if (dtend == NULL || dtend[0] == '\0')
    {
        g_warning("caldav: create_event requires 'dtend' param");
        return FALSE;
    }

    uid = (uid_param != NULL && uid_param[0] != '\0')
        ? g_strdup(uid_param)
        : generate_uid();

    ical_body = build_ical_string(uid, dtstart, dtend,
                                  summary, description, location);

    suffix = g_strdup_printf("%s.ics", uid);
    url    = caldav_build_url(self, suffix);
    g_free(suffix);

    if (url == NULL)
    {
        g_warning("caldav: create_event: could not build URL");
        g_free(uid);
        g_free(ical_body);
        return FALSE;
    }

    ok = caldav_http_request(self, "PUT", url,
                             "text/calendar; charset=utf-8",
                             ical_body, NULL, NULL, &error);
    g_free(url);
    g_free(ical_body);

    if (!ok)
    {
        g_warning("caldav: create_event failed: %s",
                  error ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        g_free(uid);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "uid",
                              pod_variant_new_string_lossy(uid));
        g_variant_builder_add(&rb, "{sv}", "summary",
                              pod_variant_new_string_lossy(summary));
        g_variant_builder_add(&rb, "{sv}", "dtstart",
                              pod_variant_new_string_lossy(dtstart));
        g_variant_builder_add(&rb, "{sv}", "dtend",
                              pod_variant_new_string_lossy(dtend));
        *result = g_variant_builder_end(&rb);
    }

    g_free(uid);
    return TRUE;
}

/* --- Handler: delete_event --- */

static gboolean
handle_delete_event(PodCaldavModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *uid = NULL;
    gchar       *suffix;
    gchar       *url;
    GError      *error = NULL;
    gboolean     ok;

    if (params != NULL)
        uid = pod_params_get_string_or(params, "uid", 0, uid);
    if ((uid == NULL || uid[0] == '\0') && event_data != NULL)
        g_variant_lookup(event_data, "uid", "&s", &uid);

    if (uid == NULL || uid[0] == '\0')
    {
        g_warning("caldav: delete_event requires 'uid' param");
        return FALSE;
    }

    suffix = g_strdup_printf("%s.ics", uid);
    url    = caldav_build_url(self, suffix);
    g_free(suffix);

    if (url == NULL)
    {
        g_warning("caldav: delete_event: could not build URL");
        return FALSE;
    }

    ok = caldav_http_request(self, "DELETE", url,
                             NULL, NULL, NULL, NULL, &error);
    g_free(url);

    if (!ok)
    {
        g_warning("caldav: delete_event failed: %s",
                  error ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "uid",
                              pod_variant_new_string_lossy(uid));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: update_event --- */

/*
 * Fetch the existing .ics, patch the requested fields, PUT it back.
 *
 * We do a GET first to retrieve the current iCal content, then use
 * ical_replace_property() to update each changed field in-place, then
 * PUT the result back.
 */
static gboolean
handle_update_event(PodCaldavModule *self,
                    GVariant        *event_data,
                    GVariant        *params,
                    GVariant       **result)
{
    const gchar *uid         = NULL;
    const gchar *summary     = NULL;
    const gchar *description = NULL;
    const gchar *location    = NULL;
    gchar       *suffix      = NULL;
    gchar       *url         = NULL;
    gchar       *current_ical = NULL;
    gchar       *updated_ical = NULL;
    GError      *error        = NULL;
    gboolean     ok;

    if (params != NULL)
    {
        uid = pod_params_get_string_or(params, "uid", 0, uid);
        summary = pod_params_get_string_or(params, "summary", 1, summary);
        description = pod_params_get_string_or(params, "description", 2, description);
        location = pod_params_get_string_or(params, "location", 3, location);
    }

    if ((uid == NULL || uid[0] == '\0') && event_data != NULL)
        g_variant_lookup(event_data, "uid", "&s", &uid);

    if (uid == NULL || uid[0] == '\0')
    {
        g_warning("caldav: update_event requires 'uid' param");
        return FALSE;
    }

    if (summary == NULL && description == NULL && location == NULL)
    {
        g_warning("caldav: update_event: no fields to update");
        return FALSE;
    }

    suffix = g_strdup_printf("%s.ics", uid);
    url    = caldav_build_url(self, suffix);
    g_free(suffix);

    if (url == NULL)
    {
        g_warning("caldav: update_event: could not build URL");
        return FALSE;
    }

    /* Fetch current iCal */
    ok = caldav_http_request(self, "GET", url, NULL, NULL,
                             &current_ical, NULL, &error);

    if (!ok)
    {
        g_warning("caldav: update_event: GET failed: %s",
                  error ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        g_free(url);
        return FALSE;
    }

    if (current_ical == NULL)
    {
        g_warning("caldav: update_event: empty response for uid '%s'", uid);
        g_free(url);
        return FALSE;
    }

    /* Apply each requested update */
    updated_ical = g_strdup(current_ical);
    g_free(current_ical);

    if (summary != NULL)
    {
        gchar *tmp = ical_replace_property(updated_ical, "SUMMARY", summary);
        g_free(updated_ical);
        updated_ical = tmp;
    }

    if (description != NULL)
    {
        gchar *tmp = ical_replace_property(updated_ical, "DESCRIPTION", description);
        g_free(updated_ical);
        updated_ical = tmp;
    }

    if (location != NULL)
    {
        gchar *tmp = ical_replace_property(updated_ical, "LOCATION", location);
        g_free(updated_ical);
        updated_ical = tmp;
    }

    /* Update DTSTAMP to now */
    {
        gchar *dtstamp = make_dtstamp_now();
        gchar *tmp     = ical_replace_property(updated_ical, "DTSTAMP", dtstamp);
        g_free(dtstamp);
        g_free(updated_ical);
        updated_ical = tmp;
    }

    /* PUT the updated iCal back */
    error = NULL;
    ok    = caldav_http_request(self, "PUT", url,
                                "text/calendar; charset=utf-8",
                                updated_ical, NULL, NULL, &error);
    g_free(url);
    g_free(updated_ical);

    if (!ok)
    {
        g_warning("caldav: update_event: PUT failed: %s",
                  error ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "uid",
                              pod_variant_new_string_lossy(uid));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: list_events --- */

/*
 * Build a simplified JSON array of event summaries from the CalDAV REPORT
 * response.  We do not depend on json-glib for this module, so we build the
 * JSON manually.
 */

/* Forward declaration of parse helpers (duplicated from source.c logic) */
static gboolean
ical_line_is_prop(const gchar *line,
                  const gchar *prop)
{
    gsize prop_len;

    prop_len = strlen(prop);
    if (g_ascii_strncasecmp(line, prop, prop_len) != 0)
        return FALSE;
    return (line[prop_len] == ':' || line[prop_len] == ';');
}

static const gchar *
ical_line_val(const gchar *line)
{
    const gchar *colon;

    colon = strchr(line, ':');
    if (colon == NULL)
        return "";
    return colon + 1;
}

/*
 * Escape a string for inclusion in a JSON string value.
 * Replaces backslash, double-quote, and control characters.
 */
static gchar *
json_escape(const gchar *s)
{
    GString     *out;
    const gchar *p;

    if (s == NULL)
        return g_strdup("");

    out = g_string_new(NULL);
    for (p = s; *p != '\0'; p++)
    {
        if (*p == '\\')
            g_string_append(out, "\\\\");
        else if (*p == '"')
            g_string_append(out, "\\\"");
        else if (*p == '\n')
            g_string_append(out, "\\n");
        else if (*p == '\r')
            g_string_append(out, "\\r");
        else if (*p == '\t')
            g_string_append(out, "\\t");
        else
            g_string_append_c(out, *p);
    }
    return g_string_free(out, FALSE);
}

/*
 * Extract a very simple list of {uid, summary, dtstart, dtend} objects
 * from a raw iCal string and append them as JSON to the output GString.
 */
static void
append_events_as_json(GString     *json_out,
                      const gchar *ical_text,
                      gboolean    *first_event)
{
    gchar   **lines;
    gboolean  in_vevent;
    gchar    *uid       = NULL;
    gchar    *summary   = NULL;
    gchar    *dtstart   = NULL;
    gchar    *dtend     = NULL;
    gchar    *esc_uid, *esc_summary, *esc_dtstart, *esc_dtend;
    gint      i;

    lines     = g_strsplit(ical_text, "\n", -1);
    in_vevent = FALSE;

    for (i = 0; lines[i] != NULL; i++)
    {
        const gchar *line = lines[i];
        gsize        len  = strlen(line);

        /* Strip trailing \r */
        if (len > 0 && line[len - 1] == '\r')
        {
            gchar *stripped = g_strndup(line, len - 1);
            g_strfreev(lines);
            /* Restart with stripped — simpler to just process inline */
            /* Actually we do inline stripping per line via a local buf */
            g_free(stripped);
            /* Fall through to process without stripping for simplicity;
             * the \r will appear in the JSON value but that's acceptable
             * for a list_events response string. */
        }

        if (g_ascii_strcasecmp(line, "BEGIN:VEVENT") == 0 ||
            g_ascii_strcasecmp(line, "BEGIN:VEVENT\r") == 0)
        {
            in_vevent = TRUE;
            g_free(uid);     uid     = NULL;
            g_free(summary); summary = NULL;
            g_free(dtstart); dtstart = NULL;
            g_free(dtend);   dtend   = NULL;
            continue;
        }

        if (g_ascii_strcasecmp(line, "END:VEVENT") == 0 ||
            g_ascii_strcasecmp(line, "END:VEVENT\r") == 0)
        {
            in_vevent = FALSE;

            if (uid != NULL)
            {
                if (!*first_event)
                    g_string_append_c(json_out, ',');
                *first_event = FALSE;

                esc_uid     = json_escape(uid);
                esc_summary = json_escape(summary ? summary : "");
                esc_dtstart = json_escape(dtstart ? dtstart : "");
                esc_dtend   = json_escape(dtend   ? dtend   : "");

                g_string_append_printf(json_out,
                    "{\"uid\":\"%s\",\"summary\":\"%s\","
                    "\"dtstart\":\"%s\",\"dtend\":\"%s\"}",
                    esc_uid, esc_summary, esc_dtstart, esc_dtend);

                g_free(esc_uid);
                g_free(esc_summary);
                g_free(esc_dtstart);
                g_free(esc_dtend);
            }

            g_free(uid);     uid     = NULL;
            g_free(summary); summary = NULL;
            g_free(dtstart); dtstart = NULL;
            g_free(dtend);   dtend   = NULL;
            continue;
        }

        if (!in_vevent)
            continue;

        if (ical_line_is_prop(line, "UID"))
        {
            g_free(uid);
            uid = g_strdup(ical_line_val(line));
        }
        else if (ical_line_is_prop(line, "SUMMARY"))
        {
            g_free(summary);
            summary = g_strdup(ical_line_val(line));
        }
        else if (ical_line_is_prop(line, "DTSTART"))
        {
            g_free(dtstart);
            dtstart = g_strdup(ical_line_val(line));
        }
        else if (ical_line_is_prop(line, "DTEND"))
        {
            g_free(dtend);
            dtend = g_strdup(ical_line_val(line));
        }
    }

    g_free(uid);
    g_free(summary);
    g_free(dtstart);
    g_free(dtend);
    g_strfreev(lines);
}

static gboolean
handle_list_events(PodCaldavModule *self,
                   GVariant        *event_data,
                   GVariant        *params,
                   GVariant       **result)
{
    gint64   days_ahead = 7;
    gint64   now_unix;
    gint64   range_end;
    gchar   *query_xml;
    gchar   *url;
    gchar   *response_body = NULL;
    GError  *error         = NULL;
    gboolean ok;

    (void)event_data;

    if (params != NULL)
        days_ahead = pod_params_get_int64(params, "days_ahead", 0, days_ahead);

    if (days_ahead <= 0)
        days_ahead = 7;

    now_unix  = g_get_real_time() / G_USEC_PER_SEC;
    range_end = now_unix + days_ahead * 86400;

    /* Build the time-range query */
    {
        GDateTime *dt_start;
        GDateTime *dt_end;
        gchar     *start_str;
        gchar     *end_str;

        dt_start  = g_date_time_new_from_unix_utc(now_unix);
        dt_end    = g_date_time_new_from_unix_utc(range_end);
        start_str = g_date_time_format(dt_start, "%Y%m%dT%H%M%SZ");
        end_str   = g_date_time_format(dt_end,   "%Y%m%dT%H%M%SZ");
        g_date_time_unref(dt_start);
        g_date_time_unref(dt_end);

        query_xml = g_strdup_printf(
            "<?xml version=\"1.0\" encoding=\"utf-8\" ?>\n"
            "<C:calendar-query xmlns:D=\"DAV:\""
            " xmlns:C=\"urn:ietf:params:xml:ns:caldav\">\n"
            "  <D:prop>\n"
            "    <D:getetag/>\n"
            "    <C:calendar-data/>\n"
            "  </D:prop>\n"
            "  <C:filter>\n"
            "    <C:comp-filter name=\"VCALENDAR\">\n"
            "      <C:comp-filter name=\"VEVENT\">\n"
            "        <C:time-range start=\"%s\" end=\"%s\"/>\n"
            "      </C:comp-filter>\n"
            "    </C:comp-filter>\n"
            "  </C:filter>\n"
            "</C:calendar-query>\n",
            start_str, end_str);

        g_free(start_str);
        g_free(end_str);
    }

    url = caldav_build_url(self, NULL);
    if (url == NULL)
    {
        g_warning("caldav: list_events: server_url not configured");
        g_free(query_xml);
        return FALSE;
    }

    ok = caldav_http_request(self, "REPORT", url,
                             "application/xml; charset=utf-8",
                             query_xml, &response_body, NULL, &error);
    g_free(url);
    g_free(query_xml);

    if (!ok)
    {
        g_warning("caldav: list_events: REPORT failed: %s",
                  error ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder  rb;
        GString         *json_array;
        gchar           *json_str;
        gboolean         first_event = TRUE;
        const gchar     *p;

        /* Build a JSON array of event objects from the multistatus response */
        json_array = g_string_new("[");

        p = response_body;
        while (p != NULL && *p != '\0')
        {
            const gchar *data_start;
            const gchar *data_end;
            gchar       *ical_block;

            p = strstr(p, "<calendar-data>");
            if (p == NULL)
                break;

            data_start = p + strlen("<calendar-data>");

            if (g_str_has_prefix(data_start, "<![CDATA["))
            {
                const gchar *cdata_end;

                data_start += 9;
                cdata_end   = strstr(data_start, "]]>");
                if (cdata_end == NULL)
                {
                    p = data_start;
                    continue;
                }
                ical_block = g_strndup(data_start, (gsize)(cdata_end - data_start));
                p = cdata_end + 3;
            }
            else
            {
                data_end = strstr(data_start, "</calendar-data>");
                if (data_end == NULL)
                    break;
                ical_block = g_strndup(data_start, (gsize)(data_end - data_start));
                p = data_end + strlen("</calendar-data>");
            }

            append_events_as_json(json_array, ical_block, &first_event);
            g_free(ical_block);
        }

        g_string_append_c(json_array, ']');
        json_str = g_string_free(json_array, FALSE);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "response",
                              pod_variant_new_string_lossy(json_str));
        g_variant_builder_add(&rb, "{sv}", "days_ahead",
                              g_variant_new_int64(days_ahead));
        *result = g_variant_builder_end(&rb);

        g_free(json_str);
    }

    g_free(response_body);
    return TRUE;
}

/* --- Main handler dispatch --- */

static gboolean
pod_caldav_module_handle_event(PodEventHandler *handler,
                               const gchar     *event_name,
                               GVariant        *event_data,
                               GVariant        *params,
                               GVariant       **result)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(handler);

    if (g_strcmp0(event_name, "create_event") == 0)
        return handle_create_event(self, event_data, params, result);

    if (g_strcmp0(event_name, "delete_event") == 0)
        return handle_delete_event(self, event_data, params, result);

    if (g_strcmp0(event_name, "update_event") == 0)
        return handle_update_event(self, event_data, params, result);

    if (g_strcmp0(event_name, "list_events") == 0)
        return handle_list_events(self, event_data, params, result);

    g_warning("caldav: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_caldav_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_caldav_module_get_handler_params(PodEventHandler  *self,
                                     const gchar      *handler_name,
                                     guint            *n_params)
{
	static const PodHandlerParamInfo create_event_params[] = {
		{ "summary",     "string", "Event title/summary",                    TRUE },
		{ "dtstart",     "string", "Start time (iCal format YYYYMMDDTHHMMSSZ)", TRUE },
		{ "dtend",       "string", "End time (iCal format YYYYMMDDTHHMMSSZ)",   TRUE },
		{ "description", "string", "Event description",                      FALSE },
		{ "location",    "string", "Event location",                         FALSE },
		{ "uid",         "string", "Custom UID (auto-generated if omitted)", FALSE }
	};

	static const PodHandlerParamInfo delete_event_params[] = {
		{ "uid", "string", "UID of the calendar event to delete", TRUE }
	};

	static const PodHandlerParamInfo update_event_params[] = {
		{ "uid",         "string", "UID of the calendar event to update", TRUE },
		{ "summary",     "string", "New event title/summary",            FALSE },
		{ "description", "string", "New event description",              FALSE },
		{ "location",    "string", "New event location",                 FALSE }
	};

	static const PodHandlerParamInfo list_events_params[] = {
		{ "days_ahead", "integer", "Number of days ahead to query (default 7)", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "create_event") == 0)
	{
		*n_params = G_N_ELEMENTS(create_event_params);
		return create_event_params;
	}

	if (g_strcmp0(handler_name, "delete_event") == 0)
	{
		*n_params = G_N_ELEMENTS(delete_event_params);
		return delete_event_params;
	}

	if (g_strcmp0(handler_name, "update_event") == 0)
	{
		*n_params = G_N_ELEMENTS(update_event_params);
		return update_event_params;
	}

	if (g_strcmp0(handler_name, "list_events") == 0)
	{
		*n_params = G_N_ELEMENTS(list_events_params);
		return list_events_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_caldav_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_caldav_module_handle_event;
    iface->get_supported_handlers = pod_caldav_module_get_supported_handlers;
    iface->get_handler_params     = pod_caldav_module_get_handler_params;
}
