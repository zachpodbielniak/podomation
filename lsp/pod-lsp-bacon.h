/*
 * pod-lsp-bacon.h - bacon-language-server subprocess proxy for bacon blocks
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Manages a child bacon-language-server process to provide language
 * features (completion, hover, definition, diagnostics) for inline
 * bacon {} blocks in .pod files.
 */

#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* PodLspBacon                                                         */
/* ------------------------------------------------------------------ */

typedef struct _PodLspBacon PodLspBacon;

PodLspBacon *pod_lsp_bacon_new(void);

gboolean     pod_lsp_bacon_start(PodLspBacon *self);

void         pod_lsp_bacon_stop(PodLspBacon *self);

void         pod_lsp_bacon_free(PodLspBacon *self);

void         pod_lsp_bacon_sync_document(PodLspBacon *self,
                                         const gchar *uri,
                                         const gchar *pod_text);

void         pod_lsp_bacon_close_document(PodLspBacon *self,
                                          const gchar *uri);

/* Returns TRUE if position is inside a bacon block */
gboolean     pod_lsp_bacon_find_block(PodLspBacon *self,
                                      const gchar *uri,
                                      guint        line,
                                      guint        col);

/* Forward completion request, translating positions */
JsonNode    *pod_lsp_bacon_completion(PodLspBacon *self,
                                      const gchar *uri,
                                      guint        line,
                                      guint        col);

JsonNode    *pod_lsp_bacon_hover(PodLspBacon *self,
                                 const gchar *uri,
                                 guint        line,
                                 guint        col);

JsonNode    *pod_lsp_bacon_definition(PodLspBacon *self,
                                      const gchar *uri,
                                      guint        line,
                                      guint        col);

JsonArray   *pod_lsp_bacon_get_diagnostics(PodLspBacon *self,
                                           const gchar *uri);

G_END_DECLS
