/*
 * pod-repl-result.h - Boxed result type for REPL evaluation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * PodReplResultKind:
 * @POD_REPL_RESULT_EMPTY: no output (blank line, continuation prompt)
 * @POD_REPL_RESULT_VALUE: handler returned a GVariant value
 * @POD_REPL_RESULT_OUTPUT: informational text output
 * @POD_REPL_RESULT_ERROR: error message
 * @POD_REPL_RESULT_INFO: REPL command response (module list, help, etc.)
 * @POD_REPL_RESULT_QUIT: user requested exit
 * @POD_REPL_RESULT_CONTINUE: multi-line input, waiting for more
 *
 * Discriminator for #PodReplResult.
 */
typedef enum {
	POD_REPL_RESULT_EMPTY = 0,
	POD_REPL_RESULT_VALUE,
	POD_REPL_RESULT_OUTPUT,
	POD_REPL_RESULT_ERROR,
	POD_REPL_RESULT_INFO,
	POD_REPL_RESULT_QUIT,
	POD_REPL_RESULT_CONTINUE
} PodReplResultKind;

/**
 * PodReplResult:
 * @kind: the result type
 * @text: (nullable): human-readable representation
 * @value: (nullable): raw GVariant from handler dispatch
 *
 * Boxed type returned by pod_repl_eval(). Callers inspect @kind to
 * decide how to present the result.
 */
typedef struct _PodReplResult {
	PodReplResultKind  kind;
	gchar             *text;
	GVariant          *value;
} PodReplResult;

#define POD_TYPE_REPL_RESULT (pod_repl_result_get_type())

GType          pod_repl_result_get_type (void) G_GNUC_CONST;

/**
 * pod_repl_result_new:
 * @kind: the result kind
 * @text: (nullable): human-readable text (copied)
 * @value: (nullable): a GVariant result (ref taken)
 *
 * Creates a new #PodReplResult.
 *
 * Returns: (transfer full): a newly allocated #PodReplResult
 */
PodReplResult *pod_repl_result_new     (PodReplResultKind  kind,
                                        const gchar       *text,
                                        GVariant          *value);

/**
 * pod_repl_result_copy:
 * @result: a #PodReplResult
 *
 * Returns: (transfer full): a deep copy
 */
PodReplResult *pod_repl_result_copy    (const PodReplResult *result);

/**
 * pod_repl_result_free:
 * @result: (nullable): a #PodReplResult to free
 *
 * Frees a #PodReplResult and its owned data.
 */
void           pod_repl_result_free    (PodReplResult *result);

G_END_DECLS
