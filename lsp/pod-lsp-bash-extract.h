/*
 * pod-lsp-bash-extract.h - Find bash blocks in .pod source text
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/**
 * PodBashBlockInfo:
 * @block_index:      0-based index among all bash blocks in the file
 * @start_line:       0-based line of the opening '{' after 'bash'
 * @start_col:        0-based column of the opening '{'
 * @end_line:         0-based line of the closing '}'
 * @end_col:          0-based column of the closing '}'
 * @code_start_line:  0-based line where user code begins (line after '{')
 * @code:             the extracted bash code text (owned)
 *
 * Position information for a single inline bash block found in a .pod file.
 */
typedef struct _PodBashBlockInfo
{
	guint   block_index;
	guint   start_line;
	guint   start_col;
	guint   end_line;
	guint   end_col;
	guint   code_start_line;
	gchar  *code;
} PodBashBlockInfo;

/**
 * pod_lsp_extract_bash_blocks:
 * @pod_text: the full .pod source text
 *
 * Scans @pod_text for inline `bash { ... }` blocks and returns a
 * list of #PodBashBlockInfo with their positions and code text.
 * Handles nested braces, string literals (single and double quoted),
 * and bash # line comments.
 *
 * Returns: (element-type PodBashBlockInfo) (transfer full):
 *   a list of block infos, or %NULL if none found.
 *   Free with pod_bash_block_info_list_free().
 */
GSList *pod_lsp_extract_bash_blocks(const gchar *pod_text);

/**
 * pod_lsp_find_bash_block_at:
 * @blocks: list returned by pod_lsp_extract_bash_blocks()
 * @line:   0-based line in the .pod file
 * @col:    0-based column in the .pod file
 *
 * Returns the block that contains the given position, or %NULL.
 *
 * Returns: (transfer none) (nullable): the containing block
 */
PodBashBlockInfo *pod_lsp_find_bash_block_at(GSList *blocks,
                                              guint   line,
                                              guint   col);

void pod_bash_block_info_free     (PodBashBlockInfo *info);
void pod_bash_block_info_list_free(GSList           *list);

G_END_DECLS
