/*
 * pod-vault-module.h - HashiCorp Vault secret source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls Vault for token and lease expiry events and provides outbound REST
 * API calls to read, write, delete, list, and rotate secrets.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_VAULT_MODULE (pod_vault_module_get_type())

G_DECLARE_FINAL_TYPE(PodVaultModule, pod_vault_module,
                     POD, VAULT_MODULE, PodModule)

PodVaultModule *pod_vault_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
