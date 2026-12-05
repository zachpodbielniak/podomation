/*
 * pod-caldav-source.c - CalDAV calendar poll event source
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls a CalDAV server on a configurable interval. Parses iCalendar
 * (RFC 5545) VEVENT objects and emits events based on start/end proximity.
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>   /* sscanf() when parsing iCal timestamps */

#include "pod-caldav-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_event_starting",  /* fires lookahead_minutes before dtstart */
    "on_event_started",   /* fires when dtstart passes */
    "on_event_ending",    /* fires when dtend is imminent */
    "on_all_day_event",   /* fires once for all-day events on their date */
    "on_new_event",       /* fires when a new uid is seen */
    NULL
};

/* --- iCal VEVENT structure --- */

typedef struct _ICalEvent
{
    gchar    *uid;
    gchar    *summary;
    gchar    *description;
    gchar    *location;
    gchar    *organizer;
    gchar    *status;
    gchar    *rrule;
    gchar    *duration;

    /* Raw string values as parsed */
    gchar    *dtstart_raw;
    gchar    *dtend_raw;

    /* Parsed timestamps (seconds since Unix epoch, 0 if all-day) */
    gint64    dtstart_unix;
    gint64    dtend_unix;

    /* TRUE if this is an all-day (date-only) event */
    gboolean  all_day;

    /* YYYY-MM-DD for all-day events */
    gchar    *date_str;
} ICalEvent;

static void
ical_event_free(ICalEvent *ev)
{
    if (ev == NULL)
        return;
    g_free(ev->uid);
    g_free(ev->summary);
    g_free(ev->description);
    g_free(ev->location);
    g_free(ev->organizer);
    g_free(ev->status);
    g_free(ev->rrule);
    g_free(ev->duration);
    g_free(ev->dtstart_raw);
    g_free(ev->dtend_raw);
    g_free(ev->date_str);
    g_free(ev);
}

/* --- DateTime parsing --- */

/*
 * Parse an iCal datetime string into a Unix timestamp.
 *
 * Accepted formats:
 *   20260101T090000Z  — UTC
 *   20260101T090000   — local (treated as UTC for simplicity)
 *   20260101          — all-day date (sets *out_all_day = TRUE, returns 0)
 *
 * Returns the Unix timestamp, or 0 on parse failure / all-day events.
 */
static gint64
parse_ical_datetime(const gchar *raw,
                    gboolean    *out_all_day,
                    gchar      **out_date_str)
{
    gint   year, month, day;
    gint   hour, min, sec;
    GDateTime *dt;
    gint64     ts;
    gsize      len;

    if (out_all_day != NULL)
        *out_all_day = FALSE;
    if (out_date_str != NULL)
        *out_date_str = NULL;

    if (raw == NULL || raw[0] == '\0')
        return 0;

    /* Strip TZID= prefix if present (e.g. DTSTART;TZID=America/New_York:...) */
    {
        const gchar *colon;

        colon = strchr(raw, ':');
        if (colon != NULL)
            raw = colon + 1;
    }

    len = strlen(raw);

    /* All-day: "20260101" (8 chars, no T) */
    if (len == 8 && strchr(raw, 'T') == NULL)
    {
        if (sscanf(raw, "%4d%2d%2d", &year, &month, &day) != 3)
            return 0;

        if (out_all_day != NULL)
            *out_all_day = TRUE;
        if (out_date_str != NULL)
            *out_date_str = g_strdup_printf("%04d-%02d-%02d", year, month, day);
        return 0;
    }

    /* Datetime: "20260101T090000Z" or "20260101T090000" */
    if (len >= 15 && raw[8] == 'T')
    {
        if (sscanf(raw, "%4d%2d%2dT%2d%2d%2d",
                   &year, &month, &day, &hour, &min, &sec) != 6)
            return 0;

        dt = g_date_time_new_utc(year, month, day, hour, min, (gdouble)sec);
        if (dt == NULL)
            return 0;

        ts = g_date_time_to_unix(dt);
        g_date_time_unref(dt);
        return ts;
    }

    return 0;
}

/* Format a Unix timestamp as ISO 8601 UTC string: "YYYY-MM-DDTHH:MM:SSZ" */
static gchar *
format_unix_as_iso8601(gint64 unix_ts)
{
    GDateTime *dt;
    gchar     *str;

    dt = g_date_time_new_from_unix_utc(unix_ts);
    if (dt == NULL)
        return g_strdup("");

    str = g_date_time_format(dt, "%Y-%m-%dT%H:%M:%SZ");
    g_date_time_unref(dt);
    return str;
}

/* --- iCal unfolding and line parsing --- */

/*
 * iCalendar lines may be "folded" — continued on the next line with a
 * leading space or tab.  Unfold by removing CRLF+LWSP sequences.
 *
 * Returns a newly-allocated unfolded copy of the input.
 */
static gchar *
ical_unfold(const gchar *data)
{
    GString *out;
    gsize    i;
    gsize    len;

    out = g_string_new(NULL);
    len = strlen(data);

    for (i = 0; i < len; i++)
    {
        if (data[i] == '\r' && i + 1 < len && data[i + 1] == '\n')
        {
            /* CRLF — check for fold (next char is space or tab) */
            if (i + 2 < len && (data[i + 2] == ' ' || data[i + 2] == '\t'))
            {
                /* Skip CRLF + leading whitespace (fold continuation) */
                i += 2;
                continue;
            }
            /* Not a fold — emit a plain newline */
            g_string_append_c(out, '\n');
            i++; /* skip the LF */
        }
        else if (data[i] == '\n')
        {
            if (i + 1 < len && (data[i + 1] == ' ' || data[i + 1] == '\t'))
            {
                /* LF-only fold */
                i++;
                continue;
            }
            g_string_append_c(out, '\n');
        }
        else
        {
            g_string_append_c(out, data[i]);
        }
    }

    return g_string_free(out, FALSE);
}

/*
 * Extract the property value from a line like "SUMMARY:Team Meeting"
 * or "DTSTART;TZID=...:20260101T090000".
 *
 * Returns the portion after the first ':'.
 */
static const gchar *
ical_line_value(const gchar *line)
{
    const gchar *colon;

    colon = strchr(line, ':');
    if (colon == NULL)
        return "";
    return colon + 1;
}

/*
 * Check if a line starts with the given property name (case-insensitive
 * prefix match up to ':' or ';').
 */
static gboolean
ical_line_is(const gchar *line,
             const gchar *prop)
{
    gsize prop_len;

    prop_len = strlen(prop);
    if (g_ascii_strncasecmp(line, prop, prop_len) != 0)
        return FALSE;

    /* Next char must be ':' or ';' */
    return (line[prop_len] == ':' || line[prop_len] == ';');
}

/* --- Parse VEVENT blocks out of raw iCal text --- */

static GList *
parse_ical_events(const gchar *ical_text)
{
    gchar    *unfolded;
    gchar   **lines;
    GList    *events;
    ICalEvent *ev;
    gboolean   in_vevent;
    gint       i;

    events    = NULL;
    ev        = NULL;
    in_vevent = FALSE;

    unfolded = ical_unfold(ical_text);
    lines    = g_strsplit(unfolded, "\n", -1);
    g_free(unfolded);

    for (i = 0; lines[i] != NULL; i++)
    {
        const gchar *line;
        const gchar *val;

        /* Strip trailing CR if present */
        line = lines[i];
        if (line[0] == '\0')
            continue;

        if (g_ascii_strcasecmp(line, "BEGIN:VEVENT") == 0)
        {
            in_vevent = TRUE;
            ev        = g_new0(ICalEvent, 1);
            continue;
        }

        if (g_ascii_strcasecmp(line, "END:VEVENT") == 0)
        {
            in_vevent = FALSE;
            if (ev != NULL)
            {
                /* Parse datetime fields */
                gboolean all_day    = FALSE;
                gchar   *date_str   = NULL;
                gint64   dtstart_ts = 0;
                gint64   dtend_ts   = 0;

                if (ev->dtstart_raw != NULL)
                    dtstart_ts = parse_ical_datetime(ev->dtstart_raw,
                                                     &all_day, &date_str);

                if (ev->dtend_raw != NULL)
                    dtend_ts = parse_ical_datetime(ev->dtend_raw,
                                                   NULL, NULL);

                ev->dtstart_unix = dtstart_ts;
                ev->dtend_unix   = dtend_ts;
                ev->all_day      = all_day;
                ev->date_str     = date_str; /* may be NULL */

                if (ev->uid != NULL)
                    events = g_list_prepend(events, ev);
                else
                    ical_event_free(ev);

                ev = NULL;
            }
            continue;
        }

        if (!in_vevent || ev == NULL)
            continue;

        /* --- Extract known properties --- */

        if (ical_line_is(line, "UID"))
        {
            val = ical_line_value(line);
            g_free(ev->uid);
            ev->uid = g_strdup(val);
        }
        else if (ical_line_is(line, "SUMMARY"))
        {
            val = ical_line_value(line);
            g_free(ev->summary);
            ev->summary = g_strdup(val);
        }
        else if (ical_line_is(line, "DESCRIPTION"))
        {
            val = ical_line_value(line);
            g_free(ev->description);
            ev->description = g_strdup(val);
        }
        else if (ical_line_is(line, "LOCATION"))
        {
            val = ical_line_value(line);
            g_free(ev->location);
            ev->location = g_strdup(val);
        }
        else if (ical_line_is(line, "ORGANIZER"))
        {
            val = ical_line_value(line);
            g_free(ev->organizer);
            ev->organizer = g_strdup(val);
        }
        else if (ical_line_is(line, "STATUS"))
        {
            val = ical_line_value(line);
            g_free(ev->status);
            ev->status = g_strdup(val);
        }
        else if (ical_line_is(line, "RRULE"))
        {
            val = ical_line_value(line);
            g_free(ev->rrule);
            ev->rrule = g_strdup(val);
        }
        else if (ical_line_is(line, "DURATION"))
        {
            val = ical_line_value(line);
            g_free(ev->duration);
            ev->duration = g_strdup(val);
        }
        else if (ical_line_is(line, "DTSTART"))
        {
            /* Store the full line value (may include TZID in parameter part) */
            g_free(ev->dtstart_raw);
            ev->dtstart_raw = g_strdup(line);
        }
        else if (ical_line_is(line, "DTEND"))
        {
            g_free(ev->dtend_raw);
            ev->dtend_raw = g_strdup(line);
        }
    }

    if (ev != NULL)
        ical_event_free(ev);

    g_strfreev(lines);

    return g_list_reverse(events);
}

/* --- Extract calendar-data blocks from a CalDAV multistatus response --- */

/*
 * The server returns XML like:
 *
 *   <multistatus>
 *     <response>
 *       ...
 *       <calendar-data>BEGIN:VCALENDAR\r\n...\r\nEND:VCALENDAR\r\n</calendar-data>
 *     </response>
 *   </multistatus>
 *
 * We do simple substring scanning — no XML library required.
 */
static GList *
extract_all_calendar_data(const gchar *multistatus_xml)
{
    GList       *ical_blocks;
    const gchar *p;
    const gchar *start_tag;
    const gchar *end_tag;
    const gchar *data_start;
    const gchar *data_end;

    start_tag   = "<calendar-data>";
    end_tag     = "</calendar-data>";
    ical_blocks = NULL;
    p           = multistatus_xml;

    while (p != NULL && *p != '\0')
    {
        gchar *block;

        p = strstr(p, start_tag);
        if (p == NULL)
            break;

        data_start = p + strlen(start_tag);

        /* Handle CDATA sections: <calendar-data><![CDATA[...]]></calendar-data> */
        if (g_str_has_prefix(data_start, "<![CDATA["))
        {
            const gchar *cdata_end;

            data_start += 9; /* skip "<![CDATA[" */
            cdata_end   = strstr(data_start, "]]>");
            if (cdata_end == NULL)
            {
                p = data_start;
                continue;
            }

            block = g_strndup(data_start, (gsize)(cdata_end - data_start));
            ical_blocks = g_list_prepend(ical_blocks, block);
            p = cdata_end + 3; /* skip "]]>" */
        }
        else
        {
            data_end = strstr(data_start, end_tag);
            if (data_end == NULL)
                break;

            block = g_strndup(data_start, (gsize)(data_end - data_start));
            ical_blocks = g_list_prepend(ical_blocks, block);
            p = data_end + strlen(end_tag);
        }
    }

    return g_list_reverse(ical_blocks);
}

/* --- Build the CalDAV REPORT XML body --- */

static gchar *
build_calendar_query_xml(gint64 range_start_unix,
                         gint64 range_end_unix)
{
    GDateTime *dt_start;
    GDateTime *dt_end;
    gchar     *start_str;
    gchar     *end_str;
    gchar     *xml;

    dt_start  = g_date_time_new_from_unix_utc(range_start_unix);
    dt_end    = g_date_time_new_from_unix_utc(range_end_unix);

    /* Format as CalDAV time-range: YYYYMMDDTHHMMSSz */
    start_str = g_date_time_format(dt_start, "%Y%m%dT%H%M%SZ");
    end_str   = g_date_time_format(dt_end,   "%Y%m%dT%H%M%SZ");

    g_date_time_unref(dt_start);
    g_date_time_unref(dt_end);

    xml = g_strdup_printf(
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

    return xml;
}

/* --- Event firing helpers --- */

/*
 * Build a dedup key from uid + dtstart_unix so that each uid+occurrence
 * combination is tracked independently (supports recurring events).
 */
static gchar *
make_fired_key(const gchar *uid,
               gint64       dtstart_unix,
               const gchar *event_type)
{
    return g_strdup_printf("%s|%lld|%s", uid,
                           (long long)dtstart_unix, event_type);
}

static gboolean
already_fired(PodCaldavModule *self,
              const gchar     *key)
{
    return g_hash_table_contains(self->fired_events, key);
}

static void
mark_fired(PodCaldavModule *self,
           const gchar     *key)
{
    g_hash_table_insert(self->fired_events, g_strdup(key),
                        GINT_TO_POINTER(1));
}

/*
 * Remove fired-event entries whose dtend has passed — prevents the
 * hash table from growing forever for one-shot non-recurring events.
 */
static void
expire_fired_events(PodCaldavModule *self,
                    gint64           now_unix)
{
    GHashTableIter iter;
    gpointer       key;
    GList         *to_remove = NULL;
    GList         *l;

    g_hash_table_iter_init(&iter, self->fired_events);
    while (g_hash_table_iter_next(&iter, &key, NULL))
    {
        const gchar *k = (const gchar *)key;
        const gchar *sep;
        gint64       dtstart_unix;

        /* Key format: uid|dtstart_unix|event_type */
        sep = strchr(k, '|');
        if (sep == NULL)
            continue;

        sep++;
        dtstart_unix = (gint64)g_ascii_strtoll(sep, NULL, 10);

        /* If the event started more than 24h ago, remove the tracking entry */
        if (dtstart_unix > 0 && (now_unix - dtstart_unix) > 86400)
            to_remove = g_list_prepend(to_remove, key);
    }

    for (l = to_remove; l != NULL; l = l->next)
        g_hash_table_remove(self->fired_events, l->data);

    g_list_free(to_remove);
}

/* --- Core poll logic --- */

static void
caldav_process_events(PodCaldavModule *self,
                      GList           *events)
{
    GList   *l;
    gint64   now_unix;
    gint64   lookahead_secs;
    gint64   poll_secs;

    now_unix       = g_get_real_time() / G_USEC_PER_SEC;
    lookahead_secs = (gint64)self->lookahead_minutes * 60;
    poll_secs      = (gint64)self->poll_interval_seconds;

    expire_fired_events(self, now_unix);

    for (l = events; l != NULL; l = l->next)
    {
        ICalEvent       *ev = (ICalEvent *)l->data;
        GVariantBuilder  builder;
        GVariant        *event_data;
        gchar           *fire_key;

        if (ev->uid == NULL)
            continue;

        /* --- All-day event --- */
        if (ev->all_day && ev->date_str != NULL)
        {
            GDateTime *today_dt;
            gchar     *today_str;

            today_dt  = g_date_time_new_now_utc();
            today_str = g_date_time_format(today_dt, "%Y-%m-%d");
            g_date_time_unref(today_dt);

            if (g_strcmp0(ev->date_str, today_str) == 0)
            {
                fire_key = make_fired_key(ev->uid, 0, "all_day");
                if (!already_fired(self, fire_key))
                {
                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "uid",
                                          pod_variant_new_string_lossy(ev->uid));
                    g_variant_builder_add(&builder, "{sv}", "summary",
                                          pod_variant_new_string_lossy(
                                              ev->summary ? ev->summary : ""));
                    g_variant_builder_add(&builder, "{sv}", "description",
                                          pod_variant_new_string_lossy(
                                              ev->description ? ev->description : ""));
                    g_variant_builder_add(&builder, "{sv}", "location",
                                          pod_variant_new_string_lossy(
                                              ev->location ? ev->location : ""));
                    g_variant_builder_add(&builder, "{sv}", "date",
                                          pod_variant_new_string_lossy(ev->date_str));

                    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
                    g_signal_emit_by_name(self, "event-fired",
                                          "on_all_day_event", event_data);
                    g_variant_unref(event_data);
                    mark_fired(self, fire_key);
                }
                g_free(fire_key);
            }

            g_free(today_str);
            continue;
        }

        /* Skip events with no parseable start time */
        if (ev->dtstart_unix == 0)
            continue;

        /* --- on_new_event: uid seen for the first time --- */
        fire_key = make_fired_key(ev->uid, ev->dtstart_unix, "new");
        if (!already_fired(self, fire_key))
        {
            gchar *dtstart_iso = format_unix_as_iso8601(ev->dtstart_unix);
            gchar *dtend_iso   = format_unix_as_iso8601(ev->dtend_unix);

            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&builder, "{sv}", "uid",
                                  pod_variant_new_string_lossy(ev->uid));
            g_variant_builder_add(&builder, "{sv}", "summary",
                                  pod_variant_new_string_lossy(
                                      ev->summary ? ev->summary : ""));
            g_variant_builder_add(&builder, "{sv}", "dtstart",
                                  pod_variant_new_string_lossy(dtstart_iso));
            g_variant_builder_add(&builder, "{sv}", "dtend",
                                  pod_variant_new_string_lossy(dtend_iso));

            event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
            g_signal_emit_by_name(self, "event-fired", "on_new_event", event_data);
            g_variant_unref(event_data);
            mark_fired(self, fire_key);

            g_free(dtstart_iso);
            g_free(dtend_iso);
        }
        g_free(fire_key);

        /* --- on_event_starting: dtstart is within lookahead window --- */
        {
            gint64 secs_until = ev->dtstart_unix - now_unix;

            if (secs_until >= 0 && secs_until <= lookahead_secs)
            {
                fire_key = make_fired_key(ev->uid, ev->dtstart_unix, "starting");
                if (!already_fired(self, fire_key))
                {
                    gchar  *dtstart_iso    = format_unix_as_iso8601(ev->dtstart_unix);
                    gchar  *dtend_iso      = format_unix_as_iso8601(ev->dtend_unix);
                    gint64  minutes_until  = secs_until / 60;

                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "uid",
                                          pod_variant_new_string_lossy(ev->uid));
                    g_variant_builder_add(&builder, "{sv}", "summary",
                                          pod_variant_new_string_lossy(
                                              ev->summary ? ev->summary : ""));
                    g_variant_builder_add(&builder, "{sv}", "description",
                                          pod_variant_new_string_lossy(
                                              ev->description ? ev->description : ""));
                    g_variant_builder_add(&builder, "{sv}", "location",
                                          pod_variant_new_string_lossy(
                                              ev->location ? ev->location : ""));
                    g_variant_builder_add(&builder, "{sv}", "dtstart",
                                          pod_variant_new_string_lossy(dtstart_iso));
                    g_variant_builder_add(&builder, "{sv}", "dtend",
                                          pod_variant_new_string_lossy(dtend_iso));
                    g_variant_builder_add(&builder, "{sv}", "organizer",
                                          pod_variant_new_string_lossy(
                                              ev->organizer ? ev->organizer : ""));
                    g_variant_builder_add(&builder, "{sv}", "minutes_until",
                                          g_variant_new_int64(minutes_until));

                    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
                    g_signal_emit_by_name(self, "event-fired",
                                          "on_event_starting", event_data);
                    g_variant_unref(event_data);
                    mark_fired(self, fire_key);

                    g_free(dtstart_iso);
                    g_free(dtend_iso);
                }
                g_free(fire_key);
            }
        }

        /* --- on_event_started: dtstart is in [now - poll_interval, now] --- */
        {
            gint64 secs_since = now_unix - ev->dtstart_unix;

            if (secs_since >= 0 && secs_since <= poll_secs)
            {
                fire_key = make_fired_key(ev->uid, ev->dtstart_unix, "started");
                if (!already_fired(self, fire_key))
                {
                    gchar *dtstart_iso = format_unix_as_iso8601(ev->dtstart_unix);
                    gchar *dtend_iso   = format_unix_as_iso8601(ev->dtend_unix);

                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "uid",
                                          pod_variant_new_string_lossy(ev->uid));
                    g_variant_builder_add(&builder, "{sv}", "summary",
                                          pod_variant_new_string_lossy(
                                              ev->summary ? ev->summary : ""));
                    g_variant_builder_add(&builder, "{sv}", "description",
                                          pod_variant_new_string_lossy(
                                              ev->description ? ev->description : ""));
                    g_variant_builder_add(&builder, "{sv}", "location",
                                          pod_variant_new_string_lossy(
                                              ev->location ? ev->location : ""));
                    g_variant_builder_add(&builder, "{sv}", "dtstart",
                                          pod_variant_new_string_lossy(dtstart_iso));
                    g_variant_builder_add(&builder, "{sv}", "dtend",
                                          pod_variant_new_string_lossy(dtend_iso));

                    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
                    g_signal_emit_by_name(self, "event-fired",
                                          "on_event_started", event_data);
                    g_variant_unref(event_data);
                    mark_fired(self, fire_key);

                    g_free(dtstart_iso);
                    g_free(dtend_iso);
                }
                g_free(fire_key);
            }
        }

        /* --- on_event_ending: dtend is in [now, now + poll_interval] --- */
        if (ev->dtend_unix > 0)
        {
            gint64 secs_to_end = ev->dtend_unix - now_unix;

            if (secs_to_end >= 0 && secs_to_end <= poll_secs)
            {
                fire_key = make_fired_key(ev->uid, ev->dtstart_unix, "ending");
                if (!already_fired(self, fire_key))
                {
                    gchar *dtend_iso = format_unix_as_iso8601(ev->dtend_unix);

                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "uid",
                                          pod_variant_new_string_lossy(ev->uid));
                    g_variant_builder_add(&builder, "{sv}", "summary",
                                          pod_variant_new_string_lossy(
                                              ev->summary ? ev->summary : ""));
                    g_variant_builder_add(&builder, "{sv}", "dtend",
                                          pod_variant_new_string_lossy(dtend_iso));

                    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
                    g_signal_emit_by_name(self, "event-fired",
                                          "on_event_ending", event_data);
                    g_variant_unref(event_data);
                    mark_fired(self, fire_key);

                    g_free(dtend_iso);
                }
                g_free(fire_key);
            }
        }
    }
}

/* --- Poll tick --- */

static void
caldav_do_poll(PodCaldavModule *self)
{
    gint64  now_unix;
    gint64  range_start;
    gint64  range_end;
    gchar  *query_xml;
    gchar  *url;
    gchar  *response_body = NULL;
    GError *error         = NULL;
    gboolean ok;
    GList  *ical_blocks;
    GList  *all_events;
    GList  *l;

    now_unix    = g_get_real_time() / G_USEC_PER_SEC;
    range_start = now_unix - 3600;            /* 1 hour ago */
    range_end   = now_unix + 86400;           /* 24 hours ahead */

    query_xml = build_calendar_query_xml(range_start, range_end);

    url = caldav_build_url(self, NULL);
    if (url == NULL)
    {
        g_warning("caldav: server_url not configured");
        g_free(query_xml);
        return;
    }

    ok = caldav_http_request(self, "REPORT", url,
                             "application/xml; charset=utf-8",
                             query_xml, &response_body, NULL, &error);
    g_free(url);
    g_free(query_xml);

    if (!ok)
    {
        g_warning("caldav: poll failed: %s",
                  error ? error->message : "unknown error");
        if (error != NULL)
            g_error_free(error);
        return;
    }

    if (response_body == NULL)
        return;

    /* Extract iCal blocks from multistatus XML */
    ical_blocks = extract_all_calendar_data(response_body);
    g_free(response_body);

    /* Parse all VEVENT objects */
    all_events = NULL;
    for (l = ical_blocks; l != NULL; l = l->next)
    {
        GList *block_events;

        block_events = parse_ical_events((const gchar *)l->data);
        all_events   = g_list_concat(all_events, block_events);
    }

    g_list_free_full(ical_blocks, g_free);

    /* Process and fire events */
    caldav_process_events(self, all_events);

    g_list_free_full(all_events, (GDestroyNotify)ical_event_free);
}

static gboolean
caldav_poll_timer_cb(gpointer user_data)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(user_data);

    if (!self->running)
        return G_SOURCE_REMOVE;

    caldav_do_poll(self);
    return G_SOURCE_CONTINUE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_caldav_module_start(PodEventSource  *source,
                        GMainContext    *context,
                        GError         **error)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(source);

    (void)error;

    if (self->running)
        return TRUE;

    if (self->server_url == NULL || self->server_url[0] == '\0')
    {
        g_warning("caldav: no server_url configured");
        return TRUE;
    }

    self->running = TRUE;

    /* Immediate first poll, then on the interval */
    caldav_do_poll(self);

    /*
     * The context this source was handed, and the GSource rather than
     * its id.
     *
     * g_timeout_add_seconds() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine --
     * where start() is given the context the application pushed -- this
     * timer was attached to a loop nobody runs and the poll never
     * happened at all -- and the start function said so itself, by
     * discarding the context it was handed. g_source_remove() searches
     * that same default context, so the stop path could not have
     * removed it either.
     */
    self->poll_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval_seconds,
        caldav_poll_timer_cb, self);

    g_message("caldav: event source started (poll every %us)",
              self->poll_interval_seconds);
    return TRUE;
}

static void
pod_caldav_module_stop(PodEventSource *source)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(source);

    self->running = FALSE;

    pod_source_clear(&self->poll_source);

    g_message("caldav: event source stopped");
}

static PodEventKind
pod_caldav_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_caldav_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_caldav_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_caldav_module_start;
    iface->stop                 = pod_caldav_module_stop;
    iface->get_event_kind       = pod_caldav_module_get_event_kind;
    iface->get_supported_events = pod_caldav_module_get_supported_events;
}
