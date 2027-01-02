/*
 * pod-json.c - JSON that somebody else wrote
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * json-glib takes more than JSON: comments, strings in single quotes, more
 * than one value, escapes of its own. What is read here is only as much as
 * it takes to know where a string begins and ends, in the way of
 * json-scanner.c, and everything else is left to json-glib.
 */

#include <json-glib/json-glib.h>
#include <string.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "pod-json.h"
#include "pod-json-private.h"
#include "pod-key-cost-private.h"

/* Where json_walk() is, and what it makes of the text on its way. */
typedef struct
{
    const gchar *p;
    const gchar *end;
    GString     *bare;   /* (nullable): the text with its strings cut short */
    PodKeyCost  *cost;   /* (nullable) */
    PodKey       key;    /* the last string, if it may be a name */
    gboolean     named;  /* whether it was the last token */
} JsonWalk;

/*
 * json_read_unit:
 * @p: behind a "\u"
 *
 * Returns: the number of four hexadecimal digits, or -1 if they are not
 *   there
 */
static gint
json_read_unit(const gchar *p,
               const gchar *end)
{
    gint unit = 0;
    gint i;

    if (end - p < 4)
        return -1;
    for (i = 0; i < 4; i++)
    {
        if (!g_ascii_isxdigit(p[i]))
            return -1;
        unit = unit * 16 + g_ascii_xdigit_value(p[i]);
    }
    return unit;
}

/*
 * json_read_escape:
 * @p: behind a backslash
 * @bytes: (out): what it stands for, in up to six bytes
 * @n_bytes: (out): how many those are
 * @common: (out): whether every reader of JSON has this one
 *
 * Returns: how long it is, or 0 if it is none
 */
static gsize
json_read_escape(const gchar *p,
                 const gchar *end,
                 gchar       *bytes,
                 gint        *n_bytes,
                 gboolean    *common)
{
    static const gchar  letters[] = "\"\\/ntrbf";
    static const gchar  meaning[] = "\"\\/\n\t\r\b\f";
    const gchar        *letter;
    gunichar            c;
    gint                unit;
    gsize               length;

    if (p >= end)
        return 0;
    *n_bytes = 1;
    *common  = TRUE;

    letter = strchr(letters, *p);
    if (letter != NULL)
    {
        bytes[0] = meaning[letter - letters];
        return 1;
    }

    if (*p == 'u')
    {
        unit   = json_read_unit(p + 1, end);
        length = 5;
        if (unit < 0)
            return 0;
        c = (gunichar)unit;
        if (c >= 0xd800 && c <= 0xdfff)
        {
            if (c > 0xdbff || end - p < 11 || p[5] != '\\' || p[6] != 'u')
                return 0;
            unit = json_read_unit(p + 7, end);
            if (unit < 0xdc00 || unit > 0xdfff)
                return 0;
            c = 0x10000 + ((c & 0x3ff) << 10) + ((gunichar)unit & 0x3ff);
            length = 11;
        }
        *n_bytes = g_unichar_to_utf8(c, bytes);
        *common  = c != 0;
        return length;
    }

    *common = FALSE;
    if (*p >= '0' && *p <= '7')
    {
        c = 0;
        for (length = 0; length < 3 && p + length < end &&
                         p[length] >= '0' && p[length] <= '7'; length++)
            c = c * 8 + (gunichar)(p[length] - '0');
        *n_bytes = g_unichar_to_utf8(c, bytes);
        return length;
    }

    /* A whole character, unless the text is not UTF-8 and ends in it. */
    length   = MIN((gsize)(g_utf8_next_char(p) - p), (gsize)(end - p));
    *n_bytes = (gint)length;
    memcpy(bytes, p, length);
    return length;
}

/*
 * json_walk_string:
 *
 * Goes past a string, with @walk->p at its first quote. In the bare text
 * one letter stands for whatever is in it, and with that the first thing
 * that another json-glib might refuse. One that this one refuses is left
 * as it is, with all that is behind it, as the last it will look at.
 *
 * Returns: whether json-glib goes on behind it
 */
static gboolean
json_walk_string(JsonWalk *walk)
{
    const gchar *start = walk->p;
    const gchar *p = start + 1;
    const gchar *odd = NULL;
    gsize        odd_length = 0;
    gboolean     in_key = TRUE;   /* whether there was no NUL yet */
    gchar        quote = *start;

    pod_key_begin(&walk->key);
    while (p < walk->end && *p != quote)
    {
        gchar    bytes[6];
        gint     n_bytes = 1;
        gint     i;
        gsize    length = 1;
        gboolean common = TRUE;

        bytes[0] = *p;
        if (quote == '"' && *p == '\\')
        {
            length = 1 + json_read_escape(p + 1, walk->end, bytes, &n_bytes,
                                          &common);
            if (length == 1)
                return FALSE;
        }
        else if (quote == '"' && strchr("\n\t\r\f\b", *p) != NULL)
            return FALSE;
        else
            common = (guchar)*p >= 0x20;

        if (!common && odd == NULL)
        {
            odd        = p;
            odd_length = length;
        }
        for (i = 0; i < n_bytes && walk->cost != NULL && in_key; i++)
        {
            in_key = bytes[i] != '\0';
            if (in_key)
                pod_key_feed(walk->cost, &walk->key, bytes[i]);
        }
        p += length;
    }
    if (p >= walk->end)
        return FALSE;

    if (walk->bare != NULL)
    {
        g_string_append_c(walk->bare, quote);
        if (odd != NULL)
            g_string_append_len(walk->bare, odd, (gssize)odd_length);
        else if (p > start + 1)
            g_string_append_c(walk->bare, 'k');
        g_string_append_c(walk->bare, quote);
    }
    walk->p = p + 1;
    return TRUE;
}

/*
 * json_comment_end:
 * @p: a slash that is not in a string
 *
 * A comment that no star begins ends at the next slash, and not with its
 * line: that is what json-glib does.
 *
 * Returns: where it ends
 */
static const gchar *
json_comment_end(const gchar *p,
                 const gchar *end)
{
    const gchar *close;

    if (p + 1 < end && p[1] == '*')
    {
        /* Not strstr(): the text need not end in a NUL. */
        for (close = p + 2; close + 1 < end; close++)
        {
            if (close[0] == '*' && close[1] == '/')
                return close + 2;
        }
        return end;
    }
    close = memchr(p + 1, '/', (gsize)(end - (p + 1)));
    return close != NULL ? close + 1 : end;
}

/* Goes through the text as json-glib does, for what @walk asks. */
static void
json_walk(JsonWalk *walk)
{
    while (walk->p < walk->end)
    {
        const gchar *from = walk->p;
        gchar        c = *from;

        if (c == '"' || c == '\'')
        {
            if (!json_walk_string(walk))
                break;
            walk->named = TRUE;
            continue;
        }

        walk->p = c == '/' ? json_comment_end(from, walk->end) : from + 1;
        if (walk->bare != NULL)
            g_string_append_len(walk->bare, from, walk->p - from);
        if (walk->cost == NULL || c == '/' || strchr(" \t\r\n", c) != NULL)
            continue;

        if (c == '{' || c == '[')
            pod_key_cost_open(walk->cost, c == '{');
        else if (c == '}' || c == ']')
            pod_key_cost_close(walk->cost);
        else if (c == ':' && walk->named && pod_key_cost_in_object(walk->cost))
            pod_key_cost_add(walk->cost, &walk->key);
        walk->named = FALSE;
    }

    if (walk->bare != NULL)
        g_string_append_len(walk->bare, walk->p, walk->end - walk->p);
}

/*
 * json_check:
 * @spare: (nullable): steps that a number of texts share beyond one for each
 *   of their bytes; %NULL for a text on its own
 *
 * The check itself, of a text that has no NUL in it.
 */
static gboolean
json_check(const gchar  *text,
           gsize         length,
           guint64      *spare,
           GError      **error)
{
    g_autoptr(PodKeyCost) cost = NULL;
    JsonWalk              walk = { 0 };
    guint64               steps;
    gboolean              ok;

    cost = pod_key_cost_new(length);
    if (spare != NULL)
        pod_key_cost_limit(cost, length + *spare);
    walk.p    = text;
    walk.end  = text + length;
    walk.cost = cost;
    json_walk(&walk);

    ok    = pod_key_cost_check(cost, error);
    steps = pod_key_cost_steps(cost);
    if (spare != NULL && steps > length)
        *spare -= MIN(steps - length, *spare);
    return ok;
}

gboolean
pod_json_check(const gchar  *text,
               GError      **error)
{
    g_return_val_if_fail(text != NULL, FALSE);

    return json_check(text, strlen(text), NULL, error);
}

gboolean
pod_json_check_length(const gchar  *text,
                      gsize         length,
                      GError      **error)
{
    g_return_val_if_fail(text != NULL || length == 0, FALSE);

    if (length == 0)
        return TRUE;
    if (memchr(text, '\0', length) != NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "the text has a NUL in it");
        return FALSE;
    }
    return json_check(text, length, NULL, error);
}

struct _JsonNode *
pod_json_parse(const gchar  *text,
               gsize         length,
               gsize         max_bytes,
               GError      **error)
{
    return pod_json_parse_shared(text, length, max_bytes, NULL, error);
}

struct _JsonNode *
pod_json_parse_shared(const gchar  *text,
                      gsize         length,
                      gsize         max_bytes,
                      guint64      *spare,
                      GError      **error)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autoptr(GError)     parse_error = NULL;
    JsonNode             *root;

    g_return_val_if_fail(text != NULL || length == 0, NULL);

    /* The limit first: nothing else looks at a text that is too long. */
    if (length > max_bytes)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
                    "%" G_GSIZE_FORMAT " bytes of JSON, and %" G_GSIZE_FORMAT
                    " are the most", length, max_bytes);
        return NULL;
    }
    if (length == 0 || memchr(text, '\0', length) != NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            length == 0 ? "not JSON: the text is empty"
                                        : "not JSON: the text has a NUL in it");
        return NULL;
    }
    if (!json_check(text, length, spare, error))
        return NULL;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, text, (gssize)length,
                                    &parse_error))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "not JSON: %s", parse_error->message);
        return NULL;
    }

    /* json-glib takes a text of nothing but space, and has no root then. */
    root = json_parser_steal_root(parser);
    if (root == NULL)
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                            "not JSON: there is no value in the text");
    return root;
}

gboolean
pod_json_is_valid(const gchar *text)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autoptr(GString)    bare = NULL;
    JsonWalk              walk = { 0 };

    g_return_val_if_fail(text != NULL, FALSE);

    if (!g_utf8_validate(text, -1, NULL))
        return FALSE;

    /* Every name is the same then, and takes the place of the last. */
    bare      = g_string_new(NULL);
    walk.p    = text;
    walk.end  = text + strlen(text);
    walk.bare = bare;
    json_walk(&walk);

    parser = json_parser_new();
    return json_parser_load_from_data(parser, bare->str, (gssize)bare->len,
                                      NULL);
}

/* --- How much text is parsed at once --- */

/*
 * A tree of JsonNodes takes some hundred times its text, and every parked
 * pipe has a thread of its own: 64 texts of 2 MiB parsed side by side took
 * 14 GiB. So the process parses at most this much text at once, or one text
 * alone if that is longer. The others wait on their own worker, in the order
 * they got here, while their pipes stay parked. There is one count for the
 * process, whichever module the text is parsed for.
 */
#define JSON_PARSING_MAX ((gsize)4 * 1024 * 1024)

static GMutex json_turn_lock;
static GCond  json_turn_changed;
static GQueue json_turn_waiting = G_QUEUE_INIT;  /* under json_turn_lock */
static gsize  json_turn_bytes;                   /* under json_turn_lock */
static guint  json_trims;                        /* under json_turn_lock */

/* A waiter looks at its cancellable when it is woken. */
static void
json_turn_wake(GCancellable *cancellable,
               gpointer      data)
{
    (void)cancellable;
    (void)data;

    g_mutex_lock(&json_turn_lock);
    g_cond_broadcast(&json_turn_changed);
    g_mutex_unlock(&json_turn_lock);
}

/*
 * pod_json_turn_take:
 *
 * With no @cancellable the caller is where it was called (see
 * pod_pending_run()), which may be the engine's thread: that one must not
 * wait, so the text is counted and goes in at once. It is no way round the
 * limit there, as that thread does one call at a time, on top of which only
 * what was admitted before can be running; those who wait see it counted.
 * With handler_timeout_seconds set, handlers run on GTask threads and come
 * here too, and several of those can be in at once, as in 1.10.
 */
gboolean
pod_json_turn_take(gsize          bytes,
                   GCancellable  *cancellable,
                   GError       **error)
{
    gchar    place;   /* its address is this caller's place in the queue */
    gulong   heard;
    gboolean taken;

    if (cancellable == NULL)
    {
        g_mutex_lock(&json_turn_lock);
        json_turn_bytes += bytes;
        g_mutex_unlock(&json_turn_lock);
        return TRUE;
    }

    /* Not under the lock: it calls at once if cancelled already. */
    heard = g_cancellable_connect(cancellable, G_CALLBACK(json_turn_wake),
                                  NULL, NULL);

    g_mutex_lock(&json_turn_lock);
    g_queue_push_tail(&json_turn_waiting, &place);
    while (!g_cancellable_is_cancelled(cancellable) &&
           (g_queue_peek_head(&json_turn_waiting) != &place ||
            (json_turn_bytes > 0 &&
             json_turn_bytes + bytes > JSON_PARSING_MAX)))
        g_cond_wait(&json_turn_changed, &json_turn_lock);
    g_queue_remove(&json_turn_waiting, &place);
    taken = !g_cancellable_set_error_if_cancelled(cancellable, error);
    if (taken)
        json_turn_bytes += bytes;
    /* The next one may fit as well. */
    g_cond_broadcast(&json_turn_changed);
    g_mutex_unlock(&json_turn_lock);

    /* Not under the lock: it waits for the callback to be over. */
    g_cancellable_disconnect(cancellable, heard);
    return taken;
}

/*
 * TRUE once enough text has been parsed that what it left with the allocator
 * is worth a malloc_trim(); @bytes is what the caller has just parsed. One
 * sum for the process.
 *
 * Not after every text: a trim holds the lock of each arena while it walks
 * it, the engine's own too, and dozens of texts just above the limit for
 * parsing in place are parsed side by side. Their trims together stopped the
 * engine's thread for half a second and more where the heap had many free
 * blocks. Half of JSON_PARSING_MAX bounds what can stay behind.
 */
static gboolean
json_trim_is_due(gsize bytes)
{
    static gsize since_trim;   /* under json_turn_lock */
    gboolean     due;

    g_mutex_lock(&json_turn_lock);
    since_trim += bytes;
    due = since_trim >= JSON_PARSING_MAX / 2;
    if (due)
    {
        since_trim = 0;
        json_trims++;
    }
    g_mutex_unlock(&json_turn_lock);
    return due;
}

void
pod_json_turn_give(gsize         bytes,
                   GCancellable *cancellable)
{
    /*
     * What free() is given stays with the allocator, in the arena of the
     * thread that had it, and a tree taken one at a time by 64 threads
     * stayed 64 times over: 5 to 10 GiB for 2 MiB texts. Hand it back
     * before the next one begins, or the next few if they are short. Not in
     * place, where this could be the engine's thread, and there is one arena
     * to fill again.
     */
    if (cancellable != NULL && json_trim_is_due(bytes))
    {
#ifdef __GLIBC__
        (void)malloc_trim(0);
#endif
    }

    g_mutex_lock(&json_turn_lock);
    json_turn_bytes -= bytes;
    g_cond_broadcast(&json_turn_changed);
    g_mutex_unlock(&json_turn_lock);
}

void
pod_json_turn_state(gsize *held,
                    guint *waiting,
                    guint *trims)
{
    g_mutex_lock(&json_turn_lock);
    if (held != NULL)
        *held = json_turn_bytes;
    if (waiting != NULL)
        *waiting = g_queue_get_length(&json_turn_waiting);
    if (trims != NULL)
        *trims = json_trims;
    g_mutex_unlock(&json_turn_lock);
}

/* --- The parts of a text that is not parsed --- */

/* Goes past space and comments. */
static const gchar *
span_skip_space(const gchar *p,
                const gchar *end)
{
    while (p < end)
    {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            p++;
        else if (*p == '/')
            p = json_comment_end(p, end);
        else
            break;
    }
    return p;
}

/*
 * span_skip_string:
 * @p: at a quote
 *
 * Only where the string ends is asked, as json-glib has it: a backslash
 * takes the next byte with it between double quotes and not between single
 * ones. What else may be wrong with it is for whoever parses it.
 *
 * Returns: behind the closing quote, or %NULL if there is none
 */
static const gchar *
span_skip_string(const gchar *p,
                 const gchar *end)
{
    gchar quote = *p++;

    while (p < end && *p != quote)
        p += quote == '"' && *p == '\\' && p + 1 < end ? 2 : 1;
    return p < end ? p + 1 : NULL;
}

/*
 * span_skip_value:
 * @deep: (out): whether it is nested deeper than %POD_JSON_DEPTH
 *
 * Goes past one value. The brackets in it are counted and not matched: one
 * that has the wrong ones is refused by itself when it is parsed. Nothing
 * is kept for a level, so any depth is got past.
 *
 * Returns: behind it, or %NULL if there is none or it does not end
 */
static const gchar *
span_skip_value(const gchar *p,
                const gchar *end,
                gboolean    *deep)
{
    gsize depth = 0;

    *deep = FALSE;
    if (p >= end)
        return NULL;
    if (*p == '"' || *p == '\'')
        return span_skip_string(p, end);
    if (*p != '{' && *p != '[')
    {
        const gchar *from = p;

        while (p < end && strchr(",:]}{[\"' \t\r\n/", *p) == NULL)
            p++;
        return p > from ? p : NULL;
    }

    while (p < end)
    {
        if (*p == '"' || *p == '\'')
        {
            p = span_skip_string(p, end);
            if (p == NULL)
                return NULL;
            continue;
        }
        if (*p == '/')
        {
            p = json_comment_end(p, end);
            continue;
        }
        if (*p == '{' || *p == '[')
        {
            if (++depth > POD_JSON_DEPTH)
                *deep = TRUE;
        }
        else if ((*p == '}' || *p == ']') && --depth == 0)
            return p + 1;
        p++;
    }
    return NULL;
}

void
pod_json_spans_init(PodJsonSpans *spans,
                    const gchar  *value,
                    gsize         length)
{
    memset(spans, 0, sizeof(*spans));
    spans->end = value + length;
    spans->p   = span_skip_space(value, spans->end);
    if (spans->p < spans->end && (*spans->p == '{' || *spans->p == '['))
    {
        spans->close = *spans->p == '{' ? '}' : ']';
        spans->p++;
    }
    else
        spans->broken = TRUE;
}

gboolean
pod_json_spans_next(PodJsonSpans *spans,
                    PodJsonSpan  *span)
{
    const gchar *p;
    const gchar *after;

    if (spans->broken || spans->close == '\0')
        return FALSE;

    memset(span, 0, sizeof(*span));
    p = span_skip_space(spans->p, spans->end);
    if (p < spans->end && *p == spans->close)
    {
        /* Nothing may follow it. */
        spans->broken = span_skip_space(p + 1, spans->end) != spans->end;
        spans->close  = '\0';
        return FALSE;
    }
    if (spans->started)
    {
        if (p >= spans->end || *p != ',')
            goto broken;
        p = span_skip_space(p + 1, spans->end);
    }

    if (spans->close == '}')
    {
        if (p >= spans->end || (*p != '"' && *p != '\''))
            goto broken;
        after = span_skip_string(p, spans->end);
        if (after == NULL)
            goto broken;
        span->name        = p;
        span->name_length = (gsize)(after - p);
        p = span_skip_space(after, spans->end);
        if (p >= spans->end || *p != ':')
            goto broken;
        p = span_skip_space(p + 1, spans->end);
    }

    after = span_skip_value(p, spans->end, &span->deep);
    if (after == NULL)
        goto broken;
    span->value    = p;
    span->length   = (gsize)(after - p);
    spans->p       = after;
    spans->started = TRUE;
    return TRUE;

broken:
    spans->broken = TRUE;
    return FALSE;
}

/* Whether the quoted name of @span stands for @name. */
static gboolean
span_is_named(const PodJsonSpan *span,
              const gchar       *name)
{
    const gchar *p = span->name + 1;
    const gchar *end = span->name + span->name_length - 1;

    while (p < end)
    {
        gchar    bytes[6];
        gint     n_bytes = 1;
        gsize    length = 1;
        gboolean common;

        bytes[0] = *p;
        if (*span->name == '"' && *p == '\\')
        {
            length = 1 + json_read_escape(p + 1, end, bytes, &n_bytes,
                                          &common);
            if (length == 1)
                return FALSE;
        }
        if (strncmp(name, bytes, (gsize)n_bytes) != 0)
            return FALSE;
        name += n_bytes;
        p    += length;
    }
    return *name == '\0';
}

gboolean
pod_json_elements(const gchar        *text,
                  gsize               length,
                  const gchar *const *path,
                  PodJsonSpans       *elements)
{
    const gchar  *value = text;
    PodJsonSpans  spans;
    PodJsonSpan   span;
    guint         i;

    memset(elements, 0, sizeof(*elements));
    for (i = 0; path[i] != NULL; i++)
    {
        PodJsonSpan found = { 0 };

        pod_json_spans_init(&spans, value, length);
        if (spans.broken)
            /* Further in, a value that holds nothing has no such member. */
            return i > 0;
        if (spans.close != '}')
            return TRUE;
        /* The last of a name is the one json-glib keeps. */
        while (pod_json_spans_next(&spans, &span))
            if (span_is_named(&span, path[i]))
                found = span;
        if (spans.broken)
            return FALSE;
        if (found.value == NULL)
            return TRUE;
        value  = found.value;
        length = found.length;
    }

    pod_json_spans_init(&spans, value, length);
    if (spans.broken || spans.close != ']')
        return TRUE;
    *elements = spans;
    while (pod_json_spans_next(&spans, &span))
        ;
    return !spans.broken;
}

/* --- One member of a text that is not parsed --- */

#define LOG_INTERVAL (60 * G_USEC_PER_SEC)

void
pod_json_scan_init(PodJsonScan *scan,
                   const gchar *key,
                   guint        depth)
{
    memset(scan, 0, sizeof(*scan));
    scan->key  = key;
    scan->want = depth;
}

/* The number that was being read is over. */
static void
scan_number_done(PodJsonScan *scan)
{
    scan->in_number = FALSE;
    if (!scan->has_number || scan->number > scan->largest)
        scan->largest = scan->number;
    scan->has_number = TRUE;
}

static void
scan_string_done(PodJsonScan *scan)
{
    scan->in_string = FALSE;
    scan->string[scan->length] = '\0';
    if (scan->in_value)
    {
        scan->in_value = FALSE;
        if (!scan->unclean)
        {
            memcpy(scan->text, scan->string, scan->length + 1);
            scan->has_text = TRUE;
        }
    }
    else
        scan->named = scan->depth == scan->want && !scan->unclean;
}

void
pod_json_scan_feed(PodJsonScan *scan,
                   const gchar *data,
                   gsize        length)
{
    gsize i;

    for (i = 0; i < length; i++)
    {
        gchar c = data[i];

        if (scan->in_string)
        {
            if (scan->escaped)
                scan->escaped = FALSE;
            else if (c == '\\')
                scan->escaped = scan->unclean = TRUE;
            else if (c == '"')
                scan_string_done(scan);
            else if (scan->length + 1 < sizeof(scan->string))
                scan->string[scan->length++] = c;
            else
                scan->unclean = TRUE;
            continue;
        }
        if (scan->in_number)
        {
            if (g_ascii_isdigit(c) && scan->number < G_MAXINT64 / 10)
            {
                scan->number = scan->number * 10 + (c - '0');
                continue;
            }
            scan_number_done(scan);
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;

        if (c == '"')
        {
            scan->in_string = TRUE;
            scan->unclean   = FALSE;
            scan->length    = 0;
            scan->in_value  = scan->expect;
        }
        else if (scan->expect && g_ascii_isdigit(c))
        {
            scan->in_number = TRUE;
            scan->number    = c - '0';
        }
        else if (c == '{' || c == '[')
            scan->depth++;
        else if ((c == '}' || c == ']') && scan->depth > 0)
            scan->depth--;

        scan->expect = c == ':' && scan->named &&
                       strcmp(scan->string, scan->key) == 0;
        scan->named = FALSE;
    }
}

gboolean
pod_log_limit(PodLogLimit *limit,
              guint       *unlogged)
{
    gint64 now = g_get_monotonic_time();

    if (limit->logged != 0 && now - limit->logged < LOG_INTERVAL)
    {
        limit->unlogged++;
        return FALSE;
    }
    *unlogged       = limit->unlogged;
    limit->logged   = now;
    limit->unlogged = 0;
    return TRUE;
}
