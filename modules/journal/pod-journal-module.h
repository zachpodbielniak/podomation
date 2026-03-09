/*
 * pod-journal-module.h - Systemd journal watcher event source module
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

#define POD_TYPE_JOURNAL_MODULE (pod_journal_module_get_type())

G_DECLARE_FINAL_TYPE(PodJournalModule, pod_journal_module, POD, JOURNAL_MODULE, PodModule)

/**
 * pod_journal_module_new:
 * @match: a match filter string (e.g. "UNIT=sshd.service" or a regex pattern)
 *
 * Creates a new #PodJournalModule that watches the systemd journal
 * for entries matching @match by spawning `journalctl --follow --output=json`.
 *
 * Returns: (transfer full): a new #PodJournalModule
 */
PodJournalModule *pod_journal_module_new(const gchar *match);

/**
 * pod_module_register:
 *
 * Module entry point. Returns the #GType of the module implementation.
 *
 * Returns: the #GType for #PodJournalModule
 */
G_MODULE_EXPORT GType pod_module_register(void);

G_END_DECLS
