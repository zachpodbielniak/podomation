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

gchar *
pod_double_to_string(gdouble value)
{
    static const gchar *const formats[] = { "%.15g", "%.16g", "%.17g" };
    gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];
    guint i;

    /* 17 always round-trips, and writes 0.1 as 0.10000000000000001. */
    for (i = 0; i < G_N_ELEMENTS(formats); i++)
    {
        g_ascii_formatd(buffer, sizeof(buffer), formats[i], value);
        if (g_ascii_strtod(buffer, NULL) == value)
            break;
    }

    return g_strdup(buffer);
}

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

typedef struct
{
    gint               ref_count;
    GMutex             lock;
    GCond              cond;
    gboolean           done;
    gboolean           abandoned;
    PodContextCallFunc func;
    gpointer           data;
    GDestroyNotify     data_free;
    GDestroyNotify     result_free;
    gpointer           result;
} ContextCall;

static void
context_call_unref(ContextCall *call)
{
    if (!g_atomic_int_dec_and_test(&call->ref_count))
        return;

    if (call->result != NULL && call->result_free != NULL)
        call->result_free(call->result);
    /* A context destroyed before dispatching still frees the data. */
    if (call->data != NULL && call->data_free != NULL)
        call->data_free(call->data);
    g_mutex_clear(&call->lock);
    g_cond_clear(&call->cond);
    g_free(call);
}

static gboolean
context_call_dispatch(gpointer user_data)
{
    ContextCall *call = user_data;
    gpointer     result;

    result = call->func(call->data);
    if (call->data_free != NULL)
        call->data_free(call->data);
    call->data = NULL;

    g_mutex_lock(&call->lock);
    call->result = result;
    call->done   = TRUE;
    g_cond_signal(&call->cond);
    g_mutex_unlock(&call->lock);

    return G_SOURCE_REMOVE;
}

gpointer
pod_context_call_sync(GMainContext       *context,
                      PodContextCallFunc  func,
                      gpointer            data,
                      GDestroyNotify      data_free,
                      GDestroyNotify      result_free,
                      guint               timeout_ms)
{
    ContextCall *call;
    GSource     *source;
    gint64       deadline;
    gpointer     result = NULL;

    g_return_val_if_fail(func != NULL, NULL);

    call = g_new0(ContextCall, 1);
    call->ref_count   = 2;     /* ours, and the source's */
    call->func        = func;
    call->data        = data;
    call->data_free   = data_free;
    call->result_free = result_free;
    g_mutex_init(&call->lock);
    g_cond_init(&call->cond);

    source = g_idle_source_new();
    g_source_set_callback(source, context_call_dispatch, call,
                          (GDestroyNotify)context_call_unref);
    g_source_attach(source, context);
    g_source_unref(source);

    deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;

    g_mutex_lock(&call->lock);
    while (!call->done)
    {
        if (!g_cond_wait_until(&call->cond, &call->lock, deadline))
            break;
    }
    if (call->done)
    {
        result = call->result;
        call->result = NULL;
    }
    else
    {
        call->abandoned = TRUE;
    }
    g_mutex_unlock(&call->lock);

    context_call_unref(call);

    return result;
}

GVariant *
pod_variant_new_string_lossy_len(const gchar *data,
                                 gsize        length)
{
    g_autofree gchar *valid = NULL;

    if (data == NULL || length == 0)
        return g_variant_new_string("");

    /* Given a length, this replaces a NUL as it does any invalid byte. */
    valid = g_utf8_make_valid(data, (gssize)length);
    return g_variant_new_string(valid);
}
