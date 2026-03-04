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

/* Package-private setters for use by concrete subclasses in configure() */
void         pod_ai_module_set_system_prompt (PodAiModule *self,
                                              const gchar *prompt);
void         pod_ai_module_set_max_tokens    (PodAiModule *self,
                                              guint        max_tokens);
const gchar *pod_ai_module_get_system_prompt (PodAiModule *self);
guint        pod_ai_module_get_max_tokens    (PodAiModule *self);

G_END_DECLS
