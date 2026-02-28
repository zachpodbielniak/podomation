/*
 * pod-dsl-parser.h - Recursive descent parser for the podomation DSL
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

#define POD_TYPE_DSL_PARSER (pod_dsl_parser_get_type())

G_DECLARE_FINAL_TYPE(PodDslParser, pod_dsl_parser, POD, DSL_PARSER, GObject)

/**
 * PodDslPodDecl:
 * @pod_name: the identifier given to this pod instance
 * @module_name: the module that provides the constructor
 * @constructor_name: the constructor function name within the module
 * @args: (element-type utf8): argument list passed to the constructor
 *
 * Represents a parsed pod declaration of the form:
 *   POD name = Module:Constructor(arg1, arg2);
 *
 * Free with pod_dsl_pod_decl_free().
 */
typedef struct _PodDslPodDecl {
    gchar     *pod_name;
    gchar     *module_name;
    gchar     *constructor_name;
    GPtrArray *args;    /* GPtrArray of gchar* */
} PodDslPodDecl;

/**
 * PodDslBinding:
 * @pod_name: the pod instance this binding attaches to
 * @event_name: the event name, possibly including a path suffix (e.g. "OnGet-/api/v1")
 * @module_name: the module that provides the handler
 * @handler_name: the handler function name within the module
 * @args: (element-type utf8): argument list passed to the handler
 * @result_name: (nullable): if non-%NULL, the handler's result is captured
 *   under this name for use in string interpolation by later bindings
 *
 * Represents a parsed event binding of the form:
 *   pod_name -> EventName = Module->Handler(arg1, arg2);
 * Or with result capture:
 *   res result_var := pod_name -> EventName = Module->Handler(arg1, arg2);
 *
 * Free with pod_dsl_binding_free().
 */
typedef struct _PodDslBinding {
    gchar     *pod_name;
    gchar     *event_name;   /* e.g. "on_tick" or "on_get-/api/v1" */
    gchar     *module_name;
    gchar     *handler_name;
    GPtrArray *args;         /* GPtrArray of gchar* */
    gchar     *result_name;  /* NULL if no result capture */
} PodDslBinding;

/**
 * PodDslProgram:
 * @pod_decls: (element-type PodDslPodDecl): array of pod declarations
 * @bindings: (element-type PodDslBinding): array of event bindings
 *
 * The complete result of parsing a podomation DSL source file.
 * Free with pod_dsl_program_free().
 */
typedef struct _PodDslProgram {
    GPtrArray *pod_decls;   /* GPtrArray of PodDslPodDecl* */
    GPtrArray *bindings;    /* GPtrArray of PodDslBinding* */
} PodDslProgram;

/**
 * pod_dsl_parser_new:
 *
 * Creates a new DSL parser.
 *
 * Returns: (transfer full): a new #PodDslParser
 */
PodDslParser *pod_dsl_parser_new(void);

/**
 * pod_dsl_parser_parse:
 * @self: a #PodDslParser
 * @source: the DSL source text to parse
 * @error: (nullable): return location for a #GError, or %NULL
 *
 * Parses the DSL source text into a #PodDslProgram. On failure, returns
 * %NULL and sets @error with domain %POD_ERROR and code
 * %POD_ERROR_DSL_SYNTAX.
 *
 * Returns: (transfer full) (nullable): the parsed program, or %NULL on error
 */
PodDslProgram *pod_dsl_parser_parse(PodDslParser  *self,
                                    const gchar   *source,
                                    GError       **error);

/**
 * pod_dsl_pod_decl_free:
 * @decl: (nullable): a #PodDslPodDecl to free
 *
 * Frees a pod declaration and all its owned strings.
 */
void pod_dsl_pod_decl_free(PodDslPodDecl *decl);

/**
 * pod_dsl_binding_free:
 * @binding: (nullable): a #PodDslBinding to free
 *
 * Frees an event binding and all its owned strings.
 */
void pod_dsl_binding_free(PodDslBinding *binding);

/**
 * pod_dsl_program_free:
 * @program: (nullable): a #PodDslProgram to free
 *
 * Frees an entire parsed program, including all declarations and bindings.
 */
void pod_dsl_program_free(PodDslProgram *program);

G_END_DECLS
