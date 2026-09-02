/*
 * pod-acme-module.c - ACME TLS certificate management handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides the "acme" handler module which shells out to an ACME client
 * (acme.sh or certbot) to issue, renew, and revoke certificates, and uses
 * openssl to read certificate expiry dates.
 *
 * Handler logic: pod-acme-handler.c
 */

#include <podomation.h>

#include "pod-acme-private.h"

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodAcmeModule, pod_acme_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_acme_module_event_handler_init))

enum
{
    PROP_0,
    PROP_CLIENT,
    N_ACME_PROPERTIES
};

static GParamSpec *acme_properties[N_ACME_PROPERTIES] = { NULL };

/* ------------------------------------------------------------------ */
/* PodModule virtual methods                                          */
/* ------------------------------------------------------------------ */

static const gchar *
pod_acme_module_get_name(PodModule *module)
{
    (void)module;
    return "acme";
}

static const gchar *
pod_acme_module_get_description(PodModule *module)
{
    (void)module;
    return "ACME TLS certificate management: issue, renew, revoke via "
           "acme.sh or certbot; expiry checks via openssl";
}

static const gchar *
pod_acme_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  acme:\n"
        "    enabled: true\n";
}

static const gchar *
pod_acme_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  acme:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([client])   Create an acme handler\n"
        "    client (string, optional): ACME client executable to use.\n"
        "                              Default: \"acme.sh\". Use \"certbot\"\n"
        "                              for Let's Encrypt certbot.\n"
        "\n"
        "BACKEND\n"
        "  Shells out to the configured ACME client (acme.sh or certbot)\n"
        "  for certificate lifecycle operations, and to `openssl x509` for\n"
        "  expiry date inspection.\n"
        "\n"
        "HANDLERS\n"
        "  issue          Issue a new certificate for a domain\n"
        "    Params: domain (string, required)\n"
        "    Returns: ok\n"
        "  renew          Renew a certificate (or all certificates)\n"
        "    Params: domain (string, optional): if omitted, renews all\n"
        "    Returns: ok\n"
        "  revoke         Revoke a certificate for a domain\n"
        "    Params: domain (string, required)\n"
        "    Returns: ok\n"
        "  get_expiry     Read the expiry date from a certificate file\n"
        "    Params: cert_path (string, required): path to the PEM cert\n"
        "    Returns: cert_path, not_after (raw date string), ok\n"
        "\n"
        "EXAMPLES\n"
        "  pod ca = acme->new();\n"
        "  pod ca_cb = acme->new(\"certbot\");\n"
        "\n"
        "  /* Issue a new certificate */\n"
        "  http->on_post(\"/issue\") => acme->issue(\"example.com\");\n"
        "\n"
        "  /* Renew a certificate when the cert_monitor warns it is expiring */\n"
        "  pod cert = cert_monitor->new(\"example.com\", 443);\n"
        "  cert->on_expiring => acme->renew(\"example.com\");\n"
        "  cert->on_expiring => system->execute(\"systemctl reload nginx\");\n"
        "\n"
        "  /* Check expiry of a local file */\n"
        "  pod t = timer->new(86400000);\n"
        "  res exp := t->on_tick => acme->get_expiry(\"/etc/ssl/certs/my.pem\");\n"
        "  t->on_tick where exp->ok == \"true\"\n"
        "      => log->write_info(\"cert expires: {exp->not_after}\");\n"
        "\n"
        "NOTES\n"
        "  - The ACME client must be installed and on PATH (or provide the\n"
        "    full path as the client argument to new()).\n"
        "  - HTTP or DNS challenge infrastructure must already be configured\n"
        "    for the ACME client before calling issue/renew.\n"
        "  - issue, renew, and revoke make real network requests and mutate\n"
        "    certificate state. Use with care in automation.\n"
        "  - get_expiry is read-only and safe to call frequently.\n";
}

static gboolean
pod_acme_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_acme_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_acme_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_acme_module_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    const gchar *client = "acme.sh";

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = (const gchar *)g_ptr_array_index(constructor_args, 0);
        if (arg != NULL && arg[0] != '\0')
            client = arg;
    }

    return POD_MODULE(g_object_new(POD_TYPE_ACME_MODULE,
                                   "client", client,
                                   NULL));
}

static const PodConstructorParamInfo acme_constructor_params[] = {
    { "client", "string",
      "ACME client executable (\"acme.sh\" or \"certbot\"). Default: \"acme.sh\".",
      FALSE }
};

static const PodConstructorParamInfo *
pod_acme_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(acme_constructor_params);
    return acme_constructor_params;
}

/* ------------------------------------------------------------------ */
/* GObject property accessors                                         */
/* ------------------------------------------------------------------ */

static void
pod_acme_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodAcmeModule *self = POD_ACME_MODULE(object);
    switch (prop_id)
    {
    case PROP_CLIENT:
        g_value_set_string(value, self->client);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_acme_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodAcmeModule *self = POD_ACME_MODULE(object);
    switch (prop_id)
    {
    case PROP_CLIENT:
        g_free(self->client);
        self->client = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_acme_module_finalize(GObject *object)
{
    PodAcmeModule *self = POD_ACME_MODULE(object);
    g_clear_pointer(&self->client, g_free);
    G_OBJECT_CLASS(pod_acme_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class / instance init                                              */
/* ------------------------------------------------------------------ */

static void
pod_acme_module_class_init(PodAcmeModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_acme_module_get_property;
    object_class->set_property = pod_acme_module_set_property;
    object_class->finalize     = pod_acme_module_finalize;

    module_class->get_name              = pod_acme_module_get_name;
    module_class->get_description       = pod_acme_module_get_description;
    module_class->get_config_example    = pod_acme_module_get_config_example;
    module_class->get_help              = pod_acme_module_get_help;
    module_class->activate              = pod_acme_module_activate;
    module_class->deactivate            = pod_acme_module_deactivate;
    module_class->configure             = pod_acme_module_configure;
    module_class->create_instance       = pod_acme_module_create_instance;
    module_class->get_constructor_params = pod_acme_module_get_constructor_params;

    acme_properties[PROP_CLIENT] =
        g_param_spec_string("client",
                            "Client",
                            "ACME client executable (e.g. acme.sh or certbot)",
                            "acme.sh",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties(object_class, N_ACME_PROPERTIES,
                                      acme_properties);
}

static void
pod_acme_module_init(PodAcmeModule *self)
{
    self->client = g_strdup("acme.sh");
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
    return POD_TYPE_ACME_MODULE;
}
