/*
 * pod-print-module.c - Console output handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "StringLine" and "String" events by printing the first
 * parameter (or a summary of event_data) to stdout.
 */

#include <podomation.h>

#include "pod-print-module.h"

/* ------------------------------------------------------------------ */
/* PodPrintModule instance                                            */
/* ------------------------------------------------------------------ */

struct _PodPrintModule
{
    PodModule parent_instance;
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "string_line",
    "string",
    NULL
};

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_print_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    const gchar *message = NULL;

    (void)handler;

    g_return_val_if_fail(event_name != NULL, FALSE);

    /* Try to get the message from params — handle all standard formats */
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        g_variant_lookup(params, "message", "&s", &message);
    }
    else if (params != NULL &&
             g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *first = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
            {
                message = g_variant_get_string(first, NULL);
            }
            g_variant_unref(first);
        }
    }
    else if (params != NULL &&
             g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        message = g_variant_get_string(params, NULL);
    }

    /* Fallback: if no params, try to summarise event_data */
    if (message == NULL && event_data != NULL)
    {
        gchar *summary = g_variant_print(event_data, FALSE);
        if (g_strcmp0(event_name, "string_line") == 0)
            g_print("%s\n", summary);
        else
            g_print("%s", summary);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "message",
                                  pod_variant_new_string_lossy(summary));
            *result = g_variant_builder_end(&rb);
        }
        g_free(summary);
        return TRUE;
    }

    if (message == NULL)
    {
        g_warning("Print: no message provided for event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (g_strcmp0(event_name, "string_line") == 0)
    {
        g_print("%s\n", message);
    }
    else if (g_strcmp0(event_name, "string") == 0)
    {
        g_print("%s", message);
    }
    else
    {
        g_warning("Print: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "message",
                              pod_variant_new_string_lossy(message));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static const gchar *const *
pod_print_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_print_module_get_handler_params(PodEventHandler  *self,
                                    const gchar      *handler_name,
                                    guint            *n_params)
{
    static const PodHandlerParamInfo string_params[] = {
        { "message", "string", "Text to print", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "string_line") == 0 ||
        g_strcmp0(handler_name, "string") == 0)
    {
        *n_params = G_N_ELEMENTS(string_params);
        return string_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_print_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_print_module_handle_event;
    iface->get_supported_handlers = pod_print_module_get_supported_handlers;
    iface->get_handler_params     = pod_print_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_print_module_get_name(PodModule *module)
{
    (void)module;
    return "print";
}

static const gchar *
pod_print_module_get_description(PodModule *module)
{
    (void)module;
    return "Console output handler for printing strings to stdout";
}

static const gchar *
pod_print_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  print:\n"
        "    enabled: true\n"
        "    colorize: true\n";
}

static const gchar *
pod_print_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  print:\n"
        "    enabled: true\n"
        "    colorize: true  # Enable colored output (reserved for future use)\n"
        "\n"
        "HANDLERS\n"
        "  string_line    Print a string followed by a newline to stdout\n"
        "    Params: message (string, required)\n"
        "    Returns: {message (string)}\n"
        "\n"
        "  string         Print a string to stdout (no trailing newline)\n"
        "    Params: message (string, required)\n"
        "    Returns: {message (string)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Print a dot every 5 seconds as a heartbeat pulse\n"
        "  pod pulse = timer_event->new(5000);\n"
        "  pulse->on_tick => print->string(\".\");\n"
        "\n"
        "  # Print a line with a newline on each timer tick\n"
        "  pod heartbeat = timer_event->new(5000);\n"
        "  heartbeat->on_tick => print->string_line(\"heartbeat tick\");\n"
        "\n"
        "NOTES\n"
        "  - If no params are given, event_data is printed as a GVariant string.\n"
        "  - Output goes directly to stdout via g_print().\n";
}

static gboolean
pod_print_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_print_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodPrintModule, pod_print_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_print_module_event_handler_init))

static void
pod_print_module_class_init(PodPrintModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = pod_print_module_get_name;
    module_class->get_description    = pod_print_module_get_description;
    module_class->get_config_example = pod_print_module_get_config_example;
    module_class->get_help           = pod_print_module_get_help;
    module_class->activate           = pod_print_module_activate;
    module_class->deactivate      = pod_print_module_deactivate;
}

static void
pod_print_module_init(PodPrintModule *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_PRINT_MODULE;
}
