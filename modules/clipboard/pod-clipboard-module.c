/*
 * pod-clipboard-module.c - Clipboard module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Watches the Wayland clipboard via `wl-paste` (polled) and writes it via
 * `wl-copy`.
 *
 * Source logic:  pod-clipboard-source.c
 * Handler logic: pod-clipboard-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-clipboard-private.h"

/* ------------------------------------------------------------------ */
/* Shell-out helpers                                                  */
/* ------------------------------------------------------------------ */

static const gchar *const clip_read_argv[] = { "wl-paste", "-n", "-t",
                                               "text/plain", NULL };

/*
 * Apply the size cap in one place, so the sync and async paths agree.
 */
static gchar *
clip_truncate(gchar *out)
{
    if (out != NULL && strlen(out) > CLIP_MAX_BYTES)
        out[CLIP_MAX_BYTES] = '\0';
    return out;
}

gchar *
pod_clip_read(void)
{
    gchar *out = NULL;

    /*
     * Bounded. A Wayland clipboard read waits on the selection owner to
     * serve the data, so an unresponsive owner would otherwise block here
     * forever. The poll path uses pod_clip_read_async() instead; this
     * remains for the handler path, where a caller wants an answer now.
     */
    if (!pod_subprocess_run_sync(clip_read_argv, NULL,
                                 POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                                 &out, NULL, NULL, NULL))
        return NULL;

    return clip_truncate(out);
}

void
pod_clip_read_async(GCancellable        *cancellable,
                    GAsyncReadyCallback  callback,
                    gpointer             user_data)
{
    pod_subprocess_run_async(clip_read_argv, NULL,
                             POD_SUBPROCESS_DEFAULT_TIMEOUT_MS,
                             cancellable, callback, user_data);
}

gchar *
pod_clip_read_finish(GAsyncResult *result)
{
    gchar *out = NULL;

    if (!pod_subprocess_run_finish(result, &out, NULL, NULL, NULL))
        return NULL;

    return clip_truncate(out);
}

GVariant *
pod_clip_status(void)
{
    GVariantBuilder b;
    gchar          *text = pod_clip_read();

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "text",
                          pod_variant_new_string_lossy(text != NULL ? text : ""));
    g_variant_builder_add(&b, "{sv}", "length",
                          g_variant_new_int32(text != NULL
                                                  ? (gint)strlen(text) : 0));
    g_free(text);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodClipboardModule, pod_clipboard_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_clipboard_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_clipboard_module_event_handler_init))

enum
{
    PROP_0,
    PROP_POLL_INTERVAL,
    N_CLIP_PROPERTIES
};

static GParamSpec *clip_properties[N_CLIP_PROPERTIES] = { NULL };

static const gchar *
pod_clipboard_module_get_name(PodModule *module)
{
    (void)module;
    return "clipboard";
}

static const gchar *
pod_clipboard_module_get_description(PodModule *module)
{
    (void)module;
    return "Wayland clipboard monitoring and control (wl-paste / wl-copy)";
}

static const gchar *
pod_clipboard_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  clipboard:\n"
        "    enabled: true\n";
}

static const gchar *
pod_clipboard_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  clipboard:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([poll_interval_s])   Create a clipboard source + handler\n"
        "    poll_interval_s (integer, optional): poll cadence. Default: 2.\n"
        "\n"
        "BACKEND\n"
        "  Polls `wl-paste -n` for text changes and writes with `wl-copy`\n"
        "  (Wayland). Degrades quietly without wl-clipboard.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_copy   The clipboard text changed\n"
        "    Data: text, length\n"
        "\n"
        "HANDLERS\n"
        "  set           Put text on the clipboard\n"
        "    Params: text (string, required)\n"
        "  clear         Empty the clipboard\n"
        "  clear_after   Clear the clipboard after N seconds\n"
        "    Params: seconds (string, required)\n"
        "  get           Return the current clipboard text\n"
        "\n"
        "EXAMPLES\n"
        "  pod clip = clipboard->new();\n"
        "  clip->on_copy where event->text =~ \"[0-9]{16}\"\n"
        "      => clipboard->clear_after(\"30\");\n"
        "\n"
        "NOTES\n"
        "  - Only text/plain clipboards are observed.\n"
        "  - Filter sensitive content with a where clause and clear_after.\n";
}

static gboolean
pod_clipboard_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_clipboard_module_deactivate(PodModule *module)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_clipboard_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_clipboard_module_create_instance(PodModule   *self,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    guint poll = CLIP_DEFAULT_POLL_S;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        guint64      val = g_ascii_strtoull(arg, NULL, 10);
        if (val > 0 && val <= G_MAXUINT)
            poll = (guint)val;
    }
    return POD_MODULE(g_object_new(POD_TYPE_CLIPBOARD_MODULE,
                                   "poll-interval", poll, NULL));
}

static const PodConstructorParamInfo clip_constructor_params[] = {
    { "poll_interval_s", "integer",
      "Seconds between clipboard polls. Default: 2.", FALSE }
};

static const PodConstructorParamInfo *
pod_clipboard_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(clip_constructor_params);
    return clip_constructor_params;
}

static void
pod_clipboard_module_get_property(GObject *object, guint prop_id,
                                  GValue *value, GParamSpec *pspec)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(object);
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
pod_clipboard_module_set_property(GObject *object, guint prop_id,
                                  const GValue *value, GParamSpec *pspec)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(object);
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
pod_clipboard_module_dispose(GObject *object)
{
    PodClipboardModule *self = POD_CLIPBOARD_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    pod_source_clear(&self->clear_source);

    /* stop() already cancelled any in-flight read; drop the handle. */
    g_clear_object(&self->read_cancellable);

    g_clear_pointer(&self->last_text, g_free);
    G_OBJECT_CLASS(pod_clipboard_module_parent_class)->dispose(object);
}

static void
pod_clipboard_module_class_init(PodClipboardModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_clipboard_module_get_property;
    object_class->set_property = pod_clipboard_module_set_property;
    object_class->dispose      = pod_clipboard_module_dispose;

    module_class->get_name           = pod_clipboard_module_get_name;
    module_class->get_description    = pod_clipboard_module_get_description;
    module_class->get_config_example = pod_clipboard_module_get_config_example;
    module_class->get_help           = pod_clipboard_module_get_help;
    module_class->activate           = pod_clipboard_module_activate;
    module_class->deactivate         = pod_clipboard_module_deactivate;
    module_class->configure          = pod_clipboard_module_configure;
    module_class->create_instance    = pod_clipboard_module_create_instance;
    module_class->get_constructor_params =
        pod_clipboard_module_get_constructor_params;

    clip_properties[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval", "Poll interval",
                          "Seconds between clipboard polls",
                          1, G_MAXUINT, CLIP_DEFAULT_POLL_S,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, N_CLIP_PROPERTIES,
                                      clip_properties);
}

static void
pod_clipboard_module_init(PodClipboardModule *self)
{
    self->poll_interval = CLIP_DEFAULT_POLL_S;
    self->monitoring    = FALSE;
    self->context       = NULL;
    self->poll_source   = NULL;
    self->clear_source  = NULL;
    self->have_state    = FALSE;
    self->last_text     = NULL;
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
    return POD_TYPE_CLIPBOARD_MODULE;
}
