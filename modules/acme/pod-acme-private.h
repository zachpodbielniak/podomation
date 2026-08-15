/*
 * pod-acme-private.h - Shared internals for the acme module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <gio/gio.h>

#include "pod-acme-module.h"

/*
 * Time budget for an ACME client invocation, in milliseconds.
 *
 * Certificate issuance and renewal wait on ACME challenge round-trips with
 * a remote CA, so this is deliberately far larger than the default
 * shell-out budget. It exists to bound a wedged client, not to enforce a
 * latency target.
 */
#define ACME_TIMEOUT_MS (300000)   /* 5 minutes */

struct _PodAcmeModule
{
    PodModule parent_instance;

    gchar *client; /* ACME client executable, e.g. "acme.sh" or "certbot" */
};

/* ---- Interface init ---- */
void pod_acme_module_event_handler_init(PodEventHandlerInterface *iface);
