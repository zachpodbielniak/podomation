/*
 * pod-rss-module.h - RSS/Atom feed event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls RSS 2.0 and Atom feeds at a configurable interval, emitting
 * events for each new item. Implements both PodEventSource (for new-item
 * and error events) and PodEventHandler (to add/remove feeds at runtime).
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_RSS_MODULE (pod_rss_module_get_type())

G_DECLARE_FINAL_TYPE(PodRssModule, pod_rss_module,
                     POD, RSS_MODULE, PodModule)

PodRssModule *pod_rss_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
