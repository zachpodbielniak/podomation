/*
 * pod-context-handler.c - Context PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handlers: set_context (mutate + emit), get_context (read-only).
 */

#include <podomation.h>
#include <string.h>

#include "pod-context-private.h"

static const gchar *const supported_handlers[] = {
    "set_context",
    "get_context",
    NULL
};

/* ------------------------------------------------------------------ */
/* Parameter helpers                                                  */
/* ------------------------------------------------------------------ */

/*
 * Extract the first string from a GVariant tuple, or from a a{sv} dict
 * under the key "name". Returns a newly-allocated string or NULL.
 */
static gchar *
ctx_string_arg(GVariant *params, gsize index)
{
    static const gchar *const param_keys[] = { "name", "seconds", "text" };
    gchar    *result = NULL;
    GVariant *v;

    if (params == NULL)
        return NULL;

    if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    else if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
    {
        /* Named param dict — look up by positional key name. */
        if (index < G_N_ELEMENTS(param_keys))
        {
            v = g_variant_lookup_value(params, param_keys[index], NULL);
            if (v != NULL)
            {
                if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
                    result = g_variant_dup_string(v, NULL);
                g_variant_unref(v);
            }
        }
    }
    return result;
}

/* ------------------------------------------------------------------ */
/* handle_event                                                       */
/* ------------------------------------------------------------------ */

static gboolean
pod_context_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodContextModule *self = POD_CONTEXT_MODULE(handler);
    GVariantBuilder   b;

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* ----- get_context ----- */
    if (g_strcmp0(event_name, "get_context") == 0)
    {
        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "state",
                              pod_variant_new_string_lossy(
                                  self->current != NULL ? self->current : ""));
        if (result != NULL)
            *result = g_variant_ref_sink(g_variant_builder_end(&b));
        else
            g_variant_builder_clear(&b);
        return TRUE;
    }

    /* ----- set_context ----- */
    if (g_strcmp0(event_name, "set_context") == 0)
    {
        gchar *name;

        name = ctx_string_arg(params, 0);
        if (name == NULL || name[0] == '\0')
        {
            g_free(name);
            g_warning("Context: set_context requires a non-empty 'name'");
            return FALSE;
        }

        pod_context_apply(self, name, TRUE);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "ok",
                              g_variant_new_string("true"));
        g_variant_builder_add(&b, "{sv}", "state",
                              pod_variant_new_string_lossy(name));
        if (result != NULL)
            *result = g_variant_ref_sink(g_variant_builder_end(&b));
        else
            g_variant_builder_clear(&b);

        g_free(name);
        return TRUE;
    }

    g_warning("Context: unsupported handler '%s'", event_name);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static const gchar *const *
pod_context_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_context_module_get_handler_params(PodEventHandler *self,
                                      const gchar     *handler_name,
                                      guint           *n_params)
{
    static const PodHandlerParamInfo set_params[] = {
        { "name", "string", "New context name (e.g. \"away\", \"home\")", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set_context") == 0)
    {
        *n_params = G_N_ELEMENTS(set_params);
        return set_params;
    }

    /* get_context takes no parameters. */
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_context_module_get_handler_return_fields(PodEventHandler *self,
                                             const gchar     *handler_name,
                                             guint           *n_fields)
{
    static const PodHandlerReturnInfo set_fields[] = {
        { "ok",    "string", "\"true\" on success" },
        { "state", "string", "The new context name" }
    };
    static const PodHandlerReturnInfo get_fields[] = {
        { "state", "string", "The current context name" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "set_context") == 0)
    {
        *n_fields = G_N_ELEMENTS(set_fields);
        return set_fields;
    }
    if (g_strcmp0(handler_name, "get_context") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_fields);
        return get_fields;
    }

    *n_fields = 0;
    return NULL;
}

void
pod_context_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_context_module_handle_event;
    iface->get_supported_handlers    = pod_context_module_get_supported_handlers;
    iface->get_handler_params        = pod_context_module_get_handler_params;
    iface->get_handler_return_fields = pod_context_module_get_handler_return_fields;
}
