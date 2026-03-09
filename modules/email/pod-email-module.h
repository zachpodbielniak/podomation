/*
 * pod-email-module.h - Email IMAP source and SMTP handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls an IMAP mailbox for new messages and sends email via SMTP,
 * both using libetpan.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_EMAIL_MODULE (pod_email_module_get_type())

G_DECLARE_FINAL_TYPE(PodEmailModule, pod_email_module,
                     POD, EMAIL_MODULE, PodModule)

PodEmailModule *pod_email_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
