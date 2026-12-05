/*
 * pod-idle-module.c - Idle module: shared helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Session idle / lock / suspend monitoring via GNOME Mutter IdleMonitor,
 * GNOME ScreenSaver, and systemd-logind.
 *
 * Event source logic: pod-idle-source.c
 * Event handler logic: pod-idle-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-idle-private.h"

/* ------------------------------------------------------------------ */
/* Shared helpers                                                     */
/* ------------------------------------------------------------------ */

gint
pod_idle_get_seconds(PodIdleModule *self)
{
    GVariant *ret;
    guint64   ms = 0;

    if (self->idle_proxy == NULL)
        self->idle_proxy = g_dbus_proxy_new_for_bus_sync(
            G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
            MUTTER_IDLE_NAME, MUTTER_IDLE_PATH, MUTTER_IDLE_IFACE, NULL, NULL);

    if (self->idle_proxy == NULL)
        return -1;

    ret = g_dbus_proxy_call_sync(self->idle_proxy, "GetIdletime", NULL,
                                 G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (ret == NULL)
        return -1;

    g_variant_get(ret, "(t)", &ms);
    g_variant_unref(ret);
    return (gint)(ms / 1000);
}

GVariant *
pod_idle_build_status(PodIdleModule *self)
{
    GVariantBuilder b;
    gint            secs = pod_idle_get_seconds(self);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "idle_seconds",
                          g_variant_new_int32(secs >= 0 ? secs : 0));
    g_variant_builder_add(&b, "{sv}", "locked",
                          pod_variant_new_string_lossy(self->locked ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "inhibited",
                          pod_variant_new_string_lossy(self->inhibit_fd >= 0 ? "true"
                                                                     : "false"));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodIdleModule, pod_idle_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_idle_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_idle_module_event_handler_init))

enum
{
    PROP_0,
    PROP_POLL_INTERVAL,
    N_IDLE_PROPERTIES
};

static GParamSpec *idle_properties[N_IDLE_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule overrides                                                */
/* ------------------------------------------------------------------ */

static const gchar *
pod_idle_module_get_name(PodModule *module)
{
    (void)module;
    return "idle";
}

static const gchar *
pod_idle_module_get_description(PodModule *module)
{
    (void)module;
    return "Session idle, lock, and suspend event source + handler "
           "(GNOME Mutter / ScreenSaver / systemd-logind)";
}

static const gchar *
pod_idle_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  idle:\n"
        "    enabled: true\n";
}

static const gchar *
pod_idle_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  idle:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([poll_interval_s])   Create an idle/lock/suspend source + handler\n"
        "    poll_interval_s (integer, optional): how often to poll idle time.\n"
        "      Default: 2 seconds.\n"
        "\n"
        "BACKEND\n"
        "  Idle time via GNOME Mutter IdleMonitor (session bus); lock/unlock via\n"
        "  GNOME ScreenSaver; suspend/resume via systemd-logind (system bus).\n"
        "  Each source degrades independently if its service is unavailable.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_idle(N)        The session has been idle for N seconds (edge)\n"
        "    Data: idle_seconds (int)\n"
        "  on_active         The user became active again (idle reset)\n"
        "  on_lock           The screen was locked\n"
        "  on_unlock         The screen was unlocked\n"
        "  on_suspend        The system is about to suspend\n"
        "  on_resume         The system resumed from suspend\n"
        "\n"
        "HANDLERS\n"
        "  lock              Lock the screen\n"
        "  suspend           Suspend the system\n"
        "  inhibit           Block idle/sleep/lid until uninhibit (logind)\n"
        "    Params: what (string, optional): sleep|idle|shutdown (default sleep)\n"
        "  uninhibit         Release a held inhibitor\n"
        "  get_status        Return idle_seconds, locked, inhibited\n"
        "\n"
        "EXAMPLES\n"
        "  pod session = idle->new();\n"
        "  session->on_idle(300) => power->change_power_profile(\"power-saver\");\n"
        "  session->on_active    => power->change_power_profile(\"balanced\");\n"
        "  session->on_lock      => mpris->pause();\n"
        "  session->on_suspend   => wifi->disable(\"wlan0\");\n"
        "  session->on_resume    => wifi->scan();\n"
        "\n"
        "  # Keep the machine awake during a long job\n"
        "  builder->on_start => idle->inhibit(\"idle\");\n"
        "  builder->on_done  => idle->uninhibit();\n"
        "\n"
        "NOTES\n"
        "  - on_idle(N) is edge-triggered (fires once at N seconds) and re-arms\n"
        "    after the user becomes active. N is in seconds.\n"
        "  - Idle time needs GNOME Mutter; lock/unlock needs GNOME ScreenSaver;\n"
        "    suspend/resume needs systemd-logind. Missing pieces just go quiet.\n"
        "  - Booleans in event/status data are the strings \"true\"/\"false\".\n";
}

static gboolean
pod_idle_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_idle_module_deactivate(PodModule *module)
{
    PodIdleModule *self = POD_IDLE_MODULE(module);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_idle_module_configure(PodModule *module,
                          gpointer   config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_idle_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    guint poll = IDLE_DEFAULT_POLL_S;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        guint64      val = g_ascii_strtoull(arg, NULL, 10);
        if (val > 0 && val <= G_MAXUINT)
            poll = (guint)val;
    }

    return POD_MODULE(g_object_new(POD_TYPE_IDLE_MODULE,
                                   "poll-interval", poll, NULL));
}

static const PodConstructorParamInfo idle_constructor_params[] = {
    {
        "poll_interval_s", "integer",
        "Seconds between idle-time polls. Default: 2.", FALSE
    }
};

static const PodConstructorParamInfo *
pod_idle_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(idle_constructor_params);
    return idle_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_idle_module_get_property(GObject *object, guint prop_id,
                             GValue *value, GParamSpec *pspec)
{
    PodIdleModule *self = POD_IDLE_MODULE(object);

    switch (prop_id)
    {
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_idle_module_set_property(GObject *object, guint prop_id,
                             const GValue *value, GParamSpec *pspec)
{
    PodIdleModule *self = POD_IDLE_MODULE(object);

    switch (prop_id)
    {
    case PROP_POLL_INTERVAL:
        self->poll_interval = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_idle_module_dispose(GObject *object)
{
    PodIdleModule *self = POD_IDLE_MODULE(object);

    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    if (self->inhibit_fd >= 0)
    {
        close(self->inhibit_fd);
        self->inhibit_fd = -1;
    }

    g_clear_object(&self->idle_proxy);
    g_clear_object(&self->ss_proxy);
    g_clear_object(&self->login_proxy);

    G_OBJECT_CLASS(pod_idle_module_parent_class)->dispose(object);
}

static void
pod_idle_module_class_init(PodIdleModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_idle_module_get_property;
    object_class->set_property = pod_idle_module_set_property;
    object_class->dispose      = pod_idle_module_dispose;

    module_class->get_name               = pod_idle_module_get_name;
    module_class->get_description        = pod_idle_module_get_description;
    module_class->get_config_example     = pod_idle_module_get_config_example;
    module_class->get_help               = pod_idle_module_get_help;
    module_class->activate               = pod_idle_module_activate;
    module_class->deactivate             = pod_idle_module_deactivate;
    module_class->configure              = pod_idle_module_configure;
    module_class->create_instance        = pod_idle_module_create_instance;
    module_class->get_constructor_params = pod_idle_module_get_constructor_params;

    idle_properties[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval", "Poll interval",
                          "Seconds between idle-time polls",
                          1, G_MAXUINT, IDLE_DEFAULT_POLL_S,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_IDLE_PROPERTIES,
                                      idle_properties);
}

static void
pod_idle_module_init(PodIdleModule *self)
{
    self->poll_interval = IDLE_DEFAULT_POLL_S;
    self->monitoring    = FALSE;
    self->context       = NULL;
    self->idle_proxy    = NULL;
    self->ss_proxy      = NULL;
    self->login_proxy   = NULL;
    self->poll_source   = NULL;
    self->inhibit_fd    = -1;
    self->have_state    = FALSE;
    self->idle_seconds  = -1;
    self->locked        = FALSE;
    self->have_lock     = FALSE;
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_IDLE_MODULE;
}
