/*
 * pod-gitlab-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-gitlab-private.h"

/* What pod-config.c gives modules.gitlab.listen_port to begin with. */
#define POD_GITLAB_CONFIG_PORT (9877)

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_API_URL,
    PROP_WEBHOOK_SECRET,
    PROP_ACCESS_TOKEN,
    PROP_WEBHOOK_PATH,
    PROP_LISTEN_PORT,
    PROP_BIND_ADDRESS,
    PROP_MAX_BODY_BYTES,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodGitlabModule, pod_gitlab_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_gitlab_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_gitlab_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_gitlab_module_get_name(PodModule *module)
{
    (void)module;
    return "gitlab";
}

static const gchar *
pod_gitlab_module_get_description(PodModule *module)
{
    (void)module;
    return "GitLab webhook source and API handler";
}

static const gchar *
pod_gitlab_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  gitlab:\n"
        "    enabled: true\n"
        "    api_url: \"https://gitlab.com\"\n"
        "    webhook_secret: \"\"           # X-Gitlab-Token for verification\n"
        "    access_token: \"\"             # Personal or project access token\n"
        "    webhook_path: \"/gitlab\"\n"
        "    listen_port: 9877\n"
        "    # bind_address omitted: 127.0.0.1 until webhook_secret is set\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n";
}

static const gchar *
pod_gitlab_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  gitlab:\n"
        "    enabled: true\n"
        "    api_url: \"https://gitlab.com\"    # GitLab instance URL\n"
        "    webhook_secret: \"\"               # X-Gitlab-Token for verification\n"
        "    access_token: \"\"                 # Personal or project access token\n"
        "    webhook_path: \"/gitlab\"           # Webhook endpoint path\n"
        "    listen_port: 9877                 # Port for webhook HTTP listener\n"
        "    # bind_address: \"127.0.0.1\"       # or omit; \"0.0.0.0\" opens every interface\n"
        "    max_body_bytes: 2097152    # largest request body, 413 above it\n"
        "\n"
        "  DSL:\n"
        "    gitlab->config(access_token: \"glpat-...\", webhook_secret: \"mysecret\",\n"
        "                   listen_port: 9877);\n"
        "    gitlab->config_from_file(\"/etc/podomation/gitlab.yaml\");\n"
        "\n"
        "  Requires a GitLab instance. Configure a webhook in your project's\n"
        "  Settings > Webhooks and set the secret token to match webhook_secret.\n"
        "  Create a personal or project access token for outbound API calls.\n"
        "\n"
        "EVENTS (source - received via webhook)\n"
        "  on_push              Push to repository\n"
        "  on_merge_request     MR opened/closed/merged/updated\n"
        "  on_issue             Issue opened/closed/updated\n"
        "  on_note              Comment on issue/MR/commit/snippet\n"
        "  on_tag_push          Tag pushed to repository\n"
        "  on_pipeline          Pipeline status changed\n"
        "  on_job               Job status changed\n"
        "  on_release           Release created/updated\n"
        "  on_wiki              Wiki page created/edited\n"
        "  on_webhook           Any webhook event (catch-all)\n"
        "\n"
        "HANDLERS (outbound API calls)\n"
        "  create_issue         Create a new issue\n"
        "    Params: project (string), title (string), description (string)\n"
        "\n"
        "  comment_issue        Comment on an issue (create note)\n"
        "    Params: project (string), iid (int), body (string)\n"
        "\n"
        "  close_issue          Close an issue\n"
        "    Params: project (string), iid (int)\n"
        "\n"
        "  create_mr            Create a merge request\n"
        "    Params: project (string), title (string), source_branch (string),\n"
        "            target_branch (string), description (string)\n"
        "\n"
        "  comment_mr           Comment on a merge request (create note)\n"
        "    Params: project (string), iid (int), body (string)\n"
        "\n"
        "  merge_mr             Merge a merge request\n"
        "    Params: project (string), iid (int)\n"
        "\n"
        "  close_mr             Close a merge request\n"
        "    Params: project (string), iid (int)\n"
        "\n"
        "  update_commit_status Update pipeline/commit status\n"
        "    Params: project (string), sha (string), state (string)\n"
        "    States: pending, running, success, failed, canceled\n"
        "\n"
        "  create_release       Create a release\n"
        "    Params: project (string), tag_name (string),\n"
        "            name (string), description (string)\n"
        "\n"
        "  add_label            Add label to issue/MR\n"
        "    Params: project (string), iid (int), label (string)\n"
        "\n"
        "  remove_label         Remove label from issue/MR\n"
        "    Params: project (string), iid (int), label (string)\n"
        "\n"
        "  api_call             Raw API call\n"
        "    Params: method (string), endpoint (string), body (string)\n"
        "\n"
        "EXAMPLES\n"
        "  pod gl = gitlab_event->new();\n"
        "  gl->on_push where event->branch == \"main\"\n"
        "    => log->write_info(\"push to main by {event->user_name}\");\n"
        "  gl->on_merge_request where event->action == \"open\"\n"
        "    => log->write_info(\"MR !{event->iid}: {event->title}\");\n"
        "  gl->on_pipeline where event->status == \"failed\"\n"
        "    => email->send(\"Pipeline failed for {event->ref}\");\n"
        "  gl->on_push where event->branch == \"main\"\n"
        "    => gitlab_event->update_commit_status(\n"
        "         \"{event->project_id}\", \"{event->checkout_sha}\",\n"
        "         \"success\");\n"
        "\n"
        "NOTES\n"
        "  - A bad token is 401 and no event. With no webhook_secret the\n"
        "    listener stays on 127.0.0.1 unless bind_address is set.\n"
        "    \"0.0.0.0\" or \"::\" with no secret opens the port.\n"
        "  - Every event has a boolean verified. TRUE only when this request's\n"
        "    token was checked and right. JSON cannot set that field.\n"
        "  - access_token is required for outbound API calls (handlers).\n"
        "  - Project can be a numeric ID or a path like \"group/project\".\n"
        "  - Paths are automatically URL-encoded (/ becomes %%2F).\n";
}

static gboolean
pod_gitlab_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_gitlab_module_deactivate(PodModule *module)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(module);

    if (self->listening)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_gitlab_module_configure_impl(PodModule *module,
                                  gpointer   config)
{
    PodGitlabModule *self;
    PodConfig       *cfg;
    PodGitlabConfig *gc;

    if (config == NULL)
        return;

    self = POD_GITLAB_MODULE(module);
    cfg  = POD_CONFIG(config);
    gc   = &cfg->modules.gitlab;

    if (gc->api_url != NULL)
    {
        g_free(self->api_url);
        self->api_url = g_strdup(gc->api_url);
    }

    if (gc->webhook_secret != NULL)
    {
        g_free(self->webhook_secret);
        self->webhook_secret = g_strdup(gc->webhook_secret);
    }

    if (gc->access_token != NULL)
    {
        g_free(self->access_token);
        self->access_token = g_strdup(gc->access_token);
    }

    if (gc->webhook_path != NULL)
    {
        g_free(self->webhook_path);
        self->webhook_path = g_strdup(gc->webhook_path);
    }

    if (gc->listen_port > 0)
    {
        GHashTable *fields = pod_config_get_module_fields(cfg, "gitlab");

        self->listen_port = gc->listen_port;
        self->port_not_chosen =
            gc->listen_port == POD_GITLAB_CONFIG_PORT &&
            (fields == NULL || !g_hash_table_contains(fields, "listen_port"));
    }

    /* NULL is unset. A reload that drops the key must not keep the old one. */
    g_free(self->bind_address);
    self->bind_address = g_strdup(gc->bind_address);
}

/*
 * pod_gitlab_module_create_instance:
 *
 * The module itself, started by a program that embeds it, listens on the
 * configuration's default port. A pod never has: it listens where it is
 * told to and nowhere else, so the default is not handed on to it as the
 * settings somebody chose are.
 */
static PodModule *
pod_gitlab_module_create_instance(PodModule   *module,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    PodModule *instance = pod_module_new_instance(module);

    (void)constructor_name;
    (void)constructor_args;

    if (POD_GITLAB_MODULE(module)->port_not_chosen)
        g_object_set(instance, "listen-port", 0u, NULL);
    return instance;
}

/* --- GObject lifecycle --- */

static void
pod_gitlab_module_get_property(GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_value_set_string(value, self->api_url);
        break;
    case PROP_WEBHOOK_SECRET:
        g_value_set_string(value, self->webhook_secret);
        break;
    case PROP_ACCESS_TOKEN:
        g_value_set_string(value, self->access_token);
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
pod_gitlab_module_set_property(GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(object);

    switch (prop_id)
    {
    case PROP_API_URL:
        g_free(self->api_url);
        self->api_url = g_value_dup_string(value);
        break;
    case PROP_WEBHOOK_SECRET:
        g_free(self->webhook_secret);
        self->webhook_secret = g_value_dup_string(value);
        break;
    case PROP_ACCESS_TOKEN:
        g_free(self->access_token);
        self->access_token = g_value_dup_string(value);
        break;
    case PROP_WEBHOOK_PATH:
        g_free(self->webhook_path);
        self->webhook_path = g_value_dup_string(value);
        break;
    case PROP_LISTEN_PORT:
        self->listen_port = g_value_get_uint(value);
        self->port_not_chosen = FALSE;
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
pod_gitlab_module_dispose(GObject *object)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(object);

    if (self->server != NULL && self->listening)
    {
        soup_server_disconnect(self->server);
        self->listening = FALSE;
    }

    g_clear_object(&self->server);
    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_gitlab_module_parent_class)->dispose(object);
}

static void
pod_gitlab_module_finalize(GObject *object)
{
    PodGitlabModule *self = POD_GITLAB_MODULE(object);

    g_free(self->api_url);
    g_free(self->webhook_secret);
    g_free(self->access_token);
    g_free(self->webhook_path);
    g_free(self->bind_address);

    G_OBJECT_CLASS(pod_gitlab_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_gitlab_module_class_init(PodGitlabModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_gitlab_module_get_property;
    obj_class->set_property = pod_gitlab_module_set_property;
    obj_class->dispose      = pod_gitlab_module_dispose;
    obj_class->finalize     = pod_gitlab_module_finalize;

    mod_class->get_name           = pod_gitlab_module_get_name;
    mod_class->get_description    = pod_gitlab_module_get_description;
    mod_class->get_config_example = pod_gitlab_module_get_config_example;
    mod_class->get_help           = pod_gitlab_module_get_help;
    mod_class->activate           = pod_gitlab_module_activate;
    mod_class->deactivate         = pod_gitlab_module_deactivate;
    mod_class->configure          = pod_gitlab_module_configure_impl;
    mod_class->create_instance    = pod_gitlab_module_create_instance;

    props[PROP_API_URL] =
        g_param_spec_string("api-url", "API URL",
                            "GitLab instance URL",
                            "https://gitlab.com",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_SECRET] =
        g_param_spec_string("webhook-secret", "Webhook Secret",
                            "X-Gitlab-Token value for webhook verification",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ACCESS_TOKEN] =
        g_param_spec_string("access-token", "Access Token",
                            "Personal or project access token for API calls",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WEBHOOK_PATH] =
        g_param_spec_string("webhook-path", "Webhook Path",
                            "URL path for the webhook endpoint",
                            "/gitlab",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LISTEN_PORT] =
        g_param_spec_uint("listen-port", "Listen Port",
                          "TCP port for the webhook HTTP listener",
                          0, 65535, 0,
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
pod_gitlab_module_init(PodGitlabModule *self)
{
    self->api_url        = g_strdup("https://gitlab.com");
    self->webhook_secret = NULL;
    self->access_token   = NULL;
    self->webhook_path   = g_strdup("/gitlab");
    self->listen_port    = 0;
    self->bind_address   = NULL;
    self->server         = NULL;
    self->session        = NULL;
    self->listening      = FALSE;
}

/* --- Public API --- */

PodGitlabModule *
pod_gitlab_module_new(void)
{
    return g_object_new(POD_TYPE_GITLAB_MODULE, NULL);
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
    return POD_TYPE_GITLAB_MODULE;
}
