/*
 * pod-repl-result.c - Boxed result type for REPL evaluation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-repl-result.h"

PodReplResult *
pod_repl_result_new(PodReplResultKind  kind,
                    const gchar       *text,
                    GVariant          *value)
{
	PodReplResult *result;

	result = g_new0(PodReplResult, 1);
	result->kind  = kind;
	result->text  = g_strdup(text);
	result->value = value ? g_variant_ref_sink(value) : NULL;

	return result;
}

PodReplResult *
pod_repl_result_copy(const PodReplResult *result)
{
	if (!result)
		return NULL;

	return pod_repl_result_new(result->kind,
	                           result->text,
	                           result->value);
}

void
pod_repl_result_free(PodReplResult *result)
{
	if (!result)
		return;

	g_free(result->text);
	if (result->value)
		g_variant_unref(result->value);
	g_free(result);
}

G_DEFINE_BOXED_TYPE(PodReplResult,
                    pod_repl_result,
                    pod_repl_result_copy,
                    pod_repl_result_free)
