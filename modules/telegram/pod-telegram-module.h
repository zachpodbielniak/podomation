/*
 * pod-telegram-module.h - Telegram Bot API source + handler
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

#define POD_TYPE_TELEGRAM_MODULE (pod_telegram_module_get_type())

G_DECLARE_FINAL_TYPE(PodTelegramModule, pod_telegram_module, POD, TELEGRAM_MODULE,
                     PodModule)

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
