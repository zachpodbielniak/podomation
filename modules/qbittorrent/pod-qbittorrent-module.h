/* pod-qbittorrent-module.h — qBittorrent event source + handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls the qBittorrent Web API sync endpoint for torrent state changes
 * and exposes handlers for managing torrents programmatically.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_QBITTORRENT_MODULE (pod_qbittorrent_module_get_type ())

G_DECLARE_FINAL_TYPE (PodQbittorrentModule, pod_qbittorrent_module,
                      POD, QBITTORRENT_MODULE, PodModule)

PodQbittorrentModule *pod_qbittorrent_module_new (void);

G_MODULE_EXPORT GType pod_module_register (void);

G_END_DECLS
