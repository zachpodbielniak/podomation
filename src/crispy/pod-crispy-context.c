/*
 * pod-crispy-context.c - Runtime context for user crispy scripts
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Implements the PodCrispyContext accessor functions declared in
 * pod-crispy-context.h.  These functions are linked into the
 * podomation binary and resolved at runtime by user .so files
 * via -Wl,--export-dynamic.
 */

#include "crispy/pod-crispy-context.h"
#include "core/pod-util.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define CRISPY_LOG_DOMAIN "CrispyUser"

/* ------------------------------------------------------------------ */
/*  Construction / destruction (internal)                              */
/* ------------------------------------------------------------------ */

PodCrispyContext *
pod_crispy_context_new(void)
{
    PodCrispyContext *ctx;

    ctx = g_new0(PodCrispyContext, 1);
    ctx->results = g_hash_table_new_full(g_str_hash, g_str_equal,
                                         g_free, g_free);
    return ctx;
}

void
pod_crispy_context_free(PodCrispyContext *ctx)
{
    if (ctx == NULL)
        return;

    g_clear_pointer(&ctx->results, g_hash_table_unref);
    g_free(ctx);
}

/* ------------------------------------------------------------------ */
/*  Internal setters                                                   */
/* ------------------------------------------------------------------ */

void
pod_crispy_context_set_event_data(PodCrispyContext *ctx,
                                  GVariant         *event_data)
{
    g_return_if_fail(ctx != NULL);
    ctx->event_data = event_data;
}

void
pod_crispy_context_set_scope(PodCrispyContext *ctx,
                             GHashTable       *scope)
{
    g_return_if_fail(ctx != NULL);
    ctx->scope = scope;
}

void
pod_crispy_context_set_params(PodCrispyContext *ctx,
                              GVariant         *params)
{
    g_return_if_fail(ctx != NULL);
    ctx->params = params;
}

void
pod_crispy_context_set_engine(PodCrispyContext *ctx,
                              gpointer          engine)
{
    g_return_if_fail(ctx != NULL);
    ctx->engine = engine;
}

void
pod_crispy_context_set_module(PodCrispyContext *ctx,
                              gpointer          module)
{
    g_return_if_fail(ctx != NULL);
    ctx->module = module;
}

void
pod_crispy_context_set_source_config(PodCrispyContext *ctx,
                                     GHashTable       *config)
{
    g_return_if_fail(ctx != NULL);
    ctx->source_config = config;
}

void
pod_crispy_context_set_source_running(PodCrispyContext *ctx,
                                      gboolean          running)
{
    g_return_if_fail(ctx != NULL);
    g_atomic_int_set(&ctx->source_running, running ? 1 : 0);
}

void
pod_crispy_context_set_dispatch_context(PodCrispyContext *ctx,
                                        GMainContext     *context)
{
    g_return_if_fail(ctx != NULL);
    ctx->dispatch_context = context;
}

/* ------------------------------------------------------------------ */
/*  Event data                                                        */
/* ------------------------------------------------------------------ */

GVariant *
pod_crispy_get_event_data(PodCrispyContext *ctx)
{
    g_return_val_if_fail(ctx != NULL, NULL);
    return ctx->event_data;
}

const gchar *
pod_crispy_get_event_field(PodCrispyContext *ctx,
                           const gchar      *field)
{
    const gchar *val = NULL;

    g_return_val_if_fail(ctx != NULL, NULL);
    g_return_val_if_fail(field != NULL, NULL);

    if (ctx->event_data == NULL)
        return NULL;

    if (!g_variant_is_of_type(ctx->event_data, G_VARIANT_TYPE("a{sv}")))
        return NULL;

    g_variant_lookup(ctx->event_data, field, "&s", &val);
    return val;
}

/* ------------------------------------------------------------------ */
/*  Scope / result variables                                          */
/* ------------------------------------------------------------------ */

const gchar *
pod_crispy_get_var(PodCrispyContext *ctx,
                   const gchar      *result_name,
                   const gchar      *field)
{
    GVariant    *result_data;
    const gchar *val = NULL;

    g_return_val_if_fail(ctx != NULL, NULL);
    g_return_val_if_fail(result_name != NULL, NULL);
    g_return_val_if_fail(field != NULL, NULL);

    if (ctx->scope == NULL)
        return NULL;

    result_data = (GVariant *)g_hash_table_lookup(ctx->scope, result_name);
    if (result_data == NULL)
        return NULL;

    if (!g_variant_is_of_type(result_data, G_VARIANT_TYPE("a{sv}")))
        return NULL;

    g_variant_lookup(result_data, field, "&s", &val);
    return val;
}

GHashTable *
pod_crispy_get_scope(PodCrispyContext *ctx)
{
    g_return_val_if_fail(ctx != NULL, NULL);
    return ctx->scope;
}

/* ------------------------------------------------------------------ */
/*  Handler parameters                                                */
/* ------------------------------------------------------------------ */

const gchar *
pod_crispy_get_param(PodCrispyContext *ctx,
                     const gchar      *name)
{
    g_return_val_if_fail(ctx != NULL, NULL);
    g_return_val_if_fail(name != NULL, NULL);

    if (ctx->params == NULL)
        return NULL;

    /* Dict format: look up by name directly */
    if (g_variant_is_of_type(ctx->params, G_VARIANT_TYPE("a{sv}")))
    {
        const gchar *val = NULL;

        g_variant_lookup(ctx->params, name, "&s", &val);
        return val;
    }

    /* Tuple format: try to parse name as numeric index */
    if (g_variant_is_of_type(ctx->params, G_VARIANT_TYPE_TUPLE))
    {
        gchar  *end = NULL;
        gulong  idx;

        idx = strtoul(name, &end, 10);
        if (end != NULL && *end == '\0' && end != name)
            return pod_crispy_get_param_at(ctx, (guint)idx);
    }

    return NULL;
}

const gchar *
pod_crispy_get_param_at(PodCrispyContext *ctx,
                        guint             index)
{
    g_return_val_if_fail(ctx != NULL, NULL);

    if (ctx->params == NULL)
        return NULL;

    if (index >= g_variant_n_children(ctx->params))
        return NULL;

    /*
     * Tuple of strings: each child is a plain string.
     * The borrowed string is valid as long as ctx->params is alive
     * (GVariant children share the parent's serialized buffer).
     */
    if (g_variant_is_of_type(ctx->params, G_VARIANT_TYPE_TUPLE))
    {
        g_autoptr(GVariant) child = NULL;

        child = g_variant_get_child_value(ctx->params, index);
        if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING))
            return g_variant_get_string(child, NULL);
        return NULL;
    }

    /*
     * Dict a{sv}: return the string value of the nth entry.
     * Useful for positional iteration over a named-param dict.
     */
    if (g_variant_is_of_type(ctx->params, G_VARIANT_TYPE("a{sv}")))
    {
        g_autoptr(GVariant) entry = NULL;
        g_autoptr(GVariant) val   = NULL;

        entry = g_variant_get_child_value(ctx->params, index);
        g_variant_get(entry, "{&sv}", NULL, &val);
        if (val != NULL && g_variant_is_of_type(val, G_VARIANT_TYPE_STRING))
            return g_variant_get_string(val, NULL);
        return NULL;
    }

    return NULL;
}

guint
pod_crispy_get_param_count(PodCrispyContext *ctx)
{
    g_return_val_if_fail(ctx != NULL, 0);

    if (ctx->params == NULL)
        return 0;

    return (guint)g_variant_n_children(ctx->params);
}

GVariant *
pod_crispy_get_params(PodCrispyContext *ctx)
{
    g_return_val_if_fail(ctx != NULL, NULL);
    return ctx->params;
}

/* ------------------------------------------------------------------ */
/*  Results                                                           */
/* ------------------------------------------------------------------ */

void
pod_crispy_set_result(PodCrispyContext *ctx,
                      const gchar      *key,
                      const gchar      *value)
{
    g_return_if_fail(ctx != NULL);
    g_return_if_fail(key != NULL);

    if (ctx->results == NULL)
        ctx->results = g_hash_table_new_full(g_str_hash, g_str_equal,
                                             g_free, g_free);

    g_hash_table_replace(ctx->results,
                         g_strdup(key),
                         g_strdup(value != NULL ? value : ""));
}

GVariant *
pod_crispy_build_result(PodCrispyContext *ctx)
{
    GVariantBuilder  builder;
    GHashTableIter   iter;
    gpointer         key;
    gpointer         value;

    g_return_val_if_fail(ctx != NULL, NULL);

    if (ctx->results == NULL || g_hash_table_size(ctx->results) == 0)
        return NULL;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_hash_table_iter_init(&iter, ctx->results);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        g_variant_builder_add(&builder, "{@sv}",
                              pod_variant_new_string_lossy((const gchar *)key),
                              pod_variant_new_string_lossy((const gchar *)value));
    }

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/*  Logging                                                           */
/* ------------------------------------------------------------------ */

void
pod_crispy_log_info(PodCrispyContext *ctx,
                    const gchar      *fmt, ...)
{
    va_list       args;
    g_autofree gchar *msg = NULL;

    (void)ctx;
    g_return_if_fail(fmt != NULL);

    va_start(args, fmt);
    msg = g_strdup_vprintf(fmt, args);
    va_end(args);

    g_log(CRISPY_LOG_DOMAIN, G_LOG_LEVEL_INFO, "%s", msg);
}

void
pod_crispy_log_warning(PodCrispyContext *ctx,
                       const gchar      *fmt, ...)
{
    va_list       args;
    g_autofree gchar *msg = NULL;

    (void)ctx;
    g_return_if_fail(fmt != NULL);

    va_start(args, fmt);
    msg = g_strdup_vprintf(fmt, args);
    va_end(args);

    g_log(CRISPY_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "%s", msg);
}

void
pod_crispy_log_error(PodCrispyContext *ctx,
                     const gchar      *fmt, ...)
{
    va_list       args;
    g_autofree gchar *msg = NULL;

    (void)ctx;
    g_return_if_fail(fmt != NULL);

    va_start(args, fmt);
    msg = g_strdup_vprintf(fmt, args);
    va_end(args);

    g_log(CRISPY_LOG_DOMAIN, G_LOG_LEVEL_CRITICAL, "%s", msg);
}

void
pod_crispy_log_debug(PodCrispyContext *ctx,
                     const gchar      *fmt, ...)
{
    va_list       args;
    g_autofree gchar *msg = NULL;

    (void)ctx;
    g_return_if_fail(fmt != NULL);

    va_start(args, fmt);
    msg = g_strdup_vprintf(fmt, args);
    va_end(args);

    g_log(CRISPY_LOG_DOMAIN, G_LOG_LEVEL_DEBUG, "%s", msg);
}

/* ------------------------------------------------------------------ */
/*  Custom events                                                     */
/* ------------------------------------------------------------------ */

typedef struct
{
    gpointer  module;     /* borrowed, caller guarantees lifetime */
    gchar    *event_name; /* owned */
    GVariant *event_data; /* owned, nullable */
} PodCrispyFireEventData;

static gboolean
fire_event_idle_cb(gpointer user_data)
{
    PodCrispyFireEventData *fed = user_data;

    g_signal_emit_by_name(fed->module, "event-fired",
                          fed->event_name, fed->event_data);

    g_free(fed->event_name);
    if (fed->event_data != NULL)
        g_variant_unref(fed->event_data);
    g_free(fed);

    return G_SOURCE_REMOVE;
}

static GVariant *
build_fire_event_data(va_list ap)
{
    GVariantBuilder  builder;
    const gchar     *key;
    const gchar     *value;
    gboolean         has_data = FALSE;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    while ((key = va_arg(ap, const gchar *)) != NULL)
    {
        value = va_arg(ap, const gchar *);
        g_variant_builder_add(&builder, "{sv}", key,
                              pod_variant_new_string_lossy(value));
        has_data = TRUE;
    }

    if (has_data)
        return g_variant_ref_sink(g_variant_builder_end(&builder));

    g_variant_builder_clear(&builder);
    return NULL;
}

void
pod_crispy_fire_event(PodCrispyContext *ctx,
                      const gchar      *event_name,
                      ...)
{
    va_list   args;
    GVariant *event_data;

    g_return_if_fail(ctx != NULL);
    g_return_if_fail(event_name != NULL);

    if (ctx->module == NULL)
    {
        g_warning("pod_crispy_fire_event: no module context, "
                  "cannot fire event '%s'", event_name);
        return;
    }

    va_start(args, event_name);
    event_data = build_fire_event_data(args);
    va_end(args);

    /*
     * If a dispatch context is set (source-thread mode), marshal the
     * signal emission to the target main context via an idle source.
     * Otherwise emit directly (handler mode, already on main thread).
     */
    if (ctx->dispatch_context != NULL)
    {
        PodCrispyFireEventData *fed;
        GSource                *idle;

        fed = g_new0(PodCrispyFireEventData, 1);
        fed->module     = ctx->module;
        fed->event_name = g_strdup(event_name);
        fed->event_data = event_data;  /* transfer ownership */

        idle = g_idle_source_new();
        g_source_set_callback(idle, fire_event_idle_cb, fed, NULL);
        g_source_attach(idle, ctx->dispatch_context);
        g_source_unref(idle);
    }
    else
    {
        g_signal_emit_by_name(ctx->module, "event-fired",
                              event_name, event_data);
        if (event_data != NULL)
            g_variant_unref(event_data);
    }
}

/* ------------------------------------------------------------------ */
/*  Source lifecycle                                                   */
/* ------------------------------------------------------------------ */

gboolean
pod_crispy_source_should_run(PodCrispyContext *ctx)
{
    g_return_val_if_fail(ctx != NULL, FALSE);
    return g_atomic_int_get(&ctx->source_running) != 0;
}

const gchar *
pod_crispy_source_get_config(PodCrispyContext *ctx,
                             const gchar      *key)
{
    g_return_val_if_fail(ctx != NULL, NULL);
    g_return_val_if_fail(key != NULL, NULL);

    if (ctx->source_config == NULL)
        return NULL;

    return (const gchar *)g_hash_table_lookup(ctx->source_config, key);
}

/* ------------------------------------------------------------------ */
/*  Compiler flags for user C scripts                                  */
/* ------------------------------------------------------------------ */

gchar *
pod_crispy_default_cc_flags(const gchar *include_path)
{
    /*
     * An argv, not a command line. g_spawn_command_line_sync() lexes its
     * argument with g_shell_parse_argv() and spawns the result directly
     * -- there is no shell, so a "2>/dev/null" on the end is a package
     * name, not a redirection. pkg-config then exits 1 for a package it
     * cannot find and every library flag is dropped.
     *
     * stderr is captured below anyway, which is what the redirection was
     * reaching for.
     */
    static const gchar *argv[] = {
        "pkg-config", "--cflags", "--libs",
        "glib-2.0", "gobject-2.0", "gio-2.0", "gio-unix-2.0",
        "gmodule-2.0", "libsoup-3.0", "json-glib-1.0",
        NULL
    };
    g_autofree gchar *out = NULL;
    g_autofree gchar *err = NULL;
    GString          *flags;
    gint              wait_status = 0;

    flags = g_string_new(NULL);

    /* The include path for pod-crispy-context.h */
    if (include_path != NULL)
        g_string_append_printf(flags, "-I%s ", include_path);

    /* So a user .so can resolve host symbols */
    g_string_append(flags, "-Wl,--export-dynamic ");

    if (g_spawn_sync(NULL, (gchar **)argv, NULL,
                     G_SPAWN_SEARCH_PATH, NULL, NULL,
                     &out, &err, &wait_status, NULL) &&
        g_spawn_check_wait_status(wait_status, NULL) &&
        out != NULL)
    {
        g_strstrip(out);
        g_string_append(flags, out);
    }
    else
    {
        /*
         * Naming the failure here rather than letting the compiler
         * report a missing glib.h from inside a generated file the
         * person never wrote.
         */
        g_warning("crispy: pkg-config gave no library flags%s%s; a C "
                  "script will not find glib's headers",
                  (err != NULL && *err != '\0') ? ": " : "",
                  (err != NULL && *err != '\0') ? g_strstrip(err) : "");
    }

    g_string_append(flags, " -lm");

    return g_string_free(flags, FALSE);
}
