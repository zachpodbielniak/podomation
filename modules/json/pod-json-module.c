/*
 * pod-json-module.c - JSON parsing and manipulation handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides handlers for parsing JSON strings into structured GVariant
 * results that can be iterated with foreach and inspected with ->property:
 *
 *   parse       Parse a JSON string into an a{sv} dict
 *   extract     Extract a value by dot-notation path (e.g. "data.items")
 *   stringify   Convert an a{sv} result back to a JSON string
 *   keys        Return comma-separated top-level keys of a JSON object
 *   length      Return the length of a JSON array or object
 */

#include <podomation.h>
#include <string.h>
#include <json-glib/json-glib.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "pod-json-module.h"

/* ------------------------------------------------------------------ */
/* PodJsonModule instance                                             */
/* ------------------------------------------------------------------ */

struct _PodJsonModule
{
    PodModule parent_instance;
};

/* Forward declaration for interface init */
static void pod_json_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodJsonModule, pod_json_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_json_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "parse",
    "extract",
    "stringify",
    "keys",
    "length",
    NULL
};

/* ================================================================== */
/* Helpers                                                            */
/* ================================================================== */

/*
 * get_first_string_param:
 * @params: handler params tuple
 *
 * Returns the first string parameter. Caller must g_free().
 */
static gchar *
get_first_string_param(GVariant *params)
{
    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(params, NULL));

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *first = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
        {
            gchar *s = g_strdup(g_variant_get_string(first, NULL));
            g_variant_unref(first);
            return s;
        }
        g_variant_unref(first);
    }

    return NULL;
}

/*
 * get_string_param_at:
 * @params: handler params tuple
 * @index:  zero-based index
 *
 * Returns string parameter at given index. Caller must g_free().
 */
static gchar *
get_string_param_at(GVariant *params, gsize index)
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
 * load_text:
 * @handler_name: the handler that is given @json_str
 * @event_data: what it was given besides
 * @result: (out) (optional): where its result goes
 *
 * Parses @json_str, unless it was made to take a long time: then the handler
 * fails because of its text, and the result holds "error".
 *
 * Returns: whether @parser has it
 */
static gboolean
load_text(JsonParser   *parser,
          const gchar  *handler_name,
          const gchar  *json_str,
          GVariant     *event_data,
          GVariant    **result)
{
    g_autoptr(GError) error = NULL;

    if (!pod_json_check(json_str, &error))
    {
        g_warning("json: %s is undecided: %s", handler_name, error->message);
        pod_dispatch_undecided(event_data);
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(error->message));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (!json_parser_load_from_data(parser, json_str, -1, &error))
    {
        g_warning("json: %s failed: %s", handler_name, error->message);
        return FALSE;
    }
    return TRUE;
}

/* Forward declaration */
static GVariant *json_node_to_gvariant(JsonNode *node);

/*
 * json_object_to_gvariant:
 * @obj: a JsonObject
 *
 * Recursively converts a JSON object to an a{sv} GVariant dict.
 * All scalar values are stored as strings for DSL compatibility.
 * Nested objects become nested a{sv}. Arrays become av.
 *
 * Returns: (transfer full): a new a{sv} GVariant
 */
static GVariant *
json_object_to_gvariant(JsonObject *obj)
{
    GVariantBuilder  builder;
    GList           *members;
    GList           *l;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    members = json_object_get_members(obj);
    for (l = members; l != NULL; l = l->next)
    {
        const gchar *key = (const gchar *)l->data;
        JsonNode    *val_node = json_object_get_member(obj, key);
        GVariant    *val_variant;

        val_variant = json_node_to_gvariant(val_node);
        g_variant_builder_add(&builder, "{@sv}", pod_variant_new_string_lossy(key), val_variant);
    }
    g_list_free(members);

    return g_variant_builder_end(&builder);
}

/*
 * json_array_to_gvariant:
 * @array: a JsonArray
 *
 * Converts a JSON array to an av (array of variants) GVariant.
 * Each element is recursively converted.
 *
 * Returns: (transfer full): a new av GVariant
 */
static GVariant *
json_array_to_gvariant(JsonArray *array)
{
    GVariantBuilder  builder;
    guint            i;
    guint            len;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));

    len = json_array_get_length(array);
    for (i = 0; i < len; i++)
    {
        JsonNode *elem = json_array_get_element(array, i);
        g_variant_builder_add(&builder, "v", json_node_to_gvariant(elem));
    }

    return g_variant_builder_end(&builder);
}

/*
 * json_node_to_gvariant:
 * @node: any JsonNode
 *
 * Recursively converts a JsonNode to a GVariant:
 *   - object → a{sv}
 *   - array  → av
 *   - string → s
 *   - int    → s (string, for DSL comparison compatibility)
 *   - double → s (string)
 *   - bool   → s ("true" / "false")
 *   - null   → s ("")
 *
 * Returns: (transfer full): a new GVariant
 */
static GVariant *
json_node_to_gvariant(JsonNode *node)
{
    switch (json_node_get_node_type(node))
    {
    case JSON_NODE_OBJECT:
        return json_object_to_gvariant(json_node_get_object(node));

    case JSON_NODE_ARRAY:
        return json_array_to_gvariant(json_node_get_array(node));

    case JSON_NODE_VALUE:
        {
            GType vtype = json_node_get_value_type(node);

            if (vtype == G_TYPE_STRING)
            {
                return pod_variant_new_string_lossy(
                    json_node_get_string(node));
            }
            else if (vtype == G_TYPE_INT64)
            {
                gchar buf[32];
                g_snprintf(buf, sizeof(buf), "%" G_GINT64_FORMAT,
                           json_node_get_int(node));
                return pod_variant_new_string_lossy(buf);
            }
            else if (vtype == G_TYPE_DOUBLE)
            {
                g_autofree gchar *text = NULL;

                text = pod_double_to_string(json_node_get_double(node));
                return pod_variant_new_string_lossy(text);
            }
            else if (vtype == G_TYPE_BOOLEAN)
            {
                return pod_variant_new_string_lossy(
                    json_node_get_boolean(node) ? "true" : "false");
            }
            else
            {
                return g_variant_new_string("");
            }
        }

    case JSON_NODE_NULL:
        return g_variant_new_string("");

    default:
        return g_variant_new_string("");
    }
}

/* ================================================================== */
/* Handler: parse                                                     */
/* ================================================================== */

/*
 * handle_parse:
 *
 * Parses a JSON string into an a{sv} GVariant dict.
 *
 * If the top-level JSON is an object, each key becomes a property.
 * If the top-level JSON is an array, the result has:
 *   - "count" → string representation of array length
 *   - "items" → av GVariant containing the elements
 *
 * All scalar values are converted to strings for DSL compatibility.
 * Nested objects become nested a{sv}, arrays become av.
 */
static gboolean
handle_parse(GVariant  *params,
             GVariant  *event_data,
             GVariant **result)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autofree gchar     *json_str = NULL;
    JsonNode             *root;

    json_str = get_first_string_param(params);
    if (json_str == NULL || *json_str == '\0')
    {
        g_warning("json: parse requires a JSON string parameter");
        return FALSE;
    }

    parser = json_parser_new();
    if (!load_text(parser, "parse", json_str, event_data, result))
        return FALSE;

    root = json_parser_get_root(parser);
    if (root == NULL)
    {
        g_warning("json: parse returned empty document");
        return FALSE;
    }

    if (result != NULL)
    {
        switch (json_node_get_node_type(root))
        {
        case JSON_NODE_OBJECT:
            *result = json_object_to_gvariant(json_node_get_object(root));
            break;

        case JSON_NODE_ARRAY:
            {
                GVariantBuilder rb;
                JsonArray      *arr = json_node_get_array(root);
                gchar           count_str[32];

                g_snprintf(count_str, sizeof(count_str), "%u",
                           json_array_get_length(arr));

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "count",
                                      pod_variant_new_string_lossy(count_str));
                g_variant_builder_add(&rb, "{sv}", "items",
                                      json_array_to_gvariant(arr));
                *result = g_variant_builder_end(&rb);
            }
            break;

        default:
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "value",
                                      json_node_to_gvariant(root));
                *result = g_variant_builder_end(&rb);
            }
            break;
        }
    }

    return TRUE;
}

/* ================================================================== */
/* Handler: extract                                                   */
/* ================================================================== */

/*
 * handle_extract:
 *
 * Extract a value from a JSON string by dot-notation path.
 * Example: json->extract(json_str, "data.items.0.name")
 *
 * Returns a{sv} with "value" containing the extracted value.
 */
static gboolean
handle_extract(GVariant  *params,
               GVariant  *event_data,
               GVariant **result)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autofree gchar     *json_str = NULL;
    g_autofree gchar     *path_str = NULL;
    JsonNode             *root;
    JsonNode             *current;
    gchar               **path_parts;
    guint                 i;

    (void)event_data;

    json_str = get_first_string_param(params);
    path_str = get_string_param_at(params, 1);

    if (json_str == NULL || path_str == NULL)
    {
        g_warning("json: extract requires (json_string, path)");
        return FALSE;
    }

    parser = json_parser_new();
    if (!load_text(parser, "extract", json_str, event_data, result))
        return FALSE;

    root = json_parser_get_root(parser);
    if (root == NULL)
        return FALSE;

    /* Walk the dot-separated path */
    current = root;
    path_parts = g_strsplit(path_str, ".", -1);

    for (i = 0; path_parts[i] != NULL && current != NULL; i++)
    {
        const gchar *segment = path_parts[i];

        if (json_node_get_node_type(current) == JSON_NODE_OBJECT)
        {
            JsonObject *obj = json_node_get_object(current);
            if (json_object_has_member(obj, segment))
                current = json_object_get_member(obj, segment);
            else
            {
                current = NULL;
                break;
            }
        }
        else if (json_node_get_node_type(current) == JSON_NODE_ARRAY)
        {
            gchar *endp;
            glong  idx = strtol(segment, &endp, 10);

            if (*endp != '\0')
            {
                current = NULL;
                break;
            }

            {
                JsonArray *arr = json_node_get_array(current);
                if (idx >= 0 && (guint)idx < json_array_get_length(arr))
                    current = json_array_get_element(arr, (guint)idx);
                else
                {
                    current = NULL;
                    break;
                }
            }
        }
        else
        {
            current = NULL;
            break;
        }
    }
    g_strfreev(path_parts);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        if (current != NULL)
            g_variant_builder_add(&rb, "{sv}", "value",
                                  json_node_to_gvariant(current));
        else
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ================================================================== */
/* Handler: stringify                                                 */
/* ================================================================== */

/*
 * handle_stringify:
 *
 * Takes a JSON string and re-serializes it (useful for pretty-printing
 * or just ensuring valid JSON). For now, pass-through.
 */
static gboolean
handle_stringify(GVariant  *params,
                 GVariant  *event_data,
                 GVariant **result)
{
    g_autofree gchar *json_str = NULL;

    (void)event_data;

    json_str = get_first_string_param(params);
    if (json_str == NULL)
    {
        g_warning("json: stringify requires a string parameter");
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(json_str));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ================================================================== */
/* Handler: keys                                                      */
/* ================================================================== */

/*
 * handle_keys:
 *
 * Returns comma-separated top-level keys of a JSON object.
 */
static gboolean
handle_keys(GVariant  *params,
            GVariant  *event_data,
            GVariant **result)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autofree gchar     *json_str = NULL;
    JsonNode             *root;

    (void)event_data;

    json_str = get_first_string_param(params);
    if (json_str == NULL)
    {
        g_warning("json: keys requires a JSON string parameter");
        return FALSE;
    }

    parser = json_parser_new();
    if (!load_text(parser, "keys", json_str, event_data, result))
        return FALSE;

    root = json_parser_get_root(parser);
    if (root == NULL ||
        json_node_get_node_type(root) != JSON_NODE_OBJECT)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  g_variant_new_string(""));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    if (result != NULL)
    {
        GVariantBuilder  rb;
        JsonObject      *obj = json_node_get_object(root);
        GList           *members = json_object_get_members(obj);
        GString         *keys_str = g_string_new(NULL);
        GList           *l;

        for (l = members; l != NULL; l = l->next)
        {
            if (keys_str->len > 0)
                g_string_append_c(keys_str, ',');
            g_string_append(keys_str, (const gchar *)l->data);
        }
        g_list_free(members);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(keys_str->str));
        *result = g_variant_builder_end(&rb);
        g_string_free(keys_str, TRUE);
    }

    return TRUE;
}

/* ================================================================== */
/* Handler: length                                                    */
/* ================================================================== */

/*
 * handle_length:
 *
 * Returns the length of a JSON array or number of keys in a JSON object.
 */
static gboolean
handle_length(GVariant  *params,
              GVariant  *event_data,
              GVariant **result)
{
    g_autoptr(JsonParser) parser = NULL;
    g_autofree gchar     *json_str = NULL;
    JsonNode             *root;
    guint                 len = 0;

    (void)event_data;

    json_str = get_first_string_param(params);
    if (json_str == NULL)
    {
        g_warning("json: length requires a JSON string parameter");
        return FALSE;
    }

    parser = json_parser_new();
    if (!load_text(parser, "length", json_str, event_data, result))
        return FALSE;

    root = json_parser_get_root(parser);
    if (root != NULL)
    {
        if (json_node_get_node_type(root) == JSON_NODE_ARRAY)
            len = json_array_get_length(json_node_get_array(root));
        else if (json_node_get_node_type(root) == JSON_NODE_OBJECT)
            len = json_object_get_size(json_node_get_object(root));
    }

    if (result != NULL)
    {
        GVariantBuilder rb;
        gchar           buf[32];

        g_snprintf(buf, sizeof(buf), "%u", len);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(buf));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* ================================================================== */
/* Event handler dispatch                                             */
/* ================================================================== */

/* Has the handler named @event_name done what it does, on this thread. */
static gboolean
json_handle(const gchar  *event_name,
            GVariant     *event_data,
            GVariant     *params,
            GVariant    **result)
{
    if (g_strcmp0(event_name, "parse") == 0)
        return handle_parse(params, event_data, result);

    if (g_strcmp0(event_name, "extract") == 0)
        return handle_extract(params, event_data, result);

    if (g_strcmp0(event_name, "stringify") == 0)
        return handle_stringify(params, event_data, result);

    if (g_strcmp0(event_name, "keys") == 0)
        return handle_keys(params, event_data, result);

    if (g_strcmp0(event_name, "length") == 0)
        return handle_length(params, event_data, result);

    g_warning("json: unsupported handler '%s'", event_name);
    if (result != NULL)
        *result = NULL;
    return FALSE;
}

/*
 * A text longer than this is worked on by another thread, while the pipe is
 * parked: 2 MiB take most of a second to check and parse, and the engine's
 * thread has everything else to do.
 */
#define JSON_IN_PLACE_MAX ((gsize)64 * 1024)

/* What a worker has of one call. It may outlive the pipe. */
typedef struct
{
    gchar    *event_name;
    GVariant *event_data;   /* (nullable), for pod_dispatch_undecided() */
    GVariant *params;       /* a copy of the text, and of the path */
} JsonJob;

static void
json_job_free(gpointer data)
{
    JsonJob *job = data;

    g_free(job->event_name);
    if (job->event_data != NULL)
        g_variant_unref(job->event_data);
    g_variant_unref(job->params);
    g_free(job);
}

/* The text among @params, without a copy, and how long it is. */
static gsize
json_text_length(GVariant *params)
{
    g_autoptr(GVariant) first = NULL;
    gsize               length = 0;

    if (params == NULL)
        return 0;
    if (g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        g_variant_get_string(params, &length);
        return length;
    }
    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        first = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
            g_variant_get_string(first, &length);
    }
    return length;
}

/* ------------------------------------------------------------------ */
/* How much text is parsed at once                                    */
/* ------------------------------------------------------------------ */

/*
 * A tree of JsonNodes takes some hundred times its text, and every parked
 * pipe has a thread of its own: 64 texts of 2 MiB parsed side by side took
 * 14 GiB. So the process parses at most this much text at once, or one text
 * alone if that is longer. The others wait on their own worker, in the order
 * they got here, while their pipes stay parked.
 */
#define JSON_PARSING_MAX ((gsize)4 * 1024 * 1024)

static GMutex json_turn_lock;
static GCond  json_turn_changed;
static GQueue json_turn_waiting = G_QUEUE_INIT;  /* under json_turn_lock */
static gsize  json_turn_bytes;                   /* under json_turn_lock */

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
 * Takes @bytes of text into what is being parsed, once they fit and those
 * who came before are in. FALSE with @error set if @cancellable is cancelled
 * first; nothing is taken then.
 *
 * With no @cancellable the caller is where it was called (see
 * pod_pending_run()), which may be the engine's thread: that one must not
 * wait, so the text is counted and goes in at once. It is no way round the
 * limit there, as that thread does one call at a time, on top of which only
 * what was admitted before can be running; those who wait see it counted.
 * With handler_timeout_seconds set, handlers run on GTask threads and come
 * here too, and several of those can be in at once, as in 1.10.
 */
static gboolean
json_turn_take(gsize          bytes,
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

static void
json_turn_give(gsize bytes)
{
    g_mutex_lock(&json_turn_lock);
    json_turn_bytes -= bytes;
    g_cond_broadcast(&json_turn_changed);
    g_mutex_unlock(&json_turn_lock);
}

#ifdef __GLIBC__
/*
 * TRUE once enough text has been parsed that what it left with the allocator
 * is worth a malloc_trim(); @bytes is what the caller has just parsed.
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
        since_trim = 0;
    g_mutex_unlock(&json_turn_lock);
    return due;
}
#endif

/* Returns (bmv): what the handler returned, and its result. */
static GVariant *
json_job_work(gpointer       data,
              GCancellable  *cancellable,
              GError       **error)
{
    JsonJob  *job    = data;
    GVariant *result = NULL;
    GVariant *answer;
    gboolean  ok;
    gsize     bytes;

    /* stringify parses nothing. */
    bytes = g_strcmp0(job->event_name, "stringify") != 0
                ? json_text_length(job->params) : 0;
    if (bytes > 0 && !json_turn_take(bytes, cancellable, error))
        return NULL;

    /* The tree is gone when this returns, before the turn is given back. */
    ok = json_handle(job->event_name, job->event_data, job->params, &result);
    answer = g_variant_new("(bmv)", ok, result);
    /* Serialised here, so that the engine's thread only takes it. */
    (void)g_variant_get_data(answer);

#ifdef __GLIBC__
    /*
     * What free() is given stays with the allocator, in the arena of the
     * thread that had it, and a tree taken one at a time by 64 threads
     * stayed 64 times over: 5 to 10 GiB for 2 MiB texts. Hand it back
     * before the next one begins, or the next few if they are short. Not in
     * place, where this could be the engine's thread, and there is one arena
     * to fill again.
     */
    if (bytes > 0 && cancellable != NULL && json_trim_is_due(bytes))
        (void)malloc_trim(0);
#endif
    if (bytes > 0)
        json_turn_give(bytes);
    return answer;
}

/* A job for @params, whose text has been found to be long. */
static JsonJob *
json_job_new(const gchar *event_name,
             GVariant    *event_data,
             GVariant    *params)
{
    g_autofree gchar *text = get_first_string_param(params);
    g_autofree gchar *path = get_string_param_at(params, 1);
    JsonJob          *job  = g_new0(JsonJob, 1);
    GVariant         *copy;

    copy = path != NULL ? g_variant_new("(ss)", text, path)
                        : g_variant_new("(s)", text);

    job->event_name = g_strdup(event_name);
    job->event_data = event_data != NULL ? g_variant_ref(event_data) : NULL;
    job->params     = g_variant_ref_sink(copy);
    return job;
}

static gboolean
pod_json_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    g_autoptr(GVariant) answer = NULL;
    g_autoptr(GVariant) maybe  = NULL;
    g_autoptr(GVariant)  boxed = NULL;
    g_autoptr(GError)   error  = NULL;
    gsize               length;
    gboolean            ok     = FALSE;

    (void)handler;

    g_return_val_if_fail(event_name != NULL, FALSE);

    length = json_text_length(params);
    if (length <= JSON_IN_PLACE_MAX ||
        !g_strv_contains(supported_handlers, event_name))
        return json_handle(event_name, event_data, params, result);

    if (result != NULL)
        *result = NULL;

    /* Too much to be worked on at all, and so undecided. */
    if (length > POD_OUTPUT_MAX)
    {
        g_autofree gchar *why = NULL;

        why = g_strdup_printf("the text is larger than the %d bytes that are "
                              "taken", POD_OUTPUT_MAX);
        g_warning("json: %s is undecided: %s", event_name, why);
        pod_dispatch_undecided(event_data);
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string(why));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    /* Where the pipe cannot park, this is done in place. */
    if (!pod_pending_run(0, json_job_work,
                         json_job_new(event_name, event_data, params),
                         json_job_free, &answer, &error))
    {
        if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_debug("json: %s given up", event_name);
        else
            g_warning("json: %s failed: %s", event_name, error->message);
        return FALSE;
    }

    g_variant_get_child(answer, 0, "b", &ok);
    maybe = g_variant_get_child_value(answer, 1);
    boxed = g_variant_get_maybe(maybe);
    if (boxed != NULL && result != NULL)
        *result = g_variant_get_variant(boxed);
    return ok;
}

static const gchar *const *
pod_json_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_json_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
    static const PodHandlerParamInfo parse_params[] = {
        { "json_string", "string", "JSON string to parse", TRUE }
    };
    static const PodHandlerParamInfo extract_params[] = {
        { "json_string", "string", "JSON string to extract from", TRUE },
        { "path", "string", "Dot-notation path (e.g. data.items.0.name)", TRUE }
    };
    static const PodHandlerParamInfo stringify_params[] = {
        { "json_string", "string", "JSON string to re-serialize", TRUE }
    };
    static const PodHandlerParamInfo keys_params[] = {
        { "json_string", "string", "JSON object string", TRUE }
    };
    static const PodHandlerParamInfo length_params[] = {
        { "json_string", "string", "JSON array or object string", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "parse") == 0)
    {
        *n_params = G_N_ELEMENTS(parse_params);
        return parse_params;
    }
    if (g_strcmp0(handler_name, "extract") == 0)
    {
        *n_params = G_N_ELEMENTS(extract_params);
        return extract_params;
    }
    if (g_strcmp0(handler_name, "stringify") == 0)
    {
        *n_params = G_N_ELEMENTS(stringify_params);
        return stringify_params;
    }
    if (g_strcmp0(handler_name, "keys") == 0)
    {
        *n_params = G_N_ELEMENTS(keys_params);
        return keys_params;
    }
    if (g_strcmp0(handler_name, "length") == 0)
    {
        *n_params = G_N_ELEMENTS(length_params);
        return length_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_json_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_json_module_handle_event;
    iface->get_supported_handlers = pod_json_module_get_supported_handlers;
    iface->get_handler_params     = pod_json_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_json_module_get_name(PodModule *module)
{
    (void)module;
    return "json";
}

static const gchar *
pod_json_module_get_description(PodModule *module)
{
    (void)module;
    return "JSON parsing, extraction, and manipulation handlers";
}

static const gchar *
pod_json_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  json:\n"
        "    enabled: true\n";
}

static const gchar *
pod_json_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  json:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  parse          Parse a JSON string into a structured result\n"
        "    Params: json_string (string, required)\n"
        "    Returns: a{sv} dict — object keys become properties;\n"
        "             array wraps as {count, items} where items is av.\n"
        "             All scalars stored as strings for DSL compatibility.\n"
        "\n"
        "  extract        Extract a value by dot-notation path\n"
        "    Params: json_string (string), path (string)\n"
        "    Returns: {value (string or structured)}\n"
        "\n"
        "  stringify      Pass-through / re-serialize a JSON string\n"
        "    Params: json_string (string)\n"
        "    Returns: {value (string)}\n"
        "\n"
        "  keys           Return comma-separated top-level keys\n"
        "    Params: json_string (string)\n"
        "    Returns: {value (string: \"key1,key2,key3\")}\n"
        "\n"
        "  length         Return the length of an array or object\n"
        "    Params: json_string (string)\n"
        "    Returns: {value (string: \"5\")}\n"
        "\n"
        "EXAMPLES\n"
        "  # Parse an HTTP JSON response body\n"
        "  res raw := timer->on_tick => network->http_get(\"http://api/items\");\n"
        "  res data := timer->on_tick => json->parse(\"{raw->message_body}\");\n"
        "\n"
        "  # Iterate a JSON array\n"
        "  foreach item in data->items {\n"
        "      log->write_info(\"{item->name}: {item->status}\");\n"
        "  }\n"
        "\n"
        "  # Extract a nested value\n"
        "  res val := timer->on_tick => json->extract(\"{raw->message_body}\", "
        "\"data.users.0.email\");\n"
        "\n"
        "NOTES\n"
        "  - A text longer than 64 KiB is worked on while the pipe waits\n"
        "    aside; one longer than 16 MiB is not taken, and is undecided.\n"
        "    At most 4 MiB of such text, or one longer text, is parsed at\n"
        "    once in the process; the others wait their turn.\n"
        "  - All JSON scalars (numbers, booleans) are stored as strings\n"
        "    for DSL string-comparison compatibility.\n"
        "  - Nested objects become nested a{sv} dicts (->property works).\n"
        "  - Arrays become av variants (iterable with foreach).\n"
        "  - null values become empty strings.\n"
        "  - An object in which thousands of names repeat or collide is not\n"
        "    parsed: the handler fails, which does not count against the pod.\n";
}

static gboolean
pod_json_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_json_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_json_module_class_init(PodJsonModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name           = pod_json_module_get_name;
    module_class->get_description    = pod_json_module_get_description;
    module_class->get_config_example = pod_json_module_get_config_example;
    module_class->get_help           = pod_json_module_get_help;
    module_class->activate           = pod_json_module_activate;
    module_class->deactivate         = pod_json_module_deactivate;
}

static void
pod_json_module_init(PodJsonModule *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_JSON_MODULE;
}
