/*
 * pod-cmacs-private.h - Private internals shared across cmacs module files
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-cmacs-module.h"

/* D-Bus coordinates of a cmacs editor instance (session bus). */
#define CMACS_DEFAULT_BUS  "org.cmacs.Editor"
#define CMACS_OBJECT_PATH  "/org/cmacs/Editor"
#define CMACS_IFACE_CORE   "org.cmacs.Editor1"

/*
 * Event descriptor: maps one cmacs D-Bus signal to a Podomation event.
 *
 * @fields names the positional signal arguments (arg i -> fields[i].name). The
 * source converts each argument by GVariant type (string -> string, integer ->
 * int32, boolean -> the strings "true"/"false"). A row with no fields (n_fields
 * == 0, fields == NULL) is an argument-less signal.
 *
 * The firehose signal (Events.Event) is handled specially by the source and is
 * represented by the single @event_name == "on_event" row.
 */
typedef struct
{
    const gchar                 *iface_suffix;  /* iface after CMACS_IFACE_CORE "." (NULL = core) */
    const gchar                 *member;        /* D-Bus signal member, e.g. "FileOpened" */
    const gchar                 *event_name;    /* Podomation event, e.g. "on_file_opened" */
    const gchar                 *desc;          /* one-line description (help/hint) */
    const PodEventDataFieldInfo *fields;        /* positional arg -> named field, or NULL */
    guint                        n_fields;
} CmacsEventDesc;

/*
 * Handler descriptor: maps one Podomation handler to a cmacs D-Bus method.
 *
 * @in_sig is the method's D-Bus input tuple signature; it drives how the handler
 * builds the call arguments from the DSL params (s -> string, b -> bool from
 * "true"/"false", i/u -> 32-bit int, x/t -> 64-bit int, d -> double). @returns
 * names the reply tuple positionally (reply child i -> returns[i].name); a void
 * method has no returns (n_returns == 0, returns == NULL). Two handlers
 * (gi_call, insert_org) take non-scalar inputs and are built specially.
 */
typedef struct
{
    const gchar                *handler;       /* Podomation handler name */
    const gchar                *iface_suffix;  /* iface after CMACS_IFACE_CORE "." (NULL = core) */
    const gchar                *method;        /* D-Bus method, e.g. "EditExact" */
    const gchar                *in_sig;        /* D-Bus input signature, e.g. "(ssb)" */
    const gchar                *desc;          /* one-line description (help/hint) */
    const PodHandlerParamInfo  *params;        /* DSL params, or NULL */
    guint                       n_params;
    const PodHandlerReturnInfo *returns;       /* reply-tuple field names, or NULL */
    guint                       n_returns;
} CmacsHandlerDesc;

/* Descriptor tables (defined in pod-cmacs-module.c; sentinel-terminated). */
extern const CmacsEventDesc   cmacs_event_table[];
extern const CmacsHandlerDesc cmacs_handler_table[];

struct _PodCmacsModule
{
    PodModule parent_instance;

    /* Per-pod config (constructor). */
    gchar *bus_name;          /* target instance well-known name */

    /* Runtime. */
    gboolean         monitoring;
    GDBusConnection *connection;     /* session bus, shared by source + handler */
    guint            subscription_id;
};

/* ---- Shared helpers (pod-cmacs-module.c) ---- */

/* Ensure a session-bus connection exists (lazy, shared). Returns it or NULL. */
GDBusConnection *pod_cmacs_connection (PodCmacsModule *self);

/* Build the full interface name "org.cmacs.Editor1[.<suffix>]" (transfer full). */
gchar *pod_cmacs_full_iface (const gchar *suffix);

/* Look up an event descriptor by D-Bus signal member, or NULL. */
const CmacsEventDesc *pod_cmacs_event_lookup (const gchar *member);

/* Look up a handler descriptor by Podomation handler name, or NULL. */
const CmacsHandlerDesc *pod_cmacs_handler_lookup (const gchar *handler);

/* Add @value to an a{sv} builder under @name, encoding by GVariant type
 * (string -> string, bool -> "true"/"false", int -> int32, string-array ->
 * newline-joined, otherwise the printed form). */
void pod_cmacs_add_sv (GVariantBuilder *b, const gchar *name, GVariant *value);

/* Convert a CamelCase D-Bus member to an "on_snake_case" event (transfer full). */
gchar *pod_cmacs_member_to_event (const gchar *member);

/* ---- Interface inits (pod-cmacs-source.c / pod-cmacs-handler.c) ---- */

void pod_cmacs_module_event_source_init  (PodEventSourceInterface  *iface);
void pod_cmacs_module_event_handler_init (PodEventHandlerInterface *iface);

/* Source: dispatch a received D-Bus signal to a Podomation event (testable). */
void pod_cmacs_dispatch_signal (PodCmacsModule *self,
                                const gchar    *interface_name,
                                const gchar    *signal_name,
                                GVariant       *parameters);
