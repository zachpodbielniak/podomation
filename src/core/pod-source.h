/*
 * pod-source.h - Attach a GSource to a context and hold it, not its id
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * A GSource id is only meaningful inside the GMainContext the source was
 * attached to, and every context numbers its sources from 1. So the pair
 *
 *     self->source_id = g_source_attach(gsource, context);
 *     ...
 *     g_source_remove(self->source_id);
 *
 * is two bugs whenever @context is not the global default -- which is
 * every embedded engine, since pod_engine_get_main_context() hands a
 * source module the context the *application* pushed:
 *
 *   1. g_source_remove() searches the default context only. It does not
 *      find the source, so the timer is never destroyed: it keeps firing
 *      into a stopped module and the module leaks it.
 *   2. If the default context happens to have a source with the same
 *      small integer -- and both contexts start at 1 -- that unrelated
 *      source is destroyed instead. g_source_remove() reports nothing
 *      when it succeeds, so this is silent in both directions.
 *
 * The remedy is to keep the GSource pointer. These helpers make that the
 * short spelling: pod_timeout_source_attach() returns the source with a
 * reference the caller owns, and pod_source_clear() destroys it against
 * whatever context it is actually on.
 *
 * They are `static inline` rather than exported functions on purpose. A
 * module is a .so with no library on its link line: it resolves every
 * pod_* symbol from the process that dlopen()s it, and a static archive
 * only contributes the objects something already referenced. So an
 * exported helper used by modules and by nothing in the binary linking
 * them is an undefined symbol at load time -- which is a runtime failure
 * in a test binary that links libpodomation and passes its own link
 * step. Defining them here costs a few lines per translation unit and
 * cannot fail that way.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/**
 * pod_source_attach:
 * @source: (transfer full): the source to attach
 * @context: (nullable): the context to attach it to
 *
 * Attaches @source to @context and hands back the caller's reference
 * rather than an id.
 *
 * A %NULL @context is the **global default** context -- not the
 * thread-default, and this is worth spelling out because the opposite is
 * easy to assume and was asserted here in prose before it was checked.
 * `g_source_attach(src, NULL)` is what `g_timeout_add()` and
 * `g_idle_add()` do, so passing %NULL is these helpers behaving exactly
 * like the functions they exist to replace: it fixes the removal half
 * and nothing else. Verified against GLib 2.88.3 with a thread-default
 * pushed; `tests/test-source-helpers.c` pins it.
 *
 * A caller with no context of its own wants
 * `g_main_context_get_thread_default()`, which is %NULL only when there
 * is genuinely nothing pushed.
 *
 * Returns: (transfer full): @source
 */
static inline GSource *
pod_source_attach(GSource      *source,
                  GMainContext *context)
{
    g_return_val_if_fail(source != NULL, NULL);

    /*
     * The return of g_source_attach() is deliberately discarded. It is
     * an id scoped to @context, and handing one back is what invites the
     * g_source_remove() this exists to replace.
     */
    (void)g_source_attach(source, context);

    return source;
}

/**
 * pod_timeout_source_attach:
 * @context: (nullable): the context to attach to; %NULL is the
 *   global default, see pod_source_attach()
 * @interval_ms: timeout in milliseconds
 * @func: (scope notified): the callback
 * @data: user data for @func
 *
 * The context-safe replacement for g_timeout_add(), which always
 * attaches to the global default however the thread-default is set.
 * Context-safe because it *takes* one, not because %NULL means
 * something better.
 *
 * Returns: (transfer full): the attached source
 */
static inline GSource *
pod_timeout_source_attach(GMainContext *context,
                          guint         interval_ms,
                          GSourceFunc   func,
                          gpointer      data)
{
    GSource *source;

    g_return_val_if_fail(func != NULL, NULL);

    source = g_timeout_source_new(interval_ms);
    g_source_set_callback(source, func, data, NULL);

    return pod_source_attach(source, context);
}

/**
 * pod_timeout_source_attach_seconds:
 * @context: (nullable): the context to attach to; %NULL is the
 *   global default, see pod_source_attach()
 * @interval_s: timeout in seconds
 * @func: (scope notified): the callback
 * @data: user data for @func
 *
 * The context-safe replacement for g_timeout_add_seconds().
 *
 * Returns: (transfer full): the attached source
 */
static inline GSource *
pod_timeout_source_attach_seconds(GMainContext *context,
                                  guint         interval_s,
                                  GSourceFunc   func,
                                  gpointer      data)
{
    GSource *source;

    g_return_val_if_fail(func != NULL, NULL);

    source = g_timeout_source_new_seconds(interval_s);
    g_source_set_callback(source, func, data, NULL);

    return pod_source_attach(source, context);
}

/**
 * pod_idle_source_attach:
 * @context: (nullable): the context to attach to; %NULL is the
 *   global default, see pod_source_attach()
 * @func: (scope notified): the callback
 * @data: user data for @func
 *
 * The context-safe replacement for g_idle_add().
 *
 * Returns: (transfer full): the attached source
 */
static inline GSource *
pod_idle_source_attach(GMainContext *context,
                       GSourceFunc   func,
                       gpointer      data)
{
    GSource *source;

    g_return_val_if_fail(func != NULL, NULL);

    source = g_idle_source_new();
    g_source_set_callback(source, func, data, NULL);

    return pod_source_attach(source, context);
}

/**
 * pod_io_watch_source_attach:
 * @context: (nullable): the context to attach to; %NULL is the
 *   global default, see pod_source_attach()
 * @channel: the channel to watch
 * @condition: the condition to watch for
 * @func: (scope notified): the callback
 * @data: user data for @func
 *
 * The context-safe replacement for g_io_add_watch(), which always
 * attaches to the global default however the thread-default is set.
 *
 * This one matters more than the timers it sits beside: an fd watch on
 * the wrong loop is not a slow feature, it is a device, a FIFO or a
 * libvirt socket that is never read at all, behind a module that
 * reports itself as running.
 *
 * Returns: (transfer full): the attached source
 */
static inline GSource *
pod_io_watch_source_attach(GMainContext *context,
                           GIOChannel   *channel,
                           GIOCondition  condition,
                           GIOFunc       func,
                           gpointer      data)
{
    GSource *source;

    g_return_val_if_fail(channel != NULL, NULL);
    g_return_val_if_fail(func != NULL, NULL);

    source = g_io_create_watch(channel, condition);

    /*
     * G_SOURCE_FUNC() rather than a plain cast: a GIOFunc and a
     * GSourceFunc are not compatible function types and
     * -Wcast-function-type says so. This is exactly what
     * g_io_add_watch_full() does internally -- a GIOChannel source
     * dispatches its callback as a GIOFunc.
     */
    g_source_set_callback(source, G_SOURCE_FUNC(func), data, NULL);

    return pod_source_attach(source, context);
}

/**
 * pod_source_clear:
 * @source: (inout) (nullable): location of the held #GSource
 *
 * Destroys the source against the context it is on, drops the caller's
 * reference and sets *@source to %NULL. Safe on a location already
 * holding %NULL, and safe to call twice.
 *
 * This is what replaces g_source_remove(): a #GSource knows its own
 * context and an id does not.
 */
static inline void
pod_source_clear(GSource **source)
{
    GSource *held;

    if (source == NULL || *source == NULL)
        return;

    held = *source;
    *source = NULL;

    /*
     * g_source_destroy() finds the context from the source itself, so
     * this works wherever it was attached -- which is the whole point.
     * The unref is ours: pod_source_attach() kept the caller's
     * reference rather than dropping it the way the id-based idiom does.
     */
    g_source_destroy(held);
    g_source_unref(held);
}

G_END_DECLS
