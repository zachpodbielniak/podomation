/*
 * pod-state-store-module.c - Persistent key-value store handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "set", "get", "delete", "increment", and "has" events
 * using an in-memory GHashTable with optional flat-file persistence.
 */

#include <podomation.h>
#include <string.h>
#include <stdio.h>

#include "pod-state-store-module.h"

/* ------------------------------------------------------------------ */
/* PodStateStoreModule instance                                       */
/* ------------------------------------------------------------------ */

struct _PodStateStoreModule
{
    PodModule parent_instance;

    GHashTable *store;       /* gchar* -> gchar* (owned keys and values) */
    gchar      *db_path;     /* optional file path for persistence       */
};

/* Forward declaration for interface init */
static void pod_state_store_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodStateStoreModule, pod_state_store_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_state_store_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "set",
    "get",
    "delete",
    "increment",
    "has",
    NULL
};

/* ------------------------------------------------------------------ */
/* Flat-file persistence helpers                                      */
/* ------------------------------------------------------------------ */

static void
load_store_from_file(PodStateStoreModule *self)
{
    g_autoptr(GFile) file = NULL;
    g_autoptr(GFileInputStream) stream = NULL;
    g_autoptr(GDataInputStream) input = NULL;
    g_autoptr(GError) error = NULL;
    gchar *line;

    if (self->db_path == NULL || self->db_path[0] == '\0')
        return;

    file = g_file_new_for_path(self->db_path);
    stream = g_file_read(file, NULL, &error);
    if (stream == NULL)
    {
        /* A missing file is normal for a new store; other failures are not. */
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
            g_warning("StateStore: failed to read %s: %s",
                      self->db_path, error->message);
        return;
    }

    /* Read complete records: fixed-size chunks truncate long values and
     * can turn the remainder after a chunk boundary into a phantom key. */
    input = g_data_input_stream_new(G_INPUT_STREAM(stream));
    g_data_input_stream_set_newline_type(input, G_DATA_STREAM_NEWLINE_TYPE_LF);
    while ((line = g_data_input_stream_read_line(input, NULL, NULL, &error)) != NULL)
    {
        gchar *eq;

        /* Split only at the first '='; values can contain further '='. */
        eq = strchr(line, '=');
        if (eq != NULL)
        {
            *eq = '\0';
            g_hash_table_insert(self->store, g_strdup(line), g_strdup(eq + 1));
        }
        g_free(line);
    }

    if (error != NULL)
        g_warning("StateStore: failed to read %s: %s",
                  self->db_path, error->message);
    g_message("StateStore: loaded %u entries from %s",
              g_hash_table_size(self->store), self->db_path);
}

static void
save_store_to_file(PodStateStoreModule *self)
{
    FILE         *fp;
    GHashTableIter iter;
    gpointer       key, value;

    if (self->db_path == NULL || self->db_path[0] == '\0')
        return;

    fp = fopen(self->db_path, "w");
    if (fp == NULL)
    {
        g_warning("StateStore: failed to write to %s", self->db_path);
        return;
    }

    g_hash_table_iter_init(&iter, self->store);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        fprintf(fp, "%s=%s\n", (const gchar *)key, (const gchar *)value);
    }

    fclose(fp);
    g_message("StateStore: saved %u entries to %s",
              g_hash_table_size(self->store), self->db_path);
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_state_store_module_handle_event(PodEventHandler  *handler,
                                    const gchar      *event_name,
                                    GVariant         *event_data,
                                    GVariant         *params,
                                    GVariant        **result)
{
    PodStateStoreModule *self = POD_STATE_STORE_MODULE(handler);
    const gchar         *key  = NULL;
    g_autoptr(GVariant) key_param = NULL;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* Reject unknown actions before resolving their undeclared arguments. */
    if (!g_strv_contains(supported_handlers, event_name))
    {
        g_warning("StateStore: unsupported event '%s'", event_name);
        return FALSE;
    }

    /* Keep empty strings as data and own the value throughout dispatch. */
    key_param = pod_params_lookup_value(handler, event_name, params, "key");
    if (key_param != NULL && g_variant_is_of_type(key_param, G_VARIANT_TYPE_STRING))
        key = g_variant_get_string(key_param, NULL);

    if (key == NULL)
    {
        g_warning("StateStore: no key provided for event '%s'", event_name);
        return FALSE;
    }

    /* --- "set" handler --- */
    if (g_strcmp0(event_name, "set") == 0)
    {
        const gchar *value = NULL;
        g_autoptr(GVariant) value_param = NULL;

        value_param = pod_params_lookup_value(handler, event_name, params, "value");
        if (value_param != NULL && g_variant_is_of_type(value_param, G_VARIANT_TYPE_STRING))
            value = g_variant_get_string(value_param, NULL);

        if (value == NULL)
        {
            g_warning("StateStore: set requires string key and value parameters");
            return FALSE;
        }

        g_hash_table_insert(self->store, g_strdup(key), g_strdup(value));

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(value));
            g_variant_builder_add(&rb, "{sv}", "stored",
                                  g_variant_new_boolean(TRUE));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "get" handler --- */
    if (g_strcmp0(event_name, "get") == 0)
    {
        const gchar *value;
        gboolean     found;

        value = g_hash_table_lookup(self->store, key);
        found = (value != NULL);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(found ? value : ""));
            g_variant_builder_add(&rb, "{sv}", "found",
                                  g_variant_new_boolean(found));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "delete" handler --- */
    if (g_strcmp0(event_name, "delete") == 0)
    {
        gboolean deleted;

        deleted = g_hash_table_remove(self->store, key);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "deleted",
                                  g_variant_new_boolean(deleted));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "increment" handler --- */
    if (g_strcmp0(event_name, "increment") == 0)
    {
        const gchar *existing;
        gint64       num_value = 0;
        gchar       *new_str;

        existing = g_hash_table_lookup(self->store, key);
        if (existing != NULL)
            num_value = g_ascii_strtoll(existing, NULL, 10);

        num_value++;
        new_str = g_strdup_printf("%" G_GINT64_FORMAT, num_value);
        g_hash_table_insert(self->store, g_strdup(key), new_str);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(new_str));
            g_variant_builder_add(&rb, "{sv}", "new_value",
                                  g_variant_new_int32((gint32)num_value));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "has" handler --- */
    if (g_strcmp0(event_name, "has") == 0)
    {
        gboolean exists;

        exists = g_hash_table_contains(self->store, key);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "exists",
                                  g_variant_new_boolean(exists));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    g_warning("StateStore: unsupported event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_state_store_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_state_store_module_get_handler_params(PodEventHandler  *self,
                                          const gchar      *handler_name,
                                          guint            *n_params)
{
	static const PodHandlerParamInfo set_params[] = {
		{ "key",   "string", "Storage key",    TRUE },
		{ "value", "string", "Value to store", TRUE }
	};
	static const PodHandlerParamInfo key_params[] = {
		{ "key", "string", "Storage key", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "set") == 0)
	{
		*n_params = G_N_ELEMENTS(set_params);
		return set_params;
	}

	if (g_strcmp0(handler_name, "get") == 0 ||
	    g_strcmp0(handler_name, "delete") == 0 ||
	    g_strcmp0(handler_name, "increment") == 0 ||
	    g_strcmp0(handler_name, "has") == 0)
	{
		*n_params = G_N_ELEMENTS(key_params);
		return key_params;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_state_store_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_state_store_module_handle_event;
    iface->get_supported_handlers = pod_state_store_module_get_supported_handlers;
    iface->get_handler_params     = pod_state_store_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_state_store_module_get_name(PodModule *module)
{
    (void)module;
    return "state_store";
}

static const gchar *
pod_state_store_module_get_description(PodModule *module)
{
    (void)module;
    return "Persistent key-value store handler (SQLite-backed)";
}

static const gchar *
pod_state_store_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  state_store:\n"
        "    enabled: true\n"
        "    db_path: \"\"\n";
}

static const gchar *
pod_state_store_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  state_store:\n"
        "    enabled: true\n"
        "    db_path: \"\"  # File path for flat-file persistence (empty = in-memory only)\n"
        "\n"
        "HANDLERS\n"
        "  set          Store a key-value pair\n"
        "    Params: key (string, required), value (string, required)\n"
        "    Returns: {key (string), value (string), stored (bool)}\n"
        "\n"
        "  get          Retrieve a value by key\n"
        "    Params: key (string, required)\n"
        "    Returns: {key (string), value (string), found (bool)}\n"
        "\n"
        "  delete       Remove a key-value pair\n"
        "    Params: key (string, required)\n"
        "    Returns: {key (string), deleted (bool)}\n"
        "\n"
        "  increment    Increment a numeric value by 1 (creates key with value 1 if missing)\n"
        "    Params: key (string, required)\n"
        "    Returns: {key (string), value (string), new_value (int32)}\n"
        "\n"
        "  has          Check if a key exists\n"
        "    Params: key (string, required)\n"
        "    Returns: {key (string), exists (bool)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Increment a deploy counter each time a file is created\n"
        "  pod deploy_watch = inotify_event->new(\"/var/www/html\");\n"
        "  deploy_watch->on_create => state_store->increment(\"deploy_count\");\n"
        "\n"
        "  # Store the timestamp of the last deployment\n"
        "  deploy_watch->on_create => state_store->set(\"last_deploy\", \"{timestamp}\");\n"
        "\n"
        "  # Retrieve the current count and log it\n"
        "  res count := deploy_watch->on_create => state_store->get(\"deploy_count\");\n"
        "  deploy_watch->on_create => log->write_info(\"deployment #{count->value} completed\");\n"
        "\n"
        "  # Track API health status\n"
        "  pod api_health = healthcheck->new(\"https://api.example.com/health\", 30);\n"
        "  api_health->on_unhealthy => state_store->set(\"api_status\", \"down\");\n"
        "  api_health->on_recovered => state_store->set(\"api_status\", \"up\");\n"
        "\n"
        "NOTES\n"
        "  - Values are stored as strings; increment parses as int64.\n"
        "  - If db_path is set, state is loaded on activate and saved on deactivate.\n"
        "  - Flat-file format is simple key=value lines (no escaping).\n";
}

static gboolean
pod_state_store_module_activate(PodModule *module)
{
    PodStateStoreModule *self = POD_STATE_STORE_MODULE(module);

    load_store_from_file(self);
    return TRUE;
}

static void
pod_state_store_module_deactivate(PodModule *module)
{
    PodStateStoreModule *self = POD_STATE_STORE_MODULE(module);

    save_store_to_file(self);
}

static void
pod_state_store_module_configure_impl(PodModule *module,
                                      gpointer   config)
{
    PodStateStoreModule  *self;
    PodConfig            *cfg;
    PodStateStoreConfig  *sc;

    if (config == NULL)
        return;

    self = POD_STATE_STORE_MODULE(module);
    cfg  = POD_CONFIG(config);
    sc   = &cfg->modules.state_store;

    g_free(self->db_path);
    self->db_path = g_strdup(sc->db_path);
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_state_store_module_dispose(GObject *object)
{
    PodStateStoreModule *self = POD_STATE_STORE_MODULE(object);

    g_clear_pointer(&self->store, g_hash_table_unref);

    G_OBJECT_CLASS(pod_state_store_module_parent_class)->dispose(object);
}

static void
pod_state_store_module_finalize(GObject *object)
{
    PodStateStoreModule *self = POD_STATE_STORE_MODULE(object);

    g_free(self->db_path);

    G_OBJECT_CLASS(pod_state_store_module_parent_class)->finalize(object);
}

static void
pod_state_store_module_class_init(PodStateStoreModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_state_store_module_dispose;
    object_class->finalize = pod_state_store_module_finalize;

    module_class->get_name        = pod_state_store_module_get_name;
    module_class->get_description    = pod_state_store_module_get_description;
    module_class->get_config_example = pod_state_store_module_get_config_example;
    module_class->get_help           = pod_state_store_module_get_help;
    module_class->activate           = pod_state_store_module_activate;
    module_class->deactivate      = pod_state_store_module_deactivate;
    module_class->configure       = pod_state_store_module_configure_impl;
}

static void
pod_state_store_module_init(PodStateStoreModule *self)
{
    self->store   = g_hash_table_new_full(g_str_hash, g_str_equal,
                                          g_free, g_free);
    self->db_path = NULL;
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
    return POD_TYPE_STATE_STORE_MODULE;
}
