/*
 * pod-chat-module.h - Matrix chat event source and message handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_CHAT_MODULE (pod_chat_module_get_type())

G_DECLARE_FINAL_TYPE(PodChatModule, pod_chat_module, POD, CHAT_MODULE, PodModule)

/**
 * pod_chat_module_new:
 * @room_id: the Matrix room ID to monitor
 *
 * Creates a new #PodChatModule. As an event source it polls a Matrix
 * room for new messages and emits "on_message" / "on_mention". As a
 * handler it supports "send_message" and "send_reaction".
 *
 * Returns: (transfer full): a new #PodChatModule
 */
PodChatModule *pod_chat_module_new(const gchar *room_id);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodChatModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
