/*
 * pod-firewall-private.h - Shared internals for the firewall module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "pod-firewall-module.h"

struct _PodFirewallModule
{
    PodModule parent_instance;
};

/* ---- Interface init ---- */
void pod_firewall_module_event_handler_init(PodEventHandlerInterface *iface);
