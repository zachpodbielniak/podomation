/*
 * pod-db-module.c - Abstract base class for database modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include "pod-db-module.h"
#include "pod-enums.h"

#include "core/pod-params.h"
#include "core/pod-util.h"

/**
 * SECTION:pod-db-module
 * @title: PodDbModule
 * @short_description: Abstract base class for database modules
 *
 * #PodDbModule provides the common plumbing for database-backed modules.
 * It implements #PodEventSource (emitting "on_change" when a subscribed
 * table or channel reports modifications) and #PodEventHandler (handling
 * query, execute, and transaction events).
 *
 * Concrete subclasses override the virtual methods to supply the
 * database-specific implementation (SQLite, PostgreSQL, etc.).
 */

/* --- Forward declarations for interface init --- */

static void pod_db_module_event_source_init  (PodEventSourceInterface  *iface);
static void pod_db_module_event_handler_init (PodEventHandlerInterface *iface);

/* --- Private data --- */

typedef struct _PodDbModulePrivate PodDbModulePrivate;

struct _PodDbModulePrivate
{
    gchar        *connection_info;
    GMainContext *context;
    gboolean      in_transaction;
};

G_DEFINE_ABSTRACT_TYPE_WITH_CODE(PodDbModule, pod_db_module, POD_TYPE_MODULE,
    G_ADD_PRIVATE(PodDbModule)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,  pod_db_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_db_module_event_handler_init))

/* --- Supported event names --- */

static const gchar *source_events[]  = { "on_change", NULL };
static const gchar *handler_events[] = {
    "query", "execute", "execute_script",
    "begin", "commit", "rollback",
    "subscribe", "unsubscribe",
    NULL
};

/* --- Helper: build error result --- */

static GVariant *
build_error_result(const gchar *message)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "success",
                          g_variant_new_boolean(FALSE));
    g_variant_builder_add(&rb, "{sv}", "error",
                          pod_variant_new_string_lossy(message != NULL ? message : "unknown error"));
    return g_variant_builder_end(&rb);
}

/* --- Helper: build success result --- */

static GVariant *
build_success_result(void)
{
    GVariantBuilder rb;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "success",
                          g_variant_new_boolean(TRUE));
    return g_variant_builder_end(&rb);
}

/* --- PodEventSource interface --- */

static gboolean
pod_db_module_source_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodDbModule        *self = POD_DB_MODULE(source);
    PodDbModulePrivate *priv = pod_db_module_get_instance_private(self);

    (void)error;

    priv->context = context;

    return TRUE;
}

static void
pod_db_module_source_stop(PodEventSource *source)
{
    PodDbModule        *self = POD_DB_MODULE(source);
    PodDbModulePrivate *priv = pod_db_module_get_instance_private(self);

    priv->context = NULL;
}

static PodEventKind
pod_db_module_source_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_DATABASE;
}

static const gchar *const *
pod_db_module_source_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_db_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_db_module_source_start;
    iface->stop                 = pod_db_module_source_stop;
    iface->get_event_kind       = pod_db_module_source_get_event_kind;
    iface->get_supported_events = pod_db_module_source_get_supported_events;
}

/* --- PodEventHandler interface --- */

static gboolean
pod_db_module_handler_handle_event(PodEventHandler  *handler,
                                   const gchar      *event_name,
                                   GVariant         *event_data,
                                   GVariant         *params,
                                   GVariant        **result)
{
    PodDbModule        *self  = POD_DB_MODULE(handler);
    PodDbModulePrivate *priv  = pod_db_module_get_instance_private(self);
    PodDbModuleClass   *klass = POD_DB_MODULE_GET_CLASS(self);
    GError             *error = NULL;
    const gchar        *sql   = NULL;

    (void)event_data;

    if (result != NULL)
        *result = NULL;

    /* --- query --- */
    if (g_strcmp0(event_name, "query") == 0)
    {
        GVariant *query_result;

        if (klass->db_query == NULL)
            goto unsupported;

        sql = pod_params_lookup_string(handler, event_name, params, "sql");

        if (sql == NULL)
        {
            g_warning("PodDbModule: query event missing 'sql' parameter");
            if (result != NULL)
                *result = build_error_result("missing 'sql' parameter");
            return FALSE;
        }

        query_result = klass->db_query(self, sql, params, &error);
        if (query_result == NULL)
        {
            g_warning("PodDbModule: query failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "rows", query_result);
            *result = g_variant_builder_end(&rb);
        }
        else
        {
            g_variant_unref(query_result);
        }

        return TRUE;
    }

    /* --- execute --- */
    if (g_strcmp0(event_name, "execute") == 0)
    {
        gint affected = 0;

        if (klass->db_execute == NULL)
            goto unsupported;

        sql = pod_params_lookup_string(handler, event_name, params, "sql");

        if (sql == NULL)
        {
            g_warning("PodDbModule: execute event missing 'sql' parameter");
            if (result != NULL)
                *result = build_error_result("missing 'sql' parameter");
            return FALSE;
        }

        if (!klass->db_execute(self, sql, params, &affected, &error))
        {
            g_warning("PodDbModule: execute failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "affected_rows",
                                  g_variant_new_int32(affected));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- execute_script (multi-statement SQL) --- */
    if (g_strcmp0(event_name, "execute_script") == 0)
    {
        if (klass->db_execute == NULL)
            goto unsupported;

        sql = pod_params_lookup_string(handler, event_name, params, "sql");

        if (sql == NULL)
        {
            g_warning("PodDbModule: execute_script event missing 'sql' parameter");
            if (result != NULL)
                *result = build_error_result("missing 'sql' parameter");
            return FALSE;
        }

        if (!klass->db_execute(self, sql, params, NULL, &error))
        {
            g_warning("PodDbModule: execute_script failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
            *result = build_success_result();

        return TRUE;
    }

    /* --- begin --- */
    if (g_strcmp0(event_name, "begin") == 0)
    {
        if (klass->db_begin == NULL)
            goto unsupported;

        if (priv->in_transaction)
        {
            g_warning("PodDbModule: already in a transaction");
            if (result != NULL)
                *result = build_error_result("already in a transaction");
            return FALSE;
        }

        if (!klass->db_begin(self, &error))
        {
            g_warning("PodDbModule: begin failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        priv->in_transaction = TRUE;
        if (result != NULL)
            *result = build_success_result();

        return TRUE;
    }

    /* --- commit --- */
    if (g_strcmp0(event_name, "commit") == 0)
    {
        if (klass->db_commit == NULL)
            goto unsupported;

        if (!priv->in_transaction)
        {
            g_warning("PodDbModule: no transaction to commit");
            if (result != NULL)
                *result = build_error_result("no active transaction");
            return FALSE;
        }

        if (!klass->db_commit(self, &error))
        {
            g_warning("PodDbModule: commit failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        priv->in_transaction = FALSE;
        if (result != NULL)
            *result = build_success_result();

        return TRUE;
    }

    /* --- rollback --- */
    if (g_strcmp0(event_name, "rollback") == 0)
    {
        if (klass->db_rollback == NULL)
            goto unsupported;

        if (!priv->in_transaction)
        {
            g_warning("PodDbModule: no transaction to rollback");
            if (result != NULL)
                *result = build_error_result("no active transaction");
            return FALSE;
        }

        if (!klass->db_rollback(self, &error))
        {
            g_warning("PodDbModule: rollback failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        priv->in_transaction = FALSE;
        if (result != NULL)
            *result = build_success_result();

        return TRUE;
    }

    /* --- subscribe --- */
    if (g_strcmp0(event_name, "subscribe") == 0)
    {
        const gchar *channel = NULL;

        if (klass->db_subscribe == NULL)
            goto unsupported;

        channel = pod_params_lookup_string(handler, event_name, params,
                                           "channel");

        if (channel == NULL)
        {
            g_warning("PodDbModule: subscribe event missing 'channel' parameter");
            if (result != NULL)
                *result = build_error_result("missing 'channel' parameter");
            return FALSE;
        }

        if (!klass->db_subscribe(self, channel, &error))
        {
            g_warning("PodDbModule: subscribe failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
            *result = build_success_result();

        return TRUE;
    }

    /* --- unsubscribe --- */
    if (g_strcmp0(event_name, "unsubscribe") == 0)
    {
        const gchar *channel = NULL;

        if (klass->db_unsubscribe == NULL)
            goto unsupported;

        channel = pod_params_lookup_string(handler, event_name, params,
                                           "channel");

        if (channel == NULL)
        {
            g_warning("PodDbModule: unsubscribe event missing 'channel' parameter");
            if (result != NULL)
                *result = build_error_result("missing 'channel' parameter");
            return FALSE;
        }

        if (!klass->db_unsubscribe(self, channel, &error))
        {
            g_warning("PodDbModule: unsubscribe failed: %s",
                      error != NULL ? error->message : "unknown error");
            if (result != NULL)
                *result = build_error_result(error != NULL ? error->message : "unknown error");
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
            *result = build_success_result();

        return TRUE;
    }

    /* Fall through — let subclass handle_event override catch it */
    return FALSE;

unsupported:
    g_warning("PodDbModule: event '%s' not supported by this database backend",
              event_name);
    if (result != NULL)
        *result = build_error_result("operation not supported by this backend");
    return FALSE;
}

static const gchar *const *
pod_db_module_handler_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_db_module_get_handler_params(PodEventHandler *self,
                                 const gchar     *handler_name,
                                 guint           *n_params)
{
	static const PodHandlerParamInfo query_params[] = {
		{ "sql", "string", "SQL query to execute (SELECT)", TRUE }
	};
	static const PodHandlerParamInfo execute_params[] = {
		{ "sql", "string", "SQL statement to execute (INSERT/UPDATE/DELETE)", TRUE }
	};
	static const PodHandlerParamInfo execute_script_params[] = {
		{ "sql", "string", "Multi-statement SQL script to execute", TRUE }
	};
	static const PodHandlerParamInfo subscribe_params[] = {
		{ "channel", "string", "Notification channel name to subscribe to", TRUE }
	};
	static const PodHandlerParamInfo unsubscribe_params[] = {
		{ "channel", "string", "Notification channel name to unsubscribe from", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "query") == 0)
	{
		*n_params = G_N_ELEMENTS(query_params);
		return query_params;
	}
	else if (g_strcmp0(handler_name, "execute") == 0)
	{
		*n_params = G_N_ELEMENTS(execute_params);
		return execute_params;
	}
	else if (g_strcmp0(handler_name, "execute_script") == 0)
	{
		*n_params = G_N_ELEMENTS(execute_script_params);
		return execute_script_params;
	}
	else if (g_strcmp0(handler_name, "subscribe") == 0)
	{
		*n_params = G_N_ELEMENTS(subscribe_params);
		return subscribe_params;
	}
	else if (g_strcmp0(handler_name, "unsubscribe") == 0)
	{
		*n_params = G_N_ELEMENTS(unsubscribe_params);
		return unsubscribe_params;
	}

	/* begin, commit, rollback: no params */
	*n_params = 0;
	return NULL;
}

static void
pod_db_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_db_module_handler_handle_event;
    iface->get_supported_handlers = pod_db_module_handler_get_supported_handlers;
    iface->get_handler_params     = pod_db_module_get_handler_params;
}

/* --- PodModule virtual method overrides --- */

static gboolean
pod_db_module_activate(PodModule *module)
{
    PodDbModule        *self  = POD_DB_MODULE(module);
    PodDbModulePrivate *priv  = pod_db_module_get_instance_private(self);
    PodDbModuleClass   *klass = POD_DB_MODULE_GET_CLASS(self);
    GError             *error = NULL;

    if (klass->db_open == NULL)
    {
        g_warning("PodDbModule: subclass does not implement db_open");
        return FALSE;
    }

    if (!klass->db_open(self, priv->connection_info, &error))
    {
        g_warning("PodDbModule: db_open failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }

    return TRUE;
}

static void
pod_db_module_deactivate(PodModule *module)
{
    PodDbModule      *self  = POD_DB_MODULE(module);
    PodDbModuleClass *klass = POD_DB_MODULE_GET_CLASS(self);

    if (klass->db_close != NULL)
        klass->db_close(self);
}

static const gchar *
pod_db_module_get_name(PodModule *module)
{
    (void)module;
    return "db";
}

static const gchar *
pod_db_module_get_description(PodModule *module)
{
    (void)module;
    return "Abstract database module";
}

/* --- GObject lifecycle --- */

static void
pod_db_module_dispose(GObject *object)
{
    PodDbModule        *self = POD_DB_MODULE(object);
    PodDbModulePrivate *priv = pod_db_module_get_instance_private(self);
    PodDbModuleClass   *klass = POD_DB_MODULE_GET_CLASS(self);

    /* Close the database connection if still open */
    if (klass->db_is_open != NULL && klass->db_is_open(self))
    {
        if (klass->db_close != NULL)
            klass->db_close(self);
    }

    priv->context = NULL;

    G_OBJECT_CLASS(pod_db_module_parent_class)->dispose(object);
}

static void
pod_db_module_finalize(GObject *object)
{
    PodDbModule        *self = POD_DB_MODULE(object);
    PodDbModulePrivate *priv = pod_db_module_get_instance_private(self);

    g_free(priv->connection_info);

    G_OBJECT_CLASS(pod_db_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_db_module_class_init(PodDbModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_db_module_dispose;
    object_class->finalize = pod_db_module_finalize;

    module_class->activate        = pod_db_module_activate;
    module_class->deactivate      = pod_db_module_deactivate;
    module_class->get_name        = pod_db_module_get_name;
    module_class->get_description = pod_db_module_get_description;

    /* All virtual methods default to NULL — subclasses override */
    klass->db_open        = NULL;
    klass->db_close       = NULL;
    klass->db_is_open     = NULL;
    klass->db_query       = NULL;
    klass->db_execute     = NULL;
    klass->db_begin       = NULL;
    klass->db_commit      = NULL;
    klass->db_rollback    = NULL;
    klass->db_subscribe   = NULL;
    klass->db_unsubscribe = NULL;
}

static void
pod_db_module_init(PodDbModule *self)
{
    PodDbModulePrivate *priv = pod_db_module_get_instance_private(self);

    priv->connection_info = NULL;
    priv->context         = NULL;
    priv->in_transaction  = FALSE;
}

/* --- Package-internal helpers for subclasses --- */

/**
 * pod_db_module_get_context:
 * @self: a #PodDbModule
 *
 * Retrieves the #GMainContext set during source start.
 * Used by subclasses to marshal callbacks to the main loop.
 *
 * Returns: (transfer none) (nullable): the #GMainContext
 */
GMainContext *
pod_db_module_get_context(PodDbModule *self)
{
    PodDbModulePrivate *priv;

    g_return_val_if_fail(POD_IS_DB_MODULE(self), NULL);

    priv = pod_db_module_get_instance_private(self);
    return priv->context;
}

/**
 * pod_db_module_set_connection_info:
 * @self: a #PodDbModule
 * @connection_info: (nullable): the connection string
 *
 * Sets the connection info stored in the base class private data.
 * Called by subclasses during configure().
 */
void
pod_db_module_set_connection_info(PodDbModule *self,
                                  const gchar *connection_info)
{
    PodDbModulePrivate *priv;

    g_return_if_fail(POD_IS_DB_MODULE(self));

    priv = pod_db_module_get_instance_private(self);
    g_free(priv->connection_info);
    priv->connection_info = g_strdup(connection_info);
}
