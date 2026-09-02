/*
 * pod-context-module.c - Context module: GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Presence/context state synthesizer. Holds a single named context string
 * (e.g. "home", "away", "focus") that other automations can read and write.
 * No external backend — purely in-memory.
 *
 * Source logic:  pod-context-source.c
 * Handler logic: pod-context-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-context-private.h"

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodContextModule, pod_context_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_context_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_context_module_event_handler_init))

enum
{
    PROP_0,
    PROP_INITIAL,
    N_CTX_PROPERTIES
};

static GParamSpec *ctx_properties[N_CTX_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule virtuals                                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_context_module_get_name(PodModule *module)
{
    (void)module;
    return "context";
}

static const gchar *
pod_context_module_get_description(PodModule *module)
{
    (void)module;
    return "Presence/context state synthesizer — combine idle, geo, and wifi "
           "signals into a single named context (home, away, focus, ...)";
}

static const gchar *
pod_context_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  context:\n"
        "    enabled: true\n";
}

static const gchar *
pod_context_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  context:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([initial])   Create a context source + handler\n"
        "    initial (string, optional): starting context name. Default: \"default\".\n"
        "\n"
        "BACKEND\n"
        "  Pure in-memory state machine — no external dependency. The context is\n"
        "  set by other automations via the set_context handler. The source side\n"
        "  fires transition events whenever the context changes.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_context              The context changed (any transition)\n"
        "  on_enter_context        Entering a context (optionally parameterised)\n"
        "  on_leave_context        Leaving a context (optionally parameterised)\n"
        "    Data: state (the new context), previous (the previous context)\n"
        "\n"
        "HANDLERS\n"
        "  set_context   Change the active context\n"
        "    Params: name (string, required): the new context name\n"
        "    Returns: ok (\"true\"), state (the new context)\n"
        "  get_context   Return the current context (read-only)\n"
        "    Returns: state (string)\n"
        "\n"
        "EXAMPLES\n"
        "  pod ctx = context->new(\"home\");\n"
        "  pod session = idle->new();\n"
        "\n"
        "  session->on_idle(300) => context->set_context(\"away\");\n"
        "  session->on_active   => context->set_context(\"home\");\n"
        "\n"
        "  loc->on_enter_geofence(\"home\") => context->set_context(\"home\");\n"
        "\n"
        "  ctx->on_enter_context(\"away\")\n"
        "      => display->set_brightness(\"20\");\n"
        "  ctx->on_leave_context(\"away\")\n"
        "      => display->set_brightness(\"100\");\n"
        "\n"
        "NOTES\n"
        "  - The module has no external backend. It is purely in-memory.\n"
        "  - Combine idle/geo/wifi/bluetooth signals into one named context\n"
        "    that every other automation keys off — the canonical presence hub.\n"
        "  - Quote context names that contain hyphens in on_enter_context(\"...\").\n"
        "  - The first set_context fires on_enter_context but NOT on_leave_context\n"
        "    (there is no previous context to leave).\n"
        "  - Duplicate set_context calls (same name) are silently ignored.\n";
}

static gboolean
pod_context_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_context_module_deactivate(PodModule *module)
{
    PodContextModule *self = POD_CONTEXT_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_context_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_context_module_create_instance(PodModule   *self,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    const gchar *initial = "default";

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);
        if (arg != NULL && arg[0] != '\0')
            initial = arg;
    }

    return POD_MODULE(g_object_new(POD_TYPE_CONTEXT_MODULE,
                                   "initial", initial, NULL));
}

static const PodConstructorParamInfo ctx_constructor_params[] = {
    { "initial", "string",
      "Starting context name (e.g. \"home\", \"default\"). Default: \"default\".",
      FALSE }
};

static const PodConstructorParamInfo *
pod_context_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(ctx_constructor_params);
    return ctx_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject property get/set                                          */
/* ------------------------------------------------------------------ */

static void
pod_context_module_get_property(GObject *object, guint prop_id,
                                GValue *value, GParamSpec *pspec)
{
    PodContextModule *self = POD_CONTEXT_MODULE(object);
    switch (prop_id)
    {
    case PROP_INITIAL:
        g_value_set_string(value, self->initial);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_context_module_set_property(GObject *object, guint prop_id,
                                const GValue *value, GParamSpec *pspec)
{
    PodContextModule *self = POD_CONTEXT_MODULE(object);
    switch (prop_id)
    {
    case PROP_INITIAL:
        g_free(self->initial);
        self->initial = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Dispose / finalize                                                 */
/* ------------------------------------------------------------------ */

static void
pod_context_module_dispose(GObject *object)
{
    PodContextModule *self = POD_CONTEXT_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_pointer(&self->initial,  g_free);
    g_clear_pointer(&self->current,  g_free);
    G_OBJECT_CLASS(pod_context_module_parent_class)->dispose(object);
}

/* ------------------------------------------------------------------ */
/* class_init / init                                                  */
/* ------------------------------------------------------------------ */

static void
pod_context_module_class_init(PodContextModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_context_module_get_property;
    object_class->set_property = pod_context_module_set_property;
    object_class->dispose      = pod_context_module_dispose;

    module_class->get_name               = pod_context_module_get_name;
    module_class->get_description        = pod_context_module_get_description;
    module_class->get_config_example     = pod_context_module_get_config_example;
    module_class->get_help               = pod_context_module_get_help;
    module_class->activate               = pod_context_module_activate;
    module_class->deactivate             = pod_context_module_deactivate;
    module_class->configure              = pod_context_module_configure;
    module_class->create_instance        = pod_context_module_create_instance;
    module_class->get_constructor_params = pod_context_module_get_constructor_params;

    ctx_properties[PROP_INITIAL] =
        g_param_spec_string("initial", "Initial context",
                            "Starting context name",
                            "default",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, N_CTX_PROPERTIES,
                                      ctx_properties);
}

static void
pod_context_module_init(PodContextModule *self)
{
    self->initial    = g_strdup("default");
    self->monitoring = FALSE;
    self->context    = NULL;
    self->current    = NULL;
    self->have_state = FALSE;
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
    return POD_TYPE_CONTEXT_MODULE;
}
