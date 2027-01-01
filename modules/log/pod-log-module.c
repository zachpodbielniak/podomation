/*
 * pod-log-module.c - Structured logging handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "WriteInfo", "WriteWarning", "WriteError", and "WriteDebug"
 * events by dispatching to the corresponding GLib log functions.
 */

#include <podomation.h>
#include <string.h>

#include "pod-log-module.h"

/* ------------------------------------------------------------------ */
/* PodLogModule instance                                              */
/* ------------------------------------------------------------------ */

struct _PodLogModule
{
    PodModule parent_instance;
};

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "write_info",
    "write_warning",
    "write_error",
    "write_debug",
    "parse",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

/*
 * find_string_in_data:
 * @data: event_data GVariant
 *
 * Searches for a string value in event_data, checking "body", "message",
 * "value", and then falling back to the first string value found.
 *
 * Returns: (transfer full) (nullable): a string GVariant, or %NULL
 */
static GVariant *
find_string_in_data(GVariant *data)
{
    GVariant *v;

    if (data == NULL)
        return NULL;

    if (g_variant_is_of_type(data, G_VARIANT_TYPE_STRING))
        return g_variant_ref(data);

    if (!g_variant_is_of_type(data, G_VARIANT_TYPE("a{sv}")))
        return NULL;

    /* Try well-known keys first */
    v = g_variant_lookup_value(data, "body", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    v = g_variant_lookup_value(data, "message", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    v = g_variant_lookup_value(data, "value", G_VARIANT_TYPE_STRING);
    if (v != NULL)
        return v;

    /* Fall back to first string value */
    {
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *value;

        g_variant_iter_init(&iter, data);
        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
                return value;
            g_variant_unref(value);
        }
    }

    return NULL;
}

/* ------------------------------------------------------------------ */
/* Handler: parse                                                     */
/* ------------------------------------------------------------------ */

/* Whether a pattern is sound and @error is about the text it was given. */
static gboolean
regex_gave_up(const GError *error)
{
    return g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_MATCH) ||
           g_error_matches(error, G_REGEX_ERROR, G_REGEX_ERROR_INTERNAL);
}

/*
 * parse_fail:
 * @error: (transfer full): why it is not known whether the pattern matches
 * @event_data: what the handler was given
 * @result: (out) (optional): where the handler's result goes
 *
 * Fails the handler. The result holds "error" and no "matched", which
 * would read as an answer.
 *
 * Returns: %FALSE, for the handler to return
 */
static gboolean
parse_fail(GError    *error,
           GVariant  *event_data,
           GVariant **result)
{
    g_warning("Log: parse is undecided: %s", error->message);
    pod_dispatch_undecided(event_data);

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "error",
                              pod_variant_new_string_lossy(error->message));
        *result = g_variant_builder_end(&rb);
    }

    g_error_free(error);
    return FALSE;
}

static gboolean
handle_parse(GVariant  *event_data,
             GVariant  *params,
             GVariant **result)
{
    const gchar  *pattern = NULL;
    GVariant     *str_var;
    const gchar  *input;
    GRegex       *regex;
    GMatchInfo   *match_info = NULL;
    GError       *error      = NULL;
    gboolean      matched    = FALSE;

    /* Extract pattern from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > 0)
    {
        GVariant *v0 = g_variant_get_child_value(params, 0);
        if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
            pattern = g_variant_get_string(v0, NULL);
        g_variant_unref(v0);
    }

    if (pattern == NULL)
    {
        g_warning("Log: parse requires a pattern parameter");
        return FALSE;
    }

    /* Find a string to parse */
    str_var = find_string_in_data(event_data);
    if (str_var == NULL)
    {
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            *result = g_variant_builder_end(&rb);
        }
        return TRUE;
    }

    input = g_variant_get_string(str_var, NULL);

    /* The text may have been written to keep the matcher busy. */
    regex = pod_regex_check(pattern, input, FALSE, &error)
            ? g_regex_new(pattern, 0, 0, &error) : NULL;
    if (regex == NULL)
    {
        if (regex_gave_up(error))
        {
            g_variant_unref(str_var);
            return parse_fail(error, event_data, result);
        }

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "matched",
                                  g_variant_new_boolean(FALSE));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  pod_variant_new_string_lossy(error->message));
            *result = g_variant_builder_end(&rb);
        }
        g_error_free(error);
        g_variant_unref(str_var);
        return TRUE;
    }

    matched = g_regex_match_full(regex, input, -1, 0, 0, &match_info, &error);
    if (error != NULL)
    {
        g_match_info_free(match_info);
        g_regex_unref(regex);
        g_variant_unref(str_var);
        return parse_fail(error, event_data, result);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "matched",
                              g_variant_new_boolean(matched));

        if (matched)
        {
            gchar *full_match;
            gint   n_groups;
            gint   i;

            full_match = g_match_info_fetch(match_info, 0);
            g_variant_builder_add(&rb, "{sv}", "match",
                                  pod_variant_new_string_lossy(full_match != NULL ? full_match : ""));
            g_free(full_match);

            /* Named capture groups — iterate using the pattern string */
            {
                GRegex     *name_regex;
                GMatchInfo *name_info = NULL;

                name_regex = g_regex_new("\\(\\?P<([^>]+)>", 0, 0, NULL);
                if (name_regex != NULL)
                {
                    if (g_regex_match(name_regex, pattern, 0, &name_info))
                    {
                        do
                        {
                            gchar *name  = g_match_info_fetch(name_info, 1);
                            gchar *value = g_match_info_fetch_named(match_info, name);

                            if (value != NULL)
                            {
                                g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(name),
                                                      pod_variant_new_string_lossy(value));
                                g_free(value);
                            }

                            g_free(name);
                        }
                        while (g_match_info_next(name_info, NULL));
                    }
                    g_match_info_free(name_info);
                    g_regex_unref(name_regex);
                }
            }

            /* Numbered groups */
            n_groups = g_match_info_get_match_count(match_info);
            for (i = 1; i < n_groups; i++)
            {
                gchar *group = g_match_info_fetch(match_info, i);
                gchar  key[16];

                g_snprintf(key, sizeof(key), "%d", i);
                g_variant_builder_add(&rb, "{@sv}", pod_variant_new_string_lossy(key),
                                      pod_variant_new_string_lossy(group != NULL ? group : ""));
                g_free(group);
            }
        }

        *result = g_variant_builder_end(&rb);
    }

    g_match_info_free(match_info);
    g_regex_unref(regex);
    g_variant_unref(str_var);

    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_log_module_handle_event(PodEventHandler  *handler,
                            const gchar      *event_name,
                            GVariant         *event_data,
                            GVariant         *params,
                            GVariant        **result)
{
    const gchar *message = NULL;

    (void)handler;

    g_return_val_if_fail(event_name != NULL, FALSE);

    /* Dispatch parse handler separately (uses event_data directly) */
    if (g_strcmp0(event_name, "parse") == 0)
        return handle_parse(event_data, params, result);

    /* Extract the message from the first parameter */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *first = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(first, G_VARIANT_TYPE_STRING))
            {
                message = g_variant_get_string(first, NULL);
            }
            g_variant_unref(first);
        }
    }
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        message = g_variant_get_string(params, NULL);
    }

    if (message == NULL)
    {
        g_warning("Log: no message provided for event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (g_strcmp0(event_name, "write_info") == 0)
    {
        g_message("%s", message);
    }
    else if (g_strcmp0(event_name, "write_warning") == 0)
    {
        g_warning("%s", message);
    }
    else if (g_strcmp0(event_name, "write_error") == 0)
    {
        g_critical("%s", message);
    }
    else if (g_strcmp0(event_name, "write_debug") == 0)
    {
        g_debug("%s", message);
    }
    else
    {
        g_warning("Log: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;
        const gchar    *level;

        /* Map event name to log level string */
        if (g_strcmp0(event_name, "write_info") == 0)
            level = "info";
        else if (g_strcmp0(event_name, "write_warning") == 0)
            level = "warning";
        else if (g_strcmp0(event_name, "write_error") == 0)
            level = "error";
        else
            level = "debug";

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "level",
                              pod_variant_new_string_lossy(level));
        g_variant_builder_add(&rb, "{sv}", "message",
                              pod_variant_new_string_lossy(message));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static const gchar *const *
pod_log_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_log_module_get_handler_params(PodEventHandler *self,
                                  const gchar     *handler_name,
                                  guint           *n_params)
{
    static const PodHandlerParamInfo write_info_params[] = {
        { "message", "string", "Log message text", TRUE }
    };
    static const PodHandlerParamInfo write_warning_params[] = {
        { "message", "string", "Log message text", TRUE }
    };
    static const PodHandlerParamInfo write_error_params[] = {
        { "message", "string", "Log message text", TRUE }
    };
    static const PodHandlerParamInfo write_debug_params[] = {
        { "message", "string", "Log message text", TRUE }
    };
    static const PodHandlerParamInfo parse_params[] = {
        { "pattern", "string",
          "GLib regex pattern with named or numbered capture groups",
          TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "write_info") == 0)
    {
        *n_params = G_N_ELEMENTS(write_info_params);
        return write_info_params;
    }
    else if (g_strcmp0(handler_name, "write_warning") == 0)
    {
        *n_params = G_N_ELEMENTS(write_warning_params);
        return write_warning_params;
    }
    else if (g_strcmp0(handler_name, "write_error") == 0)
    {
        *n_params = G_N_ELEMENTS(write_error_params);
        return write_error_params;
    }
    else if (g_strcmp0(handler_name, "write_debug") == 0)
    {
        *n_params = G_N_ELEMENTS(write_debug_params);
        return write_debug_params;
    }
    else if (g_strcmp0(handler_name, "parse") == 0)
    {
        *n_params = G_N_ELEMENTS(parse_params);
        return parse_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_log_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_log_module_handle_event;
    iface->get_supported_handlers = pod_log_module_get_supported_handlers;
    iface->get_handler_params     = pod_log_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_log_module_get_name(PodModule *module)
{
    (void)module;
    return "log";
}

static const gchar *
pod_log_module_get_description(PodModule *module)
{
    (void)module;
    return "Structured logging handler using GLib log functions";
}

static const gchar *
pod_log_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  log:\n"
        "    enabled: true\n";
}

static const gchar *
pod_log_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  log:\n"
        "    enabled: true\n"
        "\n"
        "HANDLERS\n"
        "  write_info       Log a message at INFO level (g_message)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_warning    Log a message at WARNING level (g_warning)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_error      Log a message at ERROR level (g_critical)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_debug      Log a message at DEBUG level (g_debug)\n"
        "    Params: message (string, required)\n"
        "\n"
        "  write_* returns: {level (string), message (string)}\n"
        "\n"
        "  parse            Extract structured data from a log line using regex\n"
        "    Params: pattern (string, required, GLib regex with named/numbered groups)\n"
        "    Input: first string found in event_data (body, message, value, or first string)\n"
        "    Returns: {matched (bool), match (string), <named groups>, \"1\", \"2\", ...}\n"
        "    Invalid pattern: {matched (bool false), error (string)}\n"
        "    Fails if the pattern is not decided within 50 ms of processor time.\n"
        "\n"
        "EXAMPLES\n"
        "  # Log a message when a health check completes\n"
        "  pod healthcheck = timer_event->new(30000);\n"
        "  res health := healthcheck->on_tick => network->http_get(\"https://example.com/health\");\n"
        "  healthcheck->on_tick => log->write_debug(\"healthcheck OK: {health->message_body}\");\n"
        "\n"
        "  # Log a warning when a health check fails\n"
        "  if health->status_code != \"200\" {\n"
        "    healthcheck->on_tick => log->write_warning(\"healthcheck FAIL: {health->status_code}\");\n"
        "  }\n"
        "\n"
        "  # Log info after a successful job\n"
        "  pod job_queue = inotify_event->new(\"/var/spool/jobs\");\n"
        "  res job := job_queue->on_create => process->execute_and_capture(\"/usr/local/bin/process-job.sh\");\n"
        "  if job->exit_code == \"0\" {\n"
        "    job_queue->on_create => log->write_info(\"job ok: {job->stdout}\");\n"
        "  }\n"
        "\n"
        "  # Parse structured fields from a log line\n"
        "  pod tail = file_event->new(\"/var/log/app.log\");\n"
        "  res parsed := tail->on_line => log->parse(\"(?P<timestamp>\\\\S+) (?P<level>\\\\w+) (?P<message>.*)\");\n"
        "  if parsed->matched == \"true\" {\n"
        "    tail->on_line => log->write_info(\"level={parsed->level} msg={parsed->message}\");\n"
        "  }\n"
        "\n"
        "NOTES\n"
        "  - All handlers take a single positional string param.\n"
        "  - Output goes through GLib structured logging (respects G_MESSAGES_DEBUG).\n"
        "  - write_error maps to g_critical, not g_error (which aborts).\n"
        "  - parse uses GLib regex (PCRE). Named groups (?P<name>...) become\n"
        "    result keys; numbered groups become \"1\", \"2\", etc.\n";
}

static gboolean
pod_log_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_log_module_deactivate(PodModule *module)
{
    (void)module;
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodLogModule, pod_log_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_log_module_event_handler_init))

static void
pod_log_module_class_init(PodLogModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name        = pod_log_module_get_name;
    module_class->get_description    = pod_log_module_get_description;
    module_class->get_config_example = pod_log_module_get_config_example;
    module_class->get_help           = pod_log_module_get_help;
    module_class->activate           = pod_log_module_activate;
    module_class->deactivate      = pod_log_module_deactivate;
}

static void
pod_log_module_init(PodLogModule *self)
{
    (void)self;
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
    return POD_TYPE_LOG_MODULE;
}
