/*
 * pod-vm-virtmanager-source.c - libvirt PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors libvirt domain events via the virConnect event callback system.
 * Registers a custom libvirt event loop implementation that maps to GLib's
 * GMainContext, then registers callbacks for all supported domain events.
 *
 * All 14 events are push-based from libvirt's callback system.
 */

#include <podomation.h>

#include <string.h>
#include <stdlib.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>

#include "pod-vm-virtmanager-private.h"

static const gchar *source_events[] = {
    "on_lifecycle",
    "on_reboot",
    "on_io_error",
    "on_watchdog",
    "on_graphics",
    "on_device_added",
    "on_device_removed",
    "on_device_removal_failed",
    "on_disk_change",
    "on_tray_change",
    "on_block_job",
    "on_agent_lifecycle",
    "on_memory_failure",
    "on_migration_iteration",
    NULL
};

/* --- Event data field metadata --- */

static const PodEventDataFieldInfo lifecycle_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "event_type",  "string", "Lifecycle event type (defined, undefined, started, etc.)" },
    { "detail",      "string", "Event detail string" }
};

static const PodEventDataFieldInfo reboot_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" }
};

static const PodEventDataFieldInfo io_error_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "src_path",    "string", "Source path of the disk" },
    { "dev_alias",   "string", "Device alias" },
    { "action",      "string", "Action taken (none, pause, report)" }
};

static const PodEventDataFieldInfo watchdog_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "action",      "string", "Watchdog action (none, pause, reset, poweroff, shutdown, debug, inject-nmi)" }
};

static const PodEventDataFieldInfo graphics_fields[] = {
    { "domain_name",   "string", "Name of the domain" },
    { "domain_uuid",   "string", "UUID of the domain" },
    { "phase",         "string", "Connection phase (connect, initialize, disconnect)" },
    { "local_address", "string", "Local address and port" },
    { "remote_address","string", "Remote address and port" },
    { "auth_scheme",   "string", "Authentication scheme" }
};

static const PodEventDataFieldInfo device_added_fields[] = {
    { "domain_name",  "string", "Name of the domain" },
    { "domain_uuid",  "string", "UUID of the domain" },
    { "device_alias", "string", "Alias of the added device" }
};

static const PodEventDataFieldInfo device_removed_fields[] = {
    { "domain_name",  "string", "Name of the domain" },
    { "domain_uuid",  "string", "UUID of the domain" },
    { "device_alias", "string", "Alias of the removed device" }
};

static const PodEventDataFieldInfo device_removal_failed_fields[] = {
    { "domain_name",  "string", "Name of the domain" },
    { "domain_uuid",  "string", "UUID of the domain" },
    { "device_alias", "string", "Alias of the device that failed to be removed" }
};

static const PodEventDataFieldInfo disk_change_fields[] = {
    { "domain_name",  "string", "Name of the domain" },
    { "domain_uuid",  "string", "UUID of the domain" },
    { "old_src_path", "string", "Previous disk source path" },
    { "new_src_path", "string", "New disk source path" },
    { "dev_alias",    "string", "Device alias" },
    { "reason",       "string", "Reason for the change" }
};

static const PodEventDataFieldInfo tray_change_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "dev_alias",   "string", "Device alias" },
    { "reason",      "string", "Tray state (open or close)" }
};

static const PodEventDataFieldInfo block_job_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "disk_path",   "string", "Disk path" },
    { "job_type",    "string", "Block job type (copy, commit, pull, unknown)" },
    { "status",      "string", "Job status (completed, failed, canceled, ready)" }
};

static const PodEventDataFieldInfo agent_lifecycle_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "state",       "string", "Agent state (connected, disconnected)" },
    { "reason",      "string", "Reason for state change" }
};

static const PodEventDataFieldInfo memory_failure_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "recipient",   "string", "Memory failure recipient" },
    { "action",      "string", "Action taken" },
    { "flags",       "string", "Flags describing the failure" }
};

static const PodEventDataFieldInfo migration_iteration_fields[] = {
    { "domain_name", "string", "Name of the domain" },
    { "domain_uuid", "string", "UUID of the domain" },
    { "iteration",   "string", "Migration iteration number" }
};

/* ================================================================
 * GLib-based libvirt event loop integration
 *
 * libvirt requires a custom event loop via virEventRegisterImpl().
 * We map libvirt's file-handle and timeout callbacks onto GLib sources.
 *
 * Since virEventRegisterImpl() takes raw function pointers (not
 * closures), we must use static state -- and that includes the
 * GMainContext. g_io_add_watch() and g_timeout_add() attach to the
 * *global default* context however the thread-default is set, so under
 * an embedded engine every one of these landed on a loop nobody runs:
 * libvirt's socket was never polled and its timers never fired, which
 * is not a degraded event stream but no event stream at all, with a
 * connection that reports itself as open. The context start() is handed
 * is stashed here instead, and every source below is attached to it and
 * held as a GSource rather than as an id -- g_source_remove() searches
 * that same default context, so the removals could not have worked
 * either.
 * ================================================================ */

static gboolean event_loop_registered = FALSE;

/*
 * The context the sources go on. Owned -- a reference taken by
 * ensure_event_loop_registered() and never dropped -- and written once,
 * before libvirt has any of the callbacks below, so the shims read it
 * without the mutexes. virEventRegisterImpl is process-global: the first
 * module to start decides, and a second one on another context is
 * refused a change rather than moving libvirt's live sources out from
 * under it.
 *
 * It used to be borrowed from whichever start() came first, so an engine
 * that freed its context and made another (a reload, a test, an embedder
 * running two engines in turn) left libvirt attaching sources to freed
 * memory; and a start() handed NULL -- a worker thread asking for the
 * thread-default -- pinned NULL, the *global default*, which under an
 * embedded engine is a loop nobody runs (VENTURE #832).  libvirt keeps
 * the registration for the life of the process, so the reference is held
 * for the life of the process too: that is what makes it safe, not a
 * leak.
 */
static GMainContext *event_loop_context = NULL;

/* Serialises the one-time registration between modules starting at once. */
static GMutex event_loop_register_mutex;

/* --- Handle (fd watch) tracking --- */

typedef struct {
    gint              watch_id;
    gint              fd;
    GIOChannel       *channel;
    GSource          *source;
    virEventHandleCallback cb;
    void             *opaque;
    virFreeCallback   free_func;
    gboolean          removed;
} VirtGlibHandle;

static GMutex     handle_mutex;
static GHashTable *handle_table = NULL;   /* gint watch_id -> VirtGlibHandle* */
static gint        next_handle_id = 1;

/* --- Timeout tracking --- */

typedef struct {
    gint              timer_id;
    GSource          *source;
    gint              interval_ms;
    virEventTimeoutCallback cb;
    void             *opaque;
    virFreeCallback   free_func;
    gboolean          removed;
} VirtGlibTimeout;

static GMutex     timeout_mutex;
static GHashTable *timeout_table = NULL;  /* gint timer_id -> VirtGlibTimeout* */
static gint        next_timeout_id = 1;

/* --- Handle helpers --- */

static GIOCondition
vir_events_to_gio(int events)
{
    GIOCondition cond;

    cond = (GIOCondition)0;
    if (events & VIR_EVENT_HANDLE_READABLE)
        cond |= G_IO_IN;
    if (events & VIR_EVENT_HANDLE_WRITABLE)
        cond |= G_IO_OUT;
    if (events & VIR_EVENT_HANDLE_ERROR)
        cond |= G_IO_ERR;
    if (events & VIR_EVENT_HANDLE_HANGUP)
        cond |= G_IO_HUP;
    return cond;
}

static int
gio_to_vir_events(GIOCondition cond)
{
    int events;

    events = 0;
    if (cond & G_IO_IN)
        events |= VIR_EVENT_HANDLE_READABLE;
    if (cond & G_IO_OUT)
        events |= VIR_EVENT_HANDLE_WRITABLE;
    if (cond & G_IO_ERR)
        events |= VIR_EVENT_HANDLE_ERROR;
    if (cond & G_IO_HUP)
        events |= VIR_EVENT_HANDLE_HANGUP;
    return events;
}

/*
 * Dispatches one fd event to libvirt.
 *
 * Everything this needs from the handle is copied out while the mutex is
 * held.  It used to look the handle up, drop the mutex and *then* read
 * h->removed, h->cb, h->fd and h->opaque -- and libvirt removes handles
 * from its own threads (a connection closing, virConnectClose from a
 * handler), where g_hash_table_remove() runs handle_free() and frees h
 * in that gap (VENTURE #822).  The callback itself runs unlocked, since
 * libvirt calls back into update and remove from inside it; its opaque
 * stays valid because libvirt's free callback is deferred to an idle on
 * this same context, which cannot run until this dispatch returns.
 */
static gboolean
handle_watch_cb(GIOChannel   *source,
                GIOCondition  condition,
                gpointer      user_data)
{
    VirtGlibHandle         *h;
    virEventHandleCallback  cb = NULL;
    void                   *opaque = NULL;
    gint                    fd = -1;
    gint                    watch_id;

    (void)source;

    watch_id = GPOINTER_TO_INT(user_data);

    g_mutex_lock(&handle_mutex);
    h = (handle_table != NULL)
        ? g_hash_table_lookup(handle_table, GINT_TO_POINTER(watch_id))
        : NULL;
    if (h != NULL && !h->removed)
    {
        cb     = h->cb;
        opaque = h->opaque;
        fd     = h->fd;
    }
    g_mutex_unlock(&handle_mutex);

    if (cb == NULL)
        return G_SOURCE_REMOVE;

    cb(watch_id, fd, gio_to_vir_events(condition), opaque);
    return G_SOURCE_CONTINUE;
}

/*
 * g_io_add_watch() with the context spelled out. The helper keeps the
 * reference, which is what lets handle_free() destroy the source against
 * the context it is actually on.
 */
static GSource *
handle_watch_attach(GIOChannel   *channel,
                    GIOCondition  condition,
                    gint          watch_id)
{
    return pod_io_watch_source_attach(event_loop_context, channel, condition,
                                      handle_watch_cb,
                                      GINT_TO_POINTER(watch_id));
}

/*
 * libvirt's free callback, run later rather than now.
 *
 * virEventRemoveHandleFunc and virEventRemoveTimeoutFunc are called by
 * libvirt while it holds the lock for the thing being removed, and its
 * contract is that the "ff" callback is invoked *afterwards*, from the
 * event loop -- libvirt's own implementations schedule it. Calling it
 * inline deadlocks: virNetSocketEventFree takes the very lock the caller
 * is holding.
 *
 * It was reached two ways, both routine: the remote closing the
 * connection (virNetClientIncomingEvent) and the application closing it
 * (virConnectDispose). Either hung the whole process, including its
 * main loop, so an application that merely dropped a connection stopped
 * answering anything at all.
 */
typedef struct
{
    virFreeCallback ff;
    void           *opaque;
} VirtGlibPendingFree;

static gboolean
pending_free_dispatch(gpointer data)
{
    VirtGlibPendingFree *pending;

    pending = data;
    if (pending->ff != NULL)
        pending->ff(pending->opaque);
    g_free(pending);

    return G_SOURCE_REMOVE;
}

static void
defer_free_callback(virFreeCallback ff, void *opaque)
{
    VirtGlibPendingFree *pending;

    if (ff == NULL)
        return;

    pending         = g_new0(VirtGlibPendingFree, 1);
    pending->ff     = ff;
    pending->opaque = opaque;

    /*
     * Deferred exactly as before -- an idle, not this stack. Only the
     * context changes: g_idle_add() put it on the global default, so
     * under an embedded engine the free that must happen "afterwards,
     * from the event loop" happened never, and libvirt's socket
     * structures leaked on every connection close.
     *
     * The reference is handed to the context the way g_idle_add() does:
     * a one-shot with no cancel path and nothing left to hold it.
     */
    g_source_unref(pod_idle_source_attach(event_loop_context,
                                          pending_free_dispatch, pending));
}

static void
handle_free(gpointer data)
{
    VirtGlibHandle *h;

    h = data;
    pod_source_clear(&h->source);
    if (h->channel != NULL)
    {
        g_io_channel_unref(h->channel);
        h->channel = NULL;
    }
    defer_free_callback(h->free_func, h->opaque);
    g_free(h);
}

static int
glib_add_handle(int fd, int events,
                virEventHandleCallback cb,
                void *opaque,
                virFreeCallback ff)
{
    VirtGlibHandle *h;
    gint id;

    h = g_new0(VirtGlibHandle, 1);

    /*
     * Attached and filed in one critical section.  Attached first and
     * filed after, a source that fired in between -- on the loop's
     * thread, while libvirt added the handle from its own -- found no
     * entry, returned G_SOURCE_REMOVE, and the fd was never watched
     * again (VENTURE #822).  Now the callback waits on the mutex until
     * the entry exists.
     */
    g_mutex_lock(&handle_mutex);
    id = next_handle_id++;

    h->watch_id   = id;
    h->fd         = fd;
    h->cb         = cb;
    h->opaque     = opaque;
    h->free_func  = ff;
    h->removed    = FALSE;
    h->channel    = g_io_channel_unix_new(fd);
    h->source     = handle_watch_attach(h->channel,
                                        vir_events_to_gio(events),
                                        id);

    if (handle_table == NULL)
        handle_table = g_hash_table_new_full(g_direct_hash, g_direct_equal,
                                              NULL, handle_free);
    g_hash_table_insert(handle_table, GINT_TO_POINTER(id), h);
    g_mutex_unlock(&handle_mutex);

    return id;
}

static void
glib_update_handle(int watch, int events)
{
    VirtGlibHandle *h;

    /*
     * The whole update under the mutex: the same gap as handle_watch_cb(),
     * with a write through the freed handle on the other side of it
     * (VENTURE #822).  Attaching a source takes the context's lock, never
     * this one, and nothing holds the context's lock while waiting for
     * this one, so the order cannot deadlock.
     */
    g_mutex_lock(&handle_mutex);
    h = (handle_table != NULL)
        ? g_hash_table_lookup(handle_table, GINT_TO_POINTER(watch))
        : NULL;

    if (h != NULL && !h->removed)
    {
        /* Remove old watch, add new one with updated events */
        pod_source_clear(&h->source);

        if (events != 0)
        {
            h->source = handle_watch_attach(h->channel,
                                            vir_events_to_gio(events),
                                            watch);
        }
    }
    g_mutex_unlock(&handle_mutex);
}

static int
glib_remove_handle(int watch)
{
    gboolean found;

    g_mutex_lock(&handle_mutex);
    if (handle_table != NULL)
    {
        VirtGlibHandle *h;

        h = g_hash_table_lookup(handle_table, GINT_TO_POINTER(watch));
        if (h != NULL)
            h->removed = TRUE;
        found = g_hash_table_remove(handle_table, GINT_TO_POINTER(watch));
    }
    else
    {
        found = FALSE;
    }
    g_mutex_unlock(&handle_mutex);

    return found ? 0 : -1;
}

/* --- Timeout helpers --- */

/* Copied out under the mutex, as handle_watch_cb() does (VENTURE #822). */
static gboolean
timeout_fire_cb(gpointer user_data)
{
    VirtGlibTimeout         *t;
    virEventTimeoutCallback  cb = NULL;
    void                    *opaque = NULL;
    gint                     timer_id;

    timer_id = GPOINTER_TO_INT(user_data);

    g_mutex_lock(&timeout_mutex);
    t = (timeout_table != NULL)
        ? g_hash_table_lookup(timeout_table, GINT_TO_POINTER(timer_id))
        : NULL;
    if (t != NULL && !t->removed)
    {
        cb     = t->cb;
        opaque = t->opaque;
    }
    g_mutex_unlock(&timeout_mutex);

    if (cb == NULL)
        return G_SOURCE_REMOVE;

    cb(timer_id, opaque);
    return G_SOURCE_CONTINUE;
}

static void
timeout_free(gpointer data)
{
    VirtGlibTimeout *t;

    t = data;
    pod_source_clear(&t->source);
    defer_free_callback(t->free_func, t->opaque);
    g_free(t);
}

static int
glib_add_timeout(int interval,
                 virEventTimeoutCallback cb,
                 void *opaque,
                 virFreeCallback ff)
{
    VirtGlibTimeout *t;
    gint id;

    t = g_new0(VirtGlibTimeout, 1);

    /* One critical section, as glib_add_handle() (VENTURE #822). */
    g_mutex_lock(&timeout_mutex);
    id = next_timeout_id++;

    t->timer_id    = id;
    t->interval_ms = interval;
    t->cb          = cb;
    t->opaque      = opaque;
    t->free_func   = ff;
    t->removed     = FALSE;

    if (interval >= 0)
    {
        t->source = pod_timeout_source_attach(event_loop_context,
                                              (guint)interval,
                                              timeout_fire_cb,
                                              GINT_TO_POINTER(id));
    }
    else
    {
        t->source = NULL;
    }

    if (timeout_table == NULL)
        timeout_table = g_hash_table_new_full(g_direct_hash, g_direct_equal,
                                               NULL, timeout_free);
    g_hash_table_insert(timeout_table, GINT_TO_POINTER(id), t);
    g_mutex_unlock(&timeout_mutex);

    return id;
}

static void
glib_update_timeout(int timer, int interval)
{
    VirtGlibTimeout *t;

    /* Under the mutex throughout, as glib_update_handle() (VENTURE #822). */
    g_mutex_lock(&timeout_mutex);
    t = (timeout_table != NULL)
        ? g_hash_table_lookup(timeout_table, GINT_TO_POINTER(timer))
        : NULL;

    if (t != NULL && !t->removed)
    {
        /* Remove old source */
        pod_source_clear(&t->source);

        t->interval_ms = interval;

        /* Add new source if interval >= 0 */
        if (interval >= 0)
        {
            t->source = pod_timeout_source_attach(event_loop_context,
                                                  (guint)interval,
                                                  timeout_fire_cb,
                                                  GINT_TO_POINTER(timer));
        }
    }
    g_mutex_unlock(&timeout_mutex);
}

static int
glib_remove_timeout(int timer)
{
    gboolean found;

    g_mutex_lock(&timeout_mutex);
    if (timeout_table != NULL)
    {
        VirtGlibTimeout *t;

        t = g_hash_table_lookup(timeout_table, GINT_TO_POINTER(timer));
        if (t != NULL)
            t->removed = TRUE;
        found = g_hash_table_remove(timeout_table, GINT_TO_POINTER(timer));
    }
    else
    {
        found = FALSE;
    }
    g_mutex_unlock(&timeout_mutex);

    return found ? 0 : -1;
}

/*
 * Registers the shims and pins the context they attach to.
 *
 * virEventRegisterImpl() is process-global and libvirt has no way to
 * take it back, so the first source module to start decides. A second
 * one on a different context is warned about rather than obeyed: moving
 * the context under sources libvirt already holds ids for would leave
 * the live connection watching nothing.
 */
static void
ensure_event_loop_registered(GMainContext *context)
{
    GMainContext *wanted;

    /*
     * NULL means "the caller's", which is the thread-default -- asked for
     * by name, because NULL itself is the global default (AGENTS.md).
     */
    wanted = (context != NULL)
             ? g_main_context_ref(context)
             : g_main_context_ref_thread_default();

    g_mutex_lock(&event_loop_register_mutex);

    if (event_loop_registered)
    {
        if (wanted != event_loop_context)
        {
            g_warning("VmVirtmanagerModule: libvirt's event loop is already "
                      "registered on another GMainContext; this source will "
                      "be polled on the first one");
        }
        g_mutex_unlock(&event_loop_register_mutex);
        g_main_context_unref(wanted);
        return;
    }

    /* Kept for the life of the process: see event_loop_context. */
    event_loop_context = wanted;

    virEventRegisterImpl(glib_add_handle,
                          glib_update_handle,
                          glib_remove_handle,
                          glib_add_timeout,
                          glib_update_timeout,
                          glib_remove_timeout);
    event_loop_registered = TRUE;

    g_mutex_unlock(&event_loop_register_mutex);
}

/* ================================================================
 * Helper utilities
 * ================================================================ */

static gchar *
get_domain_uuid_string(virDomainPtr dom)
{
    char uuid[VIR_UUID_STRING_BUFLEN];

    virDomainGetUUIDString(dom, uuid);
    return g_strdup(uuid);
}

static void
emit_event(PodVmVirtmanagerModule *self,
           const gchar            *event_name,
           GVariant               *data)
{
    GVariant *event_data;

    event_data = g_variant_ref_sink(data);
    g_signal_emit_by_name(self, "event-fired", event_name, event_data);
    g_variant_unref(event_data);
}

/* ================================================================
 * Lifecycle event type/detail string mapping
 * ================================================================ */

static const gchar *
lifecycle_event_type_str(int event)
{
    switch (event)
    {
    case VIR_DOMAIN_EVENT_DEFINED:      return "defined";
    case VIR_DOMAIN_EVENT_UNDEFINED:    return "undefined";
    case VIR_DOMAIN_EVENT_STARTED:      return "started";
    case VIR_DOMAIN_EVENT_SUSPENDED:    return "suspended";
    case VIR_DOMAIN_EVENT_RESUMED:      return "resumed";
    case VIR_DOMAIN_EVENT_STOPPED:      return "stopped";
    case VIR_DOMAIN_EVENT_SHUTDOWN:     return "shutdown";
    case VIR_DOMAIN_EVENT_PMSUSPENDED:  return "pmsuspended";
    case VIR_DOMAIN_EVENT_CRASHED:      return "crashed";
    default:                            return "unknown";
    }
}

static const gchar *
lifecycle_detail_str(int event, int detail)
{
    (void)event;

    /*
     * Detail values overlap across event types but are generally small
     * integers. Return a generic string representation. Libvirt does not
     * provide a detail-to-string API, so we use a numeric fallback for
     * uncommon values.
     */
    switch (detail)
    {
    case 0: return "none";
    case 1: return "migrated";
    case 2: return "from-snapshot";
    default: return "other";
    }
}

/* ================================================================
 * Libvirt domain event callbacks
 * ================================================================ */

static int
on_lifecycle_cb(virConnectPtr            conn,
                virDomainPtr             dom,
                int                      event,
                int                      detail,
                void                    *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "event_type",
        pod_variant_new_string_lossy(lifecycle_event_type_str(event)));
    g_variant_builder_add(&builder, "{sv}", "detail",
        pod_variant_new_string_lossy(lifecycle_detail_str(event, detail)));

    emit_event(self, "on_lifecycle", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static void
on_reboot_cb(virConnectPtr conn,
             virDomainPtr  dom,
             void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));

    emit_event(self, "on_reboot", g_variant_builder_end(&builder));

    g_free(uuid);
}

static int
on_io_error_cb(virConnectPtr conn,
               virDomainPtr  dom,
               const char   *src_path,
               const char   *dev_alias,
               int           action,
               void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    const gchar            *action_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (action)
    {
    case VIR_DOMAIN_EVENT_IO_ERROR_NONE:   action_str = "none";   break;
    case VIR_DOMAIN_EVENT_IO_ERROR_PAUSE:  action_str = "pause";  break;
    case VIR_DOMAIN_EVENT_IO_ERROR_REPORT: action_str = "report"; break;
    default:                               action_str = "unknown"; break;
    }

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "src_path",
        pod_variant_new_string_lossy(src_path != NULL ? src_path : ""));
    g_variant_builder_add(&builder, "{sv}", "dev_alias",
        pod_variant_new_string_lossy(dev_alias != NULL ? dev_alias : ""));
    g_variant_builder_add(&builder, "{sv}", "action",
        pod_variant_new_string_lossy(action_str));

    emit_event(self, "on_io_error", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_watchdog_cb(virConnectPtr conn,
               virDomainPtr  dom,
               int           action,
               void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    const gchar            *action_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (action)
    {
    case VIR_DOMAIN_EVENT_WATCHDOG_NONE:       action_str = "none";       break;
    case VIR_DOMAIN_EVENT_WATCHDOG_PAUSE:      action_str = "pause";      break;
    case VIR_DOMAIN_EVENT_WATCHDOG_RESET:      action_str = "reset";      break;
    case VIR_DOMAIN_EVENT_WATCHDOG_POWEROFF:   action_str = "poweroff";   break;
    case VIR_DOMAIN_EVENT_WATCHDOG_SHUTDOWN:    action_str = "shutdown";   break;
    case VIR_DOMAIN_EVENT_WATCHDOG_DEBUG:      action_str = "debug";      break;
    case VIR_DOMAIN_EVENT_WATCHDOG_INJECTNMI:  action_str = "inject-nmi"; break;
    default:                                   action_str = "unknown";    break;
    }

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "action",
        pod_variant_new_string_lossy(action_str));

    emit_event(self, "on_watchdog", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_graphics_cb(virConnectPtr              conn,
               virDomainPtr               dom,
               int                        phase,
               const virDomainEventGraphicsAddress *local,
               const virDomainEventGraphicsAddress *remote,
               const char                *auth_scheme,
               const virDomainEventGraphicsSubject *subject,
               void                      *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    gchar                  *local_addr;
    gchar                  *remote_addr;
    const gchar            *phase_str;

    (void)conn;
    (void)subject;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (phase)
    {
    case VIR_DOMAIN_EVENT_GRAPHICS_CONNECT:     phase_str = "connect";     break;
    case VIR_DOMAIN_EVENT_GRAPHICS_INITIALIZE:  phase_str = "initialize";  break;
    case VIR_DOMAIN_EVENT_GRAPHICS_DISCONNECT:  phase_str = "disconnect";  break;
    default:                                    phase_str = "unknown";     break;
    }

    uuid = get_domain_uuid_string(dom);

    local_addr  = g_strdup_printf("%s:%s",
        (local != NULL && local->node != NULL) ? local->node : "",
        (local != NULL && local->service != NULL) ? local->service : "");
    remote_addr = g_strdup_printf("%s:%s",
        (remote != NULL && remote->node != NULL) ? remote->node : "",
        (remote != NULL && remote->service != NULL) ? remote->service : "");

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "phase",
        pod_variant_new_string_lossy(phase_str));
    g_variant_builder_add(&builder, "{sv}", "local_address",
        pod_variant_new_string_lossy(local_addr));
    g_variant_builder_add(&builder, "{sv}", "remote_address",
        pod_variant_new_string_lossy(remote_addr));
    g_variant_builder_add(&builder, "{sv}", "auth_scheme",
        pod_variant_new_string_lossy(auth_scheme != NULL ? auth_scheme : ""));

    emit_event(self, "on_graphics", g_variant_builder_end(&builder));

    g_free(uuid);
    g_free(local_addr);
    g_free(remote_addr);
    return 0;
}

static int
on_device_added_cb(virConnectPtr conn,
                   virDomainPtr  dom,
                   const char   *dev_alias,
                   void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);
    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "device_alias",
        pod_variant_new_string_lossy(dev_alias != NULL ? dev_alias : ""));

    emit_event(self, "on_device_added", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_device_removed_cb(virConnectPtr conn,
                     virDomainPtr  dom,
                     const char   *dev_alias,
                     void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);
    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "device_alias",
        pod_variant_new_string_lossy(dev_alias != NULL ? dev_alias : ""));

    emit_event(self, "on_device_removed", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_device_removal_failed_cb(virConnectPtr conn,
                            virDomainPtr  dom,
                            const char   *dev_alias,
                            void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);
    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "device_alias",
        pod_variant_new_string_lossy(dev_alias != NULL ? dev_alias : ""));

    emit_event(self, "on_device_removal_failed", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_disk_change_cb(virConnectPtr conn,
                  virDomainPtr  dom,
                  const char   *old_src_path,
                  const char   *new_src_path,
                  const char   *dev_alias,
                  int           reason,
                  void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    const gchar            *reason_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (reason)
    {
    case VIR_DOMAIN_EVENT_DISK_CHANGE_MISSING_ON_START:
        reason_str = "missing-on-start"; break;
    case VIR_DOMAIN_EVENT_DISK_DROP_MISSING_ON_START:
        reason_str = "drop-missing-on-start"; break;
    default:
        reason_str = "unknown"; break;
    }

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "old_src_path",
        pod_variant_new_string_lossy(old_src_path != NULL ? old_src_path : ""));
    g_variant_builder_add(&builder, "{sv}", "new_src_path",
        pod_variant_new_string_lossy(new_src_path != NULL ? new_src_path : ""));
    g_variant_builder_add(&builder, "{sv}", "dev_alias",
        pod_variant_new_string_lossy(dev_alias != NULL ? dev_alias : ""));
    g_variant_builder_add(&builder, "{sv}", "reason",
        pod_variant_new_string_lossy(reason_str));

    emit_event(self, "on_disk_change", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_tray_change_cb(virConnectPtr conn,
                  virDomainPtr  dom,
                  const char   *dev_alias,
                  int           reason,
                  void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    const gchar            *reason_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (reason)
    {
    case VIR_DOMAIN_EVENT_TRAY_CHANGE_OPEN:  reason_str = "open";  break;
    case VIR_DOMAIN_EVENT_TRAY_CHANGE_CLOSE: reason_str = "close"; break;
    default:                                 reason_str = "unknown"; break;
    }

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "dev_alias",
        pod_variant_new_string_lossy(dev_alias != NULL ? dev_alias : ""));
    g_variant_builder_add(&builder, "{sv}", "reason",
        pod_variant_new_string_lossy(reason_str));

    emit_event(self, "on_tray_change", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_block_job_cb(virConnectPtr conn,
                virDomainPtr  dom,
                const char   *disk,
                int           type,
                int           status,
                void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    const gchar            *type_str;
    const gchar            *status_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (type)
    {
    case VIR_DOMAIN_BLOCK_JOB_TYPE_PULL:    type_str = "pull";    break;
    case VIR_DOMAIN_BLOCK_JOB_TYPE_COPY:    type_str = "copy";    break;
    case VIR_DOMAIN_BLOCK_JOB_TYPE_COMMIT:  type_str = "commit";  break;
    case VIR_DOMAIN_BLOCK_JOB_TYPE_ACTIVE_COMMIT:
                                            type_str = "active-commit"; break;
    default:                                type_str = "unknown"; break;
    }

    switch (status)
    {
    case VIR_DOMAIN_BLOCK_JOB_COMPLETED: status_str = "completed"; break;
    case VIR_DOMAIN_BLOCK_JOB_FAILED:    status_str = "failed";    break;
    case VIR_DOMAIN_BLOCK_JOB_CANCELED:  status_str = "canceled";  break;
    case VIR_DOMAIN_BLOCK_JOB_READY:     status_str = "ready";     break;
    default:                             status_str = "unknown";   break;
    }

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "disk_path",
        pod_variant_new_string_lossy(disk != NULL ? disk : ""));
    g_variant_builder_add(&builder, "{sv}", "job_type",
        pod_variant_new_string_lossy(type_str));
    g_variant_builder_add(&builder, "{sv}", "status",
        pod_variant_new_string_lossy(status_str));

    emit_event(self, "on_block_job", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_agent_lifecycle_cb(virConnectPtr conn,
                      virDomainPtr  dom,
                      int           state,
                      int           reason,
                      void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    const gchar            *state_str;
    const gchar            *reason_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (state)
    {
    case VIR_CONNECT_DOMAIN_EVENT_AGENT_LIFECYCLE_STATE_CONNECTED:
        state_str = "connected"; break;
    case VIR_CONNECT_DOMAIN_EVENT_AGENT_LIFECYCLE_STATE_DISCONNECTED:
        state_str = "disconnected"; break;
    default:
        state_str = "unknown"; break;
    }

    switch (reason)
    {
    case VIR_CONNECT_DOMAIN_EVENT_AGENT_LIFECYCLE_REASON_UNKNOWN:
        reason_str = "unknown"; break;
    case VIR_CONNECT_DOMAIN_EVENT_AGENT_LIFECYCLE_REASON_DOMAIN_STARTED:
        reason_str = "domain-started"; break;
    case VIR_CONNECT_DOMAIN_EVENT_AGENT_LIFECYCLE_REASON_CHANNEL:
        reason_str = "channel"; break;
    default:
        reason_str = "other"; break;
    }

    uuid = get_domain_uuid_string(dom);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "state",
        pod_variant_new_string_lossy(state_str));
    g_variant_builder_add(&builder, "{sv}", "reason",
        pod_variant_new_string_lossy(reason_str));

    emit_event(self, "on_agent_lifecycle", g_variant_builder_end(&builder));

    g_free(uuid);
    return 0;
}

static int
on_memory_failure_cb(virConnectPtr conn,
                     virDomainPtr  dom,
                     int           recipient,
                     int           action,
                     unsigned int  flags,
                     void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    gchar                  *flags_str;
    const gchar            *recipient_str;
    const gchar            *action_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    switch (recipient)
    {
    case VIR_DOMAIN_EVENT_MEMORY_FAILURE_RECIPIENT_HYPERVISOR:
        recipient_str = "hypervisor"; break;
    case VIR_DOMAIN_EVENT_MEMORY_FAILURE_RECIPIENT_GUEST:
        recipient_str = "guest"; break;
    default:
        recipient_str = "unknown"; break;
    }

    switch (action)
    {
    case VIR_DOMAIN_EVENT_MEMORY_FAILURE_ACTION_IGNORE:
        action_str = "ignore"; break;
    case VIR_DOMAIN_EVENT_MEMORY_FAILURE_ACTION_INJECT:
        action_str = "inject"; break;
    case VIR_DOMAIN_EVENT_MEMORY_FAILURE_ACTION_FATAL:
        action_str = "fatal"; break;
    case VIR_DOMAIN_EVENT_MEMORY_FAILURE_ACTION_RESET:
        action_str = "reset"; break;
    default:
        action_str = "unknown"; break;
    }

    uuid = get_domain_uuid_string(dom);
    flags_str = g_strdup_printf("0x%x", flags);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "recipient",
        pod_variant_new_string_lossy(recipient_str));
    g_variant_builder_add(&builder, "{sv}", "action",
        pod_variant_new_string_lossy(action_str));
    g_variant_builder_add(&builder, "{sv}", "flags",
        pod_variant_new_string_lossy(flags_str));

    emit_event(self, "on_memory_failure", g_variant_builder_end(&builder));

    g_free(uuid);
    g_free(flags_str);
    return 0;
}

static int
on_migration_iteration_cb(virConnectPtr conn,
                          virDomainPtr  dom,
                          int           iteration,
                          void         *opaque)
{
    PodVmVirtmanagerModule *self;
    GVariantBuilder         builder;
    gchar                  *uuid;
    gchar                  *iter_str;

    (void)conn;
    self = POD_VM_VIRTMANAGER_MODULE(opaque);

    uuid     = get_domain_uuid_string(dom);
    iter_str = g_strdup_printf("%d", iteration);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "domain_name",
        pod_variant_new_string_lossy(virDomainGetName(dom)));
    g_variant_builder_add(&builder, "{sv}", "domain_uuid",
        pod_variant_new_string_lossy(uuid));
    g_variant_builder_add(&builder, "{sv}", "iteration",
        pod_variant_new_string_lossy(iter_str));

    emit_event(self, "on_migration_iteration", g_variant_builder_end(&builder));

    g_free(uuid);
    g_free(iter_str);
    return 0;
}

/* ================================================================
 * PodEventSource interface implementation
 * ================================================================ */

static void
deregister_callback(virConnectPtr conn, gint *cb_id)
{
    if (*cb_id >= 0)
    {
        virConnectDomainEventDeregisterAny(conn, *cb_id);
        *cb_id = -1;
    }
}

/* Closes the connection, if there is one. The caller is conn_lock's writer. */
static void
vm_close_connection(PodVmVirtmanagerModule *self)
{
    if (self->conn == NULL)
        return;

    deregister_callback(self->conn, &self->lifecycle_cb_id);
    deregister_callback(self->conn, &self->reboot_cb_id);
    deregister_callback(self->conn, &self->io_error_cb_id);
    deregister_callback(self->conn, &self->watchdog_cb_id);
    deregister_callback(self->conn, &self->graphics_cb_id);
    deregister_callback(self->conn, &self->device_added_cb_id);
    deregister_callback(self->conn, &self->device_removed_cb_id);
    deregister_callback(self->conn, &self->device_removal_failed_cb_id);
    deregister_callback(self->conn, &self->disk_change_cb_id);
    deregister_callback(self->conn, &self->tray_change_cb_id);
    deregister_callback(self->conn, &self->block_job_cb_id);
    deregister_callback(self->conn, &self->agent_lifecycle_cb_id);
    deregister_callback(self->conn, &self->migration_iteration_cb_id);
    deregister_callback(self->conn, &self->memory_failure_cb_id);

    virConnectClose(self->conn);
    self->conn = NULL;
}

/*
 * Opens the connection and registers every domain event callback on it.
 * The caller is conn_lock's writer.
 */
static gboolean
vm_open_connection(PodVmVirtmanagerModule  *self,
                   GError                 **error)
{
    self->conn = virConnectOpenAuth(self->uri,
                                    virConnectAuthPtrDefault, 0);
    if (self->conn == NULL)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "VmVirtmanagerModule: failed to connect to '%s': %s",
                    self->uri, virGetLastErrorMessage());
        return FALSE;
    }

    self->lifecycle_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_LIFECYCLE,
        VIR_DOMAIN_EVENT_CALLBACK(on_lifecycle_cb),
        self, NULL);

    self->reboot_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_REBOOT,
        VIR_DOMAIN_EVENT_CALLBACK(on_reboot_cb),
        self, NULL);

    self->io_error_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_IO_ERROR,
        VIR_DOMAIN_EVENT_CALLBACK(on_io_error_cb),
        self, NULL);

    self->watchdog_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_WATCHDOG,
        VIR_DOMAIN_EVENT_CALLBACK(on_watchdog_cb),
        self, NULL);

    self->graphics_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_GRAPHICS,
        VIR_DOMAIN_EVENT_CALLBACK(on_graphics_cb),
        self, NULL);

    self->device_added_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_DEVICE_ADDED,
        VIR_DOMAIN_EVENT_CALLBACK(on_device_added_cb),
        self, NULL);

    self->device_removed_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_DEVICE_REMOVED,
        VIR_DOMAIN_EVENT_CALLBACK(on_device_removed_cb),
        self, NULL);

    self->device_removal_failed_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_DEVICE_REMOVAL_FAILED,
        VIR_DOMAIN_EVENT_CALLBACK(on_device_removal_failed_cb),
        self, NULL);

    self->disk_change_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_DISK_CHANGE,
        VIR_DOMAIN_EVENT_CALLBACK(on_disk_change_cb),
        self, NULL);

    self->tray_change_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_TRAY_CHANGE,
        VIR_DOMAIN_EVENT_CALLBACK(on_tray_change_cb),
        self, NULL);

    self->block_job_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_BLOCK_JOB,
        VIR_DOMAIN_EVENT_CALLBACK(on_block_job_cb),
        self, NULL);

    self->agent_lifecycle_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_AGENT_LIFECYCLE,
        VIR_DOMAIN_EVENT_CALLBACK(on_agent_lifecycle_cb),
        self, NULL);

    self->migration_iteration_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_MIGRATION_ITERATION,
        VIR_DOMAIN_EVENT_CALLBACK(on_migration_iteration_cb),
        self, NULL);

    /* Memory failure needs libvirt 6.9.0; every other event here is
     * satisfied by 1.3.4, so this is the one callback worth gating rather
     * than raising the module's minimum libvirt for. When it is not
     * available the on_memory_failure event simply never fires. */
#if LIBVIR_CHECK_VERSION(6, 9, 0)
    self->memory_failure_cb_id = virConnectDomainEventRegisterAny(
        self->conn, NULL,
        VIR_DOMAIN_EVENT_ID_MEMORY_FAILURE,
        VIR_DOMAIN_EVENT_CALLBACK(on_memory_failure_cb),
        self, NULL);
#endif

    return TRUE;
}

/*
 * Whether the connection can still be used. Its libvirtd may have been
 * restarted or updated, or have crashed, and the handle then fails every
 * call for ever. -1 is a driver that cannot say, which is not a no.
 */
static gboolean
vm_connection_is_usable(PodVmVirtmanagerModule *self)
{
    return self->conn != NULL && virConnectIsAlive(self->conn) != 0;
}

gboolean
vm_hold_connection(PodVmVirtmanagerModule  *self,
                   GError                 **error)
{
    gboolean ok = TRUE;

    g_rw_lock_reader_lock(&self->conn_lock);
    if (vm_connection_is_usable(self))
        return TRUE;
    g_rw_lock_reader_unlock(&self->conn_lock);

    g_rw_lock_writer_lock(&self->conn_lock);
    /* Another thread may have reopened it while this one waited. */
    if (self->running && !vm_connection_is_usable(self))
    {
        g_message("VmVirtmanagerModule: the connection to '%s' is gone; "
                  "opening another", self->uri);
        vm_close_connection(self);
        ok = vm_open_connection(self, error);
    }
    g_rw_lock_writer_unlock(&self->conn_lock);
    if (!ok)
        return FALSE;

    g_rw_lock_reader_lock(&self->conn_lock);
    if (self->conn != NULL)
        return TRUE;
    g_rw_lock_reader_unlock(&self->conn_lock);

    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
                        "not connected to libvirt");
    return FALSE;
}

void
vm_release_connection(PodVmVirtmanagerModule *self)
{
    g_rw_lock_reader_unlock(&self->conn_lock);
}

/* Off the loop: opening a remote URI can take as long as its ssh does. */
static gpointer
vm_reconnect_thread(gpointer user_data)
{
    PodVmVirtmanagerModule *self = user_data;
    g_autoptr(GError)       error = NULL;

    if (vm_hold_connection(self, &error))
        vm_release_connection(self);
    else
        g_debug("VmVirtmanagerModule: not reconnected: %s", error->message);

    g_atomic_int_set(&self->reconnecting, 0);
    g_object_unref(self);
    return NULL;
}

/*
 * Looks after the connection when auto_reconnect is on. An action reopens
 * a dead one by itself; a program that only listens for events runs none,
 * and would hear nothing more.
 */
static gboolean
vm_reconnect_tick(gpointer user_data)
{
    g_autoptr(PodVmVirtmanagerModule) self = g_weak_ref_get(user_data);
    gboolean usable;

    if (self == NULL)
        return G_SOURCE_REMOVE;

    /* A writer is reopening or closing it already: nothing to do. */
    if (!g_rw_lock_reader_trylock(&self->conn_lock))
        return G_SOURCE_CONTINUE;
    usable = !self->running || vm_connection_is_usable(self);
    g_rw_lock_reader_unlock(&self->conn_lock);

    if (!usable &&
        g_atomic_int_compare_and_exchange(&self->reconnecting, 0, 1))
        g_thread_unref(g_thread_new("pod-libvirt", vm_reconnect_thread,
                                    g_object_ref(self)));

    return G_SOURCE_CONTINUE;
}

static void
vm_weak_ref_free(gpointer data)
{
    g_weak_ref_clear(data);
    g_free(data);
}

static gboolean
pod_vm_virtmanager_module_start(PodEventSource  *source,
                                GMainContext    *context,
                                GError         **error)
{
    PodVmVirtmanagerModule *self;

    self = POD_VM_VIRTMANAGER_MODULE(source);

    if (self->running)
    {
        /* Started already, which says nothing about the connection. */
        if (!vm_hold_connection(self, error))
            return FALSE;
        vm_release_connection(self);
        return TRUE;
    }

    if (self->uri == NULL || self->uri[0] == '\0')
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "VmVirtmanagerModule: no connection URI specified");
        return FALSE;
    }

    /* Register GLib event loop integration with libvirt */
    ensure_event_loop_registered(context);

    g_rw_lock_writer_lock(&self->conn_lock);
    if (!vm_open_connection(self, error))
    {
        g_rw_lock_writer_unlock(&self->conn_lock);
        return FALSE;
    }

    if (self->auto_reconnect)
    {
        GWeakRef *weak = g_new0(GWeakRef, 1);

        g_weak_ref_init(weak, self);
        self->reconnect_source = g_timeout_source_new_seconds(
            MAX(self->reconnect_interval_s, 1));
        g_source_set_callback(self->reconnect_source, vm_reconnect_tick,
                              weak, vm_weak_ref_free);
        g_source_attach(self->reconnect_source, event_loop_context);
    }

    self->running = TRUE;
    g_rw_lock_writer_unlock(&self->conn_lock);

    g_debug("VmVirtmanagerModule: started, connected to '%s'", self->uri);

    return TRUE;
}

static void
pod_vm_virtmanager_module_stop(PodEventSource *source)
{
    PodVmVirtmanagerModule *self;

    self = POD_VM_VIRTMANAGER_MODULE(source);

    g_rw_lock_writer_lock(&self->conn_lock);
    if (!self->running)
    {
        g_rw_lock_writer_unlock(&self->conn_lock);
        return;
    }

    self->running = FALSE;

    if (self->reconnect_source != NULL)
    {
        g_source_destroy(self->reconnect_source);
        g_clear_pointer(&self->reconnect_source, g_source_unref);
    }

    vm_close_connection(self);
    g_rw_lock_writer_unlock(&self->conn_lock);

    g_debug("VmVirtmanagerModule: stopped");
}

static PodEventKind
pod_vm_virtmanager_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_VM;
}

static const gchar *const *
pod_vm_virtmanager_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static const PodEventDataFieldInfo *
pod_vm_virtmanager_module_get_event_data_fields(PodEventSource *source,
                                                const gchar    *event_name,
                                                guint          *n_fields)
{
    (void)source;

    if (g_strcmp0(event_name, "on_lifecycle") == 0)
    {
        *n_fields = G_N_ELEMENTS(lifecycle_fields);
        return lifecycle_fields;
    }
    if (g_strcmp0(event_name, "on_reboot") == 0)
    {
        *n_fields = G_N_ELEMENTS(reboot_fields);
        return reboot_fields;
    }
    if (g_strcmp0(event_name, "on_io_error") == 0)
    {
        *n_fields = G_N_ELEMENTS(io_error_fields);
        return io_error_fields;
    }
    if (g_strcmp0(event_name, "on_watchdog") == 0)
    {
        *n_fields = G_N_ELEMENTS(watchdog_fields);
        return watchdog_fields;
    }
    if (g_strcmp0(event_name, "on_graphics") == 0)
    {
        *n_fields = G_N_ELEMENTS(graphics_fields);
        return graphics_fields;
    }
    if (g_strcmp0(event_name, "on_device_added") == 0)
    {
        *n_fields = G_N_ELEMENTS(device_added_fields);
        return device_added_fields;
    }
    if (g_strcmp0(event_name, "on_device_removed") == 0)
    {
        *n_fields = G_N_ELEMENTS(device_removed_fields);
        return device_removed_fields;
    }
    if (g_strcmp0(event_name, "on_device_removal_failed") == 0)
    {
        *n_fields = G_N_ELEMENTS(device_removal_failed_fields);
        return device_removal_failed_fields;
    }
    if (g_strcmp0(event_name, "on_disk_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(disk_change_fields);
        return disk_change_fields;
    }
    if (g_strcmp0(event_name, "on_tray_change") == 0)
    {
        *n_fields = G_N_ELEMENTS(tray_change_fields);
        return tray_change_fields;
    }
    if (g_strcmp0(event_name, "on_block_job") == 0)
    {
        *n_fields = G_N_ELEMENTS(block_job_fields);
        return block_job_fields;
    }
    if (g_strcmp0(event_name, "on_agent_lifecycle") == 0)
    {
        *n_fields = G_N_ELEMENTS(agent_lifecycle_fields);
        return agent_lifecycle_fields;
    }
    if (g_strcmp0(event_name, "on_memory_failure") == 0)
    {
        *n_fields = G_N_ELEMENTS(memory_failure_fields);
        return memory_failure_fields;
    }
    if (g_strcmp0(event_name, "on_migration_iteration") == 0)
    {
        *n_fields = G_N_ELEMENTS(migration_iteration_fields);
        return migration_iteration_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_vm_virtmanager_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_vm_virtmanager_module_start;
    iface->stop                  = pod_vm_virtmanager_module_stop;
    iface->get_event_kind        = pod_vm_virtmanager_module_get_event_kind;
    iface->get_supported_events  = pod_vm_virtmanager_module_get_supported_events;
    iface->get_event_data_fields = pod_vm_virtmanager_module_get_event_data_fields;
}
