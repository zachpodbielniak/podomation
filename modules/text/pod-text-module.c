/*
 * pod-text-module.c - Text processing and utility handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides a rich set of text utility handlers for use in event pipelines:
 *
 *   Extraction:   extract_emails, extract_urls, extract_ips, extract_numbers
 *   Stats:        word_count, line_count, char_count, count_occurrences
 *   Validation:   contains, starts_with, ends_with, is_json, is_email
 *   Transform:    truncate, slugify, split, first_line, last_line,
 *                 sort_lines, unique_lines, indent, repeat, reverse
 *   Encoding:     base64_encode, base64_decode, url_encode, url_decode
 *   Hashing:      hash_sha256, hash_md5, hash_sha1
 *   Conversion:   json_to_yaml, yaml_to_json, csv_to_json, json_to_csv,
 *                 html_strip
 *   Formatting:   format_bytes
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>
#include <json-glib/json-glib.h>
#include <yaml-glib.h>

#include "pod-text-module.h"

/* ------------------------------------------------------------------ */
/* PodTextModule instance                                             */
/* ------------------------------------------------------------------ */

struct _PodTextModule
{
    PodModule parent_instance;
};

/* Forward declaration for interface init */
static void pod_text_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodTextModule, pod_text_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_text_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    /* Extraction */
    "extract_emails",
    "extract_urls",
    "extract_ips",
    "extract_numbers",
    /* Stats */
    "word_count",
    "line_count",
    "char_count",
    "count_occurrences",
    /* Validation */
    "contains",
    "starts_with",
    "ends_with",
    "is_json",
    "is_email",
    /* Transform */
    "truncate",
    "slugify",
    "split",
    "first_line",
    "last_line",
    "sort_lines",
    "unique_lines",
    "indent",
    "repeat",
    "reverse",
    /* Encoding */
    "base64_encode",
    "base64_decode",
    "url_encode",
    "url_decode",
    /* Hashing */
    "hash_sha256",
    "hash_md5",
    "hash_sha1",
    /* Conversion */
    "json_to_yaml",
    "yaml_to_json",
    "csv_to_json",
    "json_to_csv",
    "html_strip",
    /* Formatting */
    "format_bytes",
    NULL
};

/* ================================================================== */
/* Shared helpers                                                     */
/* ================================================================== */

/*
 * find_string_in_data:
 * @data: event_data GVariant
 *
 * Searches for a string value in event_data, checking "body", "message",
 * and falling back to the first string value found.
 *
 * Returns: (transfer full) (nullable): a string GVariant, or %NULL
 */
static GVariant *
find_string_in_data(GVariant *data)
{
    GVariant *v;

    if (data == NULL)
        return NULL;

    if (g_variant_is_of_type(data, G_VARIANT_TYPE_STRING))
        return g_variant_ref(data);

    if (!g_variant_is_of_type(data, G_VARIANT_TYPE("a{sv}")))
        return NULL;

    v = g_variant_lookup_value(data, "body", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    v = g_variant_lookup_value(data, "message", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    {
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *value;

        g_variant_iter_init(&iter, data);
        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
                return value;
            g_variant_unref(value);
        }
    }

    return NULL;
}

/*
 * get_text_input:
 * @params:     handler params tuple
 * @event_data: the event's data variant
 *
 * Returns the text to operate on: first string param if present, otherwise
 * the first string found in event_data. Caller must g_free() the result.
 *
 * Returns: (transfer full) (nullable): allocated string, or %NULL
 */
static gchar *
get_text_input(GVariant *params, GVariant *event_data)
{
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v = g_variant_get_child_value(params, 0);

        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
        {
            gchar *text = g_strdup(g_variant_get_string(v, NULL));
            g_variant_unref(v);
            return text;
        }
        g_variant_unref(v);
    }

    if (event_data != NULL)
    {
        GVariant *sv = find_string_in_data(event_data);

        if (sv != NULL)
        {
            gchar *text = g_strdup(g_variant_get_string(sv, NULL));
            g_variant_unref(sv);
            return text;
        }
    }

    return NULL;
}

/*
 * get_string_param:
 * @params: handler params tuple
 * @index:  zero-based parameter index
 *
 * Returns the string at @index in @params. Caller must g_free().
 * Returns %NULL if not present or not a string.
 */
static gchar *
get_string_param(GVariant *params, gsize index)
{
    GVariant *v;
    gchar    *s;

    if (params == NULL ||
        !g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) ||
        g_variant_n_children(params) <= index)
        return NULL;

    v = g_variant_get_child_value(params, index);
    if (!g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
    {
        g_variant_unref(v);
        return NULL;
    }

    s = g_strdup(g_variant_get_string(v, NULL));
    g_variant_unref(v);
    return s;
}

/*
 * get_int_param:
 * @params:      handler params tuple
 * @index:       zero-based parameter index
 * @default_val: fallback if not present or not parseable
 *
 * Returns the integer at @index, parsing a string param if needed.
 */
static gint
get_int_param(GVariant *params, gsize index, gint default_val)
{
    GVariant *v;
    gint      result;

    if (params == NULL ||
        !g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) ||
        g_variant_n_children(params) <= index)
        return default_val;

    v = g_variant_get_child_value(params, index);

    if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT32))
    {
        result = g_variant_get_int32(v);
        g_variant_unref(v);
        return result;
    }

    if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
    {
        const gchar *s = g_variant_get_string(v, NULL);
        gchar       *end;
        glong        val;

        val = strtol(s, &end, 10);
        g_variant_unref(v);

        if (end != s && *end == '\0')
            return (gint)val;

        return default_val;
    }

    g_variant_unref(v);
    return default_val;
}

/*
 * make_value_result:
 * @value: string value to put in the result
 *
 * Returns an a{sv} GVariant with a single "value" key.
 */
static GVariant *
make_value_result(const gchar *value)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "value",
                          pod_variant_new_string_lossy(value != NULL ? value : ""));
    return g_variant_builder_end(&rb);
}

/*
 * make_count_result:
 * @count: integer count
 *
 * Returns an a{sv} GVariant with "count" (int) and "value" (string) keys.
 */
static GVariant *
make_count_result(gint count)
{
    GVariantBuilder rb;
    gchar           buf[32];

    g_snprintf(buf, sizeof(buf), "%d", count);
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "count",
                          g_variant_new_int32(count));
    g_variant_builder_add(&rb, "{sv}", "value",
                          pod_variant_new_string_lossy(buf));
    return g_variant_builder_end(&rb);
}

/*
 * make_bool_result:
 * @flag: boolean value
 *
 * Returns an a{sv} GVariant with "result" (bool) and "value" ("true"/"false").
 */
static GVariant *
make_bool_result(gboolean flag)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "result",
                          g_variant_new_boolean(flag));
    g_variant_builder_add(&rb, "{sv}", "value",
                          pod_variant_new_string_lossy(flag ? "true" : "false"));
    return g_variant_builder_end(&rb);
}

/*
 * text_undecided:
 * @error: what the matcher says
 * @event_data: what the handler was given
 *
 * Tells the engine that a handler fails because of its text. A pattern that
 * is none is a fault of this module's, and is left to be counted.
 */
static void
text_undecided(const GError *error,
               GVariant     *event_data)
{
    if (g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH) ||
        g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_INTERNAL))
        pod_dispatch_undecided(event_data);
}

/*
 * extract_all_matches:
 * @text:       input string to search
 * @pattern:    GRegex pattern
 * @first_out:  (out) (transfer full): first match, or empty string
 * @count_out:  (out): number of matches found
 * @error:      return location for a #GError
 *
 * Finds all non-overlapping matches of @pattern in @text, returning them
 * as a JSON array string like ["a","b",...].
 *
 * @pattern is one of this module's own. They take time in proportion to
 * the text, whatever is in it, and so need no pod_regex_check(). A text of
 * some megabytes can still run into a limit of the matcher, which is an
 * error here and for the caller to pass on with text_undecided(). They
 * need G_REGEX_OPTIMIZE, without which GRegex looks through the rest of the
 * text for bad UTF-8 before every match.
 *
 * Returns: (transfer full) (nullable): JSON array string, free with
 *          g_free(); %NULL with @error set, and @first_out and @count_out
 *          untouched, when the matcher could not finish
 */
static gchar *
extract_all_matches(const gchar *text,
                    const gchar *pattern,
                    gchar      **first_out,
                    gint        *count_out,
                    GError     **error)
{
    GRegex     *regex;
    GMatchInfo *match_info;
    GError     *why = NULL;
    GString    *json;
    gint        count;
    gchar      *first;
    gboolean    is_first_match;

    regex = g_regex_new(pattern, G_REGEX_OPTIMIZE, 0, error);
    if (regex == NULL)
        return NULL;

    json    = g_string_new("[");
    count   = 0;
    first   = NULL;
    is_first_match = TRUE;

    g_regex_match_full(regex, text, -1, 0, 0, &match_info, &why);
    while (why == NULL && g_match_info_matches(match_info))
    {
        gchar *match = g_match_info_fetch(match_info, 0);

        if (match != NULL)
        {
            gchar *escaped;

            if (!is_first_match)
                g_string_append_c(json, ',');

            escaped = g_strescape(match, NULL);
            g_string_append_c(json, '"');
            g_string_append(json, escaped);
            g_string_append_c(json, '"');
            g_free(escaped);

            if (first == NULL)
                first = g_strdup(match);

            g_free(match);
            count++;
            is_first_match = FALSE;
        }

        g_match_info_next(match_info, &why);
    }

    g_match_info_free(match_info);
    g_regex_unref(regex);

    if (why != NULL)
    {
        g_propagate_error(error, why);
        g_string_free(json, TRUE);
        g_free(first);
        return NULL;
    }

    g_string_append_c(json, ']');
    *first_out = first != NULL ? first : g_strdup("");
    *count_out = count;

    return g_string_free(json, FALSE);
}

/*
 * append_json_string:
 * @out: output GString
 * @s:   input C string (may be NULL)
 *
 * Appends @s as a JSON-quoted and escaped string to @out.
 */
static void
append_json_string(GString *out, const gchar *s)
{
    const gchar *p;

    if (s == NULL)
    {
        g_string_append(out, "null");
        return;
    }

    g_string_append_c(out, '"');
    for (p = s; *p != '\0'; p++)
    {
        guchar c = (guchar)*p;

        if (c == '"')        { g_string_append(out, "\\\""); }
        else if (c == '\\')  { g_string_append(out, "\\\\"); }
        else if (c == '\n')  { g_string_append(out, "\\n");  }
        else if (c == '\r')  { g_string_append(out, "\\r");  }
        else if (c == '\t')  { g_string_append(out, "\\t");  }
        else if (c < 0x20)
        {
            gchar buf[8];
            g_snprintf(buf, sizeof(buf), "\\u%04x", (guint)c);
            g_string_append(out, buf);
        }
        else
        {
            g_string_append_c(out, (gchar)c);
        }
    }
    g_string_append_c(out, '"');
}

/*
 * JSON ↔ YAML conversion is handled by yaml-glib's built-in interop:
 *   yaml_node_from_json_node() and yaml_node_to_json_node().
 * No manual traversal helpers needed.
 */

/* ================================================================== */
/* CSV helpers                                                        */
/* ================================================================== */

/*
 * csv_parse_row:
 * @ptr: (inout): pointer into the CSV text; advanced past the parsed row
 *
 * Parses one CSV row, handling RFC 4180 quoting.
 *
 * Returns: (transfer full): GPtrArray of gchar* fields (NULL-terminated).
 *          Returns NULL if @*ptr is at end-of-string.
 */
static GPtrArray *
csv_parse_row(const gchar **ptr)
{
    GPtrArray   *fields;
    GString     *field;
    const gchar *p;

    p = *ptr;
    if (p == NULL || *p == '\0')
        return NULL;

    fields = g_ptr_array_new_with_free_func(g_free);
    field  = g_string_new(NULL);

    while (*p != '\0' && *p != '\n' && *p != '\r')
    {
        if (*p == '"')
        {
            /* Quoted field */
            p++;
            while (*p != '\0')
            {
                if (*p == '"')
                {
                    if (*(p + 1) == '"')
                    {
                        /* Escaped quote */
                        g_string_append_c(field, '"');
                        p += 2;
                    }
                    else
                    {
                        p++;
                        break;
                    }
                }
                else
                {
                    g_string_append_c(field, *p);
                    p++;
                }
            }
        }
        else if (*p == ',')
        {
            g_ptr_array_add(fields, g_string_free(field, FALSE));
            field = g_string_new(NULL);
            p++;
        }
        else
        {
            g_string_append_c(field, *p);
            p++;
        }
    }

    g_ptr_array_add(fields, g_string_free(field, FALSE));

    /* Skip \r\n or \n */
    if (*p == '\r')
        p++;
    if (*p == '\n')
        p++;

    *ptr = p;
    return fields;
}

/*
 * csv_quote_field:
 * @s: field value
 *
 * Returns the field properly quoted for CSV output.
 * Returns a newly allocated string; caller must g_free().
 */
static gchar *
csv_quote_field(const gchar *s)
{
    const gchar *p;

    if (s == NULL)
        return g_strdup("");

    /* Check if quoting is needed */
    for (p = s; *p != '\0'; p++)
    {
        if (*p == '"' || *p == ',' || *p == '\n' || *p == '\r')
        {
            GString *out = g_string_new("\"");

            for (p = s; *p != '\0'; p++)
            {
                if (*p == '"')
                    g_string_append(out, "\"\"");
                else
                    g_string_append_c(out, *p);
            }
            g_string_append_c(out, '"');
            return g_string_free(out, FALSE);
        }
    }

    return g_strdup(s);
}

/* ================================================================== */
/* HTML helpers                                                       */
/* ================================================================== */

/*
 * html_strip_tags:
 * @html: input HTML string
 *
 * Removes all HTML tags from @html: from each '<' to the next '>'. A '<'
 * that none follows is text. Returns a newly allocated string.
 */
static gchar *
html_strip_tags(const gchar *html)
{
    GString     *out;
    const gchar *open;
    const gchar *close;

    if (html == NULL)
        return g_strdup("");

    out = g_string_new(NULL);
    while ((open = strchr(html, '<')) != NULL &&
           (close = strchr(open, '>')) != NULL)
    {
        g_string_append_len(out, html, open - html);
        html = close + 1;
    }
    g_string_append(out, html);

    return g_string_free(out, FALSE);
}

/*
 * decode_html_entities:
 * @text: input text that may contain HTML entities
 *
 * Decodes common HTML entities. Returns a newly allocated string.
 */
static gchar *
decode_html_entities(const gchar *text)
{
    GString     *out;
    const gchar *p;

    if (text == NULL)
        return g_strdup("");

    out = g_string_new(NULL);
    p   = text;

    while (*p != '\0')
    {
        if (*p == '&')
        {
            if (g_str_has_prefix(p, "&amp;"))
            { g_string_append_c(out, '&');  p += 5; }
            else if (g_str_has_prefix(p, "&lt;"))
            { g_string_append_c(out, '<');  p += 4; }
            else if (g_str_has_prefix(p, "&gt;"))
            { g_string_append_c(out, '>');  p += 4; }
            else if (g_str_has_prefix(p, "&quot;"))
            { g_string_append_c(out, '"');  p += 6; }
            else if (g_str_has_prefix(p, "&apos;"))
            { g_string_append_c(out, '\''); p += 6; }
            else if (g_str_has_prefix(p, "&nbsp;"))
            { g_string_append_c(out, ' ');  p += 6; }
            else
            {
                g_string_append_c(out, *p);
                p++;
            }
        }
        else
        {
            g_string_append_c(out, *p);
            p++;
        }
    }

    return g_string_free(out, FALSE);
}

/* ================================================================== */
/* Extraction handlers                                               */
/* ================================================================== */

/*
 * These match whatever text an event brings, so none may backtrack over
 * the same part of it again and again. An address is therefore looked for
 * only where a run of its characters begins, or where the last match ended:
 * from any later character the run would be gone through once more.
 */
#define EMAIL_PATTERN \
    "(?:\\G|(?<![a-zA-Z0-9._%+\\-]))" \
    "[a-zA-Z0-9._%+\\-]+@[a-zA-Z0-9.\\-]+\\.[a-zA-Z]{2,}"

#define URL_PATTERN \
    "https?://[a-zA-Z0-9.\\-_~:/?#\\[\\]@!$&'()*+,;=%]+"

#define IPV4_PATTERN \
    "\\b(?:(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\\.){3}" \
    "(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\\b"

#define NUMBER_PATTERN \
    "-?(?:[0-9]+\\.?[0-9]*|\\.[0-9]+)(?:[eE][+\\-]?[0-9]+)?"

static gboolean
handle_extract(const gchar *handler_name,
               const gchar *pattern,
               GVariant    *event_data,
               GVariant    *params,
               GVariant   **result)
{
    gchar           *text;
    gchar           *first;
    gint             count;
    gchar           *matches_json;
    GVariantBuilder  rb;
    GError          *error = NULL;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: %s requires a text input", handler_name);
        return FALSE;
    }

    matches_json = extract_all_matches(text, pattern, &first, &count, &error);
    g_free(text);
    if (matches_json == NULL)
    {
        g_warning("Text: %s: %s", handler_name, error->message);
        text_undecided(error, event_data);
        g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(matches_json));
        g_variant_builder_add(&rb, "{sv}", "first",
                              pod_variant_new_string_lossy(first));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(count));
        g_variant_builder_add(&rb, "{sv}", "found",
                              g_variant_new_boolean(count > 0));
        *result = g_variant_builder_end(&rb);
    }

    g_free(matches_json);
    g_free(first);
    return TRUE;
}

static gboolean
handle_extract_emails(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_extract("extract_emails", EMAIL_PATTERN,
                          event_data, params, result);
}

static gboolean
handle_extract_urls(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_extract("extract_urls", URL_PATTERN,
                          event_data, params, result);
}

static gboolean
handle_extract_ips(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_extract("extract_ips", IPV4_PATTERN,
                          event_data, params, result);
}

static gboolean
handle_extract_numbers(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_extract("extract_numbers", NUMBER_PATTERN,
                          event_data, params, result);
}

/* ================================================================== */
/* Stats handlers                                                    */
/* ================================================================== */

static gboolean
handle_word_count(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar  *text;
    gchar **words;
    gint    count;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: word_count requires a text input");
        return FALSE;
    }

    words = g_str_tokenize_and_fold(text, NULL, NULL);
    count = 0;
    if (words != NULL)
    {
        while (words[count] != NULL)
            count++;
        g_strfreev(words);
    }

    g_free(text);

    if (result != NULL)
        *result = make_count_result(count);

    return TRUE;
}

static gboolean
handle_line_count(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar       *text;
    const gchar *p;
    gint         count;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: line_count requires a text input");
        return FALSE;
    }

    count = 1;
    for (p = text; *p != '\0'; p++)
    {
        if (*p == '\n')
            count++;
    }

    /* Empty string = 0 lines */
    if (*text == '\0')
        count = 0;

    g_free(text);

    if (result != NULL)
        *result = make_count_result(count);

    return TRUE;
}

static gboolean
handle_char_count(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar *text;
    glong  count;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: char_count requires a text input");
        return FALSE;
    }

    count = g_utf8_strlen(text, -1);
    g_free(text);

    if (result != NULL)
        *result = make_count_result((gint)count);

    return TRUE;
}

static gboolean
handle_count_occurrences(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar       *text;
    gchar       *needle;
    const gchar *p;
    gint         count;
    gsize        needle_len;

    text   = get_text_input(params, event_data);
    needle = get_string_param(params, 1);

    if (text == NULL || needle == NULL || *needle == '\0')
    {
        g_warning("Text: count_occurrences requires text and needle params");
        g_free(text);
        g_free(needle);
        return FALSE;
    }

    count      = 0;
    needle_len = strlen(needle);

    for (p = text; (p = strstr(p, needle)) != NULL; p += needle_len)
        count++;

    g_free(text);
    g_free(needle);

    if (result != NULL)
        *result = make_count_result(count);

    return TRUE;
}

/* ================================================================== */
/* Validation handlers                                               */
/* ================================================================== */

static gboolean
handle_contains(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gchar    *needle;
    gboolean  found;

    text   = get_text_input(params, event_data);
    needle = get_string_param(params, 1);

    if (text == NULL || needle == NULL)
    {
        g_warning("Text: contains requires text and needle params");
        g_free(text);
        g_free(needle);
        return FALSE;
    }

    found = (strstr(text, needle) != NULL);
    g_free(text);
    g_free(needle);

    if (result != NULL)
        *result = make_bool_result(found);

    return TRUE;
}

static gboolean
handle_starts_with(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gchar    *prefix;
    gboolean  ok;

    text   = get_text_input(params, event_data);
    prefix = get_string_param(params, 1);

    if (text == NULL || prefix == NULL)
    {
        g_warning("Text: starts_with requires text and prefix params");
        g_free(text);
        g_free(prefix);
        return FALSE;
    }

    ok = g_str_has_prefix(text, prefix);
    g_free(text);
    g_free(prefix);

    if (result != NULL)
        *result = make_bool_result(ok);

    return TRUE;
}

static gboolean
handle_ends_with(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gchar    *suffix;
    gboolean  ok;

    text   = get_text_input(params, event_data);
    suffix = get_string_param(params, 1);

    if (text == NULL || suffix == NULL)
    {
        g_warning("Text: ends_with requires text and suffix params");
        g_free(text);
        g_free(suffix);
        return FALSE;
    }

    ok = g_str_has_suffix(text, suffix);
    g_free(text);
    g_free(suffix);

    if (result != NULL)
        *result = make_bool_result(ok);

    return TRUE;
}

static gboolean
handle_is_json(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar      *text;
    JsonParser *parser;
    GError     *error = NULL;
    gboolean    ok;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: is_json requires a text input");
        return FALSE;
    }

    parser = json_parser_new();
    ok = json_parser_load_from_data(parser, text, -1, &error);
    g_clear_error(&error);
    g_object_unref(parser);
    g_free(text);

    if (result != NULL)
        *result = make_bool_result(ok);

    return TRUE;
}

static gboolean
handle_is_email(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gboolean  ok = FALSE;
    GRegex   *regex;
    GError   *error = NULL;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: is_email requires a text input");
        return FALSE;
    }

    regex = g_regex_new("^" EMAIL_PATTERN "$", 0, 0, &error);
    if (regex != NULL)
    {
        ok = g_regex_match_full(regex, text, -1, 0, 0, NULL, &error);
        g_regex_unref(regex);
    }
    g_free(text);
    if (error != NULL)
    {
        g_warning("Text: is_email: %s", error->message);
        text_undecided(error, event_data);
        g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
        *result = make_bool_result(ok);

    return TRUE;
}

/* ================================================================== */
/* Transform handlers                                                */
/* ================================================================== */

static gboolean
handle_truncate(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar       *text;
    gint         max_len;
    gchar       *suffix;
    gchar       *out;
    glong        text_len;

    text     = get_text_input(params, event_data);
    max_len  = get_int_param(params, 1, 100);
    suffix   = get_string_param(params, 2);

    if (text == NULL)
    {
        g_warning("Text: truncate requires a text input");
        g_free(suffix);
        return FALSE;
    }

    if (suffix == NULL)
        suffix = g_strdup("...");

    text_len = g_utf8_strlen(text, -1);

    if (text_len <= (glong)max_len)
    {
        out = g_strdup(text);
    }
    else
    {
        gchar *end   = g_utf8_offset_to_pointer(text, (glong)max_len);
        gchar *trunc = g_strndup(text, (gsize)(end - text));
        out = g_strconcat(trunc, suffix, NULL);
        g_free(trunc);
    }

    g_free(text);
    g_free(suffix);

    if (result != NULL)
        *result = make_value_result(out);

    g_free(out);
    return TRUE;
}

static gboolean
handle_slugify(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gchar    *lower;
    GString  *slug;
    gchar    *p;
    gboolean  prev_dash;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: slugify requires a text input");
        return FALSE;
    }

    lower     = g_utf8_strdown(text, -1);
    slug      = g_string_new(NULL);
    prev_dash = FALSE;
    g_free(text);

    for (p = lower; *p != '\0'; p = g_utf8_next_char(p))
    {
        gunichar c = g_utf8_get_char(p);

        if ((c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9'))
        {
            g_string_append_unichar(slug, c);
            prev_dash = FALSE;
        }
        else if (!prev_dash && slug->len > 0)
        {
            g_string_append_c(slug, '-');
            prev_dash = TRUE;
        }
    }

    /* Strip trailing dash */
    while (slug->len > 0 && slug->str[slug->len - 1] == '-')
        g_string_truncate(slug, slug->len - 1);

    g_free(lower);

    if (result != NULL)
        *result = make_value_result(slug->str);

    g_string_free(slug, TRUE);
    return TRUE;
}

static gboolean
handle_split(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar           *text;
    gchar           *delim;
    gchar          **parts;
    gint             count;
    GString         *json;
    gint             i;
    GVariantBuilder  rb;

    text  = get_text_input(params, event_data);
    delim = get_string_param(params, 1);

    if (text == NULL)
    {
        g_warning("Text: split requires a text input");
        g_free(delim);
        return FALSE;
    }

    if (delim == NULL)
        delim = g_strdup(",");

    parts = g_strsplit(text, delim, -1);
    count = 0;
    while (parts[count] != NULL)
        count++;

    /* Build JSON array */
    json = g_string_new("[");
    for (i = 0; i < count; i++)
    {
        if (i > 0)
            g_string_append_c(json, ',');
        append_json_string(json, parts[i]);
    }
    g_string_append_c(json, ']');

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(json->str));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_int32(count));
        g_variant_builder_add(&rb, "{sv}", "parts",
                              g_variant_new_strv((const gchar *const *)parts,
                                                 (gssize)count));
        *result = g_variant_builder_end(&rb);
    }

    g_string_free(json, TRUE);
    g_strfreev(parts);
    g_free(delim);
    g_free(text);
    return TRUE;
}

static gboolean
handle_first_line(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar       *text;
    const gchar *end;
    gchar       *first;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: first_line requires a text input");
        return FALSE;
    }

    end = strchr(text, '\n');
    if (end != NULL)
        first = g_strndup(text, (gsize)(end - text));
    else
        first = g_strdup(text);

    g_free(text);

    if (result != NULL)
        *result = make_value_result(first);

    g_free(first);
    return TRUE;
}

static gboolean
handle_last_line(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar        *text;
    const gchar  *p;
    const gchar  *last_start;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: last_line requires a text input");
        return FALSE;
    }

    last_start = text;
    for (p = text; *p != '\0'; p++)
    {
        if (*p == '\n' && *(p + 1) != '\0')
            last_start = p + 1;
    }

    if (result != NULL)
        *result = make_value_result(last_start);

    g_free(text);
    return TRUE;
}

static gint
compare_strings(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(*(const gchar *const *)a, *(const gchar *const *)b);
}

static gboolean
handle_sort_lines(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar  *text;
    gchar **lines;
    gint    count;
    gchar  *out;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: sort_lines requires a text input");
        return FALSE;
    }

    lines = g_strsplit(text, "\n", -1);
    count = 0;
    while (lines[count] != NULL)
        count++;

    qsort(lines, (gsize)count, sizeof(gchar *), compare_strings);

    out = g_strjoinv("\n", lines);
    g_strfreev(lines);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(out);

    g_free(out);
    return TRUE;
}

static gboolean
handle_unique_lines(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gchar   **lines;
    GHashTable *seen;
    GString  *out;
    gint      i;
    gboolean  first;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: unique_lines requires a text input");
        return FALSE;
    }

    lines = g_strsplit(text, "\n", -1);
    seen  = g_hash_table_new(g_str_hash, g_str_equal);
    out   = g_string_new(NULL);
    first = TRUE;

    for (i = 0; lines[i] != NULL; i++)
    {
        if (!g_hash_table_contains(seen, lines[i]))
        {
            g_hash_table_add(seen, lines[i]);
            if (!first)
                g_string_append_c(out, '\n');
            g_string_append(out, lines[i]);
            first = FALSE;
        }
    }

    g_hash_table_destroy(seen);
    g_strfreev(lines);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(out->str);

    g_string_free(out, TRUE);
    return TRUE;
}

static gboolean
handle_indent(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gint      spaces;
    gchar    *pad;
    gchar   **lines;
    gchar   **indented;
    gint      count;
    gint      i;
    gchar    *out;

    text   = get_text_input(params, event_data);
    spaces = get_int_param(params, 1, 4);

    if (text == NULL)
    {
        g_warning("Text: indent requires a text input");
        return FALSE;
    }

    if (spaces < 0)
        spaces = 0;
    if (spaces > 256)
        spaces = 256;

    pad      = g_strnfill((gsize)spaces, ' ');
    lines    = g_strsplit(text, "\n", -1);
    count    = 0;
    while (lines[count] != NULL)
        count++;

    indented = g_new0(gchar *, (gsize)(count + 1));
    for (i = 0; i < count; i++)
        indented[i] = g_strconcat(pad, lines[i], NULL);

    out = g_strjoinv("\n", indented);

    for (i = 0; i < count; i++)
        g_free(indented[i]);
    g_free(indented);
    g_strfreev(lines);
    g_free(pad);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(out);

    g_free(out);
    return TRUE;
}

static gboolean
handle_repeat(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gint      count;
    GString  *out;
    gint      i;

    text  = get_text_input(params, event_data);
    count = get_int_param(params, 1, 1);

    if (text == NULL)
    {
        g_warning("Text: repeat requires a text input");
        return FALSE;
    }

    if (count < 0)   count = 0;
    if (count > 1000) count = 1000;

    out = g_string_new(NULL);
    for (i = 0; i < count; i++)
        g_string_append(out, text);

    g_free(text);

    if (result != NULL)
        *result = make_value_result(out->str);

    g_string_free(out, TRUE);
    return TRUE;
}

static gboolean
handle_reverse(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar  *text;
    gchar  *rev;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: reverse requires a text input");
        return FALSE;
    }

    rev = g_utf8_strreverse(text, -1);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(rev);

    g_free(rev);
    return TRUE;
}

/* ================================================================== */
/* Encoding handlers                                                 */
/* ================================================================== */

static gboolean
handle_base64_encode(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar *text;
    gchar *encoded;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: base64_encode requires a text input");
        return FALSE;
    }

    encoded = g_base64_encode((const guchar *)text, strlen(text));
    g_free(text);

    if (result != NULL)
        *result = make_value_result(encoded);

    g_free(encoded);
    return TRUE;
}

static gboolean
handle_base64_decode(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar    *text;
    gsize     out_len;
    guchar   *decoded;
    gchar    *str_result;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: base64_decode requires a text input");
        return FALSE;
    }

    decoded = g_base64_decode(text, &out_len);
    g_free(text);

    if (decoded == NULL)
    {
        if (result != NULL)
            *result = make_value_result("");
        return TRUE;
    }

    /* Ensure NUL-terminated for string handling */
    str_result = g_strndup((gchar *)decoded, out_len);
    g_free(decoded);

    if (result != NULL)
        *result = make_value_result(str_result);

    g_free(str_result);
    return TRUE;
}

static gboolean
handle_url_encode(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar *text;
    gchar *encoded;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: url_encode requires a text input");
        return FALSE;
    }

    encoded = g_uri_escape_string(text, NULL, FALSE);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(encoded != NULL ? encoded : "");

    g_free(encoded);
    return TRUE;
}

static gboolean
handle_url_decode(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar *text;
    gchar *decoded;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: url_decode requires a text input");
        return FALSE;
    }

    decoded = g_uri_unescape_string(text, NULL);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(decoded != NULL ? decoded : "");

    g_free(decoded);
    return TRUE;
}

/* ================================================================== */
/* Hashing handlers                                                  */
/* ================================================================== */

static gboolean
handle_hash(const gchar   *handler_name,
            GChecksumType  checksum_type,
            GVariant      *event_data,
            GVariant      *params,
            GVariant     **result)
{
    gchar      *text;
    GChecksum  *cs;
    const gchar *hex;
    gchar       *out;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: %s requires a text input", handler_name);
        return FALSE;
    }

    cs  = g_checksum_new(checksum_type);
    g_checksum_update(cs, (const guchar *)text, (gssize)strlen(text));
    hex = g_checksum_get_string(cs);
    out = g_strdup(hex);
    g_checksum_free(cs);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(out);

    g_free(out);
    return TRUE;
}

static gboolean
handle_hash_sha256(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_hash("hash_sha256", G_CHECKSUM_SHA256,
                       event_data, params, result);
}

static gboolean
handle_hash_md5(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_hash("hash_md5", G_CHECKSUM_MD5,
                       event_data, params, result);
}

static gboolean
handle_hash_sha1(GVariant *event_data, GVariant *params, GVariant **result)
{
    return handle_hash("hash_sha1", G_CHECKSUM_SHA1,
                       event_data, params, result);
}

/* ================================================================== */
/* Format conversion handlers                                        */
/* ================================================================== */

static gboolean
handle_json_to_yaml(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar           *text;
    JsonParser      *json_parser;
    GError          *error = NULL;
    gboolean         ok;
    gchar           *yaml_str;
    GVariantBuilder  rb;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: json_to_yaml requires a text input");
        return FALSE;
    }

    json_parser = json_parser_new();
    ok          = json_parser_load_from_data(json_parser, text, -1, &error);
    yaml_str    = NULL;
    g_free(text);
    g_clear_error(&error);

    if (ok)
    {
        JsonNode      *json_root = json_parser_get_root(json_parser);
        YamlNode      *yaml_root = yaml_node_from_json_node(json_root);
        YamlGenerator *gen       = yaml_generator_new();

        yaml_generator_set_root(gen, yaml_root);
        yaml_str = yaml_generator_to_data(gen, NULL, &error);
        g_clear_error(&error);
        g_object_unref(gen);
        yaml_node_unref(yaml_root);
    }

    g_object_unref(json_parser);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(yaml_str != NULL ? yaml_str : ""));
        g_variant_builder_add(&rb, "{sv}", "ok",
                              g_variant_new_boolean(ok && yaml_str != NULL));
        *result = g_variant_builder_end(&rb);
    }

    g_free(yaml_str);
    return TRUE;
}

static gboolean
handle_yaml_to_json(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar           *text;
    YamlParser      *yaml_parser;
    GError          *error = NULL;
    gboolean         ok;
    gchar           *json_str;
    GVariantBuilder  rb;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: yaml_to_json requires a text input");
        return FALSE;
    }

    yaml_parser = yaml_parser_new();
    ok          = yaml_parser_load_from_data(yaml_parser, text, -1, &error);
    json_str    = NULL;
    g_free(text);
    g_clear_error(&error);

    if (ok)
    {
        YamlNode *yaml_root = yaml_parser_get_root(yaml_parser);

        if (yaml_root != NULL)
        {
            JsonNode *json_root = yaml_node_to_json_node(yaml_root);
            json_str = json_to_string(json_root, FALSE);
            json_node_unref(json_root);
        }
        else
        {
            ok = FALSE;
        }
    }

    g_object_unref(yaml_parser);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(json_str != NULL ? json_str : ""));
        g_variant_builder_add(&rb, "{sv}", "ok",
                              g_variant_new_boolean(ok && json_str != NULL));
        *result = g_variant_builder_end(&rb);
    }

    g_free(json_str);
    return TRUE;
}

static gboolean
handle_csv_to_json(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar           *text;
    const gchar     *p;
    GPtrArray       *headers;
    GString         *json;
    gboolean         first_row;
    gboolean         ok;
    GVariantBuilder  rb;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: csv_to_json requires a text input");
        return FALSE;
    }

    p       = text;
    headers = csv_parse_row(&p);
    json    = g_string_new("[");
    ok      = FALSE;

    if (headers != NULL && headers->len > 0)
    {
        ok        = TRUE;
        first_row = TRUE;

        while (*p != '\0')
        {
            GPtrArray *row = csv_parse_row(&p);
            guint      i;

            if (row == NULL)
                break;

            if (!first_row)
                g_string_append_c(json, ',');

            g_string_append_c(json, '{');
            for (i = 0; i < headers->len; i++)
            {
                const gchar *header = (const gchar *)g_ptr_array_index(headers, i);
                const gchar *value  = (i < row->len)
                    ? (const gchar *)g_ptr_array_index(row, i)
                    : "";

                if (i > 0)
                    g_string_append_c(json, ',');

                append_json_string(json, header);
                g_string_append_c(json, ':');
                append_json_string(json, value);
            }
            g_string_append_c(json, '}');

            g_ptr_array_unref(row);
            first_row = FALSE;
        }
    }

    g_string_append_c(json, ']');

    if (headers != NULL)
        g_ptr_array_unref(headers);

    g_free(text);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(json->str));
        g_variant_builder_add(&rb, "{sv}", "ok",
                              g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    g_string_free(json, TRUE);
    return TRUE;
}

static gboolean
handle_json_to_csv(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar           *text;
    JsonParser      *parser;
    GError          *error = NULL;
    gboolean         ok;
    GString         *csv;
    GVariantBuilder  rb;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: json_to_csv requires a text input");
        return FALSE;
    }

    parser = json_parser_new();
    ok     = json_parser_load_from_data(parser, text, -1, &error);
    csv    = g_string_new(NULL);

    if (ok)
    {
        JsonNode *root = json_parser_get_root(parser);

        if (root != NULL &&
            json_node_get_node_type(root) == JSON_NODE_ARRAY)
        {
            JsonArray *arr      = json_node_get_array(root);
            guint      arr_len  = json_array_get_length(arr);
            GPtrArray *headers  = g_ptr_array_new();
            guint      i;
            guint      j;

            /* Collect headers from first object */
            if (arr_len > 0)
            {
                JsonNode *first = json_array_get_element(arr, 0);

                if (json_node_get_node_type(first) == JSON_NODE_OBJECT)
                {
                    JsonObject *obj      = json_node_get_object(first);
                    GList      *members  = json_object_get_members(obj);
                    GList      *m;

                    for (m = members; m != NULL; m = m->next)
                        g_ptr_array_add(headers, m->data);

                    g_list_free(members);
                }
            }

            /* Emit header row */
            for (i = 0; i < headers->len; i++)
            {
                gchar *quoted;

                if (i > 0)
                    g_string_append_c(csv, ',');
                quoted = csv_quote_field((const gchar *)g_ptr_array_index(headers, i));
                g_string_append(csv, quoted);
                g_free(quoted);
            }
            if (headers->len > 0)
                g_string_append_c(csv, '\n');

            /* Emit data rows */
            for (i = 0; i < arr_len; i++)
            {
                JsonNode *elem = json_array_get_element(arr, i);

                if (json_node_get_node_type(elem) != JSON_NODE_OBJECT)
                    continue;

                {
                    JsonObject *obj = json_node_get_object(elem);

                    for (j = 0; j < headers->len; j++)
                    {
                        const gchar *key   = (const gchar *)g_ptr_array_index(headers, j);
                        JsonNode    *val   = json_object_get_member(obj, key);
                        gchar       *val_s = NULL;
                        gchar       *quoted;

                        if (j > 0)
                            g_string_append_c(csv, ',');

                        if (val != NULL)
                        {
                            if (json_node_get_node_type(val) == JSON_NODE_VALUE &&
                                json_node_get_value_type(val) == G_TYPE_STRING)
                            {
                                val_s = g_strdup(json_node_get_string(val));
                            }
                            else
                            {
                                val_s = json_to_string(val, FALSE);
                            }
                        }

                        quoted = csv_quote_field(val_s != NULL ? val_s : "");
                        g_string_append(csv, quoted);
                        g_free(quoted);
                        g_free(val_s);
                    }
                }

                g_string_append_c(csv, '\n');
            }

            g_ptr_array_unref(headers);
        }
        else
        {
            ok = FALSE;
        }
    }
    else
    {
        g_clear_error(&error);
    }

    g_object_unref(parser);
    g_free(text);

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(csv->str));
        g_variant_builder_add(&rb, "{sv}", "ok",
                              g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }

    g_string_free(csv, TRUE);
    return TRUE;
}

static gboolean
handle_html_strip(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar *text;
    gchar *stripped;
    gchar *decoded;

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: html_strip requires a text input");
        return FALSE;
    }

    stripped = html_strip_tags(text);
    decoded  = decode_html_entities(stripped);
    g_free(stripped);
    g_free(text);

    if (result != NULL)
        *result = make_value_result(decoded);

    g_free(decoded);
    return TRUE;
}

/* ================================================================== */
/* Formatting handlers                                               */
/* ================================================================== */

static gboolean
handle_format_bytes(GVariant *event_data, GVariant *params, GVariant **result)
{
    gchar        *text;
    gchar        *end;
    guint64       bytes;
    static const gchar *units[] = { "B", "KB", "MB", "GB", "TB", "PB", NULL };
    gint          unit_idx;
    gdouble       val;
    gchar         buf[64];

    text = get_text_input(params, event_data);
    if (text == NULL)
    {
        g_warning("Text: format_bytes requires a text input");
        return FALSE;
    }

    bytes = (guint64)g_ascii_strtoull(text, &end, 10);
    g_free(text);

    if (end == text)
    {
        if (result != NULL)
            *result = make_value_result("0 B");
        return TRUE;
    }

    val      = (gdouble)bytes;
    unit_idx = 0;

    while (val >= 1024.0 && units[unit_idx + 1] != NULL)
    {
        val /= 1024.0;
        unit_idx++;
    }

    if (unit_idx == 0)
        g_snprintf(buf, sizeof(buf), "%" G_GUINT64_FORMAT " B", bytes);
    else if (val == (gdouble)(guint64)val)
        g_snprintf(buf, sizeof(buf), "%.0f %s", val, units[unit_idx]);
    else
        g_snprintf(buf, sizeof(buf), "%.1f %s", val, units[unit_idx]);

    if (result != NULL)
        *result = make_value_result(buf);

    return TRUE;
}

/* ================================================================== */
/* PodEventHandler interface                                         */
/* ================================================================== */

static gboolean
pod_text_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    (void)handler;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* Extraction */
    if (g_strcmp0(event_name, "extract_emails") == 0)
        return handle_extract_emails(event_data, params, result);
    if (g_strcmp0(event_name, "extract_urls") == 0)
        return handle_extract_urls(event_data, params, result);
    if (g_strcmp0(event_name, "extract_ips") == 0)
        return handle_extract_ips(event_data, params, result);
    if (g_strcmp0(event_name, "extract_numbers") == 0)
        return handle_extract_numbers(event_data, params, result);

    /* Stats */
    if (g_strcmp0(event_name, "word_count") == 0)
        return handle_word_count(event_data, params, result);
    if (g_strcmp0(event_name, "line_count") == 0)
        return handle_line_count(event_data, params, result);
    if (g_strcmp0(event_name, "char_count") == 0)
        return handle_char_count(event_data, params, result);
    if (g_strcmp0(event_name, "count_occurrences") == 0)
        return handle_count_occurrences(event_data, params, result);

    /* Validation */
    if (g_strcmp0(event_name, "contains") == 0)
        return handle_contains(event_data, params, result);
    if (g_strcmp0(event_name, "starts_with") == 0)
        return handle_starts_with(event_data, params, result);
    if (g_strcmp0(event_name, "ends_with") == 0)
        return handle_ends_with(event_data, params, result);
    if (g_strcmp0(event_name, "is_json") == 0)
        return handle_is_json(event_data, params, result);
    if (g_strcmp0(event_name, "is_email") == 0)
        return handle_is_email(event_data, params, result);

    /* Transform */
    if (g_strcmp0(event_name, "truncate") == 0)
        return handle_truncate(event_data, params, result);
    if (g_strcmp0(event_name, "slugify") == 0)
        return handle_slugify(event_data, params, result);
    if (g_strcmp0(event_name, "split") == 0)
        return handle_split(event_data, params, result);
    if (g_strcmp0(event_name, "first_line") == 0)
        return handle_first_line(event_data, params, result);
    if (g_strcmp0(event_name, "last_line") == 0)
        return handle_last_line(event_data, params, result);
    if (g_strcmp0(event_name, "sort_lines") == 0)
        return handle_sort_lines(event_data, params, result);
    if (g_strcmp0(event_name, "unique_lines") == 0)
        return handle_unique_lines(event_data, params, result);
    if (g_strcmp0(event_name, "indent") == 0)
        return handle_indent(event_data, params, result);
    if (g_strcmp0(event_name, "repeat") == 0)
        return handle_repeat(event_data, params, result);
    if (g_strcmp0(event_name, "reverse") == 0)
        return handle_reverse(event_data, params, result);

    /* Encoding */
    if (g_strcmp0(event_name, "base64_encode") == 0)
        return handle_base64_encode(event_data, params, result);
    if (g_strcmp0(event_name, "base64_decode") == 0)
        return handle_base64_decode(event_data, params, result);
    if (g_strcmp0(event_name, "url_encode") == 0)
        return handle_url_encode(event_data, params, result);
    if (g_strcmp0(event_name, "url_decode") == 0)
        return handle_url_decode(event_data, params, result);

    /* Hashing */
    if (g_strcmp0(event_name, "hash_sha256") == 0)
        return handle_hash_sha256(event_data, params, result);
    if (g_strcmp0(event_name, "hash_md5") == 0)
        return handle_hash_md5(event_data, params, result);
    if (g_strcmp0(event_name, "hash_sha1") == 0)
        return handle_hash_sha1(event_data, params, result);

    /* Conversion */
    if (g_strcmp0(event_name, "json_to_yaml") == 0)
        return handle_json_to_yaml(event_data, params, result);
    if (g_strcmp0(event_name, "yaml_to_json") == 0)
        return handle_yaml_to_json(event_data, params, result);
    if (g_strcmp0(event_name, "csv_to_json") == 0)
        return handle_csv_to_json(event_data, params, result);
    if (g_strcmp0(event_name, "json_to_csv") == 0)
        return handle_json_to_csv(event_data, params, result);
    if (g_strcmp0(event_name, "html_strip") == 0)
        return handle_html_strip(event_data, params, result);

    /* Formatting */
    if (g_strcmp0(event_name, "format_bytes") == 0)
        return handle_format_bytes(event_data, params, result);

    g_warning("Text: unsupported event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_text_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_text_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    static const PodHandlerParamInfo text_params[] = {
        { "text", "string", "Input text to process", TRUE },
    };
    static const PodHandlerParamInfo text_needle_params[] = {
        { "text",   "string", "Input text to search",      TRUE },
        { "needle", "string", "String to search for",      TRUE },
    };
    static const PodHandlerParamInfo text_prefix_params[] = {
        { "text",   "string", "Input text to check",        TRUE },
        { "prefix", "string", "Prefix to test against",     TRUE },
    };
    static const PodHandlerParamInfo text_suffix_params[] = {
        { "text",   "string", "Input text to check",        TRUE },
        { "suffix", "string", "Suffix to test against",     TRUE },
    };
    static const PodHandlerParamInfo truncate_params[] = {
        { "text",    "string",  "Input text",                         TRUE  },
        { "max",     "integer", "Maximum length in characters",       TRUE  },
        { "suffix",  "string",  "Ellipsis suffix (default: \"...\")", FALSE },
    };
    static const PodHandlerParamInfo split_params[] = {
        { "text",      "string", "Input text to split",            TRUE  },
        { "delimiter", "string", "Delimiter string (default: ',')", FALSE },
    };
    static const PodHandlerParamInfo indent_params[] = {
        { "text",   "string",  "Input text",                         TRUE  },
        { "spaces", "integer", "Number of spaces to indent (default: 4)", FALSE },
    };
    static const PodHandlerParamInfo repeat_params[] = {
        { "text",  "string",  "Input text",                 TRUE  },
        { "count", "integer", "Number of repetitions",      TRUE  },
    };
    static const PodHandlerParamInfo count_occ_params[] = {
        { "text",   "string", "Input text to search",  TRUE },
        { "needle", "string", "Substring to count",    TRUE },
    };

    (void)self;
    g_return_val_if_fail(n_params != NULL, NULL);

    /* Extraction: text only */
    if (g_strcmp0(handler_name, "extract_emails")  == 0 ||
        g_strcmp0(handler_name, "extract_urls")    == 0 ||
        g_strcmp0(handler_name, "extract_ips")     == 0 ||
        g_strcmp0(handler_name, "extract_numbers") == 0)
    {
        *n_params = G_N_ELEMENTS(text_params);
        return text_params;
    }

    /* Stats: text only */
    if (g_strcmp0(handler_name, "word_count") == 0 ||
        g_strcmp0(handler_name, "line_count") == 0 ||
        g_strcmp0(handler_name, "char_count") == 0)
    {
        *n_params = G_N_ELEMENTS(text_params);
        return text_params;
    }
    if (g_strcmp0(handler_name, "count_occurrences") == 0)
    {
        *n_params = G_N_ELEMENTS(count_occ_params);
        return count_occ_params;
    }

    /* Validation */
    if (g_strcmp0(handler_name, "contains") == 0)
    {
        *n_params = G_N_ELEMENTS(text_needle_params);
        return text_needle_params;
    }
    if (g_strcmp0(handler_name, "starts_with") == 0)
    {
        *n_params = G_N_ELEMENTS(text_prefix_params);
        return text_prefix_params;
    }
    if (g_strcmp0(handler_name, "ends_with") == 0)
    {
        *n_params = G_N_ELEMENTS(text_suffix_params);
        return text_suffix_params;
    }
    if (g_strcmp0(handler_name, "is_json")  == 0 ||
        g_strcmp0(handler_name, "is_email") == 0)
    {
        *n_params = G_N_ELEMENTS(text_params);
        return text_params;
    }

    /* Transform */
    if (g_strcmp0(handler_name, "truncate") == 0)
    {
        *n_params = G_N_ELEMENTS(truncate_params);
        return truncate_params;
    }
    if (g_strcmp0(handler_name, "split") == 0)
    {
        *n_params = G_N_ELEMENTS(split_params);
        return split_params;
    }
    if (g_strcmp0(handler_name, "indent") == 0)
    {
        *n_params = G_N_ELEMENTS(indent_params);
        return indent_params;
    }
    if (g_strcmp0(handler_name, "repeat") == 0)
    {
        *n_params = G_N_ELEMENTS(repeat_params);
        return repeat_params;
    }
    if (g_strcmp0(handler_name, "slugify")       == 0 ||
        g_strcmp0(handler_name, "first_line")    == 0 ||
        g_strcmp0(handler_name, "last_line")     == 0 ||
        g_strcmp0(handler_name, "sort_lines")    == 0 ||
        g_strcmp0(handler_name, "unique_lines")  == 0 ||
        g_strcmp0(handler_name, "reverse")       == 0)
    {
        *n_params = G_N_ELEMENTS(text_params);
        return text_params;
    }

    /* Encoding / hashing / conversion / formatting */
    if (g_strcmp0(handler_name, "base64_encode") == 0 ||
        g_strcmp0(handler_name, "base64_decode") == 0 ||
        g_strcmp0(handler_name, "url_encode")    == 0 ||
        g_strcmp0(handler_name, "url_decode")    == 0 ||
        g_strcmp0(handler_name, "hash_sha256")   == 0 ||
        g_strcmp0(handler_name, "hash_md5")      == 0 ||
        g_strcmp0(handler_name, "hash_sha1")     == 0 ||
        g_strcmp0(handler_name, "json_to_yaml")  == 0 ||
        g_strcmp0(handler_name, "yaml_to_json")  == 0 ||
        g_strcmp0(handler_name, "csv_to_json")   == 0 ||
        g_strcmp0(handler_name, "json_to_csv")   == 0 ||
        g_strcmp0(handler_name, "html_strip")    == 0 ||
        g_strcmp0(handler_name, "format_bytes")  == 0)
    {
        *n_params = G_N_ELEMENTS(text_params);
        return text_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_text_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_text_module_handle_event;
    iface->get_supported_handlers = pod_text_module_get_supported_handlers;
    iface->get_handler_params     = pod_text_module_get_handler_params;
}

/* ================================================================== */
/* PodModule virtual method overrides                                */
/* ================================================================== */

static const gchar *
pod_text_module_get_name(PodModule *module)
{
    (void)module;
    return "text";
}

static const gchar *
pod_text_module_get_description(PodModule *module)
{
    (void)module;
    return "Text processing and utility handler";
}

static const gchar *
pod_text_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  text:\n"
        "    enabled: true\n";
}

static const gchar *
pod_text_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  text:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  -- Extraction (all return: {value (JSON array), first, count, found}) --\n"
        "  extract_emails(text)     Extract all email addresses\n"
        "  extract_urls(text)       Extract all HTTP/HTTPS URLs\n"
        "  extract_ips(text)        Extract all IPv4 addresses\n"
        "  extract_numbers(text)    Extract all numeric values\n"
        "\n"
        "  -- Stats (all return: {count (int), value (string)}) --\n"
        "  word_count(text)         Count words\n"
        "  line_count(text)         Count lines\n"
        "  char_count(text)         Count Unicode characters\n"
        "  count_occurrences(text, needle)  Count substring occurrences\n"
        "\n"
        "  -- Validation (all return: {result (bool), value (\"true\"/\"false\")}) --\n"
        "  contains(text, needle)   True if text contains needle\n"
        "  starts_with(text, prefix) True if text starts with prefix\n"
        "  ends_with(text, suffix)  True if text ends with suffix\n"
        "  is_json(text)            True if text is valid JSON\n"
        "  is_email(text)           True if text is a valid email address\n"
        "\n"
        "  -- Transform (return: {value (string)}) --\n"
        "  truncate(text, max[, suffix])  Truncate to max chars (default suffix: \"...\")\n"
        "  slugify(text)            Convert to URL-friendly slug\n"
        "  split(text[, delimiter]) Split by delimiter; returns {value, count, parts}\n"
        "  first_line(text)         Return first line\n"
        "  last_line(text)          Return last line\n"
        "  sort_lines(text)         Sort lines alphabetically\n"
        "  unique_lines(text)       Remove duplicate lines (preserves order)\n"
        "  indent(text[, spaces])   Indent each line by N spaces (default: 4)\n"
        "  repeat(text, count)      Repeat text N times\n"
        "  reverse(text)            Reverse Unicode characters\n"
        "\n"
        "  -- Encoding (return: {value (string)}) --\n"
        "  base64_encode(text)      Encode to Base64\n"
        "  base64_decode(text)      Decode from Base64\n"
        "  url_encode(text)         Percent-encode for URL\n"
        "  url_decode(text)         Decode percent-encoded URL\n"
        "\n"
        "  -- Hashing (return: {value (hex string)}) --\n"
        "  hash_sha256(text)        SHA-256 hex digest\n"
        "  hash_md5(text)           MD5 hex digest\n"
        "  hash_sha1(text)          SHA-1 hex digest\n"
        "\n"
        "  -- Conversion (return: {value, ok (bool)}) --\n"
        "  json_to_yaml(text)       Convert JSON to YAML\n"
        "  yaml_to_json(text)       Convert YAML to JSON\n"
        "  csv_to_json(text)        Convert CSV to JSON array of objects\n"
        "  json_to_csv(text)        Convert JSON array of objects to CSV\n"
        "  html_strip(text)         Remove HTML tags and decode entities\n"
        "\n"
        "  -- Formatting --\n"
        "  format_bytes(text)       Format byte count (e.g. 1048576 -> \"1.0 MB\")\n"
        "\n"
        "EXAMPLES\n"
        "  # Extract emails from an alert body\n"
        "  res emails := alert->on_fire => text->extract_emails(\"{body}\");\n"
        "  alert->on_fire => log->write_info(\"Found {emails->count} email(s): {emails->first}\");\n"
        "\n"
        "  # Hash a secret for comparison\n"
        "  res h := webhook->on_post => text->hash_sha256(\"{payload->token}\");\n"
        "  if h->value == \"expected_hash\" { ... };\n"
        "\n"
        "  # Convert incoming YAML config to JSON for processing\n"
        "  res j := api->on_post => text->yaml_to_json(\"{body}\");\n"
        "\n"
        "  # Slugify a user-supplied title\n"
        "  res slug := event->on_data => text->slugify(\"{title}\");\n"
        "\n"
        "NOTES\n"
        "  - All handlers accept text as the first parameter OR fall back to searching\n"
        "    event_data for a string value (checking 'body', 'message', then first string).\n"
        "  - extract_* handlers return a JSON array string in 'value', the first match\n"
        "    in 'first', a count in 'count', and a boolean 'found'.\n"
        "  - json_to_yaml emits standard block-style YAML.\n"
        "  - csv_to_json expects the first row to be column headers.\n";
}

static gboolean
pod_text_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_text_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ================================================================== */
/* GObject boilerplate                                               */
/* ================================================================== */

static void
pod_text_module_class_init(PodTextModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name           = pod_text_module_get_name;
    module_class->get_description    = pod_text_module_get_description;
    module_class->get_config_example = pod_text_module_get_config_example;
    module_class->get_help           = pod_text_module_get_help;
    module_class->activate           = pod_text_module_activate;
    module_class->deactivate         = pod_text_module_deactivate;
}

static void
pod_text_module_init(PodTextModule *self)
{
    (void)self;
}

/* ================================================================== */
/* Module entry point                                                */
/* ================================================================== */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_TEXT_MODULE;
}
