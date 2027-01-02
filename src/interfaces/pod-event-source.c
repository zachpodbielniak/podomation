/*
 * pod-event-source.c - Interface for event-producing modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-event-source.h"
#include "../module/pod-module.h"

/**
 * SECTION:pod-event-source
 * @title: PodEventSource
 * @short_description: Interface for event-producing modules
 *
 * #PodEventSource is a GInterface that modules implement when they
 * produce events (timers, filesystem watchers, HTTP listeners, etc.).
 *
 * Event sources emit the #PodEventSource::event-fired signal when
 * something interesting happens. The signal carries an event name
 * (string) and event data (#GVariant) that handlers can inspect.
 */

G_DEFINE_INTERFACE(PodEventSource, pod_event_source, G_TYPE_OBJECT)

static void
pod_event_source_default_init(PodEventSourceInterface *iface)
{
    (void)iface;

    /**
     * PodEventSource::event-fired:
     * @source: the #PodEventSource that fired the event
     * @event_name: the name of the event
     * @event_data: (nullable): a #GVariant containing event payload data
     *
     * Emitted when this event source fires an event. Handlers connected
     * to this signal inspect @event_name and @event_data to determine
     * what action to take.
     *
     * It may be emitted on any thread. The engine dispatches the event on
     * its own: at once if that is the thread, and when its main context is
     * iterated next if it is not.
     */
    g_signal_new("event-fired",
                 G_TYPE_FROM_INTERFACE(iface),
                 G_SIGNAL_RUN_LAST,
                 0,                          /* class offset (none for interface) */
                 NULL, NULL,                 /* accumulator, accu_data */
                 NULL,                       /* c_marshaller (use generic) */
                 G_TYPE_NONE,                /* return type */
                 2,                          /* n_params */
                 G_TYPE_STRING,              /* event_name */
                 G_TYPE_VARIANT);            /* event_data */
}

gboolean
pod_event_source_start(PodEventSource  *self,
                       GMainContext    *context,
                       GError         **error)
{
    PodEventSourceInterface *iface;

    g_return_val_if_fail(POD_IS_EVENT_SOURCE(self), FALSE);

    iface = POD_EVENT_SOURCE_GET_IFACE(self);
    g_return_val_if_fail(iface->start != NULL, FALSE);

    /* Here, and not in each webhook module, so that the next one has it. */
    if (POD_IS_MODULE(self) &&
        !pod_module_check_credentials(POD_MODULE(self), error))
        return FALSE;

    /*
     * Start with @context pushed. A SoupServer, a GSocketService, a
     * GSubprocess wait or any *_async() call made during start attaches
     * to the thread-default context, not to the one passed here, and
     * the engine names its context without necessarily pushing it -- so
     * a source that read only its argument for the sources it attached
     * itself still bound a port, or started a read, on a loop nobody ran
     * (VENTURE #896). A source that attaches more later, from its own
     * callbacks, has to keep @context and push it there too.
     */
    if (context != NULL)
    {
        gboolean ok;

        g_main_context_push_thread_default(context);
        ok = iface->start(self, context, error);
        g_main_context_pop_thread_default(context);

        return ok;
    }

    return iface->start(self, context, error);
}

void
pod_event_source_stop(PodEventSource *self)
{
    PodEventSourceInterface *iface;

    g_return_if_fail(POD_IS_EVENT_SOURCE(self));

    iface = POD_EVENT_SOURCE_GET_IFACE(self);
    g_return_if_fail(iface->stop != NULL);

    iface->stop(self);
}

PodEventKind
pod_event_source_get_event_kind(PodEventSource *self)
{
    PodEventSourceInterface *iface;

    g_return_val_if_fail(POD_IS_EVENT_SOURCE(self), POD_EVENT_KIND_CUSTOM);

    iface = POD_EVENT_SOURCE_GET_IFACE(self);
    g_return_val_if_fail(iface->get_event_kind != NULL, POD_EVENT_KIND_CUSTOM);

    return iface->get_event_kind(self);
}

const gchar *const *
pod_event_source_get_supported_events(PodEventSource *self)
{
    PodEventSourceInterface *iface;

    g_return_val_if_fail(POD_IS_EVENT_SOURCE(self), NULL);

    iface = POD_EVENT_SOURCE_GET_IFACE(self);
    g_return_val_if_fail(iface->get_supported_events != NULL, NULL);

    return iface->get_supported_events(self);
}

const PodEventDataFieldInfo *
pod_event_source_get_event_data_fields(PodEventSource *self,
                                        const gchar    *event_name,
                                        guint          *n_fields)
{
    PodEventSourceInterface *iface;

    g_return_val_if_fail(POD_IS_EVENT_SOURCE(self), NULL);
    g_return_val_if_fail(event_name != NULL, NULL);
    g_return_val_if_fail(n_fields != NULL, NULL);

    *n_fields = 0;

    iface = POD_EVENT_SOURCE_GET_IFACE(self);

    if (iface->get_event_data_fields == NULL)
        return NULL;

    return iface->get_event_data_fields(self, event_name, n_fields);
}
