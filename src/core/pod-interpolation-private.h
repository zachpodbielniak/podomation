/*
 * pod-interpolation-private.h - What the engine shares with interpolation
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation. It is neither installed nor
 * introspected.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/*
 * pod_interpolation_lookup_result:
 * @prop: (nullable): what is wanted of it
 *
 * The result @prop is to be looked up in: the one called @name. The groups
 * that a =~ has names for are in scope one by one, as rematch__NAME, and
 * not in `rematch` itself, which has the numbered ones; for such a group it
 * is the group's text.
 *
 * Returns: (transfer none) (nullable): the result, or %NULL when there is
 *   none
 */
GVariant *pod_interpolation_lookup_result(GHashTable  *scope,
                                          const gchar *name,
                                          const gchar *prop);

G_END_DECLS
