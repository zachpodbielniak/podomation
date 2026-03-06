/*
 * pod-structured-log.h - Structured (JSON) log writer for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * When structured logging is enabled in PodConfig, log messages are
 * emitted as JSON objects rather than the default GLib format.  This
 * makes them easier to ingest into log aggregation systems like
 * Loki, Elasticsearch, or Datadog.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

#include "pod-types.h"

G_BEGIN_DECLS

/**
 * pod_structured_log_init:
 * @config: a #PodConfig whose structured_logging_enabled flag
 *          determines whether the custom writer is installed
 *
 * Installs a custom GLogWriterFunc if structured logging is
 * enabled in @config.  If disabled, this is a no-op and GLib's
 * default log writer remains active.
 *
 * Call this once during engine startup.
 */
void pod_structured_log_init(PodConfig *config);

/**
 * pod_structured_log_writer:
 * @log_level: the log level flags
 * @fields: (array length=n_fields): the structured log fields
 * @n_fields: number of entries in @fields
 * @user_data: (nullable): unused
 *
 * A GLogWriterFunc that formats each log message as a single-line
 * JSON object written to stderr.
 *
 * JSON format:
 * |[
 * {"timestamp":"2026-03-04T12:00:00Z","level":"info",
 *  "message":"something happened","domain":"pod-engine"}
 * ]|
 *
 * Returns: %G_LOG_WRITER_HANDLED
 */
GLogWriterOutput pod_structured_log_writer(GLogLevelFlags   log_level,
                                           const GLogField *fields,
                                           gsize            n_fields,
                                           gpointer         user_data);

G_END_DECLS
