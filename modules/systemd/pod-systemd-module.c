/*
 * pod-systemd-module.c - systemd module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Monitors and controls systemd units via org.freedesktop.systemd1 on the
 * system bus.
 *
 * Source logic:  pod-systemd-source.c
 * Handler logic: pod-systemd-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-systemd-private.h"

void
pod_sd_unit_free(gpointer data)
{
    SdUnit *u = data;
    if (u == NULL)
        return;
    if (u->proxy != NULL && u->props_id != 0)
        g_signal_handler_disconnect(u->proxy, u->props_id);
    g_clear_object(&u->proxy);
    g_free(u->name);
    g_free(u->path);
    g_free(u->active_state);
    g_free(u);
}

GVariant *
pod_sd_unit_status_with_mgr(GDBusProxy  *manager,
                             GBusType     bus_type,
                             const gchar *name)
{
    GVariantBuilder b;
    gchar          *state = g_strdup("unknown");
    gchar          *sub   = g_strdup("");

    if (manager != NULL && name != NULL && name[0] != '\0')
    {
        GVariant *ret = g_dbus_proxy_call_sync(
            manager, "GetUnit", g_variant_new("(s)", name),
            G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
        if (ret != NULL)
        {
            const gchar *path = NULL;
            GDBusProxy  *up;
            g_variant_get(ret, "(&o)", &path);
            up = g_dbus_proxy_new_for_bus_sync(
                bus_type, G_DBUS_PROXY_FLAGS_NONE, NULL,
                SD_NAME, path, SD_UNIT_IFACE, NULL, NULL);
            if (up != NULL)
            {
                GVariant *av = g_dbus_proxy_get_cached_property(up,
                                                                "ActiveState");
                GVariant *sv = g_dbus_proxy_get_cached_property(up, "SubState");
                if (av != NULL)
                {
                    g_free(state);
                    state = g_variant_dup_string(av, NULL);
                    g_variant_unref(av);
                }
                if (sv != NULL)
                {
                    g_free(sub);
                    sub = g_variant_dup_string(sv, NULL);
                    g_variant_unref(sv);
                }
                g_object_unref(up);
            }
            g_variant_unref(ret);
        }
        else
        {
            g_free(state);
            state = g_strdup("not-loaded");
        }
    }

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "unit",
                          pod_variant_new_string_lossy(name != NULL ? name : ""));
    g_variant_builder_add(&b, "{sv}", "active_state",
                          pod_variant_new_string_lossy(state));
    g_variant_builder_add(&b, "{sv}", "sub_state", pod_variant_new_string_lossy(sub));
    g_free(state);
    g_free(sub);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

GVariant *
pod_sd_unit_status(PodSystemdModule *self, const gchar *name)
{
    GBusType bus = self->use_user_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM;
    return pod_sd_unit_status_with_mgr(self->manager, bus, name);
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSystemdModule, pod_systemd_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_systemd_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_systemd_module_event_handler_init))

enum
{
    PROP_0,
    PROP_UNITS,
    N_SD_PROPERTIES
};

static GParamSpec *sd_properties[N_SD_PROPERTIES] = { NULL };

static const gchar *
pod_systemd_module_get_name(PodModule *module)
{
    (void)module;
    return "systemd";
}

static const gchar *
pod_systemd_module_get_description(PodModule *module)
{
    (void)module;
    return "systemd unit monitoring and control "
           "(start/stop/restart, active/failed events)";
}

static const gchar *
pod_systemd_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  systemd:\n"
        "    enabled: true\n"
        "    # use_sudo: false\n";
}

static const gchar *
pod_systemd_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  systemd:\n"
        "    enabled: true\n"
        "    use_sudo: false   # set true to dispatch control ops via sudo systemctl\n"
        "                      # requires NOPASSWD for systemctl in /etc/sudoers\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([units[, bus]])   Create a systemd source + handler\n"
        "    units (string, optional): comma-separated units to watch, e.g.\n"
        "      \"nginx.service,postgresql.service\".\n"
        "    bus (string, optional): \"system\" (default) or \"user\".\n"
        "      \"user\" connects to the session bus for user-managed units\n"
        "      (~/.config/systemd/user/).  \"system\" connects to the system bus.\n"
        "\n"
        "BACKEND\n"
        "  org.freedesktop.systemd1 on the system or session bus depending on\n"
        "  the bus argument.  Watched units' ActiveState is tracked; job\n"
        "  completions are observed globally.  Quiet without systemd.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_unit_active(NAME)    A watched unit became active\n"
        "  on_unit_inactive(NAME)  A watched unit became inactive\n"
        "  on_unit_failed(NAME)    A watched unit failed\n"
        "  on_job_done             A systemd job finished (any unit)\n"
        "    Data: unit, active_state, sub_state, result\n"
        "\n"
        "HANDLERS\n"
        "  start / stop / restart / reload   Act on a unit\n"
        "    Params: unit (string, required)\n"
        "  enable / disable                  Enable/disable a unit\n"
        "    Params: unit (string, required)\n"
        "  mask / unmask                     Mask/unmask a unit\n"
        "    Params: unit (string, required)\n"
        "    Masking creates a /dev/null symlink so the unit cannot be started.\n"
        "  get_status                        Return a unit's state\n"
        "    Params: unit (string, required)\n"
        "    Returns: unit, active_state, sub_state\n"
        "  enable_sudo                       Switch this instance to sudo mode\n"
        "    No params.  After this call all control ops (start/stop/etc.) are\n"
        "    dispatched via `sudo systemctl` instead of D-Bus.  Only valid on\n"
        "    system-bus instances; refused with a warning on user-bus instances.\n"
        "  disable_sudo                      Revert to D-Bus mode\n"
        "    No params.  Undoes enable_sudo.\n"
        "\n"
        "PRIVILEGE\n"
        "  System-bus control ops require privilege (polkit or root).  Two ways\n"
        "  to grant it when polkit is not configured:\n"
        "\n"
        "  1. YAML config (applies to all system-bus instances):\n"
        "       systemd:\n"
        "         use_sudo: true\n"
        "\n"
        "  2. Runtime handler (per-instance, no YAML needed):\n"
        "       pod sd  = systemd->new(\"nginx.service\");\n"
        "       pod eng = engine->new();\n"
        "       eng->on_startup => sd->enable_sudo();\n"
        "\n"
        "  Either way, add a NOPASSWD entry to /etc/sudoers:\n"
        "    podomation ALL=(ALL) NOPASSWD: /usr/bin/systemctl\n"
        "\n"
        "  sudo mode is silently refused for user-bus instances: `sudo systemctl`\n"
        "  addresses the system manager and cannot reach a user session.\n"
        "\n"
        "EXAMPLES\n"
        "  /* Watch system units (default) */\n"
        "  pod sd = systemd->new(\"nginx.service\");\n"
        "  sd->on_unit_failed(\"nginx.service\")\n"
        "      => retry(3) { sd->restart(\"nginx.service\"); }\n"
        "          on_failure => ntfy->publish(\"nginx will not stay up\");\n"
        "\n"
        "  /* Watch user units */\n"
        "  pod usd = systemd->new(\"myapp.service\", \"user\");\n"
        "  usd->on_unit_inactive(\"myapp.service\")\n"
        "      => usd->start(\"myapp.service\");\n"
        "\n"
        "  /* Mask a unit at startup (use_sudo: true in config) */\n"
        "  pod eng = engine->new();\n"
        "  eng->on_startup => systemd->mask(\"cups.service\");\n"
        "\n"
        "NOTES\n"
        "  - Quote unit names with dots/hyphens: on_unit_failed(\"my-app.service\").\n"
        "  - User units use the session D-Bus; no sudo needed.\n"
        "  - use_sudo only applies to system-bus control ops, not get_status.\n";
}

static gboolean
pod_systemd_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_systemd_module_deactivate(PodModule *module)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_systemd_module_configure(PodModule *module, gpointer config)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(module);
    PodConfig        *cfg;

    if (config == NULL)
        return;

    cfg = POD_CONFIG(config);
    self->use_sudo = cfg->modules.systemd.use_sudo;
}

static PodModule *
pod_systemd_module_create_instance(PodModule   *tmpl,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    const gchar      *units = "";
    const gchar      *bus   = "system";
    PodSystemdModule *inst;

    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        units = g_ptr_array_index(constructor_args, 0);
    if (constructor_args != NULL && constructor_args->len > 1)
        bus = g_ptr_array_index(constructor_args, 1);

    inst = POD_SYSTEMD_MODULE(g_object_new(POD_TYPE_SYSTEMD_MODULE,
                                            "units", units, NULL));
    inst->use_user_bus = (g_strcmp0(bus, "user") == 0);

    /* Propagate use_sudo from the template, but only for system-bus
     * instances.  sudo systemctl operates on system units; it cannot
     * control user units (it would address root's session, not ours). */
    if (!inst->use_user_bus)
        inst->use_sudo = POD_SYSTEMD_MODULE(tmpl)->use_sudo;

    return POD_MODULE(inst);
}

static const PodConstructorParamInfo sd_constructor_params[] = {
    { "units", "string",
      "Comma-separated units to watch for state changes", FALSE },
    { "bus", "string",
      "D-Bus to use: \"system\" (default) or \"user\"", FALSE }
};

static const PodConstructorParamInfo *
pod_systemd_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(sd_constructor_params);
    return sd_constructor_params;
}

static void
pod_systemd_module_get_property(GObject *object, guint prop_id,
                                GValue *value, GParamSpec *pspec)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(object);
    switch (prop_id)
    {
    case PROP_UNITS: g_value_set_string(value, self->units_csv); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_systemd_module_set_property(GObject *object, guint prop_id,
                                const GValue *value, GParamSpec *pspec)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(object);
    switch (prop_id)
    {
    case PROP_UNITS:
        g_free(self->units_csv);
        self->units_csv = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_systemd_module_dispose(GObject *object)
{
    PodSystemdModule *self = POD_SYSTEMD_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->manager);
    g_clear_pointer(&self->units_csv, g_free);
    g_clear_pointer(&self->units, g_hash_table_unref);
    G_OBJECT_CLASS(pod_systemd_module_parent_class)->dispose(object);
}

static void
pod_systemd_module_class_init(PodSystemdModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_systemd_module_get_property;
    object_class->set_property = pod_systemd_module_set_property;
    object_class->dispose      = pod_systemd_module_dispose;

    module_class->get_name           = pod_systemd_module_get_name;
    module_class->get_description    = pod_systemd_module_get_description;
    module_class->get_config_example = pod_systemd_module_get_config_example;
    module_class->get_help           = pod_systemd_module_get_help;
    module_class->activate           = pod_systemd_module_activate;
    module_class->deactivate         = pod_systemd_module_deactivate;
    module_class->configure          = pod_systemd_module_configure;
    module_class->create_instance    = pod_systemd_module_create_instance;
    module_class->get_constructor_params =
        pod_systemd_module_get_constructor_params;

    sd_properties[PROP_UNITS] =
        g_param_spec_string("units", "Units", "Units to watch", "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, N_SD_PROPERTIES,
                                      sd_properties);
}

static void
pod_systemd_module_init(PodSystemdModule *self)
{
    self->units_csv  = g_strdup("");
    self->monitoring = FALSE;
    self->context    = NULL;
    self->manager    = NULL;
    self->job_sub    = 0;
    self->units = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                        pod_sd_unit_free);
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
    return POD_TYPE_SYSTEMD_MODULE;
}
