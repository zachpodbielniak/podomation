/*
 * pod-lsp-bacon-extract.h - Find bacon blocks in .pod source text
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/**
 * PodBaconBlockInfo:
 * @block_index:      0-based index among all bacon blocks in the file
 * @start_line:       0-based line of the opening '{' after 'bacon'
 * @start_col:        0-based column of the opening '{'
 * @end_line:         0-based line of the closing '}'
 * @end_col:          0-based column of the closing '}'
 * @code_start_line:  0-based line where user code begins (line after '{')
 * @code:             the extracted bacon code text (owned)
 *
 * Position information for a single inline bacon block found in a .pod file.
 */
typedef struct _PodBaconBlockInfo
{
	guint   block_index;
	guint   start_line;
	guint   start_col;
	guint   end_line;
	guint   end_col;
	guint   code_start_line;
	gchar  *code;
} PodBaconBlockInfo;

/**
 * pod_lsp_extract_bacon_blocks:
 * @pod_text: the full .pod source text
 *
 * Scans @pod_text for inline `bacon { ... }` blocks and returns a
 * list of #PodBaconBlockInfo with their positions and code text.
 * Handles nested braces, string literals (single and double quoted),
 * C-style comments (both block and line), and bash-style # comments.
 *
 * Returns: (element-type PodBaconBlockInfo) (transfer full):
 *   a list of block infos, or %NULL if none found.
 *   Free with pod_bacon_block_info_list_free().
 */
GSList *pod_lsp_extract_bacon_blocks(const gchar *pod_text);

/**
 * pod_lsp_find_bacon_block_at:
 * @blocks: list returned by pod_lsp_extract_bacon_blocks()
 * @line:   0-based line in the .pod file
 * @col:    0-based column in the .pod file
 *
 * Returns the block that contains the given position, or %NULL.
 *
 * Returns: (transfer none) (nullable): the containing block
 */
PodBaconBlockInfo *pod_lsp_find_bacon_block_at(GSList *blocks,
                                                guint   line,
                                                guint   col);

void pod_bacon_block_info_free     (PodBaconBlockInfo *info);
void pod_bacon_block_info_list_free(GSList            *list);

G_END_DECLS
