/*
 * pod-matrix-module.h - Matrix client event source and handler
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

#define POD_TYPE_MATRIX_MODULE (pod_matrix_module_get_type())

G_DECLARE_FINAL_TYPE(PodMatrixModule, pod_matrix_module, POD, MATRIX_MODULE, PodModule)

/**
 * pod_matrix_module_new:
 * @room_id: the Matrix room ID to monitor
 *
 * Creates a new #PodMatrixModule. As an event source it polls a Matrix
 * room for new messages and emits source events such as "on_message",
 * "on_mention", "on_image", "on_reaction", "on_redaction", "on_edit",
 * "on_join", "on_leave", "on_invite", "on_topic_change",
 * "on_room_name_change", "on_typing", and "on_file". As a handler it
 * supports a comprehensive set of Matrix client-server API operations.
 *
 * Returns: (transfer full): a new #PodMatrixModule
 */
PodMatrixModule *pod_matrix_module_new(const gchar *room_id);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodMatrixModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
