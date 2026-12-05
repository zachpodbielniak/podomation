/*
 * pod-util.c - Small helpers shared across the engine and its modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "pod-util.h"

/**
 * SECTION:pod-util
 * @title: PodUtil
 * @short_description: Small shared helpers
 *
 * See pod-util.h for why pod_variant_new_string_lossy() exists.
 */

GVariant *
pod_variant_new_string_lossy(const gchar *str)
{
    g_autofree gchar *valid = NULL;

    /* NULL reads as "": every caller this replaced did that already */
    if (str == NULL)
        return g_variant_new_string("");

    /* the common case: no copy, no allocation beyond the variant */
    if (g_utf8_validate(str, -1, NULL))
        return g_variant_new_string(str);

    /*
     * Repair rather than refuse: the value is still useful to the DSL
     * with a U+FFFD where the bad bytes were, and a dropped key is
     * indistinguishable from one the script never set.
     */
    g_debug("pod_variant_new_string_lossy: replaced invalid UTF-8");
    valid = g_utf8_make_valid(str, -1);

    return g_variant_new_string(valid);
}
