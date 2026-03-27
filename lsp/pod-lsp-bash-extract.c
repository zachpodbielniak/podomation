/*
 * pod-lsp-bash-extract.c - Find bash blocks in .pod source text
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "pod-lsp-bash-extract.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* Position tracking                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
	const gchar *ptr;
	guint        line;
	guint        col;
} ScanPos;

static void
advance(ScanPos *s)
{
	if (*s->ptr == '\n') {
		s->line++;
		s->col = 0;
	} else {
		s->col++;
	}
	s->ptr++;
}

static void
advance_n(ScanPos *s, guint n)
{
	guint i;
	for (i = 0; i < n && *s->ptr != '\0'; i++)
		advance(s);
}

/* ------------------------------------------------------------------ */
/* Skip helpers                                                        */
/* ------------------------------------------------------------------ */

/* Skip a double-quoted string literal (opening '"' already consumed). */
static void
skip_dquote_string(ScanPos *s)
{
	while (*s->ptr != '\0') {
		if (*s->ptr == '\\' && *(s->ptr + 1) != '\0') {
			advance(s);
			advance(s);
			continue;
		}
		if (*s->ptr == '"') {
			advance(s);
			return;
		}
		advance(s);
	}
}

/* ------------------------------------------------------------------ */
/* Block reading                                                       */
/* ------------------------------------------------------------------ */

/*
 * Read a brace-balanced block starting right after the opening '{'.
 * Respects double-quoted strings (with escapes), single-quoted strings
 * (literal, no escapes in bash), and # line comments.  On return, @s
 * points to just past the closing '}'.  Sets *end_line and *end_col to
 * the position of the closing '}'.  Returns the code text between the
 * braces.
 */
static gchar *
read_block(ScanPos *s, guint *end_line, guint *end_col)
{
	GString *code;
	gint     depth;

	depth = 1;
	code  = g_string_new(NULL);

	while (*s->ptr != '\0' && depth > 0) {
		/* Double-quoted string literal */
		if (*s->ptr == '"') {
			g_string_append_c(code, '"');
			advance(s);
			while (*s->ptr != '\0') {
				g_string_append_c(code, *s->ptr);
				if (*s->ptr == '\\' && *(s->ptr + 1) != '\0') {
					advance(s);
					g_string_append_c(code, *s->ptr);
					advance(s);
					continue;
				}
				if (*s->ptr == '"') {
					advance(s);
					break;
				}
				advance(s);
			}
			continue;
		}

		/* Single-quoted string literal (no escapes in bash) */
		if (*s->ptr == '\'') {
			g_string_append_c(code, '\'');
			advance(s);
			while (*s->ptr != '\0') {
				g_string_append_c(code, *s->ptr);
				if (*s->ptr == '\'') {
					advance(s);
					break;
				}
				advance(s);
			}
			continue;
		}

		/* Bash line comment */
		if (*s->ptr == '#') {
			g_string_append_c(code, '#');
			advance(s);
			while (*s->ptr != '\0' && *s->ptr != '\n') {
				g_string_append_c(code, *s->ptr);
				advance(s);
			}
			continue;
		}

		/* Braces */
		if (*s->ptr == '{') {
			depth++;
		} else if (*s->ptr == '}') {
			depth--;
			if (depth == 0) {
				*end_line = s->line;
				*end_col  = s->col;
				advance(s); /* past the closing '}' */
				return g_string_free(code, FALSE);
			}
		}

		g_string_append_c(code, *s->ptr);
		advance(s);
	}

	/* Unterminated block */
	*end_line = s->line;
	*end_col  = s->col;
	return g_string_free(code, FALSE);
}

/* ------------------------------------------------------------------ */
/* Main scanner                                                        */
/* ------------------------------------------------------------------ */

static gboolean
is_word_boundary(const gchar *text, const gchar *p)
{
	if (p == text)
		return TRUE;
	{
		gchar prev = *(p - 1);
		return !g_ascii_isalnum(prev) && prev != '_';
	}
}

GSList *
pod_lsp_extract_bash_blocks(const gchar *pod_text)
{
	GSList  *blocks;
	ScanPos  s;
	guint    index;

	if (pod_text == NULL)
		return NULL;

	blocks = NULL;
	s.ptr  = pod_text;
	s.line = 0;
	s.col  = 0;
	index  = 0;

	while (*s.ptr != '\0') {
		/* Skip DSL string literals */
		if (*s.ptr == '"') {
			advance(&s);
			skip_dquote_string(&s);
			continue;
		}

		/* Skip DSL comments */
		if (*s.ptr == '#') {
			while (*s.ptr != '\0' && *s.ptr != '\n')
				advance(&s);
			continue;
		}

		/* Look for "bash" keyword */
		if (*s.ptr == 'b' && strncmp(s.ptr, "bash", 4) == 0 &&
		    is_word_boundary(pod_text, s.ptr) &&
		    !g_ascii_isalnum(*(s.ptr + 4)) && *(s.ptr + 4) != '_')
		{
			advance_n(&s, 4);

			/* Skip whitespace between "bash" and '{' */
			while (*s.ptr == ' ' || *s.ptr == '\t' ||
			       *s.ptr == '\n' || *s.ptr == '\r') {
				advance(&s);
			}

			if (*s.ptr == '{') {
				PodBashBlockInfo *info;
				guint brace_line;
				guint brace_col;
				guint end_line_out;
				guint end_col_out;
				gchar *code;

				brace_line = s.line;
				brace_col  = s.col;
				advance(&s); /* past '{' */

				code = read_block(&s, &end_line_out, &end_col_out);
				/* s now points past the closing '}' */

				info = g_new0(PodBashBlockInfo, 1);
				info->block_index     = index++;
				info->start_line      = brace_line;
				info->start_col       = brace_col;
				info->end_line        = end_line_out;
				info->end_col         = end_col_out;
				info->code_start_line = brace_line + 1;
				info->code            = code;

				blocks = g_slist_append(blocks, info);
				continue;
			}

			/* Not a block (e.g. `bash source ...`), continue */
			continue;
		}

		advance(&s);
	}

	return blocks;
}

/* ------------------------------------------------------------------ */
/* Lookup                                                              */
/* ------------------------------------------------------------------ */

PodBashBlockInfo *
pod_lsp_find_bash_block_at(GSList *blocks, guint line, guint col)
{
	GSList *l;

	for (l = blocks; l != NULL; l = l->next) {
		PodBashBlockInfo *b = (PodBashBlockInfo *) l->data;

		/* Position must be inside the block body (between { and }) */
		if (line < b->code_start_line)
			continue;
		if (line > b->end_line)
			continue;
		if (line == b->end_line && col >= b->end_col)
			continue;

		return b;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Memory management                                                   */
/* ------------------------------------------------------------------ */

void
pod_bash_block_info_free(PodBashBlockInfo *info)
{
	if (info == NULL)
		return;
	g_free(info->code);
	g_free(info);
}

void
pod_bash_block_info_list_free(GSList *list)
{
	g_slist_free_full(list, (GDestroyNotify) pod_bash_block_info_free);
}
