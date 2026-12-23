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
 * @POD_DSL_CMP_MATCH: regex match ('=~')
 * @POD_DSL_CMP_NMATCH: negated regex match ('!~')
 *
 * Comparison operators for DSL conditional expressions.
 */
typedef enum {
	POD_DSL_CMP_EQ = 0,
	POD_DSL_CMP_NEQ,
	POD_DSL_CMP_LT,
	POD_DSL_CMP_GT,
	POD_DSL_CMP_LTE,
	POD_DSL_CMP_GTE,
	POD_DSL_CMP_MATCH,
	POD_DSL_CMP_NMATCH
} PodDslCompareOp;

/**
 * PodDslCondition:
 * @result_name: the result variable name to look up
 * @property_name: the property to extract from the result
 * @op: the comparison operator
 * @value: the literal value to compare against
 *
 * A leaf conditional expression of the form: `result->property op value`
 */
typedef struct _PodDslCondition {
	gchar            *result_name;
	gchar            *property_name;
	PodDslCompareOp   op;
	gchar            *value;
} PodDslCondition;

/**
 * PodDslCondNodeKind:
 * @POD_DSL_COND_LEAF: a leaf comparison (PodDslCondition)
 * @POD_DSL_COND_AND: logical AND of two sub-conditions
 * @POD_DSL_COND_OR: logical OR of two sub-conditions
 * @POD_DSL_COND_NOT: logical NOT of a sub-condition
 *
 * Discriminator for #PodDslCondNode.
 */
typedef enum {
	POD_DSL_COND_LEAF = 0,
	POD_DSL_COND_AND,
	POD_DSL_COND_OR,
	POD_DSL_COND_NOT
} PodDslCondNodeKind;

/**
 * PodDslCondNode:
 *
 * A condition tree node supporting compound conditions
 * (AND, OR, NOT) with proper precedence. Leaf nodes wrap a
 * PodDslCondition; interior nodes combine child nodes.
 *
 * Precedence: NOT > AND > OR (same as C).
 * Parentheses override precedence.
 */
typedef struct _PodDslCondNode PodDslCondNode;
struct _PodDslCondNode {
	PodDslCondNodeKind kind;
	union {
		PodDslCondition *leaf;        /* POD_DSL_COND_LEAF */
		struct {
			PodDslCondNode *left;
			PodDslCondNode *right;
		} binary;                     /* POD_DSL_COND_AND / POD_DSL_COND_OR */
		PodDslCondNode *child;        /* POD_DSL_COND_NOT */
	};
};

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
	POD_DSL_STMT_VAR_DECL,
	POD_DSL_STMT_RETRY,
	POD_DSL_STMT_PARALLEL,
	POD_DSL_STMT_FOREACH,
	POD_DSL_STMT_SWITCH,
	POD_DSL_STMT_WAIT,
	POD_DSL_STMT_INCLUDE,
	POD_DSL_STMT_TRY,
	POD_DSL_STMT_CONFIG,
	POD_DSL_STMT_SEQUENTIAL,
	POD_DSL_STMT_BREAK,
	POD_DSL_STMT_CONTINUE,
	POD_DSL_STMT_SYNC,
	POD_DSL_STMT_FUNC_DECL,
	POD_DSL_STMT_FUNC_CALL,
	POD_DSL_STMT_RETURN,
	POD_DSL_STMT_CRISPY_INCLUDE,
	POD_DSL_STMT_CRISPY_SOURCE,
	POD_DSL_STMT_BASH_INCLUDE,
	POD_DSL_STMT_BASH_SOURCE,
	POD_DSL_STMT_BACON_INCLUDE,
	POD_DSL_STMT_BACON_SOURCE
} PodDslStmtKind;

typedef struct _PodDslStatement PodDslStatement;
typedef struct _PodDslBinding   PodDslBinding;

/**
 * PodDslElifBranch:
 * @condition: the elif condition to evaluate
 * @stmts: (element-type PodDslStatement): statements for this elif branch
 *
 * A single elif branch within a conditional chain.
 */
typedef struct _PodDslElifBranch {
	PodDslCondNode   *condition;     /* compound condition tree */
	GPtrArray        *stmts;         /* GPtrArray of PodDslStatement* */
} PodDslElifBranch;

/**
 * PodDslConditional:
 * @condition: the condition to evaluate
 * @then_stmts: (element-type PodDslStatement): statements for the true branch
 * @elif_branches: (element-type PodDslElifBranch) (nullable): elif chain
 * @else_stmts: (element-type PodDslStatement) (nullable): statements for the false branch
 *
 * An if/elif/else conditional block in the DSL.
 */
typedef struct _PodDslConditional {
	PodDslCondNode   *condition;       /* compound condition tree */
	GPtrArray        *then_stmts;      /* GPtrArray of PodDslStatement* */
	GPtrArray        *elif_branches;   /* GPtrArray of PodDslElifBranch* (nullable) */
	GPtrArray        *else_stmts;      /* GPtrArray of PodDslStatement* (nullable) */
} PodDslConditional;

/**
 * PodDslRetryPolicy:
 * @max_retries: maximum number of retry attempts
 * @backoff_strategy: "none", "linear", or "exponential"
 * @initial_delay_ms: initial delay between retries in milliseconds
 *
 * Configuration for a retry block's backoff behaviour.
 */
typedef struct _PodDslRetryPolicy {
	guint   max_retries;
	gchar  *backoff_strategy;  /* "none", "linear", "exponential" */
	guint   initial_delay_ms;  /* default: 1000 */
} PodDslRetryPolicy;

/**
 * PodDslRetryBlock:
 * @policy: the retry policy (owned)
 * @body_stmts: (element-type PodDslStatement): statements inside the retry block
 * @on_failure: (nullable): binding to invoke on exhaustion
 *
 * A retry block wrapping a set of statements with automatic retry logic.
 */
typedef struct _PodDslRetryBlock {
	PodDslRetryPolicy  *policy;
	GPtrArray          *body_stmts;       /* GPtrArray of PodDslStatement* */
	PodDslBinding      *on_failure;       /* nullable */
} PodDslRetryBlock;

/**
 * PodDslParallelBlock:
 * @body_stmts: (element-type PodDslStatement): statements to execute in parallel
 * @pod_name: (nullable): the pod of a guarded inline block
 * @event_name: (nullable): the event of a guarded inline block
 * @guard: (nullable): the where clause of an inline block
 *
 * A parallel block that runs its body statements concurrently.
 */
typedef struct _PodDslParallelBlock {
	GPtrArray *body_stmts;  /* GPtrArray of PodDslStatement* */

	/* The `pod->event where cond =>` an inline block was written after.
	 * Set only when there was a where clause; it decides the block as a
	 * whole, once, before any of its statements run. */
	gchar          *pod_name;    /* nullable */
	gchar          *event_name;  /* nullable */
	PodDslCondNode *guard;       /* nullable, owned */
	gpointer        rt_pod;      /* Runtime PodPod* (owned reference), set by
	                              * engine init when there is a guard */
} PodDslParallelBlock;

/**
 * PodDslSyncBlock:
 * @body_stmts: (element-type PodDslStatement): statements to execute synchronously
 * @pod_name: (nullable): the pod of a guarded inline block
 * @event_name: (nullable): the event of a guarded inline block
 * @guard: (nullable): the where clause of an inline block
 *
 * An explicit synchronous execution block (counterpart to parallel).
 * Statements execute in strict order with shared scope.
 * Syntax: sync { statement; statement; ... };
 */
typedef struct _PodDslSyncBlock {
	GPtrArray *body_stmts;  /* GPtrArray of PodDslStatement* */

	/* As in PodDslParallelBlock: an inline block's where clause. */
	gchar          *pod_name;    /* nullable */
	gchar          *event_name;  /* nullable */
	PodDslCondNode *guard;       /* nullable, owned */
	gpointer        rt_pod;      /* Runtime PodPod* (owned reference), set by
	                              * engine init when there is a guard */
} PodDslSyncBlock;

/**
 * PodDslSequentialBlock:
 * @body_stmts: (element-type PodDslStatement): statements to execute sequentially
 *
 * A sequential block that runs its body statements in order.
 * Syntax: { statement; statement; ... };
 */
typedef struct _PodDslSequentialBlock {
	GPtrArray *body_stmts;  /* GPtrArray of PodDslStatement* */
} PodDslSequentialBlock;

/**
 * PodDslForeachBlock:
 * @iterator_name: the loop variable name (set per iteration)
 * @source_name: the result variable to iterate over
 * @source_property: the property to extract (e.g. "names")
 * @separator: delimiter for splitting strings (default ",")
 * @body_stmts: (element-type PodDslStatement): body statements
 *
 * A foreach block that iterates over a comma-separated list or array:
 *   foreach item in result->property { ... }
 */
typedef struct _PodDslForeachBlock {
	gchar     *iterator_name;
	gchar     *source_name;
	gchar     *source_property;
	gchar     *separator;
	GPtrArray *body_stmts;  /* GPtrArray of PodDslStatement* */
} PodDslForeachBlock;

/**
 * PodDslSwitchCase:
 * @value: the case value to match against (NULL for default)
 * @body_stmts: (element-type PodDslStatement): statements for this case
 *
 * A single case within a switch block.
 */
typedef struct _PodDslSwitchCase {
	gchar     *value;       /* NULL for default case */
	GPtrArray *body_stmts;  /* GPtrArray of PodDslStatement* */
} PodDslSwitchCase;

/**
 * PodDslSwitchBlock:
 * @condition: the condition providing the value to switch on
 * @cases: (element-type PodDslSwitchCase): array of case branches
 *
 * A switch block with multiple case branches and optional default:
 *   switch result->property { case "val" { ... } default { ... } }
 */
typedef struct _PodDslSwitchBlock {
	PodDslCondition *condition;     /* reuse: result_name->property_name */
	GPtrArray       *cases;         /* GPtrArray of PodDslSwitchCase* */
} PodDslSwitchBlock;

/**
 * PodDslWaitStmt:
 * @duration: duration string (e.g. "5s", "100ms", "2m")
 *
 * A wait statement that pauses execution:
 *   wait "5s";
 */
typedef struct _PodDslWaitStmt {
	gchar *duration;
} PodDslWaitStmt;

/**
 * PodDslIncludeStmt:
 * @path: file path to include
 *
 * An include statement that loads another pod file:
 *   include "path/to/workflow.pod";
 */
typedef struct _PodDslIncludeStmt {
	gchar *path;
} PodDslIncludeStmt;

/**
 * PodDslTryBlock:
 * @body_stmts: (element-type PodDslStatement): statements to try
 * @error_stmts: (element-type PodDslStatement): error handler statements
 *
 * A try/on_error block for inline error handling:
 *   try { ... } on_error { ... }
 */
typedef struct _PodDslTryBlock {
	GPtrArray *body_stmts;   /* GPtrArray of PodDslStatement* */
	GPtrArray *error_stmts;  /* GPtrArray of PodDslStatement* */
} PodDslTryBlock;

/**
 * PodDslConfigStmt:
 * @module_name: the module to configure
 * @method_name: "config" or "config_from_file"
 * @args: (element-type utf8): positional args (e.g. file path for config_from_file)
 * @kwargs: (nullable): named args (e.g. smtp_host: "...", smtp_port: 587)
 *
 * A module configuration statement of the form:
 *   email->config(smtp_host: "smtp.example.com", smtp_port: 587);
 * Or:
 *   email->config_from_file("/etc/podomation/email.yaml");
 *
 * Free with pod_dsl_config_stmt_free().
 */
typedef struct _PodDslConfigStmt {
	gchar      *module_name;
	gchar      *method_name;   /* "config" or "config_from_file" */
	GPtrArray  *args;          /* GPtrArray of gchar* — positional args */
	GHashTable *kwargs;        /* gchar* → GVariant* — named args (nullable) */
} PodDslConfigStmt;

/**
 * PodDslFuncDecl:
 * @name: the function name
 * @params: (element-type utf8): parameter names
 * @body_stmts: (element-type PodDslStatement): function body statements
 *
 * A function declaration:
 *   fn name(param1, param2) { ... }
 */
typedef struct _PodDslFuncDecl {
	gchar     *name;
	GPtrArray *params;       /* GPtrArray of gchar* (parameter names) */
	GPtrArray *body_stmts;   /* GPtrArray of PodDslStatement* */
} PodDslFuncDecl;

/**
 * PodDslFuncCall:
 * @name: the function name to invoke
 * @args: (element-type utf8): positional argument values
 * @kwargs: (nullable): named argument values (gchar* -> gchar*)
 *
 * A function call statement:
 *   name(arg1, arg2, key: "value");
 */
typedef struct _PodDslFuncCall {
	gchar      *name;
	GPtrArray  *args;      /* GPtrArray of gchar* — positional args */
	GHashTable *kwargs;    /* gchar* → gchar* — named args (nullable) */
} PodDslFuncCall;

/**
 * PodDslReturnStmt:
 * @value: (nullable): optional return value expression
 *
 * A return statement within a function:
 *   return;
 *   return "value";
 */
typedef struct _PodDslReturnStmt {
	gchar *value;          /* nullable */
} PodDslReturnStmt;

/**
 * PodDslCrispyInclude:
 * @file_path: path to the C source file to compile and load
 *
 * A crispy include statement that compiles a C file and registers
 * its handlers for use in subsequent bindings:
 *   crispy include "path/to/handlers.c";
 *
 * Free with pod_dsl_crispy_include_free().
 */
typedef struct _PodDslCrispyInclude {
	gchar *file_path;
} PodDslCrispyInclude;

/**
 * PodDslCrispySource:
 * @file_path: path to the C source file implementing the event source
 * @alias: (nullable): optional alias for referencing the source in bindings
 * @config: (nullable): key-value config passed to the source (gchar* -> gchar*)
 *
 * A crispy source statement that compiles a C file and runs it as
 * a long-lived event source:
 *   crispy source "path/to/source.c" as my_source { key = "value"; };
 *
 * Free with pod_dsl_crispy_source_free().
 */
typedef struct _PodDslCrispySource {
	gchar      *file_path;
	gchar      *alias;      /* nullable */
	GHashTable *config;     /* gchar* -> gchar* (nullable) */
} PodDslCrispySource;

/**
 * PodDslBashInclude:
 * @file_path: path to the bash script to load
 *
 * A bash include statement:
 *   bash include "path/to/script.sh";
 *
 * Free with pod_dsl_bash_include_free().
 */
typedef struct _PodDslBashInclude {
	gchar *file_path;
} PodDslBashInclude;

/**
 * PodDslBashSource:
 * @file_path: path to the bash script implementing the event source
 * @alias: (nullable): optional alias for referencing the source
 * @config: (nullable): key-value config passed to the source
 *
 * A bash source statement:
 *   bash source "path/to/source.sh" as my_source { key = "value"; };
 *
 * Free with pod_dsl_bash_source_free().
 */
typedef struct _PodDslBashSource {
	gchar      *file_path;
	gchar      *alias;      /* nullable */
	GHashTable *config;     /* gchar* -> gchar* (nullable) */
} PodDslBashSource;

/**
 * PodDslBaconInclude:
 * @file_path: path to the bacon script to compile and load
 *
 * A bacon include statement:
 *   bacon include "path/to/script.bacon";
 *
 * Free with pod_dsl_bacon_include_free().
 */
typedef struct _PodDslBaconInclude {
	gchar *file_path;
} PodDslBaconInclude;

/**
 * PodDslBaconSource:
 * @file_path: path to the bacon source file implementing the event source
 * @alias: (nullable): optional alias for referencing the source
 * @config: (nullable): key-value config passed to the source
 *
 * A bacon source statement:
 *   bacon source "path/to/source.bacon" as my_source { key = "value"; };
 *
 * Free with pod_dsl_bacon_source_free().
 */
typedef struct _PodDslBaconSource {
	gchar      *file_path;
	gchar      *alias;      /* nullable */
	GHashTable *config;     /* gchar* -> gchar* (nullable) */
} PodDslBaconSource;

/**
 * PodDslStatement:
 * @kind: discriminator indicating the statement type
 *
 * A tagged union representing a single statement in the DSL program.
 */
struct _PodDslStatement {
	PodDslStmtKind kind;
	union {
		PodDslBinding       *binding;
		PodDslConditional   *conditional;
		PodDslVarDecl       *var_decl;
		PodDslRetryBlock    *retry_block;
		PodDslParallelBlock *parallel_block;
		PodDslForeachBlock  *foreach_block;
		PodDslSwitchBlock   *switch_block;
		PodDslWaitStmt      *wait_stmt;
		PodDslIncludeStmt   *include_stmt;
		PodDslTryBlock          *try_block;
		PodDslConfigStmt        *config_stmt;
		PodDslSyncBlock         *sync_block;
		PodDslSequentialBlock   *sequential_block;
		PodDslFuncDecl          *func_decl;
		PodDslFuncCall          *func_call;
		PodDslReturnStmt        *return_stmt;
		PodDslCrispyInclude     *crispy_include;
		PodDslCrispySource      *crispy_source;
		PodDslBashInclude       *bash_include;
		PodDslBashSource        *bash_source;
		PodDslBaconInclude      *bacon_include;
		PodDslBaconSource       *bacon_source;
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
    gchar      *pod_name;
    gchar      *module_name;
    gchar      *constructor_name;
    GPtrArray  *args;      /* GPtrArray of gchar* — positional args */
    GHashTable *kwargs;    /* gchar* → GVariant* — named args (nullable) */
} PodDslPodDecl;

/**
 * PodDslHandlerRef:
 * @module_name: the module that provides the handler
 * @handler_name: the handler function name within the module
 * @args: (element-type utf8): argument list passed to the handler
 *
 * Represents a single handler invocation in a pipe chain.
 * Free with pod_dsl_handler_ref_free().
 */
typedef struct _PodDslHandlerRef {
    gchar      *module_name;
    gchar      *handler_name;
    GPtrArray  *args;        /* GPtrArray of gchar* — positional args */
    GHashTable *kwargs;      /* gchar* → GVariant* — named args (nullable) */
    gpointer    rt_binding;  /* Runtime PodBinding*, set by engine init */
} PodDslHandlerRef;

/**
 * PodDslBinding:
 * @pod_name: the pod instance this binding attaches to
 * @event_name: the event name, possibly including a path suffix (e.g. "OnGet-/api/v1")
 * @module_name: the module that provides the handler
 * @handler_name: the handler function name within the module
 * @args: (element-type utf8): argument list passed to the handler
 * @result_name: (nullable): if non-%NULL, the handler's result is captured
 *   under this name for use in string interpolation by later bindings
 * @pipe_stages: (nullable): pipe chain stages after the primary handler.
 *   Each element is a #PodDslHandlerRef. %NULL if no pipe operators used.
 *
 * Represents a parsed event binding of the form:
 *   pod_name -> EventName = Module->Handler(arg1, arg2);
 * Or with result capture:
 *   res result_var := pod_name -> EventName = Module->Handler(arg1, arg2);
 * Or with pipe chain:
 *   pod_name -> EventName => Handler1(arg1) | Handler2("{pipe->x}");
 *
 * Free with pod_dsl_binding_free().
 */
struct _PodDslBinding {
    gchar           *pod_name;
    gchar           *event_name;   /* e.g. "on_tick" or "on_get(/api/v1)" */
    gchar           *module_name;
    gchar           *handler_name;
    GPtrArray       *args;         /* GPtrArray of gchar* — positional args */
    GHashTable      *kwargs;       /* gchar* → GVariant* — named args (nullable) */
    gchar           *result_name;  /* NULL if no result capture */
    PodDslCondNode  *guard;        /* NULL if no where clause */
    gboolean         is_persistent; /* TRUE if declared with persist */
    guint            cb_threshold;       /* 0 = no circuit breaker */
    gchar           *cb_reset_interval;  /* duration string like "30s" */
    gpointer         rt_binding;   /* Runtime PodBinding*, set by engine init */
    gpointer         rt_pod;       /* Runtime PodPod* (owned reference), set by
                                    * engine init; also keeps rt_binding alive */
    GPtrArray       *pipe_stages;  /* GPtrArray of PodDslHandlerRef* (nullable) */

    /* Inline handler block — when set, module_name/handler_name are NULL.
     * The block's body statements replace the single handler call.
     * Only one of these may be non-NULL. */
    PodDslParallelBlock *handler_parallel;  /* nullable */
    PodDslSyncBlock     *handler_sync;      /* nullable */

    /* Inline crispy C code — when set, this binding's handler is an
     * inline C block compiled and executed via the crispy module.
     * Syntax: pod->event => crispy { C code here };
     * When set, module_name/handler_name are NULL. */
    gchar *handler_crispy_code;  /* nullable — inline C source text */

    /* Inline bash code — when set, this binding's handler is an
     * inline bash block executed via the bash module.
     * Syntax: pod->event => bash { shell code here };
     * When set, module_name/handler_name are NULL. */
    gchar *handler_bash_code;    /* nullable — inline bash source text */

    /* Inline bacon code — when set, this binding's handler is an
     * inline bacon block compiled and executed via the bacon module.
     * Syntax: pod->event => bacon { bacon code here };
     * When set, module_name/handler_name are NULL. */
    gchar *handler_bacon_code;   /* nullable — inline bacon source text */
};

/**
 * PodDslProgram:
 * @pod_decls: (element-type PodDslPodDecl): array of pod declarations
 * @bindings: (element-type PodDslBinding): array of event bindings
 * @statements: (element-type PodDslStatement): ordered statement list
 * @var_decls: (element-type PodDslVarDecl): all variable declarations
 * @config_stmts: (element-type PodDslConfigStmt): module config statements
 *
 * The complete result of parsing a podomation DSL source file.
 * Free with pod_dsl_program_free().
 */
typedef struct _PodDslProgram {
    GPtrArray  *pod_decls;    /* GPtrArray of PodDslPodDecl* */
    GPtrArray  *bindings;     /* GPtrArray of PodDslBinding* */
    GPtrArray  *statements;   /* GPtrArray of PodDslStatement* */
    GPtrArray  *var_decls;    /* GPtrArray of PodDslVarDecl* */
    GPtrArray  *config_stmts; /* GPtrArray of PodDslConfigStmt* */
    GHashTable *func_decls;   /* gchar* -> PodDslFuncDecl* (nullable) */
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
 * pod_dsl_parser_parse: (skip)
 * @self: a #PodDslParser
 * @source: the DSL source text to parse
 * @error: (nullable): return location for a #GError, or %NULL
 *
 * Parses the DSL source text into a #PodDslProgram. On failure, returns
 * %NULL and sets @error with domain %POD_ERROR and code
 * %POD_ERROR_DSL_SYNTAX.
 *
 * C-only: the AST exposes discriminated unions with ownership shared between
 * ordered statement wrappers and declaration arrays. GI cannot describe the
 * discriminator-dependent fields or their lifetime relationships. Use the
 * engine's source-loading API from language bindings.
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

/**
 * pod_dsl_retry_policy_free:
 * @policy: (nullable): a #PodDslRetryPolicy to free
 *
 * Frees a retry policy and its owned strings.
 */
void pod_dsl_retry_policy_free(PodDslRetryPolicy *policy);

/**
 * pod_dsl_retry_block_free:
 * @block: (nullable): a #PodDslRetryBlock to free
 *
 * Frees a retry block including its policy, body, and on_failure binding.
 */
void pod_dsl_retry_block_free(PodDslRetryBlock *block);

/**
 * pod_dsl_parallel_block_free:
 * @block: (nullable): a #PodDslParallelBlock to free
 *
 * Frees a parallel block including its body statements.
 */
void pod_dsl_parallel_block_free(PodDslParallelBlock *block);

void pod_dsl_sync_block_free(PodDslSyncBlock *block);

void pod_dsl_foreach_block_free(PodDslForeachBlock *block);

void pod_dsl_switch_case_free(PodDslSwitchCase *sc);

void pod_dsl_switch_block_free(PodDslSwitchBlock *block);

void pod_dsl_wait_stmt_free(PodDslWaitStmt *stmt);

void pod_dsl_include_stmt_free(PodDslIncludeStmt *stmt);

void pod_dsl_try_block_free(PodDslTryBlock *block);

void pod_dsl_sequential_block_free(PodDslSequentialBlock *block);

void pod_dsl_elif_branch_free(PodDslElifBranch *branch);

void pod_dsl_cond_node_free(PodDslCondNode *node);

/**
 * pod_dsl_cond_node_copy: (skip)
 * @node: (nullable): a #PodDslCondNode
 *
 * Copies a condition tree of any shape, leaves included.
 *
 * Returns: (transfer full) (nullable): the copy, or %NULL for %NULL
 */
PodDslCondNode *pod_dsl_cond_node_copy(const PodDslCondNode *node);

void pod_dsl_func_decl_free(PodDslFuncDecl *decl);

void pod_dsl_func_call_free(PodDslFuncCall *call);

void pod_dsl_return_stmt_free(PodDslReturnStmt *stmt);

/**
 * pod_dsl_crispy_include_free:
 * @inc: (nullable): a #PodDslCrispyInclude to free
 *
 * Frees a crispy include statement and its owned file path string.
 */
void pod_dsl_crispy_include_free(PodDslCrispyInclude *inc);

/**
 * pod_dsl_crispy_source_free:
 * @src: (nullable): a #PodDslCrispySource to free
 *
 * Frees a crispy source statement and its owned strings and config.
 */
void pod_dsl_crispy_source_free(PodDslCrispySource *src);

/**
 * pod_dsl_bash_include_free:
 * @inc: (nullable): a #PodDslBashInclude to free
 *
 * Frees a bash include statement and its owned file path string.
 */
void pod_dsl_bash_include_free(PodDslBashInclude *inc);

/**
 * pod_dsl_bash_source_free:
 * @src: (nullable): a #PodDslBashSource to free
 *
 * Frees a bash source statement and its owned strings and config.
 */
void pod_dsl_bash_source_free(PodDslBashSource *src);

/**
 * pod_dsl_bacon_include_free:
 * @inc: (nullable): a #PodDslBaconInclude to free
 *
 * Frees a bacon include statement and its owned file path string.
 */
void pod_dsl_bacon_include_free(PodDslBaconInclude *inc);

/**
 * pod_dsl_bacon_source_free:
 * @src: (nullable): a #PodDslBaconSource to free
 *
 * Frees a bacon source statement and its owned strings and config.
 */
void pod_dsl_bacon_source_free(PodDslBaconSource *src);

/**
 * pod_dsl_config_stmt_free:
 * @stmt: (nullable): a #PodDslConfigStmt to free
 *
 * Frees a config statement and its owned strings and kwargs.
 */
void pod_dsl_config_stmt_free(PodDslConfigStmt *stmt);

/**
 * pod_dsl_handler_ref_free:
 * @ref: (nullable): a #PodDslHandlerRef to free
 *
 * Frees a handler reference and its owned strings.
 */
void pod_dsl_handler_ref_free(PodDslHandlerRef *ref);

G_END_DECLS
