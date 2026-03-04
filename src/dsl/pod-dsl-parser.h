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
 * PodDslCompareOp:
 * @POD_DSL_CMP_EQ: equality ('==')
 * @POD_DSL_CMP_NEQ: inequality ('!=')
 * @POD_DSL_CMP_LT: less than ('<')
 * @POD_DSL_CMP_GT: greater than ('>')
 * @POD_DSL_CMP_LTE: less than or equal ('<=')
 * @POD_DSL_CMP_GTE: greater than or equal ('>=')
 *
 * Comparison operators for DSL conditional expressions.
 */
typedef enum {
	POD_DSL_CMP_EQ = 0,
	POD_DSL_CMP_NEQ,
	POD_DSL_CMP_LT,
	POD_DSL_CMP_GT,
	POD_DSL_CMP_LTE,
	POD_DSL_CMP_GTE
} PodDslCompareOp;

/**
 * PodDslCondition:
 * @result_name: the result variable name to look up
 * @property_name: the property to extract from the result
 * @op: the comparison operator
 * @value: the literal value to compare against
 *
 * A conditional expression of the form: `result_name result_name->property_name op value`
 */
typedef struct _PodDslCondition {
	gchar            *result_name;
	gchar            *property_name;
	PodDslCompareOp   op;
	gchar            *value;
} PodDslCondition;

/**
 * PodDslVarDecl:
 * @name: the variable name
 * @value: the string value
 * @is_global: %TRUE if declared with "global var"
 *
 * Represents a parsed variable declaration of the form:
 *   var name = "value";
 * Or:
 *   global var name = "value";
 *
 * Free with pod_dsl_var_decl_free().
 */
typedef struct _PodDslVarDecl {
	gchar    *name;
	gchar    *value;
	gboolean  is_global;
} PodDslVarDecl;

/**
 * PodDslStmtKind:
 * @POD_DSL_STMT_BINDING: a regular event binding statement
 * @POD_DSL_STMT_CONDITIONAL: an if/else conditional statement
 * @POD_DSL_STMT_VAR_DECL: a variable declaration statement
 *
 * Discriminator for #PodDslStatement.
 */
typedef enum {
	POD_DSL_STMT_BINDING = 0,
	POD_DSL_STMT_CONDITIONAL,
	POD_DSL_STMT_VAR_DECL
} PodDslStmtKind;

typedef struct _PodDslStatement PodDslStatement;
typedef struct _PodDslBinding   PodDslBinding;

/**
 * PodDslConditional:
 * @condition: the condition to evaluate
 * @then_stmts: (element-type PodDslStatement): statements for the true branch
 * @else_stmts: (element-type PodDslStatement) (nullable): statements for the false branch
 *
 * An if/else conditional block in the DSL.
 */
typedef struct _PodDslConditional {
	PodDslCondition  *condition;
	GPtrArray        *then_stmts;    /* GPtrArray of PodDslStatement* */
	GPtrArray        *else_stmts;    /* GPtrArray of PodDslStatement* (nullable) */
} PodDslConditional;

/**
 * PodDslStatement:
 * @kind: discriminator indicating binding, conditional, or var decl
 *
 * A tagged union representing a single statement in the DSL program.
 */
struct _PodDslStatement {
	PodDslStmtKind kind;
	union {
		PodDslBinding     *binding;
		PodDslConditional *conditional;
		PodDslVarDecl     *var_decl;
	};
};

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
struct _PodDslBinding {
    gchar     *pod_name;
    gchar     *event_name;   /* e.g. "on_tick" or "on_get(/api/v1)" */
    gchar     *module_name;
    gchar     *handler_name;
    GPtrArray *args;         /* GPtrArray of gchar* */
    gchar     *result_name;  /* NULL if no result capture */
    gpointer   rt_binding;   /* Runtime PodBinding*, set by engine init */
};

/**
 * PodDslProgram:
 * @pod_decls: (element-type PodDslPodDecl): array of pod declarations
 * @bindings: (element-type PodDslBinding): array of event bindings
 * @statements: (element-type PodDslStatement): ordered statement list
 * @var_decls: (element-type PodDslVarDecl): all variable declarations
 *
 * The complete result of parsing a podomation DSL source file.
 * Free with pod_dsl_program_free().
 */
typedef struct _PodDslProgram {
    GPtrArray *pod_decls;   /* GPtrArray of PodDslPodDecl* */
    GPtrArray *bindings;    /* GPtrArray of PodDslBinding* */
    GPtrArray *statements;  /* GPtrArray of PodDslStatement* */
    GPtrArray *var_decls;   /* GPtrArray of PodDslVarDecl* */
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
 * pod_dsl_var_decl_free:
 * @decl: (nullable): a #PodDslVarDecl to free
 *
 * Frees a variable declaration and its owned strings.
 */
void pod_dsl_var_decl_free(PodDslVarDecl *decl);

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

/**
 * pod_dsl_condition_free:
 * @cond: (nullable): a #PodDslCondition to free
 *
 * Frees a condition and its owned strings.
 */
void pod_dsl_condition_free(PodDslCondition *cond);

/**
 * pod_dsl_conditional_free:
 * @cond: (nullable): a #PodDslConditional to free
 *
 * Frees a conditional block including its condition and both branches.
 */
void pod_dsl_conditional_free(PodDslConditional *cond);

/**
 * pod_dsl_statement_free:
 * @stmt: (nullable): a #PodDslStatement to free
 *
 * Frees a statement and its contained binding or conditional.
 */
void pod_dsl_statement_free(PodDslStatement *stmt);

G_END_DECLS
