/*
 * pod-http-module.h - HTTP server event source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_HTTP_MODULE (pod_http_module_get_type())

G_DECLARE_FINAL_TYPE(PodHttpModule, pod_http_module, POD, HTTP_MODULE, PodModule)

/**
 * pod_http_module_new:
 * @port: the TCP port to listen on
 *
 * Creates a new #PodHttpModule that runs a SoupServer on @port.
 * It implements both #PodEventSource (emitting request events)
 * and #PodEventHandler (serving HTTP responses).
 *
 * Returns: (transfer full): a new #PodHttpModule
 */
PodHttpModule *pod_http_module_new(guint port);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodHttpModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
