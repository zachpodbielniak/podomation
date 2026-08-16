/*
 * pod-receipt-module.h - ESC/POS receipt printer handler and event source
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_RECEIPT_MODULE (pod_receipt_module_get_type())

G_DECLARE_FINAL_TYPE(PodReceiptModule, pod_receipt_module, POD, RECEIPT_MODULE, PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
