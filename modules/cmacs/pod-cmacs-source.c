/*
 * pod-cmacs-source.c - cmacs PodEventSource implementation
 *
 * Subscribes to every D-Bus signal cmacs emits on /org/cmacs/Editor and maps
 * each to a Podomation event. Known signals get a dedicated event name with
 * named payload fields (driven by the event descriptor table); the Events.Event
 * firehose becomes on_event with its data flattened; any other signal surfaces
 * as on_<member> with arg0..argN.
 *
 * Shared helpers and the descriptor tables: pod-cmacs-module.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-cmacs-private.h"

/* ------------------------------------------------------------------ */
/* Event payload builders                                             */
/* ------------------------------------------------------------------ */

/* Map the positional signal args to the descriptor's named fields. */
static GVariant *
cmacs_build_event_data(const CmacsEventDesc *desc,
                       GVariant             *params)
{
    GVariantBuilder b;
    guint           n = 0;
    guint           i;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        n = (guint)g_variant_n_children(params);

    for (i = 0; i < desc->n_fields && i < n; i++)
    {
        GVariant *child = g_variant_get_child_value(params, i);
        pod_cmacs_add_sv(&b, desc->fields[i].name, child);
        g_variant_unref(child);
    }

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* Unpack the (sssa{sv}t) firehose signal into a flat a{sv}. */
static GVariant *
cmacs_build_firehose_data(GVariant *params)
{
    GVariantBuilder b;
    const gchar    *category = NULL;
    const gchar    *name     = NULL;
    const gchar    *detail   = NULL;
    GVariant       *data     = NULL;
    guint64         ts       = 0;
    gchar          *etype;
    gchar          *tsstr;

    g_variant_get(params, "(&s&s&s@a{sv}t)",
                  &category, &name, &detail, &data, &ts);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "category",
                          pod_variant_new_string_lossy(category != NULL ? category : ""));
    g_variant_builder_add(&b, "{sv}", "name",
                          pod_variant_new_string_lossy(name != NULL ? name : ""));
    g_variant_builder_add(&b, "{sv}", "detail",
                          pod_variant_new_string_lossy(detail != NULL ? detail : ""));

    etype = g_strdup_printf("%s/%s",
                            category != NULL ? category : "",
                            name != NULL ? name : "");
    g_variant_builder_add(&b, "{sv}", "event_type", pod_variant_new_string_lossy(etype));
    g_free(etype);

    tsstr = g_strdup_printf("%" G_GUINT64_FORMAT, ts);
    g_variant_builder_add(&b, "{sv}", "timestamp_us", pod_variant_new_string_lossy(tsstr));
    g_free(tsstr);

    if (data != NULL)
    {
        GVariantIter iter;
        gchar       *key;
        GVariant    *val;

        g_variant_iter_init(&iter, data);
        while (g_variant_iter_next(&iter, "{sv}", &key, &val))
        {
            pod_cmacs_add_sv(&b, key, val);
            g_free(key);
            g_variant_unref(val);
        }
        g_variant_unref(data);
    }

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* Fallback: name the positional args arg0..argN for an unknown signal. */
static GVariant *
cmacs_build_generic_data(GVariant *params)
{
    GVariantBuilder b;
    guint           n = 0;
    guint           i;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        n = (guint)g_variant_n_children(params);

    for (i = 0; i < n; i++)
    {
        GVariant *child = g_variant_get_child_value(params, i);
        gchar    *key   = g_strdup_printf("arg%u", i);
        pod_cmacs_add_sv(&b, key, child);
        g_free(key);
        g_variant_unref(child);
    }

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* Signal dispatch (testable without a live bus)                      */
/* ------------------------------------------------------------------ */

void
pod_cmacs_dispatch_signal(PodCmacsModule *self,
                          const gchar    *interface_name,
                          const gchar    *signal_name,
                          GVariant       *parameters)
{
    const CmacsEventDesc *desc;
    GVariant             *data;

    (void)interface_name;

    if (signal_name == NULL)
        return;

    /* Firehose: Events.Event (s s s a{sv} t). */
    if (g_strcmp0(signal_name, "Event") == 0 &&
        parameters != NULL &&
        g_variant_is_of_type(parameters, G_VARIANT_TYPE("(sssa{sv}t)")))
    {
        data = cmacs_build_firehose_data(parameters);
        g_signal_emit_by_name(self, "event-fired", "on_event", data);
        g_variant_unref(data);
        return;
    }

    /* Known typed signal. */
    desc = pod_cmacs_event_lookup(signal_name);
    if (desc != NULL)
    {
        data = cmacs_build_event_data(desc, parameters);
        g_signal_emit_by_name(self, "event-fired", desc->event_name, data);
        g_variant_unref(data);
        return;
    }

    /* Unknown signal: synthesize on_<member> with arg0..argN. */
    {
        gchar *name = pod_cmacs_member_to_event(signal_name);
        data = cmacs_build_generic_data(parameters);
        g_signal_emit_by_name(self, "event-fired", name, data);
        g_variant_unref(data);
        g_free(name);
    }
}

static void
cmacs_on_signal(GDBusConnection *connection,
                const gchar     *sender_name,
                const gchar     *object_path,
                const gchar     *interface_name,
                const gchar     *signal_name,
                GVariant        *parameters,
                gpointer         user_data)
{
    (void)connection;
    (void)sender_name;
    (void)object_path;

    pod_cmacs_dispatch_signal(POD_CMACS_MODULE(user_data),
                              interface_name, signal_name, parameters);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_cmacs_module_start(PodEventSource  *source,
                       GMainContext    *context,
                       GError         **error)
{
    PodCmacsModule *self = POD_CMACS_MODULE(source);

    (void)context;

    if (self->monitoring)
        return TRUE;

    if (pod_cmacs_connection(self) == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            "cmacs: could not connect to the session bus");
        return FALSE;
    }

    /*
     * Subscribe to ALL signals (interface = NULL, member = NULL) on the cmacs
     * object path, scoped to the target instance's well-known name. The
     * descriptor table names the known ones; anything else falls through to a
     * synthesized on_<member>. Signals are edge events, so there is no startup
     * state to prime.
     */
    self->subscription_id = g_dbus_connection_signal_subscribe(
        self->connection,
        self->bus_name,        /* sender (well-known name) */
        NULL,                  /* interface -- all */
        NULL,                  /* member -- all */
        CMACS_OBJECT_PATH,     /* object path */
        NULL,                  /* arg0 -- no filtering */
        G_DBUS_SIGNAL_FLAGS_NONE,
        cmacs_on_signal,
        self,
        NULL);

    self->monitoring = TRUE;
    return TRUE;
}

static void
pod_cmacs_module_stop(PodEventSource *source)
{
    PodCmacsModule *self = POD_CMACS_MODULE(source);

    if (self->connection != NULL && self->subscription_id != 0)
        g_dbus_connection_signal_unsubscribe(self->connection,
                                             self->subscription_id);
    self->subscription_id = 0;
    self->monitoring      = FALSE;
    /* Keep the connection: the handler reuses it. dispose() clears it. */
}

static PodEventKind
pod_cmacs_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CMACS;
}

static const gchar *const *
pod_cmacs_module_get_supported_events(PodEventSource *source)
{
    static gsize        once  = 0;
    static const gchar **names = NULL;

    (void)source;

    if (g_once_init_enter(&once))
    {
        guint n = 0;
        guint i;

        while (cmacs_event_table[n].event_name != NULL)
            n++;
        names = g_new0(const gchar *, n + 1);
        for (i = 0; i < n; i++)
            names[i] = cmacs_event_table[i].event_name;
        g_once_init_leave(&once, 1);
    }

    return (const gchar *const *)names;
}

static const PodEventDataFieldInfo *
pod_cmacs_module_get_event_data_fields(PodEventSource *source,
                                       const gchar    *event_name,
                                       guint          *n_fields)
{
    guint i;

    (void)source;

    for (i = 0; cmacs_event_table[i].event_name != NULL; i++)
    {
        if (g_strcmp0(cmacs_event_table[i].event_name, event_name) == 0)
        {
            if (cmacs_event_table[i].n_fields == 0)
            {
                *n_fields = 0;
                return NULL;
            }
            *n_fields = cmacs_event_table[i].n_fields;
            return cmacs_event_table[i].fields;
        }
    }

    *n_fields = 0;
    return NULL;
}

void
pod_cmacs_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_cmacs_module_start;
    iface->stop                  = pod_cmacs_module_stop;
    iface->get_event_kind        = pod_cmacs_module_get_event_kind;
    iface->get_supported_events  = pod_cmacs_module_get_supported_events;
    iface->get_event_data_fields = pod_cmacs_module_get_event_data_fields;
}
