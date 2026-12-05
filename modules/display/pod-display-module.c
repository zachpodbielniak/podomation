/*
 * pod-display-module.c - Display module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitor hotplug + resolution via GNOME Mutter DisplayConfig, lid state via
 * UPower, brightness via gnome-settings-daemon, night light via GSettings.
 *
 * Source logic:  pod-display-source.c
 * Handler logic: pod-display-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-display-private.h"

/* ------------------------------------------------------------------ */
/* Mutter DisplayConfig query                                         */
/* ------------------------------------------------------------------ */

gint
pod_display_query(PodDisplayModule *self, gchar **out_sig)
{
    GVariant     *state;
    GVariantIter *mons;
    GVariant     *mon;
    GString      *sig;
    gint          count = 0;

    if (out_sig != NULL)
        *out_sig = NULL;
    if (self->dc_proxy == NULL)
        return -1;

    state = g_dbus_proxy_call_sync(self->dc_proxy, "GetCurrentState", NULL,
                                   G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
    if (state == NULL)
        return -1;

    sig = g_string_new(NULL);
    g_variant_get_child(state, 1, "a((ssss)a(siiddada{sv})a{sv})", &mons);
    while ((mon = g_variant_iter_next_value(mons)) != NULL)
    {
        GVariant     *info = g_variant_get_child_value(mon, 0);
        const gchar  *connector = NULL;
        GVariantIter *modes;
        GVariant     *mode;
        gint          cw = 0;
        gint          ch = 0;

        g_variant_get_child(info, 0, "&s", &connector);
        g_variant_get_child(mon, 1, "a(siiddada{sv})", &modes);
        while ((mode = g_variant_iter_next_value(modes)) != NULL)
        {
            GVariant *mprops = g_variant_get_child_value(mode, 6);
            gboolean  cur = FALSE;
            g_variant_lookup(mprops, "is-current", "b", &cur);
            if (cur)
            {
                g_variant_get_child(mode, 1, "i", &cw);
                g_variant_get_child(mode, 2, "i", &ch);
            }
            g_variant_unref(mprops);
            g_variant_unref(mode);
        }
        g_variant_iter_free(modes);

        g_string_append_printf(sig, "%s:%dx%d;",
                               connector != NULL ? connector : "?", cw, ch);
        count++;
        g_variant_unref(info);
        g_variant_unref(mon);
    }
    g_variant_iter_free(mons);
    g_variant_unref(state);

    if (out_sig != NULL)
        *out_sig = g_string_free(sig, FALSE);
    else
        g_string_free(sig, TRUE);
    return count;
}

GVariant *
pod_display_get_monitors(PodDisplayModule *self)
{
    GVariantBuilder b;
    gchar          *sig = NULL;
    gint            n   = pod_display_query(self, &sig);

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "count",
                          g_variant_new_int32(n >= 0 ? n : 0));
    g_variant_builder_add(&b, "{sv}", "monitors",
                          pod_variant_new_string_lossy(sig != NULL ? sig : ""));
    g_free(sig);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodDisplayModule, pod_display_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_display_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_display_module_event_handler_init))

static const gchar *
pod_display_module_get_name(PodModule *module)
{
    (void)module;
    return "display";
}

static const gchar *
pod_display_module_get_description(PodModule *module)
{
    (void)module;
    return "Monitor hotplug, lid, resolution, brightness and night light "
           "(GNOME Mutter / UPower / settings-daemon)";
}

static const gchar *
pod_display_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  display:\n"
        "    enabled: true\n";
}

static const gchar *
pod_display_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  display:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new()   Create a display source + handler\n"
        "\n"
        "BACKEND\n"
        "  Monitors/resolution via GNOME Mutter DisplayConfig (session bus); lid\n"
        "  state via UPower (system bus); brightness via gnome-settings-daemon;\n"
        "  night light via GSettings. Each piece degrades independently.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_monitor_connected      A monitor was plugged in\n"
        "  on_monitor_disconnected   A monitor was unplugged\n"
        "  on_resolution_change      A monitor's resolution changed\n"
        "  on_lid_close              The laptop lid was closed\n"
        "  on_lid_open               The laptop lid was opened\n"
        "    Data: count, monitors\n"
        "\n"
        "HANDLERS\n"
        "  set_brightness     Set screen brightness percent\n"
        "    Params: percent (string, required): 0-100\n"
        "  brightness_up      Step brightness up\n"
        "  brightness_down    Step brightness down\n"
        "  set_night_light    Enable/disable night light\n"
        "    Params: enable (string, optional): true|false (default true)\n"
        "  get_monitors       Return monitor count + signature\n"
        "\n"
        "EXAMPLES\n"
        "  pod screens = display->new();\n"
        "  screens->on_monitor_connected => display->set_brightness(\"80\");\n"
        "  screens->on_lid_close         => idle->suspend();\n"
        "  sunset->on_tick               => display->set_night_light(\"true\");\n"
        "\n"
        "NOTES\n"
        "  - on_monitor_* fires on count changes; on_resolution_change fires when\n"
        "    the set is the same size but a mode changed.\n"
        "  - Lid events need a laptop with a lid switch (UPower LidIsPresent).\n";
}

static gboolean
pod_display_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_display_module_deactivate(PodModule *module)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_display_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static void
pod_display_module_dispose(GObject *object)
{
    PodDisplayModule *self = POD_DISPLAY_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->dc_proxy);
    g_clear_object(&self->gsd_proxy);
    g_clear_object(&self->upower_proxy);
    g_clear_pointer(&self->monitor_sig, g_free);
    G_OBJECT_CLASS(pod_display_module_parent_class)->dispose(object);
}

static void
pod_display_module_class_init(PodDisplayModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_display_module_dispose;

    module_class->get_name           = pod_display_module_get_name;
    module_class->get_description    = pod_display_module_get_description;
    module_class->get_config_example = pod_display_module_get_config_example;
    module_class->get_help           = pod_display_module_get_help;
    module_class->activate           = pod_display_module_activate;
    module_class->deactivate         = pod_display_module_deactivate;
    module_class->configure          = pod_display_module_configure;
}

static void
pod_display_module_init(PodDisplayModule *self)
{
    self->monitoring    = FALSE;
    self->context       = NULL;
    self->dc_proxy      = NULL;
    self->gsd_proxy     = NULL;
    self->upower_proxy  = NULL;
    self->have_state    = FALSE;
    self->monitor_count = 0;
    self->monitor_sig   = NULL;
    self->have_lid      = FALSE;
    self->lid_present   = FALSE;
    self->lid_closed    = FALSE;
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
    return POD_TYPE_DISPLAY_MODULE;
}
