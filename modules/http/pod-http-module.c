/*
 * pod-http-module.c - HTTP server module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-http-source.c and the PodEventHandler implementation is in
 * pod-http-handler.c.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include "pod-http-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodHttpModule, pod_http_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_http_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_http_module_event_handler_init))

enum
{
    PROP_0,
    PROP_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    PROP_AUTH_USER,
    PROP_AUTH_PASS,
    PROP_ENABLE_BODY_PARSING,
    N_PROPERTIES
};

static GParamSpec *http_properties[N_PROPERTIES] = { NULL };

/* --- PodModule overrides --- */

static const gchar *
pod_http_module_get_name(PodModule *module)
{
    (void)module;
    return "http";
}

static const gchar *
pod_http_module_get_description(PodModule *module)
{
    (void)module;
    return "HTTP server event source and response handler";
}

static const gchar *
pod_http_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  http:\n"
        "    enabled: true\n"
        "    default_port: 8080\n"
        "    # bind_address omitted: 127.0.0.1 until auth_user is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n";
}

static const gchar *
pod_http_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  http:\n"
        "    enabled: true\n"
        "    default_port: 8080          # TCP port to listen on\n"
        "    # bind_address: \"127.0.0.1\"   # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "    auth_user: \"\"               # Basic auth username (optional)\n"
        "    auth_pass: \"\"               # Basic auth password (optional)\n"
        "    enable_body_parsing: true   # Auto-parse JSON request bodies\n"
        "\n"
        "  DSL:\n"
        "    http->config(port: 8080);  # omit bind_address until auth_user is set\n"
        "    http->config_from_file(\"/etc/podomation/http.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([port[, bind_address]])\n"
        "    port (integer, optional): port THIS pod listens on\n"
        "    bind_address (string, optional): address to bind\n"
        "\n"
        "  One pod per listener -- each binds its own port:\n"
        "    pod api  = http->new(8081);\n"
        "    pod hook = http->new(8082);\n"
        "\n"
        "  Omitted values fall back to the module-level http: config.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_get            HTTP GET request received\n"
        "  on_post           HTTP POST request received\n"
        "  on_put            HTTP PUT request received\n"
        "  on_delete         HTTP DELETE request received\n"
        "  on_patch          HTTP PATCH request received\n"
        "  on_head           HTTP HEAD request received\n"
        "  on_options        HTTP OPTIONS request received\n"
        "    Data: method (string), path (string), query (string),\n"
        "          query_params (dict), headers (dict), body (string),\n"
        "          json_body (dict, optional), verified (boolean)\n"
        "\n"
        "  Dynamic path matching: on_get(\"/path\"), on_post(\"/api/data\")\n"
        "\n"
        "HANDLERS\n"
        "  serve_text        Respond with text content\n"
        "    Params: text (string, required), content_type (string, optional)\n"
        "\n"
        "  serve_file        Respond with a file\n"
        "    Params: path (string, required — file path)\n"
        "\n"
        "  serve_directory   Serve files from a directory\n"
        "    Params: path (string, required — directory path)\n"
        "\n"
        "EXAMPLES\n"
        "  # Health check endpoint\n"
        "  pod health = http_event->new(8080);\n"
        "  health->on_get(\"/health\") => http_event->serve_text(\"ok\");\n"
        "\n"
        "  # Trigger a script via POST and return the result\n"
        "  pod trigger = http_event->new(8080);\n"
        "  res trig := trigger->on_post(\"/trigger\")\n"
        "    => process->execute_and_capture(\"/usr/local/bin/on-trigger.sh\");\n"
        "  trigger->on_post(\"/trigger\") => http_event->serve_text(\"ok: {trig->stdout}\");\n"
        "\n"
        "NOTES\n"
        "  - Built on libsoup; supports HTTP/1.1.\n"
        "  - With no auth_user and auth_pass the listener stays on\n"
        "    127.0.0.1 unless bind_address is set. A name alone is still\n"
        "    asked for, and it is not a credential: verified stays false\n"
        "    and the warning names auth_pass. \"0.0.0.0\" or \"::\" with\n"
        "    no complete password opens the port: anybody who can reach\n"
        "    it can make up events.\n"
        "  - A bad password is 401 and no event. Every event has a boolean\n"
        "    verified, TRUE only when this request's password was checked\n"
        "    and right. The request JSON cannot set that field.\n"
        "  - Path-specific events match before generic method events.\n"
        "  - Basic auth is enforced globally when auth_user is set.\n"
        "  - JSON body parsing is automatic when Content-Type is application/json.\n";
}

static gboolean
pod_http_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_http_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_http_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodHttpModule  *self;
    PodConfig      *cfg;
    PodHttpConfig  *hc;

    if (config == NULL)
        return;

    self = POD_HTTP_MODULE(module);
    cfg  = POD_CONFIG(config);
    hc   = &cfg->modules.http;

    if (hc->default_port > 0)
        self->port = hc->default_port;

    g_free(self->bind_address);
    self->bind_address = g_strdup(hc->bind_address);

    g_free(self->auth_user);
    self->auth_user = g_strdup(hc->auth_user);

    g_free(self->auth_pass);
    self->auth_pass = g_strdup(hc->auth_pass);

    self->enable_body_parsing = hc->enable_body_parsing;
}

/* --- GObject overrides --- */

static void
pod_http_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    switch (prop_id)
    {
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    case PROP_MAX_BODY_BYTES:
        g_value_set_uint(value, self->max_body_bytes);
        break;
    case PROP_BIND_ADDRESS:
        g_value_set_string(value, self->bind_address);
        break;
    case PROP_AUTH_USER:
        g_value_set_string(value, self->auth_user);
        break;
    case PROP_AUTH_PASS:
        g_value_set_string(value, self->auth_pass);
        break;
    case PROP_ENABLE_BODY_PARSING:
        g_value_set_boolean(value, self->enable_body_parsing);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_http_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    switch (prop_id)
    {
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    case PROP_MAX_BODY_BYTES:
        self->max_body_bytes = g_value_get_uint(value);
        break;
    case PROP_BIND_ADDRESS:
        g_free(self->bind_address);
        self->bind_address = g_value_dup_string(value);
        break;
    case PROP_AUTH_USER:
        g_free(self->auth_user);
        self->auth_user = g_value_dup_string(value);
        break;
    case PROP_AUTH_PASS:
        g_free(self->auth_pass);
        self->auth_pass = g_value_dup_string(value);
        break;
    case PROP_ENABLE_BODY_PARSING:
        self->enable_body_parsing = g_value_get_boolean(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_http_module_dispose(GObject *object)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    if (self->server != NULL)
    {
        if (self->listening)
        {
            soup_server_disconnect(self->server);
            self->listening = FALSE;
        }
        g_clear_object(&self->server);
    }

    G_OBJECT_CLASS(pod_http_module_parent_class)->dispose(object);
}

static void
pod_http_module_finalize(GObject *object)
{
    PodHttpModule *self = POD_HTTP_MODULE(object);

    g_free(self->bind_address);
    g_free(self->auth_user);
    g_free(self->auth_pass);

    G_OBJECT_CLASS(pod_http_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

static const PodConstructorParamInfo http_constructor_params[] = {
    {
        "port",
        "integer",
        "TCP port THIS pod listens on. Each http pod binds its own port.",
        FALSE
    },
    {
        "bind_address",
        "string",
        "Address to bind. Omitted is 127.0.0.1 until auth_user is set.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_http_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(http_constructor_params);
    return http_constructor_params;
}

/*
 * Without this the base class default discarded the port, so every http
 * pod fell back to the single module-level port and they fought over it:
 * "Error binding to address 0.0.0.0:8080: Address already in use".
 */
static PodModule *
pod_http_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "port",
                                     constructor_args, 0);
    pod_module_apply_constructor_arg(instance, "bind-address",
                                     constructor_args, 1);

    return instance;
}

static void
pod_http_module_class_init(PodHttpModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_http_module_get_property;
    object_class->set_property = pod_http_module_set_property;
    object_class->dispose      = pod_http_module_dispose;
    object_class->finalize     = pod_http_module_finalize;

    module_class->get_name        = pod_http_module_get_name;
    module_class->get_description    = pod_http_module_get_description;
    module_class->get_config_example = pod_http_module_get_config_example;
    module_class->get_help           = pod_http_module_get_help;
    module_class->activate           = pod_http_module_activate;
    module_class->deactivate      = pod_http_module_deactivate;
    module_class->configure       = pod_http_module_configure_impl;
    module_class->create_instance = pod_http_module_create_instance;
    module_class->get_constructor_params =
        pod_http_module_get_constructor_params;

    /**
     * PodHttpModule:port:
     *
     * The TCP port the HTTP server listens on.
     */
    http_properties[PROP_PORT] =
        g_param_spec_uint("port",
                          "Port",
                          "TCP port to listen on",
                          1, 65535, 8080,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT |
                          G_PARAM_STATIC_STRINGS);

    /**
     * PodHttpModule:bind-address:
     *
     * Address to listen on. %NULL (the default) is 127.0.0.1 until
     * auth_user is set, and every interface once it is. "" is unset,
     * the same as %NULL. "0.0.0.0" and "::" are every interface.
     */
    http_properties[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address",
                            "Bind Address",
                            "Address to listen on. NULL (the default) is "
                            "127.0.0.1 until auth_user and auth_pass are "
                            "both set, and every interface once they are. "
                            "\"\" is unset. An address set here is used as "
                            "given.",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodHttpModule:auth-user:
     *
     * The name a caller must give with HTTP Basic authentication; %NULL or
     * empty to ask for none.
     */
    http_properties[PROP_AUTH_USER] =
        g_param_spec_string("auth-user", "Auth User",
                            "Basic authentication user name",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * PodHttpModule:auth-pass:
     *
     * The password that goes with #PodHttpModule:auth-user.
     */
    http_properties[PROP_AUTH_PASS] =
        g_param_spec_string("auth-pass", "Auth Password",
                            "Basic authentication password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * PodHttpModule:enable-body-parsing:
     *
     * Whether a JSON body's members are added to the event.
     */
    http_properties[PROP_ENABLE_BODY_PARSING] =
        g_param_spec_boolean("enable-body-parsing", "Enable Body Parsing",
                             "Parse JSON request bodies",
                             FALSE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    http_properties[PROP_MAX_BODY_BYTES] =
        pod_http_param_spec_max_body_bytes();

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      http_properties);
}

static void
pod_http_module_init(PodHttpModule *self)
{
    self->port                = 8080;
    self->bind_address        = NULL;
    self->server              = NULL;
    self->listening           = FALSE;
    self->auth_user           = NULL;
    self->auth_pass           = NULL;
    self->enable_body_parsing = FALSE;
}

/* --- Public API --- */

PodHttpModule *
pod_http_module_new(guint port)
{
    return g_object_new(POD_TYPE_HTTP_MODULE,
                        "port", port,
                        NULL);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_HTTP_MODULE;
}
