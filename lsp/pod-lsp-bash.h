/*
 * pod-lsp-bash.h - bash-language-server subprocess proxy for bash blocks
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Manages a child bash-language-server process to provide language
 * features (completion, hover, definition, diagnostics) for inline
 * bash {} blocks in .pod files.
 */

#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* PodLspBash                                                          */
/* ------------------------------------------------------------------ */

typedef struct _PodLspBash PodLspBash;

PodLspBash *pod_lsp_bash_new(void);

gboolean    pod_lsp_bash_start(PodLspBash *self);

void        pod_lsp_bash_stop(PodLspBash *self);

void        pod_lsp_bash_free(PodLspBash *self);

void        pod_lsp_bash_sync_document(PodLspBash  *self,
                                       const gchar *uri,
                                       const gchar *pod_text);

void        pod_lsp_bash_close_document(PodLspBash  *self,
                                        const gchar *uri);

/* Returns TRUE if position is inside a bash block */
gboolean    pod_lsp_bash_find_block(PodLspBash  *self,
                                    const gchar *uri,
                                    guint        line,
                                    guint        col);

/* Forward completion request, translating positions */
JsonNode   *pod_lsp_bash_completion(PodLspBash  *self,
                                    const gchar *uri,
                                    guint        line,
                                    guint        col);

JsonNode   *pod_lsp_bash_hover(PodLspBash  *self,
                               const gchar *uri,
                               guint        line,
                               guint        col);

JsonNode   *pod_lsp_bash_definition(PodLspBash  *self,
                                    const gchar *uri,
                                    guint        line,
                                    guint        col);

JsonArray  *pod_lsp_bash_get_diagnostics(PodLspBash  *self,
                                         const gchar *uri);

G_END_DECLS
