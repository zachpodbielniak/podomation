/*
 * pod-camera-module.c - Camera module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Detects webcam (/dev/video*) and microphone (PipeWire/Pulse capture stream)
 * in-use state, polled.
 *
 * Source logic:  pod-camera-source.c
 * Handler logic: pod-camera-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-camera-private.h"

/* ------------------------------------------------------------------ */
/* Detection helpers                                                  */
/* ------------------------------------------------------------------ */

/* Is any /dev/video* node held open by a process? */
gboolean
pod_camera_detect_video(void)
{
    GPtrArray *devices = g_ptr_array_new_with_free_func(g_free);
    GDir      *dev;
    GDir      *proc;
    gboolean   in_use = FALSE;

    dev = g_dir_open("/dev", 0, NULL);
    if (dev != NULL)
    {
        const gchar *name;
        while ((name = g_dir_read_name(dev)) != NULL)
            if (g_str_has_prefix(name, "video") &&
                g_ascii_isdigit(name[5]))
                g_ptr_array_add(devices, g_strdup_printf("/dev/%s", name));
        g_dir_close(dev);
    }

    if (devices->len == 0)
    {
        g_ptr_array_unref(devices);
        return FALSE;
    }

    proc = g_dir_open("/proc", 0, NULL);
    if (proc != NULL)
    {
        const gchar *pid;
        while ((pid = g_dir_read_name(proc)) != NULL && !in_use)
        {
            gchar *fddir;
            GDir  *fds;
            const gchar *fd;

            if (!g_ascii_isdigit(pid[0]))
                continue;
            fddir = g_strdup_printf("/proc/%s/fd", pid);
            fds = g_dir_open(fddir, 0, NULL);
            if (fds != NULL)
            {
                while ((fd = g_dir_read_name(fds)) != NULL && !in_use)
                {
                    gchar *link   = g_strdup_printf("%s/%s", fddir, fd);
                    gchar *target = g_file_read_link(link, NULL);
                    guint  i;
                    if (target != NULL)
                        for (i = 0; i < devices->len; i++)
                            if (g_strcmp0(target, g_ptr_array_index(devices, i))
                                == 0)
                                in_use = TRUE;
                    g_free(target);
                    g_free(link);
                }
                g_dir_close(fds);
            }
            g_free(fddir);
        }
        g_dir_close(proc);
    }

    g_ptr_array_unref(devices);
    return in_use;
}

static const gchar *const mic_probe_argv[] = { "pactl", "list", "short",
                                               "source-outputs", NULL };

/*
 * Any non-empty listing means at least one client is recording. Shared by
 * the sync and async paths so they cannot drift apart.
 */
static gboolean
mic_active_from_output(gchar *out)
{
    if (out == NULL)
        return FALSE;

    g_strstrip(out);
    return (out[0] != '\0');
}

/* Is the microphone recording (any PulseAudio/PipeWire source-output)? */
gboolean
pod_camera_detect_mic(void)
{
    gchar    *out    = NULL;
    gboolean  active = FALSE;

    /* Bounded: pactl can block against a wedged sound server. */
    if (!pod_subprocess_run_sync(mic_probe_argv, NULL,
                                 POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                                 &out, NULL, NULL, NULL))
        return FALSE;

    active = mic_active_from_output(out);
    g_free(out);
    return active;
}

void
pod_camera_detect_mic_async(GCancellable        *cancellable,
                            GAsyncReadyCallback  callback,
                            gpointer             user_data)
{
    pod_subprocess_run_async(mic_probe_argv, NULL,
                             POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                             cancellable, callback, user_data);
}

gboolean
pod_camera_detect_mic_finish(GAsyncResult *result)
{
    gchar    *out    = NULL;
    gboolean  active = FALSE;

    if (!pod_subprocess_run_finish(result, &out, NULL, NULL, NULL))
        return FALSE;

    active = mic_active_from_output(out);
    g_free(out);
    return active;
}

GVariant *
pod_camera_status(PodCameraModule *self)
{
    GVariantBuilder b;
    (void)self;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "camera_in_use",
                          pod_variant_new_string_lossy(pod_camera_detect_video()
                                                   ? "true" : "false"));
    g_variant_builder_add(&b, "{sv}", "mic_active",
                          pod_variant_new_string_lossy(pod_camera_detect_mic()
                                                   ? "true" : "false"));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodCameraModule, pod_camera_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_camera_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_camera_module_event_handler_init))

enum
{
    PROP_0,
    PROP_POLL_INTERVAL,
    N_CAM_PROPERTIES
};

static GParamSpec *cam_properties[N_CAM_PROPERTIES] = { NULL };

static const gchar *
pod_camera_module_get_name(PodModule *module)
{
    (void)module;
    return "camera";
}

static const gchar *
pod_camera_module_get_description(PodModule *module)
{
    (void)module;
    return "Webcam and microphone in-use detection "
           "(privacy: react when the camera/mic turns on)";
}

static const gchar *
pod_camera_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  camera:\n"
        "    enabled: true\n";
}

static const gchar *
pod_camera_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  camera:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([poll_interval_s])   Create a camera/mic source + handler\n"
        "    poll_interval_s (integer, optional): poll cadence. Default: 2.\n"
        "\n"
        "BACKEND\n"
        "  Camera: any /dev/video* node held open (scans /proc/<pid>/fd).\n"
        "  Mic: any active PulseAudio/PipeWire source-output (`pactl`).\n"
        "\n"
        "EVENTS (source)\n"
        "  on_in_use         The webcam started being used\n"
        "  on_released       The webcam stopped being used\n"
        "  on_mic_active     The microphone started recording\n"
        "  on_mic_released   The microphone stopped recording\n"
        "    Data: camera_in_use, mic_active\n"
        "\n"
        "HANDLERS\n"
        "  get_status        Return camera_in_use, mic_active\n"
        "\n"
        "EXAMPLES\n"
        "  pod cam = camera->new();\n"
        "  cam->on_in_use   => gpio->set_high();     # light the ON AIR sign\n"
        "  cam->on_released => gpio->set_low();\n"
        "  cam->on_mic_active => log->write_info(\"mic hot\");\n"
        "\n"
        "NOTES\n"
        "  - System processes opening the camera may be invisible without root.\n"
        "  - Booleans are the strings \"true\"/\"false\".\n";
}

static gboolean
pod_camera_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_camera_module_deactivate(PodModule *module)
{
    PodCameraModule *self = POD_CAMERA_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_camera_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_camera_module_create_instance(PodModule   *self,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    guint poll = CAMERA_DEFAULT_POLL_S;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        guint64      val = g_ascii_strtoull(arg, NULL, 10);
        if (val > 0 && val <= G_MAXUINT)
            poll = (guint)val;
    }
    return POD_MODULE(g_object_new(POD_TYPE_CAMERA_MODULE,
                                   "poll-interval", poll, NULL));
}

static const PodConstructorParamInfo cam_constructor_params[] = {
    { "poll_interval_s", "integer",
      "Seconds between in-use polls. Default: 2.", FALSE }
};

static const PodConstructorParamInfo *
pod_camera_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(cam_constructor_params);
    return cam_constructor_params;
}

static void
pod_camera_module_get_property(GObject *object, guint prop_id,
                               GValue *value, GParamSpec *pspec)
{
    PodCameraModule *self = POD_CAMERA_MODULE(object);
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
pod_camera_module_set_property(GObject *object, guint prop_id,
                               const GValue *value, GParamSpec *pspec)
{
    PodCameraModule *self = POD_CAMERA_MODULE(object);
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
pod_camera_module_dispose(GObject *object)
{
    PodCameraModule *self = POD_CAMERA_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }

    /* stop() already cancelled any in-flight probe; drop the handle. */
    g_clear_object(&self->mic_cancellable);

    G_OBJECT_CLASS(pod_camera_module_parent_class)->dispose(object);
}

static void
pod_camera_module_class_init(PodCameraModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_camera_module_get_property;
    object_class->set_property = pod_camera_module_set_property;
    object_class->dispose      = pod_camera_module_dispose;

    module_class->get_name           = pod_camera_module_get_name;
    module_class->get_description    = pod_camera_module_get_description;
    module_class->get_config_example = pod_camera_module_get_config_example;
    module_class->get_help           = pod_camera_module_get_help;
    module_class->activate           = pod_camera_module_activate;
    module_class->deactivate         = pod_camera_module_deactivate;
    module_class->configure          = pod_camera_module_configure;
    module_class->create_instance    = pod_camera_module_create_instance;
    module_class->get_constructor_params =
        pod_camera_module_get_constructor_params;

    cam_properties[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval", "Poll interval",
                          "Seconds between in-use polls",
                          1, G_MAXUINT, CAMERA_DEFAULT_POLL_S,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, N_CAM_PROPERTIES,
                                      cam_properties);
}

static void
pod_camera_module_init(PodCameraModule *self)
{
    self->poll_interval = CAMERA_DEFAULT_POLL_S;
    self->monitoring    = FALSE;
    self->context       = NULL;
    self->poll_source   = NULL;
    self->have_cam      = FALSE;
    self->cam_in_use    = FALSE;
    self->have_mic      = FALSE;
    self->mic_active    = FALSE;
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
    return POD_TYPE_CAMERA_MODULE;
}
