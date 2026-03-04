/*
 * pod-db-module.h - Abstract base class for database modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>

#include "module/pod-module.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"

G_BEGIN_DECLS

#define POD_TYPE_DB_MODULE (pod_db_module_get_type())

G_DECLARE_DERIVABLE_TYPE(PodDbModule, pod_db_module, POD, DB_MODULE, PodModule)

/**
 * PodDbModuleClass:
 * @parent_class: the parent class structure
 * @db_open: open a database connection
 * @db_close: close the database connection
 * @db_is_open: check whether a connection is active
 * @db_query: execute a SQL query and return rows as a GVariant
 * @db_execute: execute a SQL statement and return affected row count
 * @db_begin: begin a transaction
 * @db_commit: commit the current transaction
 * @db_rollback: roll back the current transaction
 * @db_subscribe: subscribe to change notifications for a table or channel
 * @db_unsubscribe: unsubscribe from change notifications
 * @padding: reserved for ABI stability
 *
 * The class structure for #PodDbModule. Concrete database modules
 * (SQLite, PostgreSQL, etc.) override the virtual methods to provide
 * database-specific behaviour.
 *
 * #PodDbModule implements both #PodEventSource and #PodEventHandler:
 * - As a source, it emits "on_change" events when subscribed
 *   tables or channels report modifications.
 * - As a handler, it processes query/execute/transaction events.
 */
struct _PodDbModuleClass
{
    PodModuleClass parent_class;

    /* Connection lifecycle */
    gboolean   (*db_open)        (PodDbModule  *self,
                                  const gchar  *connection_info,
                                  GError      **error);
    void       (*db_close)       (PodDbModule  *self);
    gboolean   (*db_is_open)     (PodDbModule  *self);

    /* Query / Execute */
    GVariant  *(*db_query)       (PodDbModule  *self,
                                  const gchar  *sql,
                                  GVariant     *params,
                                  GError      **error);
    gboolean   (*db_execute)     (PodDbModule  *self,
                                  const gchar  *sql,
                                  GVariant     *params,
                                  gint         *affected_rows,
                                  GError      **error);

    /* Transactions */
    gboolean   (*db_begin)       (PodDbModule  *self,
                                  GError      **error);
    gboolean   (*db_commit)      (PodDbModule  *self,
                                  GError      **error);
    gboolean   (*db_rollback)    (PodDbModule  *self,
                                  GError      **error);

    /* Change notifications */
    gboolean   (*db_subscribe)   (PodDbModule  *self,
                                  const gchar  *channel,
                                  GError      **error);
    gboolean   (*db_unsubscribe) (PodDbModule  *self,
                                  const gchar  *channel,
                                  GError      **error);

    /* ABI stability padding */
    gpointer padding[4];
};

/* --- Helpers for subclasses --- */

GMainContext *pod_db_module_get_context         (PodDbModule *self);
void          pod_db_module_set_connection_info  (PodDbModule *self,
                                                  const gchar *connection_info);

G_END_DECLS
