/*
 * pod-error.h - Error domain for libpodomation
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

#include <glib.h>

G_BEGIN_DECLS

/**
 * POD_ERROR:
 *
 * Error domain for libpodomation operations.
 */
#define POD_ERROR (pod_error_quark())

/**
 * PodError:
 * @POD_ERROR_CONFIG_PARSE: failed to parse configuration file
 * @POD_ERROR_CONFIG_INVALID: configuration is invalid or incomplete
 * @POD_ERROR_CONFIG_IO: I/O error reading configuration
 * @POD_ERROR_CONFIG_COMPILE: failed to compile configuration into runtime form
 * @POD_ERROR_DSL_SYNTAX: syntax error in DSL input
 * @POD_ERROR_DSL_UNKNOWN_MODULE: DSL references an unknown module
 * @POD_ERROR_DSL_UNKNOWN_EVENT: DSL references an unknown event kind
 * @POD_ERROR_DSL_INVALID_BINDING: DSL binding definition is malformed
 * @POD_ERROR_MODULE_LOAD: failed to load a module shared object
 * @POD_ERROR_MODULE_REGISTER: module registration function failed
 * @POD_ERROR_MODULE_ACTIVATE: module activation failed
 * @POD_ERROR_MODULE_NOT_FOUND: requested module was not found
 * @POD_ERROR_ENGINE_ALREADY_RUNNING: engine is already in the running state
 * @POD_ERROR_ENGINE_NOT_CONFIGURED: engine has no configuration loaded
 * @POD_ERROR_BINDING_INVALID: binding definition is invalid
 * @POD_ERROR_NETWORK: general network error
 * @POD_ERROR_PROCESS_SPAWN: failed to spawn a child process
 * @POD_ERROR_EMAIL_SEND: failed to send an email
 * @POD_ERROR_GPIO: GPIO operation failed
 * @POD_ERROR_MQ_CONNECTION: message queue connection failed
 * @POD_ERROR_MQ_PUBLISH: message queue publish failed
 * @POD_ERROR_INTERPOLATION_MISSING_RESULT: result variable not found in scope
 * @POD_ERROR_INTERPOLATION_MISSING_PROP: property not found in result
 * @POD_ERROR_INTERPOLATION_MISSING_ENV: environment variable not found
 * @POD_ERROR_INTERPOLATION_FILTER: pipe filter parse or execution error
 * @POD_ERROR_INTERPOLATION_SHELL: shell command execution failed during interpolation
 * @POD_ERROR_HANDLER_TIMEOUT: event handler exceeded timeout
 * @POD_ERROR_HANDLER_ASYNC_FAILED: async handler invocation failed
 * @POD_ERROR_CONDITION_EVAL_FAILED: DSL conditional evaluation failed
 * @POD_ERROR_ADMIN_SOCKET: admin API socket error
 * @POD_ERROR_SUBPROCESS_TIMEOUT: child process exceeded its time budget
 * @POD_ERROR_HTTP_REDIRECT_REFUSED: a request carrying a credential was
 *   answered with a redirect, which it does not follow (see pod-http.h)
 * @POD_ERROR_SUBPROCESS_OUTPUT: child process wrote more than it may and was
 *   killed (Since 1.13.0)
 *
 * Error codes for libpodomation operations.
 */
typedef enum {
    POD_ERROR_CONFIG_PARSE = 1,
    POD_ERROR_CONFIG_INVALID,
    POD_ERROR_CONFIG_IO,
    POD_ERROR_CONFIG_COMPILE,
    POD_ERROR_DSL_SYNTAX,
    POD_ERROR_DSL_UNKNOWN_MODULE,
    POD_ERROR_DSL_UNKNOWN_EVENT,
    POD_ERROR_DSL_INVALID_BINDING,
    POD_ERROR_MODULE_LOAD,
    POD_ERROR_MODULE_REGISTER,
    POD_ERROR_MODULE_ACTIVATE,
    POD_ERROR_MODULE_NOT_FOUND,
    POD_ERROR_ENGINE_ALREADY_RUNNING,
    POD_ERROR_ENGINE_NOT_CONFIGURED,
    POD_ERROR_BINDING_INVALID,
    POD_ERROR_NETWORK,
    POD_ERROR_PROCESS_SPAWN,
    POD_ERROR_EMAIL_SEND,
    POD_ERROR_GPIO,
    POD_ERROR_MQ_CONNECTION,
    POD_ERROR_MQ_PUBLISH,
    POD_ERROR_INTERPOLATION_MISSING_RESULT,
    POD_ERROR_INTERPOLATION_MISSING_PROP,
    POD_ERROR_INTERPOLATION_MISSING_ENV,
    POD_ERROR_INTERPOLATION_FILTER,
    POD_ERROR_INTERPOLATION_SHELL,
    POD_ERROR_HANDLER_TIMEOUT,
    POD_ERROR_HANDLER_ASYNC_FAILED,
    POD_ERROR_CONDITION_EVAL_FAILED,
    POD_ERROR_INCLUDE_CYCLE,
    POD_ERROR_INCLUDE_IO,
    POD_ERROR_RETRY_EXHAUSTED,
    POD_ERROR_CIRCUIT_BREAKER_OPEN,
    POD_ERROR_PARALLEL_FAILED,
    POD_ERROR_RELOAD_FAILED,
    POD_ERROR_SECRET_RETRIEVE,
    POD_ERROR_SECRET_PROVIDER,
    POD_ERROR_ADMIN_SOCKET,     /* admin API socket error */
    POD_ERROR_SUBPROCESS_TIMEOUT, /* child process exceeded its time budget */
    POD_ERROR_HTTP_REDIRECT_REFUSED, /* credentialed request answered with a redirect */
    POD_ERROR_SUBPROCESS_OUTPUT /* child process wrote more than it may */
} PodError;

GQuark pod_error_quark(void);

G_END_DECLS
