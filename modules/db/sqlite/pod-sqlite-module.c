/*
 * pod-sqlite-module.c - SQLite database module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete database module backed by SQLite3. Overrides the
 * PodDbModule virtual methods to provide file-based SQL storage
 * with WAL mode, foreign key enforcement, and change tracking
 * via sqlite3_update_hook().
 */

#include <podomation.h>
#include <sqlite3.h>

#include "pod-sqlite-module.h"

/**
 * SECTION:pod-sqlite-module
 * @title: PodSqliteModule
 * @short_description: SQLite database module
 *
 * #PodSqliteModule is a concrete database module backed by SQLite3.
 * It supports query, execute, transactions, PRAGMA management,
 * ATTACH/DETACH, online backup, and change notification via
 * sqlite3_update_hook().
 */

/* --- Forward declarations --- */

static void pod_sqlite_module_event_handler_init(PodEventHandlerInterface *iface);

/* --- Change notification payload (marshalled to main loop) --- */

typedef struct
{
    PodSqliteModule *self;
    gchar           *table;
    gchar           *operation;
    gint64           rowid;
} SqliteChangeData;

static void
sqlite_change_data_free(gpointer data)
{
    SqliteChangeData *cd = data;

    g_free(cd->table);
    g_free(cd->operation);
    g_slice_free(SqliteChangeData, cd);
}

/* --- Instance struct --- */

struct _PodSqliteModule
{
    PodDbModule   parent_instance;

    sqlite3      *db;
    gchar        *db_path;
    gboolean      wal_mode;
    guint         busy_timeout_ms;
    gboolean      foreign_keys;
    GHashTable   *watched_tables;   /* set of table names (element-type utf8) */
};

/*
 * Register as a final type that re-implements PodEventHandler to extend
 * the base class handler with SQLite-specific events (pragma, table_info,
 * attach, detach, backup).
 */
G_DEFINE_TYPE_EXTENDED(PodSqliteModule, pod_sqlite_module, POD_TYPE_DB_MODULE,
    G_TYPE_FLAG_FINAL,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_sqlite_module_event_handler_init))

/* --- Error domain --- */

#define POD_SQLITE_ERROR (pod_sqlite_error_quark())

static GQuark
pod_sqlite_error_quark(void)
{
    return g_quark_from_static_string("pod-sqlite-error");
}

/* --- sqlite3_update_hook callback --- */

static const gchar *
operation_name(int op)
{
    switch (op)
    {
    case SQLITE_INSERT: return "INSERT";
    case SQLITE_UPDATE: return "UPDATE";
    case SQLITE_DELETE: return "DELETE";
    default:            return "UNKNOWN";
    }
}

static gboolean
emit_change_idle(gpointer user_data)
{
    SqliteChangeData *cd = user_data;
    GVariantBuilder   builder;
    GVariant         *event_data;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "table",
                          pod_variant_new_string_lossy(cd->table));
    g_variant_builder_add(&builder, "{sv}", "operation",
                          pod_variant_new_string_lossy(cd->operation));
    g_variant_builder_add(&builder, "{sv}", "rowid",
                          g_variant_new_int64(cd->rowid));

    event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_signal_emit_by_name(cd->self, "event-fired", "on_change", event_data);
    g_variant_unref(event_data);

    return G_SOURCE_REMOVE;
}

static void
on_sqlite_update(void       *user_data,
                 int         op,
                 const char *db_name,
                 const char *table_name,
                 sqlite3_int64 rowid)
{
    PodSqliteModule  *self = POD_SQLITE_MODULE(user_data);
    GMainContext     *ctx;
    SqliteChangeData *cd;
    GSource          *idle;

    (void)db_name;

    /* Only emit if this table is being watched */
    if (self->watched_tables == NULL ||
        !g_hash_table_contains(self->watched_tables, table_name))
    {
        return;
    }

    ctx = pod_db_module_get_context(POD_DB_MODULE(self));
    if (ctx == NULL)
        return;

    cd = g_slice_new0(SqliteChangeData);
    cd->self      = self;
    cd->table     = g_strdup(table_name);
    cd->operation = g_strdup(operation_name(op));
    cd->rowid     = rowid;

    idle = g_idle_source_new();
    g_source_set_callback(idle, emit_change_idle, cd, sqlite_change_data_free);
    g_source_attach(idle, ctx);
    g_source_unref(idle);
}

/* --- Helper: execute simple SQL --- */

static gboolean
exec_simple(sqlite3     *db,
            const gchar *sql,
            GError     **error)
{
    char *errmsg = NULL;
    int   rc;

    rc = sqlite3_exec(db, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK)
    {
        g_set_error(error, POD_SQLITE_ERROR, rc,
                    "%s", errmsg != NULL ? errmsg : sqlite3_errmsg(db));
        sqlite3_free(errmsg);
        return FALSE;
    }
    return TRUE;
}

/* --- PodDbModule virtual method overrides --- */

static gboolean
pod_sqlite_module_db_open(PodDbModule  *module,
                          const gchar  *connection_info,
                          GError      **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);
    const gchar     *path;
    int              rc;

    path = (self->db_path != NULL) ? self->db_path : connection_info;
    if (path == NULL)
    {
        g_warning("Podomation: db_path is NULL; cannot activate SQLite module");
        return FALSE;
    }

    rc = sqlite3_open_v2(path, &self->db,
                         SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                         NULL);
    if (rc != SQLITE_OK)
    {
        g_set_error(error, POD_SQLITE_ERROR, rc,
                    "Failed to open database '%s': %s",
                    path, self->db != NULL ? sqlite3_errmsg(self->db) : "unknown error");
        if (self->db != NULL)
        {
            sqlite3_close_v2(self->db);
            self->db = NULL;
        }
        return FALSE;
    }

    /* Apply PRAGMAs */
    if (self->wal_mode)
    {
        if (!exec_simple(self->db, "PRAGMA journal_mode=WAL;", error))
        {
            sqlite3_close_v2(self->db);
            self->db = NULL;
            return FALSE;
        }
    }

    if (self->foreign_keys)
    {
        if (!exec_simple(self->db, "PRAGMA foreign_keys=ON;", error))
        {
            sqlite3_close_v2(self->db);
            self->db = NULL;
            return FALSE;
        }
    }

    if (self->busy_timeout_ms > 0)
        sqlite3_busy_timeout(self->db, (int)self->busy_timeout_ms);

    /* Install update hook for change tracking */
    sqlite3_update_hook(self->db, on_sqlite_update, self);

    return TRUE;
}

/*
 * sqlite3_close_v2(), never sqlite3_close().
 *
 * The plain form refuses with SQLITE_BUSY when any prepared statement,
 * BLOB handle or backup is still outstanding, and leaves the connection
 * fully open and usable -- verifiably: an sqlite3_exec() straight after
 * a refused close still returns SQLITE_OK. Every call site here then set
 * the handle to NULL regardless, so the refusal was discarded along with
 * the only pointer to the connection: the file stays locked and the
 * memory is gone for the life of the process. The _v2 form marks the
 * connection a zombie and frees it when the last statement is
 * finalised, which is the behaviour every one of these sites assumed it
 * already had.
 */
static void
pod_sqlite_module_db_close(PodDbModule *module)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    if (self->db != NULL)
    {
        sqlite3_update_hook(self->db, NULL, NULL);
        sqlite3_close_v2(self->db);
        self->db = NULL;
    }
}

static gboolean
pod_sqlite_module_db_is_open(PodDbModule *module)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    return (self->db != NULL);
}

static GVariant *
pod_sqlite_module_db_query(PodDbModule  *module,
                           const gchar  *sql,
                           GVariant     *params,
                           GError      **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);
    sqlite3_stmt    *stmt = NULL;
    int              rc;
    GVariantBuilder  rows_builder;
    gint             n_cols;

    (void)params;

    if (self->db == NULL)
    {
        g_set_error_literal(error, POD_SQLITE_ERROR, 0, "database not open");
        return NULL;
    }

    rc = sqlite3_prepare_v2(self->db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK)
    {
        g_set_error(error, POD_SQLITE_ERROR, rc,
                    "prepare failed: %s", sqlite3_errmsg(self->db));
        return NULL;
    }

    n_cols = sqlite3_column_count(stmt);
    g_variant_builder_init(&rows_builder, G_VARIANT_TYPE("av"));

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
    {
        GVariantBuilder row_builder;
        gint i;

        g_variant_builder_init(&row_builder, G_VARIANT_TYPE("a{sv}"));

        for (i = 0; i < n_cols; i++)
        {
            const char *col_name = sqlite3_column_name(stmt, i);
            int         col_type = sqlite3_column_type(stmt, i);

            switch (col_type)
            {
            case SQLITE_INTEGER:
                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      g_variant_new_int64(sqlite3_column_int64(stmt, i)));
                break;
            case SQLITE_FLOAT:
                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      g_variant_new_double(sqlite3_column_double(stmt, i)));
                break;
            case SQLITE_TEXT:
                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      pod_variant_new_string_lossy((const gchar *)sqlite3_column_text(stmt, i)));
                break;
            case SQLITE_BLOB:
            {
                const void *blob = sqlite3_column_blob(stmt, i);
                int         blob_size = sqlite3_column_bytes(stmt, i);

                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
                                                                blob, (gsize)blob_size, 1));
                break;
            }
            case SQLITE_NULL:
            default:
                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      g_variant_new_maybe(G_VARIANT_TYPE_STRING, NULL));
                break;
            }
        }

        g_variant_builder_add(&rows_builder, "v",
                              g_variant_builder_end(&row_builder));
    }

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE)
    {
        g_set_error(error, POD_SQLITE_ERROR, rc,
                    "query step failed: %s", sqlite3_errmsg(self->db));
        g_variant_unref(g_variant_ref_sink(g_variant_builder_end(&rows_builder)));
        return NULL;
    }

    return g_variant_builder_end(&rows_builder);
}

static gboolean
pod_sqlite_module_db_execute(PodDbModule  *module,
                             const gchar  *sql,
                             GVariant     *params,
                             gint         *affected_rows,
                             GError      **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    (void)params;

    if (self->db == NULL)
    {
        g_set_error_literal(error, POD_SQLITE_ERROR, 0, "database not open");
        return FALSE;
    }

    if (!exec_simple(self->db, sql, error))
        return FALSE;

    if (affected_rows != NULL)
        *affected_rows = sqlite3_changes(self->db);

    return TRUE;
}

static gboolean
pod_sqlite_module_db_begin(PodDbModule *module, GError **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    return exec_simple(self->db, "BEGIN;", error);
}

static gboolean
pod_sqlite_module_db_commit(PodDbModule *module, GError **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    return exec_simple(self->db, "COMMIT;", error);
}

static gboolean
pod_sqlite_module_db_rollback(PodDbModule *module, GError **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    return exec_simple(self->db, "ROLLBACK;", error);
}

static gboolean
pod_sqlite_module_db_subscribe(PodDbModule  *module,
                               const gchar  *channel,
                               GError      **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    (void)error;

    if (self->watched_tables == NULL)
    {
        self->watched_tables = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                      g_free, NULL);
    }

    g_hash_table_add(self->watched_tables, g_strdup(channel));
    return TRUE;
}

static gboolean
pod_sqlite_module_db_unsubscribe(PodDbModule  *module,
                                 const gchar  *channel,
                                 GError      **error)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);

    (void)error;

    if (self->watched_tables != NULL)
        g_hash_table_remove(self->watched_tables, channel);

    return TRUE;
}

/* --- SQLite-specific handler events --- */

static gboolean
handle_pragma(PodSqliteModule  *self,
              const gchar      *event_name,
              GVariant         *params,
              GVariant        **result)
{
    PodEventHandler *eh    = POD_EVENT_HANDLER(self);
    const gchar     *name  = NULL;
    const gchar     *value = NULL;

    name  = pod_params_lookup_string(eh, event_name, params, "name");
    value = pod_params_lookup_string(eh, event_name, params, "value");

    if (name == NULL)
    {
        g_warning("PodSqliteModule: pragma event missing 'name' parameter");
        return FALSE;
    }

    if (value != NULL)
    {
        g_autofree gchar *sql = g_strdup_printf("PRAGMA %s = %s;", name, value);
        GError *error = NULL;

        if (!exec_simple(self->db, sql, &error))
        {
            g_warning("PodSqliteModule: PRAGMA %s = %s failed: %s",
                      name, value, error->message);
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            *result = g_variant_builder_end(&rb);
        }
    }
    else
    {
        g_autofree gchar *sql = g_strdup_printf("PRAGMA %s;", name);
        GVariant *rows;
        GError   *error = NULL;

        rows = pod_sqlite_module_db_query(POD_DB_MODULE(self), sql, NULL, &error);
        if (rows == NULL)
        {
            g_warning("PodSqliteModule: PRAGMA %s query failed: %s",
                      name, error != NULL ? error->message : "unknown");
            g_clear_error(&error);
            return FALSE;
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "success",
                                  g_variant_new_boolean(TRUE));
            g_variant_builder_add(&rb, "{sv}", "rows", rows);
            *result = g_variant_builder_end(&rb);
        }
        else
        {
            g_variant_unref(rows);
        }
    }

    return TRUE;
}

static gboolean
handle_table_info(PodSqliteModule  *self,
                  const gchar      *event_name,
                  GVariant         *params,
                  GVariant        **result)
{
    const gchar *table = NULL;
    g_autofree gchar *sql = NULL;
    GVariant *rows;
    GError   *error = NULL;

    table = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                     params, "table");

    if (table == NULL)
    {
        g_warning("PodSqliteModule: table_info event missing 'table' parameter");
        return FALSE;
    }

    sql = g_strdup_printf("PRAGMA table_info(%s);", table);
    rows = pod_sqlite_module_db_query(POD_DB_MODULE(self), sql, NULL, &error);
    if (rows == NULL)
    {
        g_warning("PodSqliteModule: table_info failed: %s",
                  error != NULL ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "columns", rows);
        *result = g_variant_builder_end(&rb);
    }
    else
    {
        g_variant_unref(rows);
    }

    return TRUE;
}

static gboolean
handle_attach(PodSqliteModule  *self,
              const gchar      *event_name,
              GVariant         *params,
              GVariant        **result)
{
    const gchar *path = NULL;
    const gchar *name = NULL;
    g_autofree gchar *sql = NULL;
    GError *error = NULL;

    path = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "path");
    name = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "name");

    if (path == NULL || name == NULL)
    {
        g_warning("PodSqliteModule: attach event missing 'path' or 'name' parameter");
        return FALSE;
    }

    sql = g_strdup_printf("ATTACH DATABASE '%s' AS %s;", path, name);
    if (!exec_simple(self->db, sql, &error))
    {
        g_warning("PodSqliteModule: attach failed: %s", error->message);
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static gboolean
handle_detach(PodSqliteModule  *self,
              const gchar      *event_name,
              GVariant         *params,
              GVariant        **result)
{
    const gchar *name = NULL;
    g_autofree gchar *sql = NULL;
    GError *error = NULL;

    name = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "name");

    if (name == NULL)
    {
        g_warning("PodSqliteModule: detach event missing 'name' parameter");
        return FALSE;
    }

    sql = g_strdup_printf("DETACH DATABASE %s;", name);
    if (!exec_simple(self->db, sql, &error))
    {
        g_warning("PodSqliteModule: detach failed: %s", error->message);
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static gboolean
handle_backup(PodSqliteModule  *self,
              const gchar      *event_name,
              GVariant         *params,
              GVariant        **result)
{
    const gchar     *dest_path = NULL;
    sqlite3         *dest_db   = NULL;
    sqlite3_backup  *backup    = NULL;
    int              rc;

    dest_path = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                         params, "path");

    if (dest_path == NULL)
    {
        g_warning("PodSqliteModule: backup event missing 'path' parameter");
        return FALSE;
    }

    rc = sqlite3_open(dest_path, &dest_db);
    if (rc != SQLITE_OK)
    {
        g_warning("PodSqliteModule: cannot open backup destination '%s': %s",
                  dest_path, sqlite3_errmsg(dest_db));
        sqlite3_close_v2(dest_db);
        return FALSE;
    }

    backup = sqlite3_backup_init(dest_db, "main", self->db, "main");
    if (backup == NULL)
    {
        g_warning("PodSqliteModule: backup init failed: %s",
                  sqlite3_errmsg(dest_db));
        sqlite3_close_v2(dest_db);
        return FALSE;
    }

    rc = sqlite3_backup_step(backup, -1);
    sqlite3_backup_finish(backup);
    sqlite3_close_v2(dest_db);

    if (rc != SQLITE_DONE)
    {
        g_warning("PodSqliteModule: backup step failed with rc=%d", rc);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "destination",
                              pod_variant_new_string_lossy(dest_path));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- PodEventHandler interface override --- */

/*
 * Store the parent (PodDbModule) handler iface for chaining.
 * This lets us handle SQLite-specific events first, then delegate
 * standard events (query, execute, begin, commit, rollback, etc.)
 * to the base class.
 */
static PodEventHandlerInterface *sqlite_parent_handler_iface = NULL;

static gboolean
pod_sqlite_module_handle_event(PodEventHandler  *handler,
                               const gchar      *event_name,
                               GVariant         *event_data,
                               GVariant         *params,
                               GVariant        **result)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(handler);

    if (result != NULL)
        *result = NULL;

    /* SQLite-specific events */
    if (g_strcmp0(event_name, "pragma") == 0)
        return handle_pragma(self, event_name, params, result);

    if (g_strcmp0(event_name, "table_info") == 0)
        return handle_table_info(self, event_name, params, result);

    if (g_strcmp0(event_name, "attach") == 0)
        return handle_attach(self, event_name, params, result);

    if (g_strcmp0(event_name, "detach") == 0)
        return handle_detach(self, event_name, params, result);

    if (g_strcmp0(event_name, "backup") == 0)
        return handle_backup(self, event_name, params, result);

    /* Chain to base class handler for standard events */
    if (sqlite_parent_handler_iface != NULL &&
        sqlite_parent_handler_iface->handle_event != NULL)
    {
        return sqlite_parent_handler_iface->handle_event(handler, event_name,
                                                          event_data, params, result);
    }

    return FALSE;
}

static const gchar *sqlite_handler_events[] = {
    "query", "execute", "execute_script",
    "begin", "commit", "rollback",
    "subscribe", "unsubscribe",
    "pragma", "table_info", "attach", "detach", "backup",
    NULL
};

static const gchar *const *
pod_sqlite_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return sqlite_handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_sqlite_module_get_handler_params(PodEventHandler *self,
                                     const gchar     *handler_name,
                                     guint           *n_params)
{
	static const PodHandlerParamInfo pragma_params[] = {
		{ "name", "string", "PRAGMA name to query or set", TRUE },
		{ "value", "string", "Value to set (omit to query current value)", FALSE }
	};
	static const PodHandlerParamInfo table_info_params[] = {
		{ "table", "string", "Table name to inspect", TRUE }
	};
	static const PodHandlerParamInfo attach_params[] = {
		{ "path", "string", "Path to the SQLite database file to attach", TRUE },
		{ "name", "string", "Schema name for the attached database", TRUE }
	};
	static const PodHandlerParamInfo detach_params[] = {
		{ "name", "string", "Schema name of the attached database to detach", TRUE }
	};
	static const PodHandlerParamInfo backup_params[] = {
		{ "path", "string", "Destination file path for the backup", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "pragma") == 0)
	{
		*n_params = G_N_ELEMENTS(pragma_params);
		return pragma_params;
	}
	else if (g_strcmp0(handler_name, "table_info") == 0)
	{
		*n_params = G_N_ELEMENTS(table_info_params);
		return table_info_params;
	}
	else if (g_strcmp0(handler_name, "attach") == 0)
	{
		*n_params = G_N_ELEMENTS(attach_params);
		return attach_params;
	}
	else if (g_strcmp0(handler_name, "detach") == 0)
	{
		*n_params = G_N_ELEMENTS(detach_params);
		return detach_params;
	}
	else if (g_strcmp0(handler_name, "backup") == 0)
	{
		*n_params = G_N_ELEMENTS(backup_params);
		return backup_params;
	}

	/* Chain to base class for inherited handlers */
	if (sqlite_parent_handler_iface != NULL &&
	    sqlite_parent_handler_iface->get_handler_params != NULL)
	{
		return sqlite_parent_handler_iface->get_handler_params(
			self, handler_name, n_params);
	}

	*n_params = 0;
	return NULL;
}

static void
pod_sqlite_module_event_handler_init(PodEventHandlerInterface *iface)
{
    sqlite_parent_handler_iface = g_type_interface_peek_parent(iface);

    iface->handle_event           = pod_sqlite_module_handle_event;
    iface->get_supported_handlers = pod_sqlite_module_get_supported_handlers;
    iface->get_handler_params     = pod_sqlite_module_get_handler_params;
}

/* --- PodModule::configure --- */

static void
pod_sqlite_module_configure(PodModule *module, gpointer config)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);
    PodConfig       *cfg;
    PodSqliteConfig *sqlite_cfg;

    if (config == NULL)
        return;

    cfg        = POD_CONFIG(config);
    sqlite_cfg = &cfg->modules.db_sqlite;

    g_free(self->db_path);
    self->db_path         = g_strdup(sqlite_cfg->db_path);
    self->wal_mode        = sqlite_cfg->wal_mode;
    self->busy_timeout_ms = sqlite_cfg->busy_timeout_ms;
    self->foreign_keys    = sqlite_cfg->foreign_keys;

    pod_db_module_set_connection_info(POD_DB_MODULE(self), self->db_path);
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_sqlite_module_get_name(PodModule *module)
{
    (void)module;
    return "db_sqlite";
}

static const gchar *
pod_sqlite_module_get_description(PodModule *module)
{
    (void)module;
    return "SQLite database module with WAL support and change tracking";
}

static const gchar *
pod_sqlite_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  db_sqlite:\n"
        "    enabled: false\n"
        "    db_path: \"\"\n";
}

static const gchar *
pod_sqlite_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  db_sqlite:\n"
        "    enabled: false\n"
        "    db_path: \"\"                  # Path to SQLite database file\n"
        "    wal_mode: true               # Enable WAL journal mode\n"
        "    busy_timeout_ms: 5000        # Busy timeout in milliseconds\n"
        "    foreign_keys: true           # Enable foreign key constraints\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([db_path])        Create a SQLite database instance\n"
        "    db_path (string, optional): Path to SQLite database file.\n"
        "      Default: uses module-level db_path config.\n"
        "\n"
        "EVENTS (source, inherited from PodDbModule)\n"
        "  on_change          Row changed via SQLite update hook\n"
        "    Data: table (string), operation (string — INSERT/UPDATE/DELETE),\n"
        "          rowid (int64)\n"
        "\n"
        "HANDLERS (inherited from PodDbModule)\n"
        "  query              Execute a SELECT query\n"
        "    Params: sql (string, required)\n"
        "\n"
        "  execute            Execute a non-SELECT statement\n"
        "    Params: sql (string, required)\n"
        "\n"
        "  execute_script     Execute multiple SQL statements\n"
        "    Params: sql (string, required)\n"
        "\n"
        "  begin              Begin a transaction\n"
        "    Params: none\n"
        "\n"
        "  commit             Commit current transaction\n"
        "    Params: none\n"
        "\n"
        "  rollback           Rollback current transaction\n"
        "    Params: none\n"
        "\n"
        "  subscribe          Watch a table for changes\n"
        "    Params: table (string, required)\n"
        "\n"
        "  unsubscribe        Stop watching a table\n"
        "    Params: table (string, required)\n"
        "\n"
        "HANDLERS (sqlite-specific)\n"
        "  pragma             Set or query a PRAGMA\n"
        "    Params: name (string, required), value (string, optional)\n"
        "\n"
        "  table_info         Get column info for a table\n"
        "    Params: table (string, required)\n"
        "\n"
        "  attach             Attach another database file\n"
        "    Params: path (string, required), name (string, required)\n"
        "\n"
        "  detach             Detach an attached database\n"
        "    Params: name (string, required)\n"
        "\n"
        "  backup             Backup the database to a file\n"
        "    Params: path (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Log events to SQLite\n"
        "  pod inbox = gotify->new();\n"
        "  pod db = db_sqlite->new(\"/data/myapp.db\");\n"
        "  inbox->on_message\n"
        "    => db_sqlite->execute(\"INSERT INTO logs (msg) VALUES ($1)\");\n"
        "\n"
        "  # React to table changes\n"
        "  db->on_change\n"
        "    => gotify->send_message(\"{table}\", \"title: DB Changed\", \"priority: 3\");\n"
        "\n"
        "  # Periodic backup\n"
        "  pod backup_timer = timer_event->new(3600000);\n"
        "  backup_timer->on_tick => db_sqlite->backup(\"/backup/app.db\");\n"
        "\n"
        "NOTES\n"
        "  - Uses SQLite3 C API directly, not through a wrapper.\n"
        "  - WAL mode is recommended for concurrent read/write access.\n"
        "  - on_change uses sqlite3_update_hook for real-time notifications.\n"
        "  - Constructor arg overrides db_path:\n"
        "    db_sqlite->new(\"/data/myapp.db\")\n"
        "  - subscribe/unsubscribe control which tables emit on_change.\n";
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo sqlite_constructor_params[] = {
    {
        "db_path",
        "string",
        "Path to SQLite database file. Default: module-level db_path config.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_sqlite_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(sqlite_constructor_params);
    return sqlite_constructor_params;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_sqlite_module_create_instance(PodModule   *module,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(module);
    PodSqliteModule *instance;

    (void)constructor_name;

    instance = g_object_new(POD_TYPE_SQLITE_MODULE, NULL);

    instance->db_path         = g_strdup(self->db_path);
    instance->wal_mode        = self->wal_mode;
    instance->busy_timeout_ms = self->busy_timeout_ms;
    instance->foreign_keys    = self->foreign_keys;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *path = g_ptr_array_index(constructor_args, 0);

        g_free(instance->db_path);
        instance->db_path = g_strdup(path);
    }

    pod_db_module_set_connection_info(POD_DB_MODULE(instance), instance->db_path);

    return POD_MODULE(instance);
}

/* --- GObject lifecycle --- */

static void
pod_sqlite_module_finalize(GObject *object)
{
    PodSqliteModule *self = POD_SQLITE_MODULE(object);

    if (self->db != NULL)
    {
        sqlite3_update_hook(self->db, NULL, NULL);
        sqlite3_close_v2(self->db);
        self->db = NULL;
    }

    g_free(self->db_path);
    g_clear_pointer(&self->watched_tables, g_hash_table_unref);

    G_OBJECT_CLASS(pod_sqlite_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_sqlite_module_class_init(PodSqliteModuleClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass   *module_class = POD_MODULE_CLASS(klass);
    PodDbModuleClass *db_class     = POD_DB_MODULE_CLASS(klass);

    object_class->finalize = pod_sqlite_module_finalize;

    module_class->configure       = pod_sqlite_module_configure;
    module_class->get_name        = pod_sqlite_module_get_name;
    module_class->get_description    = pod_sqlite_module_get_description;
    module_class->get_config_example = pod_sqlite_module_get_config_example;
    module_class->get_help           = pod_sqlite_module_get_help;
    module_class->create_instance         = pod_sqlite_module_create_instance;
    module_class->get_constructor_params  = pod_sqlite_module_get_constructor_params;

    db_class->db_open        = pod_sqlite_module_db_open;
    db_class->db_close       = pod_sqlite_module_db_close;
    db_class->db_is_open     = pod_sqlite_module_db_is_open;
    db_class->db_query       = pod_sqlite_module_db_query;
    db_class->db_execute     = pod_sqlite_module_db_execute;
    db_class->db_begin       = pod_sqlite_module_db_begin;
    db_class->db_commit      = pod_sqlite_module_db_commit;
    db_class->db_rollback    = pod_sqlite_module_db_rollback;
    db_class->db_subscribe   = pod_sqlite_module_db_subscribe;
    db_class->db_unsubscribe = pod_sqlite_module_db_unsubscribe;
}

static void
pod_sqlite_module_init(PodSqliteModule *self)
{
    self->db              = NULL;
    self->db_path         = NULL;
    self->wal_mode        = TRUE;
    self->busy_timeout_ms = 5000;
    self->foreign_keys    = TRUE;
    self->watched_tables  = NULL;
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_SQLITE_MODULE;
}
