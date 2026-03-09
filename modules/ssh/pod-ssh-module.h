/*
 * pod-ssh-module.h - SSH remote command source and SFTP file handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides an SSH event source that streams output from a remote command
 * and handlers for running commands, transferring files, and managing
 * services on remote hosts via libssh2.
 */

#pragma once

#include <glib-object.h>
#include <gmodule.h>

G_BEGIN_DECLS

#define POD_TYPE_SSH_MODULE (pod_ssh_module_get_type())

G_DECLARE_FINAL_TYPE(PodSshModule, pod_ssh_module,
                     POD, SSH_MODULE, PodModule)

PodSshModule *pod_ssh_module_new(void);

G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
