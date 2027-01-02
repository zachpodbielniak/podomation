/*
 * pod-tracer.c - Pipeline trace/debug system for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-tracer.h"
#include "pod-http.h"

#include <stdio.h>
#include <string.h>

/* Default maximum bytes to display for GVariant values */
#define TRACER_DEFAULT_MAX_PAYLOAD 4096

/*
 * Keywords whose presence in a field name indicates the value should
 * be redacted.  All comparisons are case-insensitive.
 */
static const gchar *redact_keywords[] = {
    "password", "passwd", "token", "secret",
    "key", "auth", "credential", "pass",
    NULL
};

/* ------------------------------------------------------------------ */
/* Instance struct                                                     */
/* ------------------------------------------------------------------ */

struct _PodTracer
{
    GObject        parent_instance;

    PodTraceLevel  level;
    PodTraceFormat format;
    gchar         *filter;       /* source:event glob, or NULL = all */
    gboolean       redact;       /* TRUE = redact sensitive values   */
    gsize          max_payload;  /* truncation limit (0 = unlimited) */
};

G_DEFINE_FINAL_TYPE(PodTracer, pod_tracer, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_tracer_finalize(GObject *object)
{
    PodTracer *self = POD_TRACER(object);

    g_free(self->filter);

    G_OBJECT_CLASS(pod_tracer_parent_class)->finalize(object);
}

static void
pod_tracer_class_init(PodTracerClass *klass)
{
    GObjectClass *obj_class = G_OBJECT_CLASS(klass);
    obj_class->finalize = pod_tracer_finalize;
}

static void
pod_tracer_init(PodTracer *self)
{
    self->level       = POD_TRACE_LEVEL_NONE;
    self->format      = POD_TRACE_FORMAT_PRETTY;
    self->filter      = NULL;
    self->redact      = TRUE;
    self->max_payload = TRACER_DEFAULT_MAX_PAYLOAD;
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

PodTracer *
pod_tracer_new(void)
{
    return g_object_new(POD_TYPE_TRACER, NULL);
}

/* ------------------------------------------------------------------ */
/* Configuration                                                       */
/* ------------------------------------------------------------------ */

void
pod_tracer_set_level(PodTracer *self, PodTraceLevel level)
{
    g_return_if_fail(POD_IS_TRACER(self));
    self->level = level;
}

PodTraceLevel
pod_tracer_get_level(PodTracer *self)
{
    g_return_val_if_fail(POD_IS_TRACER(self), POD_TRACE_LEVEL_NONE);
    return self->level;
}

void
pod_tracer_set_format(PodTracer *self, PodTraceFormat format)
{
    g_return_if_fail(POD_IS_TRACER(self));
    self->format = format;
}

PodTraceFormat
pod_tracer_get_format(PodTracer *self)
{
    g_return_val_if_fail(POD_IS_TRACER(self), POD_TRACE_FORMAT_PRETTY);
    return self->format;
}

void
pod_tracer_set_filter(PodTracer *self, const gchar *pattern)
{
    g_return_if_fail(POD_IS_TRACER(self));
    g_free(self->filter);
    self->filter = g_strdup(pattern);
}

const gchar *
pod_tracer_get_filter(PodTracer *self)
{
    g_return_val_if_fail(POD_IS_TRACER(self), NULL);
    return self->filter;
}

void
pod_tracer_set_redact(PodTracer *self, gboolean redact)
{
    g_return_if_fail(POD_IS_TRACER(self));
    self->redact = redact;
}

gboolean
pod_tracer_get_redact(PodTracer *self)
{
    g_return_val_if_fail(POD_IS_TRACER(self), TRUE);
    return self->redact;
}

void
pod_tracer_set_max_payload(PodTracer *self, gsize max_bytes)
{
    g_return_if_fail(POD_IS_TRACER(self));
    self->max_payload = max_bytes;
}

gsize
pod_tracer_get_max_payload(PodTracer *self)
{
    g_return_val_if_fail(POD_IS_TRACER(self), TRACER_DEFAULT_MAX_PAYLOAD);
    return self->max_payload;
}

PodTraceLevel
pod_tracer_level_from_string(const gchar *s)
{
    if (s == NULL)
        return POD_TRACE_LEVEL_NONE;
    if (g_ascii_strcasecmp(s, "normal") == 0)
        return POD_TRACE_LEVEL_NORMAL;
    if (g_ascii_strcasecmp(s, "verbose") == 0)
        return POD_TRACE_LEVEL_VERBOSE;
    if (g_ascii_strcasecmp(s, "scope-dump") == 0 ||
        g_ascii_strcasecmp(s, "scope_dump") == 0)
        return POD_TRACE_LEVEL_SCOPE_DUMP;
    return POD_TRACE_LEVEL_NONE;
}

PodTraceFormat
pod_tracer_format_from_string(const gchar *s)
{
    if (s == NULL)
        return POD_TRACE_FORMAT_PRETTY;
    if (g_ascii_strcasecmp(s, "json") == 0)
        return POD_TRACE_FORMAT_JSON;
    if (g_ascii_strcasecmp(s, "compact") == 0)
        return POD_TRACE_FORMAT_COMPACT;
    return POD_TRACE_FORMAT_PRETTY;
}

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

/*
 * key_is_sensitive:
 *
 * Returns TRUE if @key contains a known sensitive keyword (case-
 * insensitive), indicating the corresponding value should be redacted.
 */
static gboolean
key_is_sensitive(const gchar *key)
{
    const gchar **kw;
    gchar        *lower;
    gboolean      found = FALSE;

    if (key == NULL)
        return FALSE;

    /*
     * "headers" is where a rule puts Authorization and the like. Only the
     * whole word: a response_header is what a trace is read for. "query" is
     * the raw query string of an http source event, ?token= and all.
     */
    if (g_ascii_strcasecmp(key, "headers") == 0 ||
        g_ascii_strcasecmp(key, "query") == 0)
        return TRUE;

    lower = g_ascii_strdown(key, -1);
    for (kw = redact_keywords; *kw != NULL; kw++)
    {
        if (strstr(lower, *kw) != NULL)
        {
            found = TRUE;
            break;
        }
    }
    g_free(lower);
    return found;
}

/*
 * header_is_sensitive:
 *
 * The same for the name of an HTTP header, where a few more words say that
 * the value is a credential. Refresh holds a URL in a form of its own.
 */
static gboolean
header_is_sensitive(const gchar *name)
{
    static const gchar *const words[] = {
        "cookie", "session", "signature", "refresh", "csrf", "xsrf", "jwt",
        "assertion", NULL
    };
    g_autofree gchar *lower = g_ascii_strdown(name, -1);
    guint             i;

    for (i = 0; words[i] != NULL; i++)
    {
        if (strstr(lower, words[i]) != NULL)
            return TRUE;
    }
    return key_is_sensitive(name);
}

/* A field that holds what was sent or answered, which is shown as it is. */
static gboolean
key_is_body(const gchar *key)
{
    return g_strcmp0(key, "body") == 0 ||
           g_strcmp0(key, "message_body") == 0 ||
           g_strcmp0(key, "pages") == 0;
}

/*
 * Whether @text, found under @key, is a URL: by the name of its field, which
 * also catches a relative one, or by beginning as an absolute one does. With
 * a space in it, it is still taken for one: what follows "?" may be a secret.
 */
static gboolean
is_url(const gchar *key,
       const gchar *text)
{
    const gchar *p = text;

    if (key != NULL)
    {
        g_autofree gchar *lower = g_ascii_strdown(key, -1);

        if (g_str_equal(lower, "url") || g_str_equal(lower, "uri") ||
            g_str_has_suffix(lower, "_url") ||
            g_str_has_suffix(lower, "_uri") ||
            g_str_equal(lower, "location") ||
            g_str_equal(lower, "content-location"))
            return TRUE;
    }

    if (!g_ascii_isalpha(*p))
        return FALSE;
    while (g_ascii_isalnum(*p) || *p == '+' || *p == '-' || *p == '.')
        p++;
    return g_str_has_prefix(p, "://");
}

/*
 * The value of a Link header, "<url>; rel=next, <url>; ...", with each URL
 * as it may be shown. What is outside the angle brackets stays.
 */
static gchar *
scrub_link(const gchar *text)
{
    GString     *out = g_string_new(NULL);
    const gchar *open;
    const gchar *close;

    while ((open = strchr(text, '<')) != NULL &&
           (close = strchr(open, '>')) != NULL)
    {
        g_autofree gchar *url = g_strndup(open + 1,
                                          (gsize)(close - open - 1));
        g_autofree gchar *shown = pod_http_url_for_log(url);

        g_string_append_len(out, text, open + 1 - text);
        g_string_append(out, shown);
        g_string_append_c(out, '>');
        text = close + 1;
    }
    /* A '<' that is never closed: nobody can tell what follows it. */
    open = strchr(text, '<');
    if (open != NULL)
    {
        g_string_append_len(out, text, open + 1 - text);
        g_string_append(out, "[REDACTED]");
    }
    else
        g_string_append(out, text);
    return g_string_free(out, FALSE);
}

/*
 * scrub_variant:
 *
 * @value, found under @key, as a trace may show it: URLs without user,
 * password, query and fragment, and inside a dictionary the values of
 * sensitive names replaced. @in_headers says that the names are those of
 * HTTP headers. Bodies are not looked into. What is kept is not copied.
 *
 * Returns: (transfer full)
 */
static GVariant *
scrub_variant(const gchar *key,
              GVariant    *value,
              gboolean     in_headers)
{
    const gchar         *type = g_variant_get_type_string(value);
    g_autoptr(GPtrArray) children = NULL;
    GVariant           **each;
    gsize                n;
    gsize                i;

    /* Only what can hold a string, which leaves bytes and numbers alone. */
    if (key_is_body(key) || strpbrk(type, "sv") == NULL)
        return g_variant_ref(value);

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
    {
        const gchar      *text = g_variant_get_string(value, NULL);
        g_autofree gchar *shown = NULL;

        if (in_headers && key != NULL &&
            g_ascii_strcasecmp(key, "link") == 0)
            shown = scrub_link(text);
        else if (is_url(key, text))
            shown = pod_http_url_for_log(text);
        else
            return g_variant_ref(value);
        return g_variant_ref_sink(g_variant_new_string(shown));
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT))
    {
        g_autoptr(GVariant) inner = g_variant_get_variant(value);
        g_autoptr(GVariant) scrubbed = scrub_variant(key, inner, in_headers);

        return g_variant_ref_sink(g_variant_new_variant(scrubbed));
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_DICT_ENTRY))
    {
        g_autoptr(GVariant) name = g_variant_get_child_value(value, 0);
        g_autoptr(GVariant) held = g_variant_get_child_value(value, 1);
        g_autoptr(GVariant) scrubbed = NULL;
        const gchar        *field = NULL;

        if (g_variant_is_of_type(name, G_VARIANT_TYPE_STRING))
            field = g_variant_get_string(name, NULL);

        /* Only a string or a variant can be given the text instead. */
        if (field != NULL &&
            (in_headers ? header_is_sensitive(field)
                        : key_is_sensitive(field)) &&
            (g_variant_is_of_type(held, G_VARIANT_TYPE_STRING) ||
             g_variant_is_of_type(held, G_VARIANT_TYPE_VARIANT)))
        {
            GVariant *hidden = g_variant_new_string("[REDACTED]");

            if (g_variant_is_of_type(held, G_VARIANT_TYPE_VARIANT))
                hidden = g_variant_new_variant(hidden);
            scrubbed = g_variant_ref_sink(hidden);
        }
        else
            scrubbed = scrub_variant(field, held, in_headers ||
                                     g_strcmp0(field,
                                               "response_header") == 0);
        return g_variant_ref_sink(g_variant_new_dict_entry(name, scrubbed));
    }

    if (!g_variant_is_of_type(value, G_VARIANT_TYPE_ARRAY) &&
        !g_variant_is_of_type(value, G_VARIANT_TYPE_TUPLE))
        return g_variant_ref(value);

    n = g_variant_n_children(value);
    children = g_ptr_array_new_full((guint)n,
                                    (GDestroyNotify)g_variant_unref);
    for (i = 0; i < n; i++)
    {
        g_autoptr(GVariant) child = g_variant_get_child_value(value, i);

        g_ptr_array_add(children, scrub_variant(key, child, in_headers));
    }
    each = (GVariant **)children->pdata;

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_TUPLE))
        return g_variant_ref_sink(g_variant_new_tuple(each, n));
    return g_variant_ref_sink(g_variant_new_array(
        g_variant_type_element(g_variant_get_type(value)), each, n));
}

/*
 * variant_to_str:
 *
 * Renders @value as a printable string.  If @key is sensitive and
 * redaction is on, returns "[REDACTED]"; otherwise redaction goes into the
 * value, see scrub_variant().  Truncates to max_payload.
 *
 * Returns: (transfer full): newly allocated string
 */
static gchar *
variant_to_str(PodTracer   *self,
               const gchar *key,
               GVariant    *value)
{
    gchar *str;
    gchar *result;

    if (value == NULL)
        return g_strdup("(null)");

    if (self->redact && key_is_sensitive(key))
        return g_strdup("[REDACTED]");

    if (self->redact)
    {
        g_autoptr(GVariant) scrubbed = scrub_variant(
            key, value, g_strcmp0(key, "response_header") == 0);

        str = g_variant_print(scrubbed, FALSE);
    }
    else
        str = g_variant_print(value, FALSE);

    if (self->max_payload > 0 && strlen(str) > self->max_payload)
    {
        result = g_strdup_printf("%.*s...[truncated]",
                                 (int)self->max_payload, str);
        g_free(str);
        return result;
    }

    return str;
}

/*
 * asvdict_to_str:
 *
 * Renders an a{sv} GVariant as "{ key: val, ... }", applying per-key
 * redaction.  Falls back to variant_to_str for non-dict types.
 *
 * Returns: (transfer full)
 */
static gchar *
asvdict_to_str(PodTracer *self, GVariant *data)
{
    GVariantIter  iter;
    GString      *buf;
    const gchar  *key;
    GVariant     *val;
    gboolean      first;

    if (data == NULL)
        return g_strdup("{}");

    if (!g_variant_is_of_type(data, G_VARIANT_TYPE("a{sv}")))
        return variant_to_str(self, NULL, data);

    buf   = g_string_new("{");
    first = TRUE;

    /*
     * "{&sv}", not "{sv}": a plain "s" makes g_variant_iter_next() hand
     * back a fresh copy of every key, and @key is a borrowed const
     * pointer nobody frees -- so every traced a{sv} payload leaked one
     * string per field (VENTURE #732, found by LeakSanitizer).
     */
    g_variant_iter_init(&iter, data);
    while (g_variant_iter_next(&iter, "{&sv}", &key, &val))
    {
        gchar *vstr;

        if (!first)
            g_string_append(buf, ", ");
        first = FALSE;

        vstr = variant_to_str(self, key, val);
        g_string_append_printf(buf, "\"%s\": %s", key, vstr);
        g_free(vstr);
        g_variant_unref(val);
    }

    g_string_append_c(buf, '}');
    return g_string_free(buf, FALSE);
}

/*
 * tuple_to_str:
 *
 * Renders a GVariant tuple (handler params) as "(arg0, arg1, ...)",
 * applying the same per-key redaction asvdict_to_str() applies.
 *
 * A tuple carries no keys, and this function used to hand
 * variant_to_str() a NULL one -- so key_is_sensitive() could never
 * match and every positional argument was printed in full, including
 * the parameter wifi->connect declares as literally "password". The
 * names come from the handler's own declared parameter list, in the
 * same order the engine builds the tuple in (for a keyword call
 * build_params_from_kwargs() maps the names onto that order first), so
 * argument i is param_info[i].
 *
 * @handler may be NULL and a handler may decline to declare its
 * parameters; either way the words stay unnamed and are printed, which
 * is the behaviour this replaces rather than a new hole.
 *
 * Returns: (transfer full)
 */
static gchar *
tuple_to_str(PodTracer       *self,
             GVariant        *params,
             const gchar     *handler_func,
             PodEventHandler *handler)
{
    GString                   *buf;
    const PodHandlerParamInfo *param_info = NULL;
    guint                      n_params   = 0;
    gsize                      n;
    gsize                      i;

    if (params == NULL)
        return g_strdup("()");

    if (!g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        return variant_to_str(self, NULL, params);

    if (handler != NULL && handler_func != NULL)
        param_info = pod_event_handler_get_handler_params(handler,
                                                          handler_func,
                                                          &n_params);

    buf = g_string_new("(");
    n   = g_variant_n_children(params);

    for (i = 0; i < n; i++)
    {
        GVariant    *child;
        gchar       *vstr;
        const gchar *name = NULL;

        if (i > 0)
            g_string_append(buf, ", ");

        if (param_info != NULL && i < (gsize)n_params)
            name = param_info[i].name;

        child = g_variant_get_child_value(params, i);
        vstr  = variant_to_str(self, name, child);
        g_string_append(buf, vstr);
        g_free(vstr);
        g_variant_unref(child);
    }

    g_string_append_c(buf, ')');
    return g_string_free(buf, FALSE);
}

/*
 * get_ts:
 *
 * Returns "HH:MM:SS.ffffff" timestamp string (transfer full).
 */
static gchar *
get_ts(void)
{
    GDateTime *now;
    gchar     *ts;

    now = g_date_time_new_now_local();
    ts  = g_date_time_format(now, "%H:%M:%S.%f");
    g_date_time_unref(now);
    return ts;
}

/*
 * filter_ok:
 *
 * Returns TRUE if @source:@event passes the configured filter.
 */
static gboolean
filter_ok(PodTracer   *self,
          const gchar *source,
          const gchar *event)
{
    gchar    *combined;
    gboolean  match;

    if (self->filter == NULL || self->filter[0] == '\0')
        return TRUE;

    combined = g_strdup_printf("%s:%s",
                               source ? source : "",
                               event  ? event  : "");
    match = g_pattern_match_simple(self->filter, combined);
    g_free(combined);
    return match;
}

/*
 * json_esc:
 *
 * Appends JSON-escaped @s to @buf (including surrounding quotes).
 */
static void
json_esc(GString *buf, const gchar *s)
{
    const gchar *p;

    if (s == NULL)
        s = "";

    g_string_append_c(buf, '"');
    for (p = s; *p != '\0'; p++)
    {
        switch (*p)
        {
        case '"':  g_string_append(buf, "\\\""); break;
        case '\\': g_string_append(buf, "\\\\"); break;
        case '\n': g_string_append(buf, "\\n");  break;
        case '\r': g_string_append(buf, "\\r");  break;
        case '\t': g_string_append(buf, "\\t");  break;
        default:
            if ((unsigned char)*p < 0x20)
                g_string_append_printf(buf, "\\u%04x", (unsigned char)*p);
            else
                g_string_append_c(buf, *p);
            break;
        }
    }
    g_string_append_c(buf, '"');
}

/*
 * Current source/event for sub-dispatch filter matching.
 * Only accessed from the GLib main loop, so no locking needed.
 */
static gchar *g_cur_source = NULL;
static gchar *g_cur_event  = NULL;

static void
set_cur_event(const gchar *source, const gchar *event)
{
    g_free(g_cur_source);
    g_free(g_cur_event);
    g_cur_source = g_strdup(source ? source : "");
    g_cur_event  = g_strdup(event  ? event  : "");
}

/* ------------------------------------------------------------------ */
/* Trace entry points                                                  */
/* ------------------------------------------------------------------ */

void
pod_tracer_trace_event(PodTracer   *self,
                       const gchar *source_name,
                       const gchar *event_name,
                       GVariant    *event_data)
{
    gchar *ts;
    gchar *data_str;

    g_return_if_fail(POD_IS_TRACER(self));

    if (self->level == POD_TRACE_LEVEL_NONE)
        return;

    if (!filter_ok(self, source_name, event_name))
        return;

    set_cur_event(source_name, event_name);

    ts       = get_ts();
    data_str = NULL;

    if (self->level >= POD_TRACE_LEVEL_VERBOSE && event_data != NULL)
        data_str = asvdict_to_str(self, event_data);

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString *buf = g_string_new(NULL);

        g_string_append_printf(buf, "{\"type\":\"EVENT\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"source\":");
        json_esc(buf, source_name ? source_name : "");
        g_string_append(buf, ",\"event\":");
        json_esc(buf, event_name ? event_name : "");
        if (data_str != NULL)
            g_string_append_printf(buf, ",\"data\":%s", data_str);
        g_string_append_c(buf, '}');

        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
    }
    else if (self->format == POD_TRACE_FORMAT_COMPACT)
    {
        if (data_str != NULL)
            fprintf(stderr, "EVENT ts=%s source=%s event=%s data=%s\n",
                    ts,
                    source_name ? source_name : "",
                    event_name  ? event_name  : "",
                    data_str);
        else
            fprintf(stderr, "EVENT ts=%s source=%s event=%s\n",
                    ts,
                    source_name ? source_name : "",
                    event_name  ? event_name  : "");
    }
    else /* PRETTY */
    {
        if (data_str != NULL)
            fprintf(stderr, "[%s] [EVENT] %s::%s  data=%s\n",
                    ts,
                    source_name ? source_name : "",
                    event_name  ? event_name  : "",
                    data_str);
        else
            fprintf(stderr, "[%s] [EVENT] %s::%s\n",
                    ts,
                    source_name ? source_name : "",
                    event_name  ? event_name  : "");
    }

    g_free(data_str);
    g_free(ts);
}

void
pod_tracer_trace_bind_match(PodTracer   *self,
                            const gchar *pod_name,
                            const gchar *event_name,
                            const gchar *handler_module,
                            const gchar *handler_func)
{
    gchar *ts;

    g_return_if_fail(POD_IS_TRACER(self));

    if (self->level == POD_TRACE_LEVEL_NONE)
        return;

    if (!filter_ok(self, g_cur_source, event_name))
        return;

    ts = get_ts();

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString *buf = g_string_new(NULL);

        g_string_append_printf(buf, "{\"type\":\"BIND\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"pod\":");
        json_esc(buf, pod_name ? pod_name : "");
        g_string_append(buf, ",\"event\":");
        json_esc(buf, event_name ? event_name : "");
        g_string_append(buf, ",\"handler\":");
        json_esc(buf, handler_module ? handler_module : "");
        g_string_append(buf, ",\"func\":");
        json_esc(buf, handler_func ? handler_func : "");
        g_string_append_c(buf, '}');

        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
    }
    else if (self->format == POD_TRACE_FORMAT_COMPACT)
    {
        fprintf(stderr, "BIND  ts=%s pod=%s event=%s handler=%s::%s\n",
                ts,
                pod_name       ? pod_name       : "",
                event_name     ? event_name     : "",
                handler_module ? handler_module : "",
                handler_func   ? handler_func   : "");
    }
    else
    {
        fprintf(stderr, "[%s] [BIND ] pod=%s  event=%s  => %s::%s\n",
                ts,
                pod_name       ? pod_name       : "",
                event_name     ? event_name     : "",
                handler_module ? handler_module : "",
                handler_func   ? handler_func   : "");
    }

    g_free(ts);
}

void
pod_tracer_trace_bind_skip(PodTracer   *self,
                           const gchar *pod_name,
                           const gchar *event_name,
                           const gchar *handler_module,
                           const gchar *handler_func,
                           const gchar *reason)
{
    gchar *ts;

    g_return_if_fail(POD_IS_TRACER(self));

    if (self->level == POD_TRACE_LEVEL_NONE)
        return;

    if (!filter_ok(self, g_cur_source, event_name))
        return;

    ts = get_ts();

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString *buf = g_string_new(NULL);

        g_string_append_printf(buf, "{\"type\":\"SKIP\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"pod\":");
        json_esc(buf, pod_name ? pod_name : "");
        g_string_append(buf, ",\"event\":");
        json_esc(buf, event_name ? event_name : "");
        g_string_append(buf, ",\"handler\":");
        json_esc(buf, handler_module ? handler_module : "");
        g_string_append(buf, ",\"func\":");
        json_esc(buf, handler_func ? handler_func : "");
        g_string_append(buf, ",\"reason\":");
        json_esc(buf, reason ? reason : "");
        g_string_append_c(buf, '}');

        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
    }
    else if (self->format == POD_TRACE_FORMAT_COMPACT)
    {
        fprintf(stderr,
                "SKIP  ts=%s pod=%s event=%s handler=%s::%s reason=%s\n",
                ts,
                pod_name       ? pod_name       : "",
                event_name     ? event_name     : "",
                handler_module ? handler_module : "",
                handler_func   ? handler_func   : "",
                reason         ? reason         : "");
    }
    else
    {
        fprintf(stderr,
                "[%s] [SKIP ] pod=%s  %s::%s  (reason: %s)\n",
                ts,
                pod_name       ? pod_name       : "",
                handler_module ? handler_module : "",
                handler_func   ? handler_func   : "",
                reason         ? reason         : "");
    }

    g_free(ts);
}

void
pod_tracer_trace_guard_eval(PodTracer   *self,
                            const gchar *pod_name,
                            const gchar *event_name,
                            const gchar *result_name,
                            const gchar *property_name,
                            const gchar *actual_value,
                            const gchar *expected_value,
                            gboolean     passed)
{
    gchar *ts;

    g_return_if_fail(POD_IS_TRACER(self));

    if (self->level < POD_TRACE_LEVEL_VERBOSE)
        return;

    if (!filter_ok(self, g_cur_source, event_name))
        return;

    ts = get_ts();

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString *buf  = g_string_new(NULL);
        gchar   *expr = g_strdup_printf("%s->%s",
                                        result_name   ? result_name   : "",
                                        property_name ? property_name : "");

        g_string_append_printf(buf, "{\"type\":\"COND\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"pod\":");
        json_esc(buf, pod_name ? pod_name : "");
        g_string_append(buf, ",\"expr\":");
        json_esc(buf, expr);
        g_string_append(buf, ",\"actual\":");
        json_esc(buf, actual_value ? actual_value : "(null)");
        g_string_append(buf, ",\"expected\":");
        json_esc(buf, expected_value ? expected_value : "(null)");
        g_string_append_printf(buf, ",\"passed\":%s}",
                               passed ? "true" : "false");

        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
        g_free(expr);
    }
    else if (self->format == POD_TRACE_FORMAT_COMPACT)
    {
        fprintf(stderr,
                "COND  ts=%s pod=%s expr=%s->%s actual=%s expected=%s"
                " passed=%s\n",
                ts,
                pod_name       ? pod_name       : "",
                result_name    ? result_name    : "",
                property_name  ? property_name  : "",
                actual_value   ? actual_value   : "(null)",
                expected_value ? expected_value : "(null)",
                passed ? "true" : "false");
    }
    else
    {
        fprintf(stderr,
                "[%s] [COND ] pod=%s  %s->%s  actual=%s expected=%s  [%s]\n",
                ts,
                pod_name       ? pod_name       : "",
                result_name    ? result_name    : "",
                property_name  ? property_name  : "",
                actual_value   ? actual_value   : "(null)",
                expected_value ? expected_value : "(null)",
                passed ? "PASS" : "FAIL");
    }

    g_free(ts);
}

void
pod_tracer_trace_exec(PodTracer       *self,
                      const gchar     *pod_name,
                      const gchar     *handler_module,
                      const gchar     *handler_func,
                      GVariant        *params,
                      PodEventHandler *handler)
{
    gchar *ts;
    gchar *params_str;

    g_return_if_fail(POD_IS_TRACER(self));

    if (self->level == POD_TRACE_LEVEL_NONE)
        return;

    if (!filter_ok(self, g_cur_source, g_cur_event))
        return;

    ts         = get_ts();
    params_str = NULL;

    if (self->level >= POD_TRACE_LEVEL_VERBOSE && params != NULL)
        params_str = tuple_to_str(self, params, handler_func, handler);

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString *buf = g_string_new(NULL);

        g_string_append_printf(buf, "{\"type\":\"EXEC\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"pod\":");
        json_esc(buf, pod_name ? pod_name : "");
        g_string_append(buf, ",\"handler\":");
        json_esc(buf, handler_module ? handler_module : "");
        g_string_append(buf, ",\"func\":");
        json_esc(buf, handler_func ? handler_func : "");
        if (params_str != NULL)
        {
            g_string_append(buf, ",\"params\":");
            json_esc(buf, params_str);
        }
        g_string_append_c(buf, '}');

        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
    }
    else if (self->format == POD_TRACE_FORMAT_COMPACT)
    {
        if (params_str != NULL)
            fprintf(stderr,
                    "EXEC  ts=%s pod=%s handler=%s::%s params=%s\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "",
                    params_str);
        else
            fprintf(stderr,
                    "EXEC  ts=%s pod=%s handler=%s::%s\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "");
    }
    else
    {
        if (params_str != NULL)
            fprintf(stderr,
                    "[%s] [EXEC ] pod=%s  %s::%s  args=%s\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "",
                    params_str);
        else
            fprintf(stderr,
                    "[%s] [EXEC ] pod=%s  %s::%s\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "");
    }

    g_free(params_str);
    g_free(ts);
}

void
pod_tracer_trace_done(PodTracer   *self,
                      const gchar *pod_name,
                      const gchar *handler_module,
                      const gchar *handler_func,
                      gboolean     success,
                      gint64       duration_us,
                      GVariant    *result)
{
    gchar *ts;
    gchar *result_str;

    g_return_if_fail(POD_IS_TRACER(self));

    if (self->level == POD_TRACE_LEVEL_NONE)
        return;

    if (!filter_ok(self, g_cur_source, g_cur_event))
        return;

    ts         = get_ts();
    result_str = NULL;

    if (self->level >= POD_TRACE_LEVEL_VERBOSE && result != NULL)
        result_str = asvdict_to_str(self, result);

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString *buf = g_string_new(NULL);

        g_string_append_printf(buf, "{\"type\":\"DONE\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"pod\":");
        json_esc(buf, pod_name ? pod_name : "");
        g_string_append(buf, ",\"handler\":");
        json_esc(buf, handler_module ? handler_module : "");
        g_string_append(buf, ",\"func\":");
        json_esc(buf, handler_func ? handler_func : "");
        g_string_append_printf(buf,
                               ",\"success\":%s,\"duration_us\":%"
                               G_GINT64_FORMAT,
                               success ? "true" : "false",
                               duration_us);
        if (result_str != NULL)
        {
            g_string_append(buf, ",\"result\":");
            json_esc(buf, result_str);
        }
        g_string_append_c(buf, '}');

        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
    }
    else if (self->format == POD_TRACE_FORMAT_COMPACT)
    {
        if (result_str != NULL)
            fprintf(stderr,
                    "DONE  ts=%s pod=%s handler=%s::%s success=%s"
                    " duration_us=%" G_GINT64_FORMAT " result=%s\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "",
                    success ? "true" : "false",
                    duration_us,
                    result_str);
        else
            fprintf(stderr,
                    "DONE  ts=%s pod=%s handler=%s::%s success=%s"
                    " duration_us=%" G_GINT64_FORMAT "\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "",
                    success ? "true" : "false",
                    duration_us);
    }
    else
    {
        if (result_str != NULL)
            fprintf(stderr,
                    "[%s] [DONE ] pod=%s  %s::%s  [%s] %.3fms  result=%s\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "",
                    success ? "OK" : "FAIL",
                    (gdouble)duration_us / 1000.0,
                    result_str);
        else
            fprintf(stderr,
                    "[%s] [DONE ] pod=%s  %s::%s  [%s] %.3fms\n",
                    ts,
                    pod_name       ? pod_name       : "",
                    handler_module ? handler_module : "",
                    handler_func   ? handler_func   : "",
                    success ? "OK" : "FAIL",
                    (gdouble)duration_us / 1000.0);
    }

    g_free(result_str);
    g_free(ts);
}

void
pod_tracer_trace_scope(PodTracer   *self,
                       const gchar *pod_name,
                       GHashTable  *result_scope)
{
    GHashTableIter  iter;
    gpointer        key;
    gpointer        value;
    gchar          *ts;

    g_return_if_fail(POD_IS_TRACER(self));
    g_return_if_fail(result_scope != NULL);

    if (self->level < POD_TRACE_LEVEL_SCOPE_DUMP)
        return;

    if (!filter_ok(self, g_cur_source, g_cur_event))
        return;

    ts = get_ts();

    if (self->format == POD_TRACE_FORMAT_JSON)
    {
        GString  *buf   = g_string_new(NULL);
        gboolean  first = TRUE;

        g_string_append_printf(buf, "{\"type\":\"SCOPE\",\"ts\":");
        json_esc(buf, ts);
        g_string_append(buf, ",\"pod\":");
        json_esc(buf, pod_name ? pod_name : "");
        g_string_append(buf, ",\"scope\":{");

        g_hash_table_iter_init(&iter, result_scope);
        while (g_hash_table_iter_next(&iter, &key, &value))
        {
            gchar *vstr;

            if (!first)
                g_string_append_c(buf, ',');
            first = FALSE;

            vstr = variant_to_str(self,
                                  (const gchar *)key,
                                  (GVariant *)value);
            json_esc(buf, (const gchar *)key);
            g_string_append_printf(buf, ":%s", vstr);
            g_free(vstr);
        }

        g_string_append(buf, "}}");
        fprintf(stderr, "%s\n", buf->str);
        g_string_free(buf, TRUE);
    }
    else
    {
        /* Pretty and compact share the same multi-line scope dump */
        fprintf(stderr, "[%s] [SCOPE] pod=%s\n",
                ts, pod_name ? pod_name : "");

        g_hash_table_iter_init(&iter, result_scope);
        while (g_hash_table_iter_next(&iter, &key, &value))
        {
            gchar *vstr;

            vstr = variant_to_str(self,
                                  (const gchar *)key,
                                  (GVariant *)value);
            fprintf(stderr, "           %-24s = %s\n",
                    (const gchar *)key, vstr);
            g_free(vstr);
        }
    }

    g_free(ts);
}
