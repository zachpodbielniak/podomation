/*
 * pod-mastodon-module.h - Mastodon streaming API source and post handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Connects to a Mastodon server's Server-Sent Events streaming API to receive
 * real-time timeline and notification events. Posts statuses and performs
 * social actions via the Mastodon REST API.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_MASTODON_MODULE (pod_mastodon_module_get_type())

G_DECLARE_FINAL_TYPE(PodMastodonModule, pod_mastodon_module,
                     POD, MASTODON_MODULE, PodModule)

PodMastodonModule *pod_mastodon_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
