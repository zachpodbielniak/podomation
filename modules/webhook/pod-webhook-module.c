/*
 * pod-webhook-module.c - Outbound webhook handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handles "Post" events by making an HTTP POST to a URL with the
 * event_data serialised as a JSON body.  Uses libsoup-3.0 and
 * json-glib for serialisation.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-webhook-module.h"

/* The most of an answer that is kept for the pod. */
#define WEBHOOK_MAX_RESPONSE_BYTES (1024 * 1024)

/* ------------------------------------------------------------------ */
/* PodWebhookModule instance                                          */
/* ------------------------------------------------------------------ */

struct _PodWebhookModule
{
    PodModule    parent_instance;

    SoupSession *session;
    guint        timeout_seconds;
};

/* Forward declaration for interface init */
static void pod_webhook_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodWebhookModule, pod_webhook_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_webhook_module_event_handler_init))

/* Supported handler names */
static const gchar *const supported_handlers[] = {
    "post",
    NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static void
pod_webhook_module_ensure_session(PodWebhookModule *self)
{
    if (self->session == NULL)
    {
        self->session = soup_session_new();
        if (self->timeout_seconds > 0)
        {
            g_object_set(self->session,
                         "timeout", self->timeout_seconds,
                         NULL);
        }
    }
}

/*
 * variant_to_json_node:
 * @variant: a #GVariant to convert
 *
 * Recursively converts a GVariant into a JsonNode.
 *
 * Returns: (transfer full): a newly-created #JsonNode, or %NULL
 */
static JsonNode *
variant_to_json_node(GVariant *variant)
{
    JsonNode *node;

    if (variant == NULL)
        return json_node_new(JSON_NODE_NULL);

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
    {
        node = json_node_new(JSON_NODE_VALUE);
        json_node_set_string(node, g_variant_get_string(variant, NULL));
        return node;
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT32))
    {
        node = json_node_new(JSON_NODE_VALUE);
        json_node_set_int(node, g_variant_get_int32(variant));
        return node;
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT64))
    {
        node = json_node_new(JSON_NODE_VALUE);
        json_node_set_int(node, g_variant_get_int64(variant));
        return node;
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_DOUBLE))
    {
        node = json_node_new(JSON_NODE_VALUE);
        json_node_set_double(node, g_variant_get_double(variant));
        return node;
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_BOOLEAN))
    {
        node = json_node_new(JSON_NODE_VALUE);
        json_node_set_boolean(node, g_variant_get_boolean(variant));
        return node;
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE("a{sv}")))
    {
        JsonObject   *obj = json_object_new();
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *value;

        node = json_node_new(JSON_NODE_OBJECT);

        g_variant_iter_init(&iter, variant);
        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            JsonNode *child = variant_to_json_node(value);
            json_object_set_member(obj, key, child);
            g_variant_unref(value);
        }

        json_node_take_object(node, obj);
        return node;
    }
    else if (g_variant_is_of_type(variant, G_VARIANT_TYPE_TUPLE) ||
             g_variant_is_of_type(variant, G_VARIANT_TYPE("av")))
    {
        JsonArray *arr = json_array_new();
        gsize      i, n;

        node = json_node_new(JSON_NODE_ARRAY);
        n = g_variant_n_children(variant);

        for (i = 0; i < n; i++)
        {
            GVariant *child_variant = g_variant_get_child_value(variant, i);
            JsonNode *child;

            /* Unwrap the variant container for "av" type */
            if (g_variant_is_of_type(child_variant, G_VARIANT_TYPE_VARIANT))
            {
                GVariant *inner = g_variant_get_variant(child_variant);
                child = variant_to_json_node(inner);
                g_variant_unref(inner);
            }
            else
            {
                child = variant_to_json_node(child_variant);
            }

            json_array_add_element(arr, child);
            g_variant_unref(child_variant);
        }

        json_node_take_array(node, arr);
        return node;
    }

    /* Fallback: convert to string representation */
    {
        gchar *printed = g_variant_print(variant, FALSE);
        node = json_node_new(JSON_NODE_VALUE);
        json_node_set_string(node, printed);
        g_free(printed);
        return node;
    }
}

/*
 * variant_to_json_string:
 * @variant: a #GVariant to serialise
 *
 * Converts a GVariant to a JSON string using json-glib.
 *
 * Returns: (transfer full): a newly-allocated JSON string.
 *   Free with g_free().
 */
static gchar *
variant_to_json_string(GVariant *variant)
{
    JsonGenerator *generator;
    JsonNode      *root;
    gchar         *json_str;

    root = variant_to_json_node(variant);

    generator = json_generator_new();
    json_generator_set_root(generator, root);
    json_generator_set_pretty(generator, FALSE);

    json_str = json_generator_to_data(generator, NULL);

    g_object_unref(generator);
    json_node_unref(root);

    return json_str;
}

/*
 * webhook_result:
 *
 * What a pod is told of an answer. @body is @body's length long and has
 * no NUL after it, so it is never read as a C string.
 *
 * Returns: (transfer floating): an `a{sv}`
 */
static GVariant *
webhook_result(guint        status_code,
               const gchar *url,
               GBytes      *body)
{
    GVariantBuilder  rb;
    const gchar     *text = NULL;
    gsize            length = 0;

    if (body != NULL)
        text = g_bytes_get_data(body, &length);

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "status_code",
                          g_variant_new_uint32(status_code));
    g_variant_builder_add(&rb, "{sv}", "url",
                          pod_variant_new_string_lossy(url));
    g_variant_builder_add(&rb, "{sv}", "response_body",
                          pod_variant_new_string_lossy_len(text, length));
    return g_variant_builder_end(&rb);
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_webhook_module_handle_event(PodEventHandler  *handler,
                                const gchar      *event_name,
                                GVariant         *event_data,
                                GVariant         *params,
                                GVariant        **result)
{
    PodWebhookModule *self = POD_WEBHOOK_MODULE(handler);
    const gchar      *url  = NULL;
    gchar            *json_body = NULL;
    SoupMessage      *msg  = NULL;
    GBytes           *request_body = NULL;
    GBytes           *response_body = NULL;
    gboolean          truncated = FALSE;
    GError           *error = NULL;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (g_strcmp0(event_name, "post") != 0)
    {
        g_warning("Webhook: unsupported event '%s'", event_name);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Extract URL from params */
    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children > 0)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                url = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
    }
    else if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_STRING))
    {
        url = g_variant_get_string(params, NULL);
    }

    if (url == NULL)
    {
        g_warning("Webhook: post requires a URL parameter");
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    /* Serialise event_data to JSON */
    if (event_data != NULL)
    {
        json_body = variant_to_json_string(event_data);
    }
    else
    {
        json_body = g_strdup("{}");
    }

    pod_webhook_module_ensure_session(self);

    /* Create POST message */
    msg = pod_http_message_new(SOUP_METHOD_POST, url, POD_HTTP_NO_CREDENTIALS);
    if (msg == NULL)
    {
        g_warning("Webhook: invalid URL '%s'", url);
        g_free(json_body);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    request_body = g_bytes_new(json_body, strlen(json_body));
    soup_message_set_request_body_from_bytes(msg,
        "application/json", request_body);
    g_bytes_unref(request_body);

    /* Send the request synchronously */
    response_body = pod_http_send_and_read_bounded(self->session, msg,
                                                   WEBHOOK_MAX_RESPONSE_BYTES,
                                                   &truncated, NULL, &error);

    if (error != NULL)
    {
        g_warning("Webhook: POST to %s failed - %s", url, error->message);
        g_error_free(error);
        g_free(json_body);
        g_object_unref(msg);
        if (result != NULL)
            *result = NULL;
        return FALSE;
    }

    {
        guint status_code = soup_message_get_status(msg);
        g_message("Webhook: POST to %s -> %u", url, status_code);
        if (truncated)
            g_warning("Webhook: the answer from %s is over %d bytes; "
                      "the rest is dropped", url, WEBHOOK_MAX_RESPONSE_BYTES);

        if (result != NULL)
            *result = webhook_result(status_code, url, response_body);
    }

    if (response_body != NULL)
        g_bytes_unref(response_body);
    g_free(json_body);
    g_object_unref(msg);

    return TRUE;
}

static const gchar *const *
pod_webhook_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_webhook_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
    static const PodHandlerParamInfo post_params[] = {
        { "url", "string", "Webhook URL to POST to", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "post") == 0)
    {
        *n_params = G_N_ELEMENTS(post_params);
        return post_params;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_webhook_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_webhook_module_handle_event;
    iface->get_supported_handlers = pod_webhook_module_get_supported_handlers;
    iface->get_handler_params     = pod_webhook_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_webhook_module_get_name(PodModule *module)
{
    (void)module;
    return "webhook";
}

static const gchar *
pod_webhook_module_get_description(PodModule *module)
{
    (void)module;
    return "Outbound webhook handler posting event data as JSON via HTTP POST";
}

static const gchar *
pod_webhook_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  webhook:\n"
        "    enabled: true\n"
        "    timeout_seconds: 30\n";
}

static const gchar *
pod_webhook_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  webhook:\n"
        "    enabled: true\n"
        "    timeout_seconds: 30  # HTTP request timeout\n"
        "\n"
        "  DSL:\n"
        "    webhook->config_from_file(\"/etc/podomation/webhook.yaml\");\n"
        "\n"
        "HANDLERS\n"
        "  post    POST event_data as JSON to a URL\n"
        "    Params: url (string, required)\n"
        "    Returns: {status_code (uint32), url (string), response_body (string,\n"
        "      the first 1 MiB of it)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Post to a webhook on file change, log the response status\n"
        "  pod deploy_watch = inotify_event->new(\"/var/www/html\");\n"
        "  res wh := deploy_watch->on_create => webhook->post(\"https://hooks.example.com/deploy\");\n"
        "  deploy_watch->on_create => log->write_info(\"deploy webhook -> {wh->status_code}\");\n"
        "\n"
        "  # Daily summary webhook via cron\n"
        "  pod daily_summary = cron_event->new(\"0 8 * * *\");\n"
        "  res daily := daily_summary->on_schedule => webhook->post(\"https://hooks.example.com/daily-summary\");\n"
        "  daily_summary->on_schedule => log->write_info(\"daily summary webhook -> {daily->status_code}\");\n"
        "\n"
        "NOTES\n"
        "  - The entire event_data is serialised to JSON and sent as the body.\n"
        "  - Content-Type is set to application/json.\n"
        "  - If event_data is NULL, an empty JSON object ({}) is sent.\n"
        "  - The session is lazily created and reused across requests.\n";
}

static gboolean
pod_webhook_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_webhook_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_webhook_module_configure(PodModule *module,
                             gpointer   config)
{
    PodWebhookModule *self = POD_WEBHOOK_MODULE(module);
    PodConfig        *cfg;
    PodWebhookConfig *wh_config;

    if (config == NULL)
        return;

    cfg       = POD_CONFIG(config);
    wh_config = &cfg->modules.webhook;
    self->timeout_seconds = wh_config->timeout_seconds;

    /* Re-create session if already initialised so new timeout applies */
    if (self->session != NULL)
    {
        g_object_unref(self->session);
        self->session = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                */
/* ------------------------------------------------------------------ */

static void
pod_webhook_module_dispose(GObject *object)
{
    PodWebhookModule *self = POD_WEBHOOK_MODULE(object);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_webhook_module_parent_class)->dispose(object);
}

static void
pod_webhook_module_class_init(PodWebhookModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_webhook_module_dispose;

    module_class->get_name        = pod_webhook_module_get_name;
    module_class->get_description    = pod_webhook_module_get_description;
    module_class->get_config_example = pod_webhook_module_get_config_example;
    module_class->get_help           = pod_webhook_module_get_help;
    module_class->activate           = pod_webhook_module_activate;
    module_class->deactivate      = pod_webhook_module_deactivate;
    module_class->configure       = pod_webhook_module_configure;
}

static void
pod_webhook_module_init(PodWebhookModule *self)
{
    self->session         = NULL;
    self->timeout_seconds = 30;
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
    return POD_TYPE_WEBHOOK_MODULE;
}
