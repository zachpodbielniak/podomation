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

gchar *
pod_shell_join_argv(const gchar *const *argv)
{
    GString *out;
    guint    i;

    out = g_string_new(NULL);

    if (argv == NULL)
        return g_string_free(out, FALSE);

    for (i = 0; argv[i] != NULL; i++)
    {
        g_autofree gchar *quoted = g_shell_quote(argv[i]);

        if (i > 0)
            g_string_append_c(out, ' ');
        g_string_append(out, quoted);
    }

    return g_string_free(out, FALSE);
}

gboolean
pod_shell_word_is_option(const gchar *word)
{
    return word != NULL && word[0] == '-';
}

gboolean
pod_secret_equal(const gchar *a,
                 const gchar *b)
{
    guint8  da[32];
    guint8  db[32];
    gsize   la = sizeof(da);
    gsize   lb = sizeof(db);
    guint8  diff = 0;
    guint   i;
    GChecksum *ca;
    GChecksum *cb;

    ca = g_checksum_new(G_CHECKSUM_SHA256);
    cb = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(ca, (const guchar *)(a != NULL ? a : ""), -1);
    g_checksum_update(cb, (const guchar *)(b != NULL ? b : ""), -1);
    g_checksum_get_digest(ca, da, &la);
    g_checksum_get_digest(cb, db, &lb);
    g_checksum_free(ca);
    g_checksum_free(cb);

    /* No early exit: every byte is looked at whatever the earlier ones were. */
    for (i = 0; i < sizeof(da); i++)
        diff |= (guint8)(da[i] ^ db[i]);

    return diff == 0;
}
