/*
 * pod-slack-module.h - Slack Events API source and message handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives Slack Events API webhook POSTs via an embedded HTTP endpoint,
 * verifies HMAC-SHA256 signatures, parses JSON payloads into semantic events,
 * and makes outbound Slack Web API calls (post messages, add reactions, etc.).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_SLACK_MODULE (pod_slack_module_get_type())

G_DECLARE_FINAL_TYPE(PodSlackModule, pod_slack_module,
                     POD, SLACK_MODULE, PodModule)

PodSlackModule *pod_slack_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
