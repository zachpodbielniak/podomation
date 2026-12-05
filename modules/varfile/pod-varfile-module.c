/*
 * pod-varfile-module.c - Variable file loader module for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Loads variables from files in various formats and returns them as
 * a{sv} dictionaries suitable for use with podomation's var system.
 *
 * Supported formats:
 *   .env   - KEY=VALUE lines (# comments, blank lines skipped)
 *   .ini   - Standard INI with [section] headers
 *   JSON   - Objects flattened to string key-value pairs
 *   YAML   - Mappings flattened to string key-value pairs
 *   raw    - Entire file content as a single named variable
 */

#include <podomation.h>
#include <string.h>
#include <sys/stat.h>
#include <json-glib/json-glib.h>
#include <yaml-glib.h>

#include "pod-varfile-module.h"

/* Maximum file size to prevent DoS (16 MB) */
#define MAX_FILE_SIZE (16 * 1024 * 1024)

/* ------------------------------------------------------------------ */
/* PodVarfileModule instance                                           */
/* ------------------------------------------------------------------ */

struct _PodVarfileModule
{
    PodModule parent_instance;
};

/* Forward declaration for interface init */
static void pod_varfile_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodVarfileModule, pod_varfile_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_varfile_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "load_env",
    "load_ini",
    "load_json",
    "load_yaml",
    "load_raw",
    NULL
};

/* ================================================================== */
/* Shared helpers                                                      */
/* ================================================================== */

/*
 * get_string_param:
 * @params: handler params tuple
 * @index:  zero-based parameter index
 *
 * Returns the string at @index in @params.  Caller must g_free().
 * Returns %NULL if not present or not a string.
 */
static gchar *
get_string_param(GVariant *params, gsize index)
{
    GVariant *v;
    gchar    *s;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        /* Named parameters — check for "path", "section", "key_path", "name" */
        const gchar *names[] = { "path", NULL, NULL };

        if (index == 1)
        {
            /* Second param depends on handler context */
            const gchar *keys[] = { "section", "key_path", "name", NULL };
            gsize i;

            for (i = 0; keys[i] != NULL; i++)
            {
                v = g_variant_lookup_value(params, keys[i],
                                           G_VARIANT_TYPE_STRING);
                if (v != NULL)
                {
                    s = g_strdup(g_variant_get_string(v, NULL));
                    g_variant_unref(v);
                    return s;
                }
            }
            return NULL;
        }

        if (names[index] != NULL)
        {
            v = g_variant_lookup_value(params, names[index],
                                       G_VARIANT_TYPE_STRING);
            if (v != NULL)
            {
                s = g_strdup(g_variant_get_string(v, NULL));
                g_variant_unref(v);
                return s;
            }
        }
        return NULL;
    }

    if (!g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        return NULL;

    if (index >= g_variant_n_children(params))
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
 * read_file_contents:
 * @path: file path to read
 * @out_contents: (out): return location for file contents
 * @out_length: (out): return location for content length
 *
 * Reads a file with size checking.
 *
 * Returns: %TRUE on success
 */
static gboolean
read_file_contents(const gchar  *path,
                   gchar       **out_contents,
                   gsize        *out_length)
{
    struct stat st;

    if (stat(path, &st) != 0)
        return FALSE;

    if ((gsize)st.st_size > MAX_FILE_SIZE)
    {
        g_warning("varfile: file '%s' exceeds maximum size (%d bytes)",
                  path, MAX_FILE_SIZE);
        return FALSE;
    }

    return g_file_get_contents(path, out_contents, out_length, NULL);
}

/*
 * strip_whitespace:
 * @str: string to strip (modified in place)
 *
 * Strips leading and trailing whitespace from a string.
 * Returns a pointer into the original string (NOT a new allocation).
 */
static gchar *
strip_whitespace(gchar *str)
{
    gchar *end;

    while (g_ascii_isspace(*str))
        str++;

    if (*str == '\0')
        return str;

    end = str + strlen(str) - 1;
    while (end > str && g_ascii_isspace(*end))
        end--;
    *(end + 1) = '\0';

    return str;
}

/* ================================================================== */
/* load_env handler                                                    */
/* ================================================================== */

/*
 * handle_load_env:
 *
 * Parses a .env style file.  Format:
 *   - Lines of KEY=VALUE
 *   - # comments and blank lines are skipped
 *   - Values may be optionally quoted with " or '
 *   - Inline comments after unquoted values are stripped
 *   - export prefix is stripped (e.g. "export FOO=bar")
 */
static gboolean
handle_load_env(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    g_autofree gchar *path = NULL;
    g_autofree gchar *contents = NULL;
    gchar           **lines;
    gsize             len;
    gsize             i;
    GVariantBuilder   rb;

    (void)event_data;

    path = get_string_param(params, 0);
    if (path == NULL)
    {
        g_warning("varfile: load_env requires 'path' parameter");
        return FALSE;
    }

    if (!read_file_contents(path, &contents, &len))
    {
        g_warning("varfile: load_env: cannot read '%s'", path);
        return FALSE;
    }

    lines = g_strsplit(contents, "\n", -1);

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

    for (i = 0; lines[i] != NULL; i++)
    {
        gchar *line;
        gchar *eq;
        gchar *key;
        gchar *val;

        line = strip_whitespace(lines[i]);

        /* Skip blanks and comments */
        if (*line == '\0' || *line == '#')
            continue;

        /* Strip optional "export " prefix */
        if (g_str_has_prefix(line, "export "))
            line += 7;
        else if (g_str_has_prefix(line, "export\t"))
            line += 7;

        eq = strchr(line, '=');
        if (eq == NULL)
            continue;

        *eq = '\0';
        key = strip_whitespace(line);
        val = strip_whitespace(eq + 1);

        /* Skip empty keys */
        if (*key == '\0')
            continue;

        /* Strip surrounding quotes from value */
        {
            gsize val_len = strlen(val);

            if (val_len >= 2)
            {
                if ((val[0] == '"' && val[val_len - 1] == '"') ||
                    (val[0] == '\'' && val[val_len - 1] == '\''))
                {
                    val[val_len - 1] = '\0';
                    val++;
                }
            }
        }

        g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key),
                              pod_variant_new_string_lossy(val));
    }

    g_strfreev(lines);

    if (result != NULL)
        *result = g_variant_builder_end(&rb);
    else
        g_variant_builder_clear(&rb);

    return TRUE;
}

/* ================================================================== */
/* load_ini handler                                                    */
/* ================================================================== */

/*
 * handle_load_ini:
 *
 * Parses an INI file.  If a section is specified, only variables from
 * that section are returned.  If no section is specified, all variables
 * from all sections are returned with section.key naming for sectioned
 * keys and bare names for global (pre-section) keys.
 */
static gboolean
handle_load_ini(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    g_autofree gchar *path = NULL;
    g_autofree gchar *section_filter = NULL;
    g_autofree gchar *contents = NULL;
    gchar           **lines;
    gsize             len;
    gsize             i;
    g_autofree gchar *current_section = NULL;
    GVariantBuilder   rb;

    (void)event_data;

    path = get_string_param(params, 0);
    if (path == NULL)
    {
        g_warning("varfile: load_ini requires 'path' parameter");
        return FALSE;
    }

    section_filter = get_string_param(params, 1);

    if (!read_file_contents(path, &contents, &len))
    {
        g_warning("varfile: load_ini: cannot read '%s'", path);
        return FALSE;
    }

    lines = g_strsplit(contents, "\n", -1);

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

    for (i = 0; lines[i] != NULL; i++)
    {
        gchar *line;
        gchar *eq;
        gchar *key;
        gchar *val;

        line = strip_whitespace(lines[i]);

        /* Skip blanks and comments */
        if (*line == '\0' || *line == '#' || *line == ';')
            continue;

        /* Section header */
        if (*line == '[')
        {
            gchar *close = strchr(line, ']');

            if (close != NULL)
            {
                *close = '\0';
                g_free(current_section);
                current_section = g_strdup(strip_whitespace(line + 1));
            }
            continue;
        }

        eq = strchr(line, '=');
        if (eq == NULL)
            continue;

        *eq = '\0';
        key = strip_whitespace(line);
        val = strip_whitespace(eq + 1);

        if (*key == '\0')
            continue;

        /* Strip surrounding quotes from value */
        {
            gsize val_len = strlen(val);

            if (val_len >= 2)
            {
                if ((val[0] == '"' && val[val_len - 1] == '"') ||
                    (val[0] == '\'' && val[val_len - 1] == '\''))
                {
                    val[val_len - 1] = '\0';
                    val++;
                }
            }
        }

        /* Strip inline comments for unquoted values */
        {
            gchar *comment = strchr(val, '#');

            if (comment != NULL && comment > val &&
                g_ascii_isspace(*(comment - 1)))
            {
                *comment = '\0';
                /* Re-strip trailing whitespace */
                {
                    gchar *end = comment - 1;

                    while (end > val && g_ascii_isspace(*end))
                        end--;
                    *(end + 1) = '\0';
                }
            }
        }

        /* Apply section filter */
        if (section_filter != NULL)
        {
            if (current_section == NULL ||
                g_strcmp0(current_section, section_filter) != 0)
                continue;

            g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key),
                                  pod_variant_new_string_lossy(val));
        }
        else
        {
            /* No filter: prefix with section if present */
            if (current_section != NULL && *current_section != '\0')
            {
                g_autofree gchar *full_key =
                    g_strdup_printf("%s.%s", current_section, key);
                g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(full_key),
                                      pod_variant_new_string_lossy(val));
            }
            else
            {
                g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key),
                                      pod_variant_new_string_lossy(val));
            }
        }
    }

    g_strfreev(lines);

    if (result != NULL)
        *result = g_variant_builder_end(&rb);
    else
        g_variant_builder_clear(&rb);

    return TRUE;
}

/* ================================================================== */
/* load_json handler                                                   */
/* ================================================================== */

/*
 * json_node_to_string:
 * @node: a JsonNode
 *
 * Converts a JSON node to a string representation.
 * Strings are returned bare; other types are serialized.
 *
 * Returns: (transfer full): a string representation
 */
static gchar *
json_node_to_string(JsonNode *node)
{
    if (node == NULL)
        return g_strdup("");

    if (JSON_NODE_HOLDS_VALUE(node))
    {
        GType vtype = json_node_get_value_type(node);

        if (vtype == G_TYPE_STRING)
            return g_strdup(json_node_get_string(node));
        if (vtype == G_TYPE_INT64)
            return g_strdup_printf("%" G_GINT64_FORMAT,
                                   json_node_get_int(node));
        if (vtype == G_TYPE_DOUBLE)
            return g_strdup_printf("%g", json_node_get_double(node));
        if (vtype == G_TYPE_BOOLEAN)
            return g_strdup(json_node_get_boolean(node) ? "true" : "false");
    }

    if (JSON_NODE_HOLDS_NULL(node))
        return g_strdup("");

    /* For objects/arrays, serialize to JSON string */
    {
        g_autoptr(JsonGenerator) gen = json_generator_new();

        json_generator_set_root(gen, node);
        return json_generator_to_data(gen, NULL);
    }
}

/*
 * flatten_json_object:
 * @object: a JsonObject
 * @builder: GVariantBuilder to add entries to
 *
 * Flattens a JSON object to string key-value pairs.
 * Only top-level members are flattened; nested objects/arrays
 * are serialized to JSON strings.
 */
static void
flatten_json_object(JsonObject      *object,
                    GVariantBuilder *builder)
{
    JsonObjectIter iter;
    const gchar   *key;
    JsonNode      *node;

    json_object_iter_init(&iter, object);
    while (json_object_iter_next(&iter, &key, &node))
    {
        g_autofree gchar *val = json_node_to_string(node);

        g_variant_builder_add(builder, "{@sv}", pod_variant_new_string_lossy(key),
                              pod_variant_new_string_lossy(val));
    }
}

/*
 * resolve_json_path:
 * @root: root JsonNode
 * @path: dot-separated key path (e.g. "database.host")
 *
 * Navigates a JSON tree following dot-separated keys.
 *
 * Returns: (transfer none) (nullable): the resolved node, or %NULL
 */
static JsonNode *
resolve_json_path(JsonNode    *root,
                  const gchar *path)
{
    g_auto(GStrv) parts = NULL;
    JsonNode     *current;
    gsize         i;

    if (root == NULL || path == NULL || *path == '\0')
        return root;

    parts = g_strsplit(path, ".", -1);
    current = root;

    for (i = 0; parts[i] != NULL && current != NULL; i++)
    {
        if (!JSON_NODE_HOLDS_OBJECT(current))
            return NULL;

        {
            JsonObject *obj = json_node_get_object(current);

            if (!json_object_has_member(obj, parts[i]))
                return NULL;

            current = json_object_get_member(obj, parts[i]);
        }
    }

    return current;
}

static gboolean
handle_load_json(GVariant  *event_data,
                 GVariant  *params,
                 GVariant **result)
{
    g_autofree gchar      *path = NULL;
    g_autofree gchar      *key_path = NULL;
    g_autofree gchar      *contents = NULL;
    gsize                  len;
    g_autoptr(JsonParser)  parser = NULL;
    JsonNode              *root;
    JsonNode              *target;
    GVariantBuilder        rb;

    (void)event_data;

    path = get_string_param(params, 0);
    if (path == NULL)
    {
        g_warning("varfile: load_json requires 'path' parameter");
        return FALSE;
    }

    key_path = get_string_param(params, 1);

    if (!read_file_contents(path, &contents, &len))
    {
        g_warning("varfile: load_json: cannot read '%s'", path);
        return FALSE;
    }

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, contents, (gssize)len, NULL))
    {
        g_warning("varfile: load_json: parse error in '%s'", path);
        return FALSE;
    }

    root = json_parser_get_root(parser);
    if (root == NULL)
    {
        g_warning("varfile: load_json: empty document in '%s'", path);
        return FALSE;
    }

    target = resolve_json_path(root, key_path);
    if (target == NULL)
    {
        g_warning("varfile: load_json: key path '%s' not found in '%s'",
                  key_path, path);
        return FALSE;
    }

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

    if (JSON_NODE_HOLDS_OBJECT(target))
    {
        flatten_json_object(json_node_get_object(target), &rb);
    }
    else
    {
        /* Single value — return as "value" key */
        g_autofree gchar *val = json_node_to_string(target);

        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(val));
    }

    if (result != NULL)
        *result = g_variant_builder_end(&rb);
    else
        g_variant_builder_clear(&rb);

    return TRUE;
}

/* ================================================================== */
/* load_yaml handler                                                   */
/* ================================================================== */

/*
 * yaml_node_to_string:
 * @node: a YamlNode
 *
 * Converts a YAML node to a string representation.
 * Scalars are returned as-is; mappings and sequences are
 * serialized to YAML text.
 *
 * Returns: (transfer full): a string representation
 */
static gchar *
yaml_node_to_string(YamlNode *node)
{
    YamlNodeType ntype;

    if (node == NULL)
        return g_strdup("");

    ntype = yaml_node_get_node_type(node);

    if (ntype == YAML_NODE_SCALAR)
    {
        const gchar *s = yaml_node_get_string(node);

        return g_strdup(s != NULL ? s : "");
    }

    if (ntype == YAML_NODE_NULL)
        return g_strdup("");

    /* For mappings/sequences, use the generator to serialize */
    {
        g_autoptr(YamlGenerator) gen = yaml_generator_new();

        yaml_generator_set_root(gen, node);
        return yaml_generator_to_data(gen, NULL, NULL);
    }
}

/*
 * flatten_yaml_mapping:
 * @mapping: a YamlMapping
 * @builder: GVariantBuilder to add entries to
 *
 * Flattens a YAML mapping to string key-value pairs.
 */
static void
flatten_yaml_mapping(YamlMapping     *mapping,
                     GVariantBuilder *builder)
{
    GList *members;
    GList *l;

    members = yaml_mapping_get_members(mapping);

    for (l = members; l != NULL; l = l->next)
    {
        const gchar *key = (const gchar *)l->data;
        YamlNode    *val_node;

        val_node = yaml_mapping_get_member(mapping, key);
        if (val_node != NULL)
        {
            g_autofree gchar *val = yaml_node_to_string(val_node);

            g_variant_builder_add(builder, "{@sv}", pod_variant_new_string_lossy(key),
                                  pod_variant_new_string_lossy(val));
        }
    }

    g_list_free(members);
}

/*
 * resolve_yaml_path:
 * @root: root YamlNode
 * @path: dot-separated key path
 *
 * Navigates a YAML tree following dot-separated keys.
 *
 * Returns: (transfer none) (nullable): the resolved node, or %NULL
 */
static YamlNode *
resolve_yaml_path(YamlNode    *root,
                  const gchar *path)
{
    g_auto(GStrv) parts = NULL;
    YamlNode     *current;
    gsize         i;

    if (root == NULL || path == NULL || *path == '\0')
        return root;

    parts = g_strsplit(path, ".", -1);
    current = root;

    for (i = 0; parts[i] != NULL && current != NULL; i++)
    {
        YamlMapping *mapping;

        if (yaml_node_get_node_type(current) != YAML_NODE_MAPPING)
            return NULL;

        mapping = yaml_node_get_mapping(current);
        if (mapping == NULL || !yaml_mapping_has_member(mapping, parts[i]))
            return NULL;

        current = yaml_mapping_get_member(mapping, parts[i]);
    }

    return current;
}

static gboolean
handle_load_yaml(GVariant  *event_data,
                 GVariant  *params,
                 GVariant **result)
{
    g_autofree gchar      *path = NULL;
    g_autofree gchar      *key_path = NULL;
    g_autofree gchar      *contents = NULL;
    gsize                  len;
    g_autoptr(YamlParser)  parser = NULL;
    YamlNode              *root;
    YamlNode              *target;
    GVariantBuilder        rb;

    (void)event_data;

    path = get_string_param(params, 0);
    if (path == NULL)
    {
        g_warning("varfile: load_yaml requires 'path' parameter");
        return FALSE;
    }

    key_path = get_string_param(params, 1);

    if (!read_file_contents(path, &contents, &len))
    {
        g_warning("varfile: load_yaml: cannot read '%s'", path);
        return FALSE;
    }

    parser = yaml_parser_new_immutable();
    if (!yaml_parser_load_from_data(parser, contents, (gssize)len, NULL))
    {
        g_warning("varfile: load_yaml: parse error in '%s'", path);
        return FALSE;
    }

    root = yaml_parser_get_root(parser);
    if (root == NULL)
    {
        g_warning("varfile: load_yaml: empty document in '%s'", path);
        return FALSE;
    }

    target = resolve_yaml_path(root, key_path);
    if (target == NULL)
    {
        g_warning("varfile: load_yaml: key path '%s' not found in '%s'",
                  key_path, path);
        return FALSE;
    }

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));

    if (yaml_node_get_node_type(target) == YAML_NODE_MAPPING)
    {
        flatten_yaml_mapping(yaml_node_get_mapping(target), &rb);
    }
    else
    {
        /* Single value — return as "value" key */
        g_autofree gchar *val = yaml_node_to_string(target);

        g_variant_builder_add(&rb, "{sv}", "value",
                              pod_variant_new_string_lossy(val));
    }

    if (result != NULL)
        *result = g_variant_builder_end(&rb);
    else
        g_variant_builder_clear(&rb);

    return TRUE;
}

/* ================================================================== */
/* load_raw handler                                                    */
/* ================================================================== */

/*
 * handle_load_raw:
 *
 * Loads the entire file content as a single variable.
 * Optional second parameter specifies the variable name
 * (defaults to "value").
 */
static gboolean
handle_load_raw(GVariant  *event_data,
                GVariant  *params,
                GVariant **result)
{
    g_autofree gchar *path = NULL;
    g_autofree gchar *name = NULL;
    g_autofree gchar *contents = NULL;
    gsize             len;
    GVariantBuilder   rb;

    (void)event_data;

    path = get_string_param(params, 0);
    if (path == NULL)
    {
        g_warning("varfile: load_raw requires 'path' parameter");
        return FALSE;
    }

    name = get_string_param(params, 1);
    if (name == NULL)
        name = g_strdup("value");

    if (!read_file_contents(path, &contents, &len))
    {
        g_warning("varfile: load_raw: cannot read '%s'", path);
        return FALSE;
    }

    /* Strip trailing newline if present */
    if (len > 0 && contents[len - 1] == '\n')
    {
        contents[len - 1] = '\0';
        len--;
    }

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(name),
                          pod_variant_new_string_lossy(contents));

    if (result != NULL)
        *result = g_variant_builder_end(&rb);
    else
        g_variant_builder_clear(&rb);

    return TRUE;
}

/* ================================================================== */
/* PodEventHandler interface                                           */
/* ================================================================== */

static gboolean
pod_varfile_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    (void)handler;

    if (g_strcmp0(event_name, "load_env") == 0)
        return handle_load_env(event_data, params, result);
    if (g_strcmp0(event_name, "load_ini") == 0)
        return handle_load_ini(event_data, params, result);
    if (g_strcmp0(event_name, "load_json") == 0)
        return handle_load_json(event_data, params, result);
    if (g_strcmp0(event_name, "load_yaml") == 0)
        return handle_load_yaml(event_data, params, result);
    if (g_strcmp0(event_name, "load_raw") == 0)
        return handle_load_raw(event_data, params, result);

    g_warning("varfile: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_varfile_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

/* ------------------------------------------------------------------ */
/* Handler parameter introspection                                     */
/* ------------------------------------------------------------------ */

static const PodHandlerParamInfo load_env_params[] = {
    { "path", "string", "Path to the .env file", TRUE },
};

static const PodHandlerParamInfo load_ini_params[] = {
    { "path",    "string", "Path to the .ini file",                  TRUE  },
    { "section", "string", "INI section to load (omit for all)",     FALSE },
};

static const PodHandlerParamInfo load_json_params[] = {
    { "path",     "string", "Path to the JSON file",                  TRUE  },
    { "key_path", "string", "Dot-separated path to a sub-object",    FALSE },
};

static const PodHandlerParamInfo load_yaml_params[] = {
    { "path",     "string", "Path to the YAML file",                  TRUE  },
    { "key_path", "string", "Dot-separated path to a sub-mapping",   FALSE },
};

static const PodHandlerParamInfo load_raw_params[] = {
    { "path", "string", "Path to the file",                      TRUE  },
    { "name", "string", "Variable name (default: \"value\")",    FALSE },
};

static const PodHandlerParamInfo *
pod_varfile_module_get_handler_params(PodEventHandler *handler,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    (void)handler;

    if (g_strcmp0(handler_name, "load_env") == 0)
    {
        *n_params = G_N_ELEMENTS(load_env_params);
        return load_env_params;
    }
    if (g_strcmp0(handler_name, "load_ini") == 0)
    {
        *n_params = G_N_ELEMENTS(load_ini_params);
        return load_ini_params;
    }
    if (g_strcmp0(handler_name, "load_json") == 0)
    {
        *n_params = G_N_ELEMENTS(load_json_params);
        return load_json_params;
    }
    if (g_strcmp0(handler_name, "load_yaml") == 0)
    {
        *n_params = G_N_ELEMENTS(load_yaml_params);
        return load_yaml_params;
    }
    if (g_strcmp0(handler_name, "load_raw") == 0)
    {
        *n_params = G_N_ELEMENTS(load_raw_params);
        return load_raw_params;
    }

    *n_params = 0;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Handler return field introspection                                  */
/* ------------------------------------------------------------------ */

static const PodHandlerReturnInfo varfile_return_fields[] = {
    { "<key>", "string", "Variable name from the parsed file" },
};

static const PodHandlerReturnInfo raw_return_fields[] = {
    { "value", "string", "Entire file content (or custom name)" },
};

static const PodHandlerReturnInfo *
pod_varfile_module_get_handler_return_fields(PodEventHandler *handler,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    (void)handler;

    if (g_strcmp0(handler_name, "load_raw") == 0)
    {
        *n_fields = G_N_ELEMENTS(raw_return_fields);
        return raw_return_fields;
    }

    /* All other handlers return dynamic key-value pairs */
    *n_fields = G_N_ELEMENTS(varfile_return_fields);
    return varfile_return_fields;
}

static void
pod_varfile_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_varfile_module_handle_event;
    iface->get_supported_handlers    = pod_varfile_module_get_supported_handlers;
    iface->get_handler_params        = pod_varfile_module_get_handler_params;
    iface->get_handler_return_fields = pod_varfile_module_get_handler_return_fields;
}

/* ================================================================== */
/* PodModule virtual method overrides                                  */
/* ================================================================== */

static const gchar *
pod_varfile_module_get_name(PodModule *module)
{
    (void)module;
    return "varfile";
}

static const gchar *
pod_varfile_module_get_description(PodModule *module)
{
    (void)module;
    return "Load variables from files (.env, .ini, JSON, YAML, raw)";
}

static const gchar *
pod_varfile_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  varfile:\n"
        "    enabled: true\n";
}

static const gchar *
pod_varfile_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  varfile:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  load_env(path)\n"
        "    Parse a .env file (KEY=VALUE lines).\n"
        "    Supports # comments, blank lines, quoted values, and\n"
        "    'export' prefix stripping.\n"
        "    Returns: {KEY: \"value\", ...}\n"
        "\n"
        "  load_ini(path [, section])\n"
        "    Parse an INI file.  If section is given, only that section\n"
        "    is returned.  Otherwise all sections are returned with\n"
        "    section.key naming.\n"
        "    Supports # and ; comments, quoted values.\n"
        "    Returns: {key: \"value\", ...}\n"
        "\n"
        "  load_json(path [, key_path])\n"
        "    Parse a JSON file.  Optional dot-separated key_path navigates\n"
        "    to a sub-object (e.g. \"database.connection\").\n"
        "    Objects are flattened to key-value pairs; nested objects/arrays\n"
        "    are serialized to JSON strings.\n"
        "    Returns: {key: \"value\", ...}\n"
        "\n"
        "  load_yaml(path [, key_path])\n"
        "    Parse a YAML file.  Optional dot-separated key_path navigates\n"
        "    to a sub-mapping.\n"
        "    Mappings are flattened to key-value pairs; nested mappings/\n"
        "    sequences are serialized to YAML text.\n"
        "    Returns: {key: \"value\", ...}\n"
        "\n"
        "  load_raw(path [, name])\n"
        "    Load the entire file content as a single variable.\n"
        "    The variable name defaults to \"value\" unless overridden.\n"
        "    Trailing newline is stripped.\n"
        "    Returns: {name: \"file contents\"}\n"
        "\n"
        "EXAMPLES\n"
        "  # Load database config from .env file\n"
        "  res db := startup->init => varfile->load_env(\"/etc/app/.env\");\n"
        "  log->write_info(\"DB host: {db->DB_HOST}\");\n"
        "\n"
        "  # Load specific INI section\n"
        "  res cfg := startup->init => varfile->load_ini(\"/etc/app.ini\", \"database\");\n"
        "  log->write_info(\"Port: {cfg->port}\");\n"
        "\n"
        "  # Load JSON config with key path\n"
        "  res conn := startup->init => varfile->load_json(\"config.json\", \"database\");\n"
        "  log->write_info(\"Host: {conn->host}, Port: {conn->port}\");\n"
        "\n"
        "  # Load YAML config\n"
        "  res app := startup->init => varfile->load_yaml(\"config.yaml\");\n"
        "\n"
        "  # Load a secret from a file\n"
        "  res secret := startup->init => varfile->load_raw(\"/run/secrets/api_key\", \"api_key\");\n"
        "  webhook->configure(\"{secret->api_key}\");\n"
        "\n"
        "NOTES\n"
        "  - Files larger than 16 MB are rejected to prevent memory exhaustion.\n"
        "  - All values are returned as strings in the a{sv} dictionary.\n"
        "  - For JSON/YAML, non-string scalars are converted to their string\n"
        "    representation (e.g. 42 -> \"42\", true -> \"true\").\n"
        "  - The key_path parameter uses dot notation to navigate nested\n"
        "    objects/mappings (e.g. \"app.database.host\").\n";
}

static gboolean
pod_varfile_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_varfile_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ================================================================== */
/* GObject boilerplate                                                 */
/* ================================================================== */

static void
pod_varfile_module_class_init(PodVarfileModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name           = pod_varfile_module_get_name;
    module_class->get_description    = pod_varfile_module_get_description;
    module_class->get_config_example = pod_varfile_module_get_config_example;
    module_class->get_help           = pod_varfile_module_get_help;
    module_class->activate           = pod_varfile_module_activate;
    module_class->deactivate         = pod_varfile_module_deactivate;
}

static void
pod_varfile_module_init(PodVarfileModule *self)
{
    (void)self;
}

/* ================================================================== */
/* Module entry point                                                  */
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
    return POD_TYPE_VARFILE_MODULE;
}
