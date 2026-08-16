/*
 * pod-ai-module.h - Abstract base class for AI modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>

#include "module/pod-module.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include <ai-glib.h>

G_BEGIN_DECLS

#define POD_TYPE_AI_MODULE (pod_ai_module_get_type())

G_DECLARE_DERIVABLE_TYPE(PodAiModule, pod_ai_module, POD, AI_MODULE, PodModule)

/**
 * PodAiModuleClass:
 * @parent_class: the parent class structure
 * @create_provider: virtual method to create the concrete #AiProvider
 * @build_result: (nullable): virtual method to add extra fields to the
 *   result GVariant (e.g. session_id, cost_usd). Base class builds the
 *   standard fields; subclasses can chain up and add more.
 * @padding: reserved for ABI stability
 *
 * The class structure for #PodAiModule. Concrete AI modules (ai_chat,
 * ai_claude_code, ai_opencode) override @create_provider to return
 * their specific provider implementation.
 *
 * #PodAiModule implements both #PodEventSource and #PodEventHandler:
 * - As a source, it emits "on_response", "on_chunk", and "on_error"
 * - As a handler, it processes "complete", "chat", and "reset" events
 */
struct _PodAiModuleClass
{
    PodModuleClass parent_class;

    AiProvider *(*create_provider) (PodAiModule *self);
    void        (*build_result)    (PodAiModule     *self,
                                    AiResponse      *response,
                                    GVariantBuilder *builder);

    /* ABI stability padding */
    gpointer padding[4];
};

/**
 * pod_ai_module_get_provider:
 * @self: a #PodAiModule
 *
 * Retrieves the #AiProvider instance owned by this module.
 *
 * Returns: (transfer none) (nullable): the #AiProvider, or %NULL
 *   if the module has not been activated
 */
AiProvider *pod_ai_module_get_provider (PodAiModule *self);

/**
 * pod_ai_module_clear_history:
 * @self: a #PodAiModule
 *
 * Clears the conversation history for this module instance.
 */
void pod_ai_module_clear_history (PodAiModule *self);

/**
 * pod_ai_module_apply_options:
 * @provider: the ai-glib client to configure
 * @options: (nullable) (element-type utf8 utf8): setting names and their
 *   values, as strings
 * @module_name: the DSL module name, for diagnostics
 *
 * Applies @options to @provider as GObject properties.
 *
 * Every option an ai-glib client accepts is a GObject property, so setting
 * them by name reaches all of them — including the ones with no named
 * config key of their own, and the ones ai-glib adds after this was
 * written. That is the whole reason this exists rather than a hand-written
 * key per option: there are roughly seventy of them across the providers,
 * and the set moves every release.
 *
 * Keys may be written with underscores or hyphens; both resolve to the same
 * property. Values are converted to the property's declared type, so
 * `"true"`, `"20"` and `"0.5"` land as a boolean, an int and a double
 * respectively.
 *
 * An unknown name or an unconvertible value is a warning naming what was
 * available, never a silent no-op: a typo that quietly did nothing would be
 * indistinguishable from a setting that had no effect.
 *
 * Returns: the number of options successfully applied
 */
guint        pod_ai_module_apply_options     (GObject     *provider,
                                              GHashTable  *options,
                                              const gchar *module_name);

/**
 * pod_ai_module_describe_options:
 * @client_type: the #GType of an ai-glib client
 * @indent: string placed before each line, e.g. `"    "`
 *
 * Renders @client_type's settable properties as help text: one line per
 * property with its name, type, default and blurb.
 *
 * Read from the #GParamSpec at runtime rather than written out by hand, so
 * `help-module` cannot drift from what the provider actually accepts.
 *
 * Returns: (transfer full): the rendered list. Free with g_free().
 */
gchar       *pod_ai_module_describe_options  (GType        client_type,
                                              const gchar *indent);

/* Package-private setters for use by concrete subclasses in configure() */
void         pod_ai_module_set_system_prompt (PodAiModule *self,
                                              const gchar *prompt);
void         pod_ai_module_set_max_tokens    (PodAiModule *self,
                                              guint        max_tokens);
const gchar *pod_ai_module_get_system_prompt (PodAiModule *self);
guint        pod_ai_module_get_max_tokens    (PodAiModule *self);

G_END_DECLS
