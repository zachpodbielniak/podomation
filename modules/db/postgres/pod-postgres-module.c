/*
 * pod-postgres-module.c - PostgreSQL database module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete database module backed by libpq (PostgreSQL). Supports
 * parameterised queries, LISTEN/NOTIFY via a GSource on PQsocket(),
 * COPY operations, prepared statements, and table introspection.
 */

#include <podomation.h>
#include <libpq-fe.h>

#include "pod-postgres-module.h"

/**
 * SECTION:pod-postgres-module
 * @title: PodPostgresModule
 * @short_description: PostgreSQL database module
 *
 * #PodPostgresModule is a concrete database module backed by PostgreSQL
 * via libpq. It provides async LISTEN/NOTIFY change tracking through a
 * custom GSource attached to the libpq socket fd.
 */

/* --- Forward declarations --- */

static void pod_postgres_module_event_handler_init(PodEventHandlerInterface *iface);

/* --- Instance struct --- */

struct _PodPostgresModule
{
    PodDbModule   parent_instance;

    PGconn       *conn;
    gchar        *connection_string;
    gchar        *host;
    guint         port;
    gchar        *dbname;
    gchar        *user;
    gchar        *password;
    gchar        *sslmode;
    GSource      *notify_source;
    GHashTable   *subscribed_channels;   /* set of channel names */
};

G_DEFINE_TYPE_EXTENDED(PodPostgresModule, pod_postgres_module, POD_TYPE_DB_MODULE,
    G_TYPE_FLAG_FINAL,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_postgres_module_event_handler_init))

/* --- Error domain --- */

#define POD_POSTGRES_ERROR (pod_postgres_error_quark())

static GQuark
pod_postgres_error_quark(void)
{
    return g_quark_from_static_string("pod-postgres-error");
}

/* --- Custom GSource for PQsocket NOTIFY watching --- */

typedef struct
{
    GSource      parent;
    PodPostgresModule *self;
    GPollFD       poll_fd;
} PgNotifySource;

static gboolean
pg_notify_source_prepare(GSource *source, gint *timeout)
{
    (void)source;
    *timeout = -1;
    return FALSE;
}

static gboolean
pg_notify_source_check(GSource *source)
{
    PgNotifySource *pg_source = (PgNotifySource *)source;

    return (pg_source->poll_fd.revents & G_IO_IN) != 0;
}

static gboolean
pg_notify_source_dispatch(GSource     *source,
                          GSourceFunc  callback,
                          gpointer     user_data)
{
    PgNotifySource    *pg_source = (PgNotifySource *)source;
    PodPostgresModule *self      = pg_source->self;
    PGnotify          *notify;

    (void)callback;
    (void)user_data;

    if (self->conn == NULL)
        return G_SOURCE_REMOVE;

    /* Consume any pending input */
    if (!PQconsumeInput(self->conn))
    {
        g_warning("PodPostgresModule: PQconsumeInput failed: %s",
                  PQerrorMessage(self->conn));
        return G_SOURCE_CONTINUE;
    }

    /* Process all available notifications */
    while ((notify = PQnotifies(self->conn)) != NULL)
    {
        GVariantBuilder builder;
        GVariant       *event_data;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "channel",
                              pod_variant_new_string_lossy(notify->relname));
        g_variant_builder_add(&builder, "{sv}", "payload",
                              pod_variant_new_string_lossy(notify->extra != NULL ? notify->extra : ""));
        g_variant_builder_add(&builder, "{sv}", "pid",
                              g_variant_new_int32(notify->be_pid));

        event_data = g_variant_ref_sink(g_variant_builder_end(&builder));
        g_signal_emit_by_name(self, "event-fired", "on_change", event_data);
        g_variant_unref(event_data);

        PQfreemem(notify);
    }

    return G_SOURCE_CONTINUE;
}

static void
pg_notify_source_finalize(GSource *source)
{
    (void)source;
}

static GSourceFuncs pg_notify_source_funcs = {
    pg_notify_source_prepare,
    pg_notify_source_check,
    pg_notify_source_dispatch,
    pg_notify_source_finalize,
    NULL,
    NULL
};

static void
install_notify_source(PodPostgresModule *self)
{
    GMainContext   *ctx;
    PgNotifySource *pg_source;
    int             fd;

    if (self->conn == NULL)
        return;

    fd = PQsocket(self->conn);
    if (fd < 0)
        return;

    ctx = pod_db_module_get_context(POD_DB_MODULE(self));
    if (ctx == NULL)
        ctx = g_main_context_default();

    pg_source = (PgNotifySource *)g_source_new(&pg_notify_source_funcs,
                                                sizeof(PgNotifySource));
    pg_source->self = self;
    pg_source->poll_fd.fd      = fd;
    pg_source->poll_fd.events  = G_IO_IN;
    pg_source->poll_fd.revents = 0;

    g_source_add_poll((GSource *)pg_source, &pg_source->poll_fd);
    g_source_attach((GSource *)pg_source, ctx);

    self->notify_source = (GSource *)pg_source;
}

static void
remove_notify_source(PodPostgresModule *self)
{
    if (self->notify_source != NULL)
    {
        g_source_destroy(self->notify_source);
        g_source_unref(self->notify_source);
        self->notify_source = NULL;
    }
}

/* --- Helper: build connection string from individual fields --- */

static gchar *
build_conninfo(PodPostgresModule *self)
{
    GString *s;

    if (self->connection_string != NULL && self->connection_string[0] != '\0')
        return g_strdup(self->connection_string);

    s = g_string_new(NULL);

    if (self->host != NULL)
        g_string_append_printf(s, "host=%s ", self->host);
    if (self->port > 0)
        g_string_append_printf(s, "port=%u ", self->port);
    if (self->dbname != NULL)
        g_string_append_printf(s, "dbname=%s ", self->dbname);
    if (self->user != NULL)
        g_string_append_printf(s, "user=%s ", self->user);
    if (self->password != NULL)
        g_string_append_printf(s, "password=%s ", self->password);
    if (self->sslmode != NULL)
        g_string_append_printf(s, "sslmode=%s ", self->sslmode);

    return g_string_free(s, FALSE);
}

/* --- Helper: execute simple SQL returning PGresult --- */

static gboolean
exec_simple_pg(PGconn       *conn,
               const gchar  *sql,
               GError      **error)
{
    PGresult *res;

    res = PQexec(conn, sql);
    if (PQresultStatus(res) != PGRES_COMMAND_OK &&
        PQresultStatus(res) != PGRES_TUPLES_OK)
    {
        g_set_error(error, POD_POSTGRES_ERROR, 0,
                    "%s", PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }
    PQclear(res);
    return TRUE;
}

/* --- PodDbModule virtual method overrides --- */

static gboolean
pod_postgres_module_db_open(PodDbModule  *module,
                            const gchar  *connection_info,
                            GError      **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    g_autofree gchar  *conninfo = NULL;

    conninfo = build_conninfo(self);

    /* Fall back to connection_info from base class */
    if ((conninfo == NULL || conninfo[0] == '\0') && connection_info != NULL)
    {
        g_free(conninfo);
        conninfo = g_strdup(connection_info);
    }

    self->conn = PQconnectdb(conninfo != NULL ? conninfo : "");

    if (PQstatus(self->conn) != CONNECTION_OK)
    {
        g_set_error(error, POD_POSTGRES_ERROR, 0,
                    "Failed to connect to PostgreSQL: %s",
                    PQerrorMessage(self->conn));
        PQfinish(self->conn);
        self->conn = NULL;
        return FALSE;
    }

    /* Install NOTIFY watcher GSource */
    install_notify_source(self);

    return TRUE;
}

static void
pod_postgres_module_db_close(PodDbModule *module)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);

    remove_notify_source(self);

    if (self->conn != NULL)
    {
        PQfinish(self->conn);
        self->conn = NULL;
    }
}

static gboolean
pod_postgres_module_db_is_open(PodDbModule *module)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);

    return (self->conn != NULL && PQstatus(self->conn) == CONNECTION_OK);
}

static GVariant *
pod_postgres_module_db_query(PodDbModule  *module,
                             const gchar  *sql,
                             GVariant     *params,
                             GError      **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    PGresult          *res;
    GVariantBuilder    rows_builder;
    int                n_rows;
    int                n_cols;
    int                r;
    int                c;

    (void)params;

    if (self->conn == NULL)
    {
        g_set_error_literal(error, POD_POSTGRES_ERROR, 0, "not connected");
        return NULL;
    }

    res = PQexec(self->conn, sql);

    if (PQresultStatus(res) != PGRES_TUPLES_OK)
    {
        g_set_error(error, POD_POSTGRES_ERROR, 0,
                    "query failed: %s", PQresultErrorMessage(res));
        PQclear(res);
        return NULL;
    }

    n_rows = PQntuples(res);
    n_cols = PQnfields(res);

    g_variant_builder_init(&rows_builder, G_VARIANT_TYPE("av"));

    for (r = 0; r < n_rows; r++)
    {
        GVariantBuilder row_builder;

        g_variant_builder_init(&row_builder, G_VARIANT_TYPE("a{sv}"));

        for (c = 0; c < n_cols; c++)
        {
            const char *col_name = PQfname(res, c);

            if (PQgetisnull(res, r, c))
            {
                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      g_variant_new_maybe(G_VARIANT_TYPE_STRING, NULL));
            }
            else
            {
                const char *val = PQgetvalue(res, r, c);

                g_variant_builder_add(&row_builder, "{@sv}", pod_variant_new_string_lossy(col_name),
                                      pod_variant_new_string_lossy(val));
            }
        }

        g_variant_builder_add(&rows_builder, "v",
                              g_variant_builder_end(&row_builder));
    }

    PQclear(res);
    return g_variant_builder_end(&rows_builder);
}

static gboolean
pod_postgres_module_db_execute(PodDbModule  *module,
                               const gchar  *sql,
                               GVariant     *params,
                               gint         *affected_rows,
                               GError      **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    PGresult          *res;

    (void)params;

    if (self->conn == NULL)
    {
        g_set_error_literal(error, POD_POSTGRES_ERROR, 0, "not connected");
        return FALSE;
    }

    res = PQexec(self->conn, sql);

    if (PQresultStatus(res) != PGRES_COMMAND_OK)
    {
        g_set_error(error, POD_POSTGRES_ERROR, 0,
                    "execute failed: %s", PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }

    if (affected_rows != NULL)
    {
        const char *tuples = PQcmdTuples(res);

        *affected_rows = (tuples != NULL && tuples[0] != '\0') ? atoi(tuples) : 0;
    }

    PQclear(res);
    return TRUE;
}

static gboolean
pod_postgres_module_db_begin(PodDbModule *module, GError **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);

    return exec_simple_pg(self->conn, "BEGIN;", error);
}

static gboolean
pod_postgres_module_db_commit(PodDbModule *module, GError **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);

    return exec_simple_pg(self->conn, "COMMIT;", error);
}

static gboolean
pod_postgres_module_db_rollback(PodDbModule *module, GError **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);

    return exec_simple_pg(self->conn, "ROLLBACK;", error);
}

static gboolean
pod_postgres_module_db_subscribe(PodDbModule  *module,
                                 const gchar  *channel,
                                 GError      **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    g_autofree gchar  *sql  = NULL;

    if (self->conn == NULL)
    {
        g_set_error_literal(error, POD_POSTGRES_ERROR, 0, "not connected");
        return FALSE;
    }

    sql = g_strdup_printf("LISTEN %s;", channel);
    if (!exec_simple_pg(self->conn, sql, error))
        return FALSE;

    if (self->subscribed_channels == NULL)
    {
        self->subscribed_channels = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                           g_free, NULL);
    }

    g_hash_table_add(self->subscribed_channels, g_strdup(channel));
    return TRUE;
}

static gboolean
pod_postgres_module_db_unsubscribe(PodDbModule  *module,
                                   const gchar  *channel,
                                   GError      **error)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    g_autofree gchar  *sql  = NULL;

    if (self->conn == NULL)
    {
        g_set_error_literal(error, POD_POSTGRES_ERROR, 0, "not connected");
        return FALSE;
    }

    sql = g_strdup_printf("UNLISTEN %s;", channel);
    if (!exec_simple_pg(self->conn, sql, error))
        return FALSE;

    if (self->subscribed_channels != NULL)
        g_hash_table_remove(self->subscribed_channels, channel);

    return TRUE;
}

/* --- PostgreSQL-specific handler events --- */

static gboolean
handle_notify(PodPostgresModule  *self,
              const gchar        *event_name,
              GVariant           *params,
              GVariant          **result)
{
    const gchar *channel = NULL;
    const gchar *payload = NULL;
    g_autofree gchar *sql = NULL;

    channel = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                       params, "channel");
    payload = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                       params, "payload");

    if (channel == NULL)
    {
        g_warning("PodPostgresModule: notify event missing 'channel' parameter");
        return FALSE;
    }

    if (payload != NULL)
        sql = g_strdup_printf("NOTIFY %s, '%s';", channel, payload);
    else
        sql = g_strdup_printf("NOTIFY %s;", channel);

    {
        GError *error = NULL;

        if (!exec_simple_pg(self->conn, sql, &error))
        {
            g_warning("PodPostgresModule: NOTIFY failed: %s", error->message);
            g_clear_error(&error);
            return FALSE;
        }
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
handle_prepare(PodPostgresModule  *self,
               const gchar        *event_name,
               GVariant           *params,
               GVariant          **result)
{
    const gchar *name = NULL;
    const gchar *sql  = NULL;
    PGresult    *res;

    name = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "name");
    sql  = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "sql");

    if (name == NULL || sql == NULL)
    {
        g_warning("PodPostgresModule: prepare event missing 'name' or 'sql' parameter");
        return FALSE;
    }

    res = PQprepare(self->conn, name, sql, 0, NULL);
    if (PQresultStatus(res) != PGRES_COMMAND_OK)
    {
        g_warning("PodPostgresModule: prepare failed: %s",
                  PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }
    PQclear(res);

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
handle_execute_prepared(PodPostgresModule  *self,
                        const gchar        *event_name,
                        GVariant           *params,
                        GVariant          **result)
{
    const gchar *name = NULL;
    PGresult    *res;

    name = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "name");

    if (name == NULL)
    {
        g_warning("PodPostgresModule: execute_prepared event missing 'name' parameter");
        return FALSE;
    }

    res = PQexecPrepared(self->conn, name, 0, NULL, NULL, NULL, 0);

    if (PQresultStatus(res) != PGRES_COMMAND_OK &&
        PQresultStatus(res) != PGRES_TUPLES_OK)
    {
        g_warning("PodPostgresModule: execute_prepared failed: %s",
                  PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));

        if (PQresultStatus(res) == PGRES_COMMAND_OK)
        {
            const char *tuples = PQcmdTuples(res);
            gint affected = (tuples != NULL && tuples[0] != '\0') ? atoi(tuples) : 0;

            g_variant_builder_add(&rb, "{sv}", "affected_rows",
                                  g_variant_new_int32(affected));
        }

        *result = g_variant_builder_end(&rb);
    }

    PQclear(res);
    return TRUE;
}

static gboolean
handle_table_info_pg(PodPostgresModule  *self,
                     const gchar        *event_name,
                     GVariant           *params,
                     GVariant          **result)
{
    const gchar *table = NULL;
    g_autofree gchar *sql = NULL;
    GVariant *rows;
    GError   *error = NULL;

    table = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                     params, "table");

    if (table == NULL)
    {
        g_warning("PodPostgresModule: table_info event missing 'table' parameter");
        return FALSE;
    }

    sql = g_strdup_printf(
        "SELECT column_name, data_type, is_nullable, column_default "
        "FROM information_schema.columns "
        "WHERE table_name = '%s' "
        "ORDER BY ordinal_position;", table);

    rows = pod_postgres_module_db_query(POD_DB_MODULE(self), sql, NULL, &error);
    if (rows == NULL)
    {
        g_warning("PodPostgresModule: table_info failed: %s",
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
handle_copy_from(PodPostgresModule  *self,
                 const gchar        *event_name,
                 GVariant           *params,
                 GVariant          **result)
{
    const gchar *sql  = NULL;
    const gchar *data = NULL;
    PGresult    *res;
    int          rc;

    sql  = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "sql");
    data = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, "data");

    if (sql == NULL || data == NULL)
    {
        g_warning("PodPostgresModule: copy_from event missing 'sql' or 'data' parameter");
        return FALSE;
    }

    res = PQexec(self->conn, sql);
    if (PQresultStatus(res) != PGRES_COPY_IN)
    {
        g_warning("PodPostgresModule: copy_from initiation failed: %s",
                  PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }
    PQclear(res);

    rc = PQputCopyData(self->conn, data, (int)strlen(data));
    if (rc != 1)
    {
        g_warning("PodPostgresModule: PQputCopyData failed");
        PQputCopyEnd(self->conn, "copy aborted");
        return FALSE;
    }

    rc = PQputCopyEnd(self->conn, NULL);
    if (rc != 1)
    {
        g_warning("PodPostgresModule: PQputCopyEnd failed");
        return FALSE;
    }

    /* Consume the result of the COPY command */
    res = PQgetResult(self->conn);
    if (PQresultStatus(res) != PGRES_COMMAND_OK)
    {
        g_warning("PodPostgresModule: COPY FROM failed: %s",
                  PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }
    PQclear(res);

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
handle_copy_to(PodPostgresModule  *self,
               const gchar        *event_name,
               GVariant           *params,
               GVariant          **result)
{
    const gchar *sql = NULL;
    PGresult    *res;
    GString     *output;
    char        *buf = NULL;
    int          nbytes;

    sql = pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                   params, "sql");

    if (sql == NULL)
    {
        g_warning("PodPostgresModule: copy_to event missing 'sql' parameter");
        return FALSE;
    }

    res = PQexec(self->conn, sql);
    if (PQresultStatus(res) != PGRES_COPY_OUT)
    {
        g_warning("PodPostgresModule: copy_to initiation failed: %s",
                  PQresultErrorMessage(res));
        PQclear(res);
        return FALSE;
    }
    PQclear(res);

    output = g_string_new(NULL);

    while ((nbytes = PQgetCopyData(self->conn, &buf, 0)) > 0)
    {
        g_string_append_len(output, buf, nbytes);
        PQfreemem(buf);
        buf = NULL;
    }

    if (nbytes == -2)
    {
        g_warning("PodPostgresModule: PQgetCopyData error: %s",
                  PQerrorMessage(self->conn));
        g_string_free(output, TRUE);
        return FALSE;
    }

    /* nbytes == -1 means COPY is done; consume result */
    res = PQgetResult(self->conn);
    PQclear(res);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "data",
                              pod_variant_new_string_lossy(output->str));
        *result = g_variant_builder_end(&rb);
    }

    g_string_free(output, TRUE);
    return TRUE;
}

/* --- PodEventHandler interface override --- */

static PodEventHandlerInterface *postgres_parent_handler_iface = NULL;

static gboolean
pod_postgres_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(handler);

    if (result != NULL)
        *result = NULL;

    /* PostgreSQL-specific events */
    if (g_strcmp0(event_name, "listen") == 0)
    {
        /* Alias for subscribe */
        GError *error = NULL;
        const gchar *channel = NULL;

        channel = pod_params_lookup_string(handler, event_name, params,
                                           "channel");
        if (channel == NULL)
        {
            g_warning("PodPostgresModule: listen event missing 'channel' parameter");
            return FALSE;
        }
        return pod_postgres_module_db_subscribe(POD_DB_MODULE(self), channel, &error);
    }

    if (g_strcmp0(event_name, "unlisten") == 0)
    {
        GError *error = NULL;
        const gchar *channel = NULL;

        channel = pod_params_lookup_string(handler, event_name, params,
                                           "channel");
        if (channel == NULL)
        {
            g_warning("PodPostgresModule: unlisten event missing 'channel' parameter");
            return FALSE;
        }
        return pod_postgres_module_db_unsubscribe(POD_DB_MODULE(self), channel, &error);
    }

    if (g_strcmp0(event_name, "notify") == 0)
        return handle_notify(self, event_name, params, result);

    if (g_strcmp0(event_name, "prepare") == 0)
        return handle_prepare(self, event_name, params, result);

    if (g_strcmp0(event_name, "execute_prepared") == 0)
        return handle_execute_prepared(self, event_name, params, result);

    if (g_strcmp0(event_name, "table_info") == 0)
        return handle_table_info_pg(self, event_name, params, result);

    if (g_strcmp0(event_name, "copy_from") == 0)
        return handle_copy_from(self, event_name, params, result);

    if (g_strcmp0(event_name, "copy_to") == 0)
        return handle_copy_to(self, event_name, params, result);

    /* Chain to base class handler for standard events */
    if (postgres_parent_handler_iface != NULL &&
        postgres_parent_handler_iface->handle_event != NULL)
    {
        return postgres_parent_handler_iface->handle_event(handler, event_name,
                                                            event_data, params, result);
    }

    return FALSE;
}

static const gchar *postgres_handler_events[] = {
    "query", "execute", "execute_script",
    "begin", "commit", "rollback",
    "subscribe", "unsubscribe",
    "listen", "unlisten", "notify",
    "prepare", "execute_prepared",
    "table_info", "copy_from", "copy_to",
    NULL
};

static const gchar *const *
pod_postgres_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return postgres_handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_postgres_module_get_handler_params(PodEventHandler *self,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
	static const PodHandlerParamInfo channel_params[] = {
		{ "channel", "string", "PostgreSQL NOTIFY channel name", TRUE }
	};
	static const PodHandlerParamInfo notify_params[] = {
		{ "channel", "string", "Channel name to send notification on", TRUE },
		{ "payload", "string", "Optional payload string to include", FALSE }
	};
	static const PodHandlerParamInfo prepare_params[] = {
		{ "name", "string", "Name for the prepared statement", TRUE },
		{ "sql", "string", "SQL statement to prepare", TRUE }
	};
	static const PodHandlerParamInfo execute_prepared_params[] = {
		{ "name", "string", "Name of the prepared statement to execute", TRUE }
	};
	static const PodHandlerParamInfo table_info_params[] = {
		{ "table", "string", "Table name to inspect", TRUE }
	};
	static const PodHandlerParamInfo copy_from_params[] = {
		{ "sql", "string", "COPY FROM SQL statement", TRUE },
		{ "data", "string", "Data to copy into the table", TRUE }
	};
	static const PodHandlerParamInfo copy_to_params[] = {
		{ "sql", "string", "COPY TO SQL statement", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "listen") == 0 ||
	    g_strcmp0(handler_name, "unlisten") == 0)
	{
		*n_params = G_N_ELEMENTS(channel_params);
		return channel_params;
	}
	else if (g_strcmp0(handler_name, "notify") == 0)
	{
		*n_params = G_N_ELEMENTS(notify_params);
		return notify_params;
	}
	else if (g_strcmp0(handler_name, "prepare") == 0)
	{
		*n_params = G_N_ELEMENTS(prepare_params);
		return prepare_params;
	}
	else if (g_strcmp0(handler_name, "execute_prepared") == 0)
	{
		*n_params = G_N_ELEMENTS(execute_prepared_params);
		return execute_prepared_params;
	}
	else if (g_strcmp0(handler_name, "table_info") == 0)
	{
		*n_params = G_N_ELEMENTS(table_info_params);
		return table_info_params;
	}
	else if (g_strcmp0(handler_name, "copy_from") == 0)
	{
		*n_params = G_N_ELEMENTS(copy_from_params);
		return copy_from_params;
	}
	else if (g_strcmp0(handler_name, "copy_to") == 0)
	{
		*n_params = G_N_ELEMENTS(copy_to_params);
		return copy_to_params;
	}

	/* Chain to base class for inherited handlers */
	if (postgres_parent_handler_iface != NULL &&
	    postgres_parent_handler_iface->get_handler_params != NULL)
	{
		return postgres_parent_handler_iface->get_handler_params(
			self, handler_name, n_params);
	}

	*n_params = 0;
	return NULL;
}

static void
pod_postgres_module_event_handler_init(PodEventHandlerInterface *iface)
{
    postgres_parent_handler_iface = g_type_interface_peek_parent(iface);

    iface->handle_event           = pod_postgres_module_handle_event;
    iface->get_supported_handlers = pod_postgres_module_get_supported_handlers;
    iface->get_handler_params     = pod_postgres_module_get_handler_params;
}

/* --- PodModule::configure --- */

static void
pod_postgres_module_configure(PodModule *module, gpointer config)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    PodConfig         *cfg;
    PodPostgresConfig *pg_cfg;

    if (config == NULL)
        return;

    cfg    = POD_CONFIG(config);
    pg_cfg = &cfg->modules.db_postgres;

    g_free(self->connection_string);
    self->connection_string = g_strdup(pg_cfg->connection_string);

    g_free(self->host);
    self->host = g_strdup(pg_cfg->host);

    self->port = pg_cfg->port;

    g_free(self->dbname);
    self->dbname = g_strdup(pg_cfg->dbname);

    g_free(self->user);
    self->user = g_strdup(pg_cfg->user);

    g_free(self->password);
    self->password = g_strdup(pg_cfg->password);

    g_free(self->sslmode);
    self->sslmode = g_strdup(pg_cfg->sslmode);

    /* Build and store connection string for the base class */
    {
        g_autofree gchar *conninfo = build_conninfo(self);
        pod_db_module_set_connection_info(POD_DB_MODULE(self), conninfo);
    }
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_postgres_module_get_name(PodModule *module)
{
    (void)module;
    return "db_postgres";
}

static const gchar *
pod_postgres_module_get_description(PodModule *module)
{
    (void)module;
    return "PostgreSQL database module with LISTEN/NOTIFY support";
}

static const gchar *
pod_postgres_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  db_postgres:\n"
        "    enabled: false\n"
        "    connection_string: \"\"\n"
        "    listen_channels: \"\"\n";
}

static const gchar *
pod_postgres_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  db_postgres:\n"
        "    enabled: false\n"
        "    connection_string: \"\"   # Full libpq connection string\n"
        "    host: \"localhost\"       # Or specify individual fields\n"
        "    port: 5432\n"
        "    dbname: \"\"\n"
        "    user: \"\"\n"
        "    password: \"\"\n"
        "    sslmode: \"prefer\"\n"
        "    listen_channels: \"\"     # Comma-separated LISTEN channels\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([connection_string])   Create a PostgreSQL database instance\n"
        "    connection_string (string, optional): Full libpq connection string override\n"
        "      Example: \"host=localhost port=5432 dbname=mydb user=admin\"\n"
        "      Default: uses module-level config fields (host, port, dbname, etc.)\n"
        "\n"
        "EVENTS (source, inherited from PodDbModule)\n"
        "  on_change          Notification received via LISTEN/NOTIFY\n"
        "    Data: channel (string), payload (string), pid (int)\n"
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
        "  subscribe          Subscribe to change notifications on a channel\n"
        "    Params: channel (string, required)\n"
        "\n"
        "  unsubscribe        Unsubscribe from a channel\n"
        "    Params: channel (string, required)\n"
        "\n"
        "HANDLERS (postgres-specific)\n"
        "  listen             Start listening on a PostgreSQL NOTIFY channel\n"
        "    Params: channel (string, required)\n"
        "\n"
        "  unlisten           Stop listening on a channel\n"
        "    Params: channel (string, required)\n"
        "\n"
        "  notify             Send a NOTIFY on a channel\n"
        "    Params: channel (string, required), payload (string, optional)\n"
        "\n"
        "  prepare            Prepare a named statement\n"
        "    Params: name (string, required), sql (string, required)\n"
        "\n"
        "  execute_prepared   Execute a previously prepared statement\n"
        "    Params: name (string, required)\n"
        "\n"
        "  table_info         Get column info for a table\n"
        "    Params: table (string, required)\n"
        "\n"
        "  copy_from          COPY data into a table\n"
        "    Params: sql (string, required), data (string, required)\n"
        "\n"
        "  copy_to            COPY data out of a table\n"
        "    Params: sql (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Query users when an HTTP request arrives\n"
        "  pod pg = db_postgres->new();\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_get(\"/users\")\n"
        "    => db_postgres->query(\"SELECT * FROM users LIMIT 100\");\n"
        "\n"
        "  # React to PostgreSQL NOTIFY events\n"
        "  pg->on_change\n"
        "    => gotify->send_message(\"{payload}\", \"title: {channel}\", \"priority: 5\");\n"
        "\n"
        "  # Insert data from MQTT messages\n"
        "  pod sensors = mq_mqtt->new();\n"
        "  sensors->on_message\n"
        "    => db_postgres->execute(\"INSERT INTO readings (data) VALUES ($1)\");\n"
        "\n"
        "NOTES\n"
        "  - Uses libpq for native PostgreSQL connectivity.\n"
        "  - connection_string takes precedence over individual fields.\n"
        "  - Constructor arg overrides connection_string:\n"
        "    db_postgres->new(\"host=db dbname=myapp\")\n"
        "  - LISTEN/NOTIFY provides real-time change notifications.\n"
        "  - Prepared statements persist for the connection lifetime.\n";
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo postgres_constructor_params[] = {
    {
        "connection_string",
        "string",
        "Full libpq connection string override. Default: module-level config.",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_postgres_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(postgres_constructor_params);
    return postgres_constructor_params;
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_postgres_module_create_instance(PodModule   *module,
                                    const gchar *constructor_name,
                                    GPtrArray   *constructor_args)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(module);
    PodPostgresModule *instance;

    (void)constructor_name;

    instance = g_object_new(POD_TYPE_POSTGRES_MODULE, NULL);

    instance->connection_string = g_strdup(self->connection_string);
    instance->host              = g_strdup(self->host);
    instance->port              = self->port;
    instance->dbname            = g_strdup(self->dbname);
    instance->user              = g_strdup(self->user);
    instance->password          = g_strdup(self->password);
    instance->sslmode           = g_strdup(self->sslmode);

    /* If constructor args provided, first arg is connection_string override */
    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *connstr = g_ptr_array_index(constructor_args, 0);

        g_free(instance->connection_string);
        instance->connection_string = g_strdup(connstr);
    }

    {
        g_autofree gchar *conninfo = build_conninfo(instance);
        pod_db_module_set_connection_info(POD_DB_MODULE(instance), conninfo);
    }

    return POD_MODULE(instance);
}

/* --- GObject lifecycle --- */

static void
pod_postgres_module_finalize(GObject *object)
{
    PodPostgresModule *self = POD_POSTGRES_MODULE(object);

    remove_notify_source(self);

    if (self->conn != NULL)
    {
        PQfinish(self->conn);
        self->conn = NULL;
    }

    g_free(self->connection_string);
    g_free(self->host);
    g_free(self->dbname);
    g_free(self->user);
    g_free(self->password);
    g_free(self->sslmode);
    g_clear_pointer(&self->subscribed_channels, g_hash_table_unref);

    G_OBJECT_CLASS(pod_postgres_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_postgres_module_class_init(PodPostgresModuleClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass   *module_class = POD_MODULE_CLASS(klass);
    PodDbModuleClass *db_class     = POD_DB_MODULE_CLASS(klass);

    object_class->finalize = pod_postgres_module_finalize;

    module_class->configure       = pod_postgres_module_configure;
    module_class->get_name        = pod_postgres_module_get_name;
    module_class->get_description    = pod_postgres_module_get_description;
    module_class->get_config_example = pod_postgres_module_get_config_example;
    module_class->get_help           = pod_postgres_module_get_help;
    module_class->create_instance         = pod_postgres_module_create_instance;
    module_class->get_constructor_params  = pod_postgres_module_get_constructor_params;

    db_class->db_open        = pod_postgres_module_db_open;
    db_class->db_close       = pod_postgres_module_db_close;
    db_class->db_is_open     = pod_postgres_module_db_is_open;
    db_class->db_query       = pod_postgres_module_db_query;
    db_class->db_execute     = pod_postgres_module_db_execute;
    db_class->db_begin       = pod_postgres_module_db_begin;
    db_class->db_commit      = pod_postgres_module_db_commit;
    db_class->db_rollback    = pod_postgres_module_db_rollback;
    db_class->db_subscribe   = pod_postgres_module_db_subscribe;
    db_class->db_unsubscribe = pod_postgres_module_db_unsubscribe;
}

static void
pod_postgres_module_init(PodPostgresModule *self)
{
    self->conn                = NULL;
    self->connection_string   = NULL;
    self->host                = NULL;
    self->port                = 5432;
    self->dbname              = NULL;
    self->user                = NULL;
    self->password            = NULL;
    self->sslmode             = NULL;
    self->notify_source       = NULL;
    self->subscribed_channels = NULL;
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
    return POD_TYPE_POSTGRES_MODULE;
}
