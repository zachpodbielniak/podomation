/*
 * pod-gitea-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-gitea-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_API_URL,
    PROP_ACCESS_TOKEN,
    PROP_WEBHOOK_SECRET,
    PROP_WEBHOOK_PATH,
    PROP_LISTEN_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodGiteaModule, pod_gitea_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_gitea_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_gitea_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_gitea_module_get_name(PodModule *module)
{
    (void)module;
    return "gitea";
}

static const gchar *
pod_gitea_module_get_description(PodModule *module)
{
    (void)module;
    return "Gitea/Forgejo webhook event source and REST API handler";
}

static const gchar *
pod_gitea_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  gitea:\n"
        "    enabled: true\n"
        "    api_url: \"https://gitea.example.com\"\n"
        "    access_token: \"\"           # Personal access token\n"
        "    webhook_secret: \"\"         # HMAC-SHA256 secret\n"
        "    webhook_path: \"/gitea\"     # Webhook endpoint path\n"
        "    listen_port: 9878          # Port for webhook listener (0 = disabled)\n"
        "    # bind_address omitted: 127.0.0.1 until webhook_secret is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n";
}

static const gchar *
pod_gitea_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  gitea:\n"
        "    enabled: true\n"
        "    api_url: \"https://gitea.example.com\"  # Gitea/Forgejo instance URL\n"
        "    access_token: \"\"                       # Personal access token\n"
        "    webhook_secret: \"\"                     # HMAC-SHA256 webhook secret\n"
        "    webhook_path: \"/gitea\"                # URL path for webhook endpoint\n"
        "    listen_port: 9878                      # Port for HTTP listener (0 = disabled)\n"
        "    # bind_address: \"127.0.0.1\"           # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "\n"
        "  DSL:\n"
        "    gitea->config(access_token: \"token123\", webhook_secret: \"mysecret\",\n"
        "                  listen_port: 9878);\n"
        "    gitea->config_from_file(\"/etc/podomation/gitea.yaml\");\n"
        "\n"
        "  Receives Gitea/Forgejo webhook POSTs with HMAC-SHA256 signature\n"
        "  verification (X-Gitea-Signature header) and provides outbound REST\n"
        "  API calls for repository and issue management.\n"
        "\n"
        "EVENTS (source - received via webhook)\n"
        "  on_push              Push to repository\n"
        "  on_pull_request      PR opened/closed/merged/updated\n"
        "  on_issue             Issue opened/closed/edited\n"
        "  on_issue_comment     Comment on issue or PR\n"
        "  on_release           Release published\n"
        "  on_create            Branch or tag created\n"
        "  on_delete            Branch or tag deleted\n"
        "  on_fork              Repository forked\n"
        "  on_star              Repository starred/unstarred\n"
        "  on_webhook_error     Signature verification failed\n"
        "\n"
        "HANDLERS (outbound API calls)\n"
        "  create_issue         Create a new issue\n"
        "  comment_issue        Comment on an issue or PR\n"
        "  close_issue          Close an issue\n"
        "  create_label         Create a label in a repository\n"
        "  list_repos           List repos for authenticated user\n"
        "  get_repo             Get repository info\n"
        "  create_release       Create a release\n"
        "  merge_pull_request   Merge a pull request\n"
        "\n"
        "EXAMPLES\n"
        "  pod gt = gitea_event->new();\n"
        "  gt->on_push where event->branch == \"main\"\n"
        "    => log->write_info(\"push to main by {event->pusher}\");\n"
        "\n"
        "  gt->on_issue where event->action == \"opened\"\n"
        "    => gitea_event->comment_issue(\n"
        "         \"{event->repo}\",\n"
        "         \"{event->issue_number}\",\n"
        "         \"Thanks for opening this issue!\");\n"
        "\n"
        "NOTES\n"
        "  - If webhook_secret is set, all incoming webhooks are verified\n"
        "    via HMAC-SHA256 (X-Gitea-Signature). Invalid signatures receive\n"
        "    401 and on_webhook_error (verified false; remote_addr is the\n"
        "    sender's, or the proxy's when one sits in front). If unset,\n"
        "    webhooks are accepted and the\n"
        "    listener stays on 127.0.0.1 unless bind_address is set.\n"
        "    bind_address 0.0.0.0 or :: with no secret opens the port.\n"
        "  - Every event has verified (boolean): true only when this\n"
        "    request's signature was checked and was right. Copy\n"
        "    where event->verified == \"true\". The signature covers the\n"
        "    body alone. JSON cannot set the field.\n"
        "  - access_token is required for handler (outbound API) calls.\n"
        "  - listen_port of 0 disables the built-in HTTP listener.\n";
}

static gboolean
pod_gitea_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_gitea_module_deactivate(PodModule *module)
{
    PodGiteaModule *self = POD_GITEA_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_gitea_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodGiteaModule *self;
    PodConfig      *cfg;

    if (config == NULL)
        return;

    self = POD_GITEA_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.gitea.api_url != NULL)
    {
        g_free(self->api_url);
        self->api_url = g_strdup(cfg->modules.gitea.api_url);
    }

    if (cfg->modules.gitea.access_token != NULL)
    {
        g_free(self->access_token);
        self->access_token = g_strdup(cfg->modules.gitea.access_token);
    }

    if (cfg->modules.gitea.webhook_secret != NULL)
    {
        g_free(self->webhook_secret);
        self->webhook_secret = g_strdup(cfg->modules.gitea.webhook_secret);
    }

    if (cfg->modules.gitea.webhook_path != NULL)
    {
        g_free(self->webhook_path);
        self->webhook_path = g_strdup(cfg->modules.gitea.webhook_path);
    }

    if (cfg->modules.gitea.listen_port != 0)
        self->listen_port = cfg->modules.gitea.listen_port;

    /* NULL is unset. A reload that drops the key must not keep the old one. */
    g_free(self->bind_address);
    self->bind_address = g_strdup(cfg->modules.gitea.bind_address);
}

/* --- GObject lifecycle --- */

static void
pod_gitea_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodGiteaModule *self = POD_GITEA_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_value_set_string(value, self->api_url);
        break;
    case PROP_ACCESS_TOKEN:
        g_value_set_string(value, self->access_token);
        break;
    case PROP_WEBHOOK_SECRET:
        g_value_set_string(value, self->webhook_secret);
        break;
    case PROP_WEBHOOK_PATH:
        g_value_set_string(value, self->webhook_path);
        break;
    case PROP_LISTEN_PORT:
        g_value_set_uint(value, self->listen_port);
        break;
    case PROP_MAX_BODY_BYTES:
        g_value_set_uint(value, self->max_body_bytes);
        break;
    case PROP_BIND_ADDRESS:
        g_value_set_string(value, self->bind_address);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gitea_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodGiteaModule *self = POD_GITEA_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_free(self->api_url);
        self->api_url = g_value_dup_string(value);
        break;
    case PROP_ACCESS_TOKEN:
        g_free(self->access_token);
        self->access_token = g_value_dup_string(value);
        break;
    case PROP_WEBHOOK_SECRET:
        g_free(self->webhook_secret);
        self->webhook_secret = g_value_dup_string(value);
        break;
    case PROP_WEBHOOK_PATH:
        g_free(self->webhook_path);
        self->webhook_path = g_value_dup_string(value);
        break;
    case PROP_LISTEN_PORT:
        self->listen_port = g_value_get_uint(value);
        break;
    case PROP_MAX_BODY_BYTES:
        self->max_body_bytes = g_value_get_uint(value);
        break;
    case PROP_BIND_ADDRESS:
        g_free(self->bind_address);
        self->bind_address = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_gitea_module_dispose(GObject *object)
{
    PodGiteaModule *self = POD_GITEA_MODULE(object);

    if (self->server != NULL)
    {
        if (self->listening)
        {
            soup_server_disconnect(self->server);
            self->listening = FALSE;
        }
        g_clear_object(&self->server);
    }

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_gitea_module_parent_class)->dispose(object);
}

static void
pod_gitea_module_finalize(GObject *object)
{
    PodGiteaModule *self = POD_GITEA_MODULE(object);

    g_free(self->api_url);
    g_free(self->access_token);
    g_free(self->webhook_secret);
    g_free(self->webhook_path);
    g_free(self->bind_address);

    G_OBJECT_CLASS(pod_gitea_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_gitea_module_class_init(PodGiteaModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_gitea_module_get_property;
    obj_class->set_property = pod_gitea_module_set_property;
    obj_class->dispose      = pod_gitea_module_dispose;
    obj_class->finalize     = pod_gitea_module_finalize;

    mod_class->get_name           = pod_gitea_module_get_name;
    mod_class->get_description    = pod_gitea_module_get_description;
    mod_class->get_config_example = pod_gitea_module_get_config_example;
    mod_class->get_help           = pod_gitea_module_get_help;
    mod_class->activate           = pod_gitea_module_activate;
    mod_class->deactivate         = pod_gitea_module_deactivate;
    mod_class->configure          = pod_gitea_module_configure_impl;

    props[PROP_API_URL] =
        g_param_spec_string("api-url", "API URL",
                            "Gitea/Forgejo instance base URL",
                            "https://gitea.example.com",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "Personal access token for API calls",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_SECRET] =
        g_param_spec_string("webhook-secret", "Webhook Secret",
                            "HMAC-SHA256 secret for webhook verification",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_PATH] =
        g_param_spec_string("webhook-path", "Webhook Path",
                            "URL path for webhook endpoint",
                            "/gitea",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LISTEN_PORT] =
        g_param_spec_uint("listen-port", "Listen Port",
                          "Port for webhook HTTP listener (0 = disabled)",
                          0, 65535, 9878,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_BIND_ADDRESS] =
        g_param_spec_string("bind-address", "Bind Address",
                            "Address to listen on. NULL (the default) is "
                            "127.0.0.1 until webhook_secret is set, and "
                            "every interface once it is. \"\" is unset. An "
                            "address set here is used as given.",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_BODY_BYTES] =
        pod_http_param_spec_max_body_bytes();

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_gitea_module_init(PodGiteaModule *self)
{
    self->api_url        = g_strdup("https://gitea.example.com");
    self->access_token   = NULL;
    self->webhook_secret = NULL;
    self->webhook_path   = g_strdup("/gitea");
    self->listen_port    = 9878;
    self->bind_address   = NULL;
    self->server         = NULL;
    self->session        = NULL;
    self->listening      = FALSE;
}

/* --- Public API --- */

PodGiteaModule *
pod_gitea_module_new(void)
{
    return g_object_new(POD_TYPE_GITEA_MODULE, NULL);
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_GITEA_MODULE;
}
