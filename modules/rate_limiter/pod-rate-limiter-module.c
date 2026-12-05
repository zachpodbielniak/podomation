/*
 * pod-rate-limiter-module.c - Event rate limiting and throttling handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "check" and "reset" events to provide sliding-window rate
 * limiting per key.  Uses monotonic time for window tracking.
 */

#include <podomation.h>

#include "pod-rate-limiter-module.h"

/* ------------------------------------------------------------------ */
/* Rate limit state per key                                           */
/* ------------------------------------------------------------------ */

typedef struct
{
    gint64 window_start;   /* monotonic time in microseconds */
    guint  count;
} RateLimitEntry;

static RateLimitEntry *
rate_limit_entry_new(void)
{
    RateLimitEntry *entry = g_new0(RateLimitEntry, 1);
    entry->window_start = g_get_monotonic_time();
    entry->count        = 0;
    return entry;
}

/* ------------------------------------------------------------------ */
/* PodRateLimiterModule instance                                      */
/* ------------------------------------------------------------------ */

struct _PodRateLimiterModule
{
    PodModule parent_instance;

    GHashTable *buckets;                /* gchar* -> RateLimitEntry* */
    guint       default_max_events;
    guint       default_window_seconds;
};

/* Forward declaration for interface init */
static void pod_rate_limiter_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodRateLimiterModule, pod_rate_limiter_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_rate_limiter_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "check",
    "reset",
    NULL
};

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_rate_limiter_module_handle_event(PodEventHandler  *handler,
                                     const gchar      *event_name,
                                     GVariant         *event_data,
                                     GVariant         *params,
                                     GVariant        **result)
{
    PodRateLimiterModule *self = POD_RATE_LIMITER_MODULE(handler);
    const gchar          *key  = NULL;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* Extract key from first tuple element */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                key = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
    }

    if (key == NULL)
    {
        g_warning("RateLimiter: no key provided for event '%s'", event_name);
        return FALSE;
    }

    /* --- "check" handler --- */
    if (g_strcmp0(event_name, "check") == 0)
    {
        guint            max_events     = self->default_max_events;
        guint            window_seconds = self->default_window_seconds;
        gint64           now;
        gint64           window_us;
        RateLimitEntry  *entry;
        gboolean         allowed;
        guint            remaining;
        gint             seconds_until_reset;

        /* Optional overrides: tuple (key, max_events, window_seconds) */
        if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        {
            gsize n_children = g_variant_n_children(params);
            if (n_children > 1)
            {
                GVariant *v1 = g_variant_get_child_value(params, 1);
                if (g_variant_is_of_type(v1, G_VARIANT_TYPE_UINT32))
                    max_events = g_variant_get_uint32(v1);
                else if (g_variant_is_of_type(v1, G_VARIANT_TYPE_INT32))
                    max_events = (guint)g_variant_get_int32(v1);
                g_variant_unref(v1);
            }
            if (n_children > 2)
            {
                GVariant *v2 = g_variant_get_child_value(params, 2);
                if (g_variant_is_of_type(v2, G_VARIANT_TYPE_UINT32))
                    window_seconds = g_variant_get_uint32(v2);
                else if (g_variant_is_of_type(v2, G_VARIANT_TYPE_INT32))
                    window_seconds = (guint)g_variant_get_int32(v2);
                g_variant_unref(v2);
            }
        }

        now       = g_get_monotonic_time();
        window_us = (gint64)window_seconds * G_USEC_PER_SEC;

        entry = g_hash_table_lookup(self->buckets, key);
        if (entry == NULL)
        {
            entry = rate_limit_entry_new();
            g_hash_table_insert(self->buckets, g_strdup(key), entry);
        }

        /* Check if current window has expired */
        if (now > entry->window_start + window_us)
        {
            /* Reset window */
            entry->window_start = now;
            entry->count        = 1;
            allowed             = TRUE;
        }
        else if (entry->count < max_events)
        {
            entry->count++;
            allowed = TRUE;
        }
        else
        {
            allowed = FALSE;
        }

        remaining = allowed ? (max_events - entry->count) : 0;
        seconds_until_reset = (gint)((entry->window_start + window_us - now)
                                     / G_USEC_PER_SEC);
        if (seconds_until_reset < 0)
            seconds_until_reset = 0;

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "allowed",
                                  g_variant_new_boolean(allowed));
            g_variant_builder_add(&rb, "{sv}", "count",
                                  g_variant_new_uint32(entry->count));
            g_variant_builder_add(&rb, "{sv}", "remaining",
                                  g_variant_new_uint32(remaining));
            g_variant_builder_add(&rb, "{sv}", "window_reset",
                                  g_variant_new_int32(seconds_until_reset));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    /* --- "reset" handler --- */
    if (g_strcmp0(event_name, "reset") == 0)
    {
        gboolean was_present;

        was_present = g_hash_table_remove(self->buckets, key);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "key",
                                  pod_variant_new_string_lossy(key));
            g_variant_builder_add(&rb, "{sv}", "reset",
                                  g_variant_new_boolean(was_present));
            *result = g_variant_builder_end(&rb);
        }

        return TRUE;
    }

    g_warning("RateLimiter: unsupported event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_rate_limiter_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_rate_limiter_module_get_handler_params(PodEventHandler *self,
                                           const gchar     *handler_name,
                                           guint           *n_params)
{
    static const PodHandlerParamInfo check_params[] = {
        { "key", "string", "Rate limit bucket key", TRUE },
        { "max_events", "integer",
          "Maximum events allowed in window", FALSE },
        { "window_seconds", "integer",
          "Time window in seconds", FALSE }
    };
    static const PodHandlerParamInfo reset_params[] = {
        { "key", "string", "Rate limit bucket key to reset", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "check") == 0)
    {
        *n_params = G_N_ELEMENTS(check_params);
        return check_params;
    }
    else if (g_strcmp0(handler_name, "reset") == 0)
    {
        *n_params = G_N_ELEMENTS(reset_params);
        return reset_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_rate_limiter_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_rate_limiter_module_handle_event;
    iface->get_supported_handlers = pod_rate_limiter_module_get_supported_handlers;
    iface->get_handler_params     = pod_rate_limiter_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_rate_limiter_module_get_name(PodModule *module)
{
    (void)module;
    return "rate_limiter";
}

static const gchar *
pod_rate_limiter_module_get_description(PodModule *module)
{
    (void)module;
    return "Event rate limiting and throttling handler";
}

static const gchar *
pod_rate_limiter_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  rate_limiter:\n"
        "    enabled: true\n"
        "    default_max_events: 1\n"
        "    default_window_seconds: 60\n";
}

static const gchar *
pod_rate_limiter_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  rate_limiter:\n"
        "    enabled: true\n"
        "    default_max_events: 1    # Max events per window (default)\n"
        "    default_window_seconds: 60  # Sliding window size in seconds\n"
        "\n"
        "HANDLERS\n"
        "  check    Check if an event is allowed under the rate limit\n"
        "    Params: key (string, required),\n"
        "            max_events (uint32, optional, overrides config default),\n"
        "            window_seconds (uint32, optional, overrides config default)\n"
        "    Returns: {key (string), allowed (bool), count (uint32),\n"
        "              remaining (uint32), window_reset (int32 seconds)}\n"
        "\n"
        "  reset    Reset the rate limit counter for a key\n"
        "    Params: key (string, required)\n"
        "    Returns: {key (string), reset (bool - true if key existed)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Rate-limit SSH alert notifications (5 per 300s window)\n"
        "  pod ssh_log = journal_event->new(\"sshd\");\n"
        "  res ssh_limit := ssh_log->on_entry => rate_limiter->check(\"ssh_alerts\");\n"
        "  if ssh_limit->allowed == \"true\" {\n"
        "    ssh_log->on_entry => webhook->post(\"https://hooks.example.com/ssh-alert\");\n"
        "    ssh_log->on_entry => log->write_warning(\"SSH event forwarded ({ssh_limit->remaining} remaining)\");\n"
        "  }\n"
        "\n"
        "  # Rate-limit deploy notifications\n"
        "  pod deploy_watch = inotify_event->new(\"/var/www/html\");\n"
        "  res deploy_limit := deploy_watch->on_create => rate_limiter->check(\"deploy_notify\");\n"
        "  if deploy_limit->allowed == \"true\" {\n"
        "    deploy_watch->on_create => webhook->post(\"https://hooks.example.com/deploy\");\n"
        "  }\n"
        "\n"
        "  # Reset a rate limit bucket hourly\n"
        "  pod reset_timer = cron_event->new(\"0 * * * *\");\n"
        "  reset_timer->on_schedule => rate_limiter->reset(\"ssh_alerts\");\n"
        "\n"
        "NOTES\n"
        "  - Uses a sliding window based on monotonic time.\n"
        "  - Each key gets an independent counter and window.\n"
        "  - The check handler auto-increments the counter when allowed.\n"
        "  - Per-call max_events/window_seconds override the config defaults.\n";
}

static gboolean
pod_rate_limiter_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_rate_limiter_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_rate_limiter_module_configure_impl(PodModule *module,
                                       gpointer   config)
{
    PodRateLimiterModule *self;
    PodConfig            *cfg;
    PodRateLimiterConfig *rc;

    if (config == NULL)
        return;

    self = POD_RATE_LIMITER_MODULE(module);
    cfg  = POD_CONFIG(config);
    rc   = &cfg->modules.rate_limiter;

    if (rc->default_max_events > 0)
        self->default_max_events = rc->default_max_events;

    if (rc->default_window_seconds > 0)
        self->default_window_seconds = rc->default_window_seconds;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_rate_limiter_module_dispose(GObject *object)
{
    PodRateLimiterModule *self = POD_RATE_LIMITER_MODULE(object);

    g_clear_pointer(&self->buckets, g_hash_table_unref);

    G_OBJECT_CLASS(pod_rate_limiter_module_parent_class)->dispose(object);
}

static void
pod_rate_limiter_module_class_init(PodRateLimiterModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_rate_limiter_module_dispose;

    module_class->get_name        = pod_rate_limiter_module_get_name;
    module_class->get_description    = pod_rate_limiter_module_get_description;
    module_class->get_config_example = pod_rate_limiter_module_get_config_example;
    module_class->get_help           = pod_rate_limiter_module_get_help;
    module_class->activate           = pod_rate_limiter_module_activate;
    module_class->deactivate      = pod_rate_limiter_module_deactivate;
    module_class->configure       = pod_rate_limiter_module_configure_impl;
}

static void
pod_rate_limiter_module_init(PodRateLimiterModule *self)
{
    self->buckets                = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                         g_free, g_free);
    self->default_max_events     = 100;
    self->default_window_seconds = 60;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                 */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_RATE_LIMITER_MODULE;
}
