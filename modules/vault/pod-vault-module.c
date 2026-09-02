/*
 * pod-vault-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-vault-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_ADDRESS,
    PROP_TOKEN,
    PROP_ROLE_ID,
    PROP_SECRET_ID,
    PROP_AUTH_METHOD,
    PROP_NAMESPACE,
    PROP_AUTO_RENEW,
    PROP_LEASE_WATCH_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodVaultModule, pod_vault_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_vault_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_vault_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_vault_module_get_name(PodModule *module)
{
    (void)module;
    return "vault";
}

static const gchar *
pod_vault_module_get_description(PodModule *module)
{
    (void)module;
    return "HashiCorp Vault secret source and REST API handler";
}

static const gchar *
pod_vault_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  vault:\n"
        "    enabled: true\n"
        "    address: \"http://127.0.0.1:8200\"\n"
        "    token: \"\"                    # Vault token (auth_method: token)\n"
        "    role_id: \"\"                  # AppRole role ID (auth_method: approle)\n"
        "    secret_id: \"\"               # AppRole secret ID (auth_method: approle)\n"
        "    auth_method: \"token\"         # \"token\" or \"approle\"\n"
        "    namespace: \"\"               # Enterprise namespace (optional)\n"
        "    auto_renew: true\n"
        "    lease_watch_interval_s: 60   # Poll interval for token/lease checks\n";
}

static const gchar *
pod_vault_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  vault:\n"
        "    enabled: true\n"
        "    address: \"http://127.0.0.1:8200\"  # Vault server address\n"
        "    token: \"hvs.xxxxx\"                 # Root/service token (auth_method: token)\n"
        "    role_id: \"\"                         # AppRole role ID (auth_method: approle)\n"
        "    secret_id: \"\"                      # AppRole secret ID (auth_method: approle)\n"
        "    auth_method: \"token\"               # Authentication method\n"
        "    namespace: \"\"                      # Enterprise namespace (optional)\n"
        "    auto_renew: true                    # Automatically renew expiring tokens\n"
        "    lease_watch_interval_s: 60          # Seconds between token/lease checks\n"
        "\n"
        "  DSL:\n"
        "    vault->config(address: \"http://127.0.0.1:8200\", token: \"hvs.xxxxx\", namespace: \"production\");\n"
        "    vault->config_from_file(\"/etc/podomation/vault.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([address[, token[, namespace]]])\n"
        "    address (string): Vault address for THIS pod\n"
        "    token (string): Vault token\n"
        "    namespace (string): Vault namespace\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod prod = vault->new(\"https://vault.prod.example.com\", \"tokP\");\n"
        "    pod dev  = vault->new(\"https://vault.dev.example.com\", \"tokD\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  vault: config, so an existing setup that configures everything\n"
        "  in YAML and writes vault->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source - periodic polling)\n"
        "  on_token_expiring    Token expires within 5 minutes\n"
        "    Data: seconds_remaining (int64), token_accessor (string)\n"
        "\n"
        "  on_token_renewed     Token was auto-renewed\n"
        "    Data: new_ttl_seconds (int64)\n"
        "\n"
        "  on_token_expired     Token expired\n"
        "    Data: message (string)\n"
        "\n"
        "  on_lease_expiring    A tracked lease is expiring\n"
        "    Data: lease_id (string), seconds_remaining (int64), path (string)\n"
        "\n"
        "  on_auth_error        Authentication failed\n"
        "    Data: error (string)\n"
        "\n"
        "HANDLERS (outbound API calls)\n"
        "  read_secret      Read secret at path. Params: path (string)\n"
        "                   Returns: {success, data (JSON string)}\n"
        "\n"
        "  write_secret     Write/create secret. Params: path (string),\n"
        "                   data (string, JSON key-value pairs)\n"
        "\n"
        "  delete_secret    Delete secret. Params: path (string)\n"
        "\n"
        "  list_secrets     List secrets at prefix. Params: path (string)\n"
        "                   Returns: {success, keys (JSON array string)}\n"
        "\n"
        "  rotate_secret    Generate new DB credentials. Params: role (string)\n"
        "                   Returns: {success, username, password, lease_id,\n"
        "                            lease_duration}\n"
        "\n"
        "  renew_token      Manually renew token. No params.\n"
        "                   Returns: {success, new_ttl (int64)}\n"
        "\n"
        "  login_approle    Authenticate with AppRole (updates internal token).\n"
        "                   No params; uses role_id/secret_id from config.\n"
        "                   Returns: {success, token (string), ttl (int64)}\n"
        "\n"
        "EXAMPLES\n"
        "  pod v = vault->new();\n"
        "  v->on_token_expiring\n"
        "    => log->write_warn(\"Vault token expires in "
        "{event->seconds_remaining}s\");\n"
        "\n"
        "  v->on_token_expiring\n"
        "    => vault->renew_token();\n"
        "\n"
        "NOTES\n"
        "  - For KV v2 secrets, use path \"secret/data/mypath\".\n"
        "  - For KV v1, use \"secret/mypath\" directly.\n"
        "  - The on_token_expiring threshold is 300 seconds (5 minutes).\n"
        "  - If auto_renew is true, the token is renewed automatically when\n"
        "    expiring; on_token_renewed is emitted on success.\n";
}

static gboolean
pod_vault_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_vault_module_deactivate(PodModule *module)
{
    PodVaultModule *self = POD_VAULT_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_vault_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodVaultModule *self;
    PodConfig      *cfg;

    if (config == NULL)
        return;

    self = POD_VAULT_MODULE(module);
    cfg = POD_CONFIG(config);

    if (cfg->modules.vault.address != NULL)
    {
        g_free(self->address);
        self->address = g_strdup(cfg->modules.vault.address);
    }

    if (cfg->modules.vault.token != NULL)
    {
        g_free(self->token);
        self->token = g_strdup(cfg->modules.vault.token);
    }

    if (cfg->modules.vault.role_id != NULL)
    {
        g_free(self->role_id);
        self->role_id = g_strdup(cfg->modules.vault.role_id);
    }

    if (cfg->modules.vault.secret_id != NULL)
    {
        g_free(self->secret_id);
        self->secret_id = g_strdup(cfg->modules.vault.secret_id);
    }

    if (cfg->modules.vault.auth_method != NULL)
    {
        g_free(self->auth_method);
        self->auth_method = g_strdup(cfg->modules.vault.auth_method);
    }

    if (cfg->modules.vault.namespace != NULL)
    {
        g_free(self->namespace);
        self->namespace = g_strdup(cfg->modules.vault.namespace);
    }

    self->auto_renew             = cfg->modules.vault.auto_renew;
    self->lease_watch_interval_s = cfg->modules.vault.lease_watch_interval_s;
}

/* --- GObject lifecycle --- */

static void
pod_vault_module_get_property(GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
    PodVaultModule *self = POD_VAULT_MODULE(object);

    switch (prop_id)
    {
    case PROP_ADDRESS:
        g_value_set_string(value, self->address);
        break;
    case PROP_TOKEN:
        g_value_set_string(value, self->token);
        break;
    case PROP_ROLE_ID:
        g_value_set_string(value, self->role_id);
        break;
    case PROP_SECRET_ID:
        g_value_set_string(value, self->secret_id);
        break;
    case PROP_AUTH_METHOD:
        g_value_set_string(value, self->auth_method);
        break;
    case PROP_NAMESPACE:
        g_value_set_string(value, self->namespace);
        break;
    case PROP_AUTO_RENEW:
        g_value_set_boolean(value, self->auto_renew);
        break;
    case PROP_LEASE_WATCH_INTERVAL:
        g_value_set_uint(value, self->lease_watch_interval_s);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_vault_module_set_property(GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
    PodVaultModule *self = POD_VAULT_MODULE(object);

    switch (prop_id)
    {
    case PROP_ADDRESS:
        g_free(self->address);
        self->address = g_value_dup_string(value);
        break;
    case PROP_TOKEN:
        g_free(self->token);
        self->token = g_value_dup_string(value);
        break;
    case PROP_ROLE_ID:
        g_free(self->role_id);
        self->role_id = g_value_dup_string(value);
        break;
    case PROP_SECRET_ID:
        g_free(self->secret_id);
        self->secret_id = g_value_dup_string(value);
        break;
    case PROP_AUTH_METHOD:
        g_free(self->auth_method);
        self->auth_method = g_value_dup_string(value);
        break;
    case PROP_NAMESPACE:
        g_free(self->namespace);
        self->namespace = g_value_dup_string(value);
        break;
    case PROP_AUTO_RENEW:
        self->auto_renew = g_value_get_boolean(value);
        break;
    case PROP_LEASE_WATCH_INTERVAL:
        self->lease_watch_interval_s = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_vault_module_dispose(GObject *object)
{
    PodVaultModule *self = POD_VAULT_MODULE(object);

    pod_source_clear(&self->watch_source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_vault_module_parent_class)->dispose(object);
}

static void
pod_vault_module_finalize(GObject *object)
{
    PodVaultModule *self = POD_VAULT_MODULE(object);

    g_free(self->address);
    g_free(self->token);
    g_free(self->role_id);
    g_free(self->secret_id);
    g_free(self->auth_method);
    g_free(self->namespace);

    G_OBJECT_CLASS(pod_vault_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `vault:` config, so an existing configuration that sets everything in
 * YAML and writes vault->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo vault_constructor_params[] = {
    {
        "address",
        "string",
        "Vault address for THIS pod. Defaults to the module-level vault: config.",
        FALSE
    },
    {
        "token",
        "string",
        "Vault token. Defaults to the module-level vault: config.",
        FALSE
    },
    {
        "namespace",
        "string",
        "Vault namespace. Defaults to the module-level vault: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_vault_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(vault_constructor_params);
    return vault_constructor_params;
}

/* Unset optional arguments arrive as empty strings when the engine pads
 * a kwargs call, so treat "" as absent. */
static const gchar *
ctor_arg(GPtrArray *args, guint index)
{
    const gchar *value;

    if (args == NULL || index >= args->len)
        return NULL;

    value = g_ptr_array_index(args, index);
    if (value == NULL || value[0] == '\0')
        return NULL;

    return value;
}

/*
 * Without this the base class default discarded the constructor
 * arguments, so every pod shared the single target named in the
 * module-level config -- one server for the whole runtime.
 */
static PodModule *
pod_vault_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodVaultModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_vault_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "address", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "token", arg, NULL);
    arg = ctor_arg(constructor_args, 2);
    if (arg != NULL)
        g_object_set(instance, "namespace", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_vault_module_class_init(PodVaultModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_vault_module_get_property;
    obj_class->set_property = pod_vault_module_set_property;
    obj_class->dispose      = pod_vault_module_dispose;
    obj_class->finalize     = pod_vault_module_finalize;

    mod_class->get_name           = pod_vault_module_get_name;
    mod_class->get_description    = pod_vault_module_get_description;
    mod_class->get_config_example = pod_vault_module_get_config_example;
    mod_class->get_help           = pod_vault_module_get_help;
    mod_class->activate           = pod_vault_module_activate;
    mod_class->deactivate         = pod_vault_module_deactivate;
    mod_class->configure          = pod_vault_module_configure_impl;
    mod_class->create_instance = pod_vault_module_create_instance;
    mod_class->get_constructor_params =
        pod_vault_module_get_constructor_params;

    props[PROP_ADDRESS] =
        g_param_spec_string("address", "Address",
                            "Vault server address",
                            "http://127.0.0.1:8200",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_TOKEN] =
        g_param_spec_string("token", "Token",
                            "Vault token for authentication",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_ROLE_ID] =
        g_param_spec_string("role-id", "Role ID",
                            "AppRole role ID",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_SECRET_ID] =
        g_param_spec_string("secret-id", "Secret ID",
                            "AppRole secret ID",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTH_METHOD] =
        g_param_spec_string("auth-method", "Auth Method",
                            "Authentication method (\"token\" or \"approle\")",
                            "token",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_NAMESPACE] =
        g_param_spec_string("namespace", "Namespace",
                            "Vault Enterprise namespace",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTO_RENEW] =
        g_param_spec_boolean("auto-renew", "Auto Renew",
                             "Automatically renew expiring tokens",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LEASE_WATCH_INTERVAL] =
        g_param_spec_uint("lease-watch-interval", "Lease Watch Interval",
                          "Seconds between token and lease expiry checks",
                          1, 3600, 60,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_vault_module_init(PodVaultModule *self)
{
    self->address               = g_strdup("http://127.0.0.1:8200");
    self->token                 = NULL;
    self->role_id               = NULL;
    self->secret_id             = NULL;
    self->auth_method           = g_strdup("token");
    self->namespace             = NULL;
    self->auto_renew            = TRUE;
    self->lease_watch_interval_s = 60;
    self->session               = NULL;
    self->watch_source        = NULL;
    self->running               = FALSE;
    self->token_expiry_unix     = 0;
}

/* --- Public API --- */

PodVaultModule *
pod_vault_module_new(void)
{
    return g_object_new(POD_TYPE_VAULT_MODULE, NULL);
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
    return POD_TYPE_VAULT_MODULE;
}
