/*
 * pod-acme-private.h - Shared internals for the acme module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-acme-module.h"

struct _PodAcmeModule
{
    PodModule parent_instance;

    gchar *client; /* ACME client executable, e.g. "acme.sh" or "certbot" */
};

/* ---- Interface init ---- */
void pod_acme_module_event_handler_init(PodEventHandlerInterface *iface);
