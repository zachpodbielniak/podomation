/*
 * pod-sysmon-module.c - sysmon module: sampling helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Samples CPU / memory / load / temperature / swap from /proc and /sys and
 * emits threshold-crossing events.
 *
 * Source logic:  pod-sysmon-source.c
 * Handler logic: pod-sysmon-handler.c
 */

#include <podomation.h>
#include <string.h>
#include <stdio.h>

#include "pod-sysmon-private.h"

/* ------------------------------------------------------------------ */
/* Sampling                                                           */
/* ------------------------------------------------------------------ */

static gdouble
sysmon_sample_cpu(PodSysmonModule *self)
{
    gchar   *data = NULL;
    gdouble  usage = 0.0;

    if (g_file_get_contents("/proc/stat", &data, NULL, NULL))
    {
        guint64 u = 0, n = 0, s = 0, idle = 0, io = 0, irq = 0, sirq = 0, st = 0;
        if (sscanf(data, "cpu %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
                   " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
                   " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
                   " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT,
                   &u, &n, &s, &idle, &io, &irq, &sirq, &st) >= 4)
        {
            guint64 total = u + n + s + idle + io + irq + sirq + st;
            guint64 idle_all = idle + io;
            if (self->have_cpu && total > self->prev_cpu_total)
            {
                guint64 dt = total - self->prev_cpu_total;
                guint64 di = idle_all - self->prev_cpu_idle;
                usage = (1.0 - (gdouble)di / (gdouble)dt) * 100.0;
            }
            self->prev_cpu_total = total;
            self->prev_cpu_idle  = idle_all;
            self->have_cpu = TRUE;
        }
        g_free(data);
    }
    if (usage < 0.0) usage = 0.0;
    if (usage > 100.0) usage = 100.0;
    return usage;
}

static guint64
sysmon_meminfo_field(const gchar *data, const gchar *key)
{
    const gchar *p = strstr(data, key);
    if (p == NULL)
        return 0;
    p += strlen(key);
    return g_ascii_strtoull(p, NULL, 10);   /* kB */
}

static void
sysmon_sample_mem(gdouble *mem_free, gdouble *swap)
{
    gchar *data = NULL;
    *mem_free = 100.0;
    *swap = 0.0;
    if (g_file_get_contents("/proc/meminfo", &data, NULL, NULL))
    {
        guint64 total  = sysmon_meminfo_field(data, "MemTotal:");
        guint64 avail  = sysmon_meminfo_field(data, "MemAvailable:");
        guint64 swtot  = sysmon_meminfo_field(data, "SwapTotal:");
        guint64 swfree = sysmon_meminfo_field(data, "SwapFree:");
        if (total > 0)
            *mem_free = (gdouble)avail / (gdouble)total * 100.0;
        if (swtot > 0)
            *swap = (gdouble)(swtot - swfree) / (gdouble)swtot * 100.0;
        g_free(data);
    }
}

static gdouble
sysmon_sample_load(void)
{
    gchar  *data = NULL;
    gdouble load = 0.0;
    if (g_file_get_contents("/proc/loadavg", &data, NULL, NULL))
    {
        load = g_ascii_strtod(data, NULL);
        g_free(data);
    }
    return load;
}

static gdouble
sysmon_sample_temp(void)
{
    GDir    *dir;
    gdouble  max = 0.0;

    dir = g_dir_open("/sys/class/thermal", 0, NULL);
    if (dir != NULL)
    {
        const gchar *name;
        while ((name = g_dir_read_name(dir)) != NULL)
        {
            if (g_str_has_prefix(name, "thermal_zone"))
            {
                gchar *path = g_strdup_printf(
                    "/sys/class/thermal/%s/temp", name);
                gchar *data = NULL;
                if (g_file_get_contents(path, &data, NULL, NULL))
                {
                    gdouble t = g_ascii_strtod(data, NULL) / 1000.0;
                    if (t > max)
                        max = t;
                    g_free(data);
                }
                g_free(path);
            }
        }
        g_dir_close(dir);
    }
    return max;
}

void
pod_sysmon_sample(PodSysmonModule *self, SysmonSample *out)
{
    out->cpu  = sysmon_sample_cpu(self);
    out->load = sysmon_sample_load();
    out->temp = sysmon_sample_temp();
    sysmon_sample_mem(&out->mem_free, &out->swap);
}

GVariant *
pod_sysmon_metrics_variant(const SysmonSample *s)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "cpu", g_variant_new_double(s->cpu));
    g_variant_builder_add(&b, "{sv}", "mem_free",
                          g_variant_new_double(s->mem_free));
    g_variant_builder_add(&b, "{sv}", "load", g_variant_new_double(s->load));
    g_variant_builder_add(&b, "{sv}", "temp", g_variant_new_double(s->temp));
    g_variant_builder_add(&b, "{sv}", "swap", g_variant_new_double(s->swap));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSysmonModule, pod_sysmon_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_sysmon_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_sysmon_module_event_handler_init))

enum
{
    PROP_0,
    PROP_POLL_SECONDS,
    N_SYSMON_PROPERTIES
};

static GParamSpec *sysmon_properties[N_SYSMON_PROPERTIES] = { NULL };

static const gchar *
pod_sysmon_module_get_name(PodModule *module)
{
    (void)module;
    return "sysmon";
}

static const gchar *
pod_sysmon_module_get_description(PodModule *module)
{
    (void)module;
    return "System resource monitor: CPU, memory, load, temperature, swap "
           "thresholds";
}

static const gchar *
pod_sysmon_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  sysmon:\n"
        "    enabled: true\n";
}

static const gchar *
pod_sysmon_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  sysmon:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([poll_seconds])   Create a sysmon source + handler\n"
        "    poll_seconds (integer, optional): sample cadence. Default: 10.\n"
        "\n"
        "BACKEND\n"
        "  /proc/stat, /proc/meminfo, /proc/loadavg, /sys/class/thermal.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_metrics            Every poll (cpu, mem_free, load, temp, swap)\n"
        "  on_cpu_above(N)       CPU busy crossed above N percent\n"
        "  on_memory_below(N)    Free RAM crossed below N percent\n"
        "  on_load_above(N)      1-min load crossed above N\n"
        "  on_temp_above(N)      Max temperature crossed above N degrees C\n"
        "  on_swap_above(N)      Swap usage crossed above N percent\n"
        "    Data: cpu, mem_free, load, temp, swap\n"
        "\n"
        "HANDLERS\n"
        "  get_metrics   Return the latest sample\n"
        "\n"
        "EXAMPLES\n"
        "  pod sys = sysmon->new(5);\n"
        "  sys->on_cpu_above(90)    => log->write_warning(\"CPU pegged\");\n"
        "  sys->on_memory_below(10) => system->execute(\"systemctl restart hog\");\n"
        "  sys->on_temp_above(85)   => power->change_power_profile(\"power-saver\");\n"
        "\n"
        "NOTES\n"
        "  - Thresholds are edge-triggered integers (fire once per crossing).\n";
}

static gboolean
pod_sysmon_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_sysmon_module_deactivate(PodModule *module)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_sysmon_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_sysmon_module_create_instance(PodModule   *self,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    guint poll = SYSMON_DEFAULT_POLL_S;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        guint64 v = g_ascii_strtoull(g_ptr_array_index(constructor_args, 0),
                                     NULL, 10);
        if (v > 0 && v <= G_MAXUINT)
            poll = (guint)v;
    }
    return POD_MODULE(g_object_new(POD_TYPE_SYSMON_MODULE,
                                   "poll-seconds", poll, NULL));
}

static const PodConstructorParamInfo sysmon_constructor_params[] = {
    { "poll_seconds", "integer", "Sample cadence in seconds. Default: 10.",
      FALSE }
};

static const PodConstructorParamInfo *
pod_sysmon_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(sysmon_constructor_params);
    return sysmon_constructor_params;
}

static void
pod_sysmon_module_get_property(GObject *object, guint prop_id,
                               GValue *value, GParamSpec *pspec)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(object);
    switch (prop_id)
    {
    case PROP_POLL_SECONDS: g_value_set_uint(value, self->poll_seconds); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_sysmon_module_set_property(GObject *object, guint prop_id,
                               const GValue *value, GParamSpec *pspec)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(object);
    switch (prop_id)
    {
    case PROP_POLL_SECONDS: self->poll_seconds = g_value_get_uint(value); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_sysmon_module_dispose(GObject *object)
{
    PodSysmonModule *self = POD_SYSMON_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    G_OBJECT_CLASS(pod_sysmon_module_parent_class)->dispose(object);
}

static void
pod_sysmon_module_class_init(PodSysmonModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_sysmon_module_get_property;
    object_class->set_property = pod_sysmon_module_set_property;
    object_class->dispose      = pod_sysmon_module_dispose;

    module_class->get_name           = pod_sysmon_module_get_name;
    module_class->get_description    = pod_sysmon_module_get_description;
    module_class->get_config_example = pod_sysmon_module_get_config_example;
    module_class->get_help           = pod_sysmon_module_get_help;
    module_class->activate           = pod_sysmon_module_activate;
    module_class->deactivate         = pod_sysmon_module_deactivate;
    module_class->configure          = pod_sysmon_module_configure;
    module_class->create_instance    = pod_sysmon_module_create_instance;
    module_class->get_constructor_params =
        pod_sysmon_module_get_constructor_params;

    sysmon_properties[PROP_POLL_SECONDS] =
        g_param_spec_uint("poll-seconds", "Poll seconds", "Sample cadence",
                          1, G_MAXUINT, SYSMON_DEFAULT_POLL_S,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, N_SYSMON_PROPERTIES,
                                      sysmon_properties);
}

static void
pod_sysmon_module_init(PodSysmonModule *self)
{
    self->poll_seconds   = SYSMON_DEFAULT_POLL_S;
    self->monitoring     = FALSE;
    self->context        = NULL;
    self->poll_source    = NULL;
    self->prev_cpu_total = 0;
    self->prev_cpu_idle  = 0;
    self->have_cpu       = FALSE;
    self->have_state     = FALSE;
    self->cur.cpu = 0; self->cur.mem_free = 100; self->cur.load = 0;
    self->cur.temp = 0; self->cur.swap = 0;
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
    return POD_TYPE_SYSMON_MODULE;
}
