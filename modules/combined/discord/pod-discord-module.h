/*
 * pod-discord-module.h - Discord interaction webhook source and REST API handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Receives Discord interaction webhook POSTs via an embedded HTTP endpoint,
 * verifies Ed25519 signatures (via GnuTLS if available), handles PING
 * interactions, parses slash commands and component interactions into events,
 * and makes outbound Discord REST API v10 calls.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_DISCORD_MODULE (pod_discord_module_get_type())

G_DECLARE_FINAL_TYPE(PodDiscordModule, pod_discord_module,
                     POD, DISCORD_MODULE, PodModule)

PodDiscordModule *pod_discord_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
