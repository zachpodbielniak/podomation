/*
 * pod-acme-handler.c - ACME PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handlers: issue, renew, revoke (shell out to the ACME client),
 *           get_expiry (openssl x509 read-only query).
 */

#include <podomation.h>
#include <string.h>

#include "pod-acme-private.h"

static const gchar *const supported_handlers[] = {
    "issue",
    "renew",
    "revoke",
    "get_expiry",
    NULL
};

/* ------------------------------------------------------------------ */
/* Utility: extract a string argument from the handler params variant */
/* ------------------------------------------------------------------ */

static gchar *
acme_string_arg(GVariant *params, gsize index)
{
    gchar *result = NULL;
    if (params != NULL &&
        g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(params) > index)
    {
        GVariant *v = g_variant_get_child_value(params, index);
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
            result = g_variant_dup_string(v, NULL);
        g_variant_unref(v);
    }
    return result;
}

/* ------------------------------------------------------------------ */
/* Shell-out helpers                                                  */
/* ------------------------------------------------------------------ */

/*
 * acme_run - run a command and wait for it to exit successfully.
 * Returns TRUE on exit status 0, FALSE otherwise.
 */
static gboolean
acme_run(const gchar *const *argv)
{
    GSubprocess *p;
    gboolean     ok;

    p = g_subprocess_newv(argv,
                          G_SUBPROCESS_FLAGS_STDOUT_SILENCE |
                          G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                          NULL);
    if (p == NULL)
        return FALSE;

    ok = g_subprocess_wait_check(p, NULL, NULL);
    g_object_unref(p);
    return ok;
}

/*
 * acme_capture - run a command and capture its stdout as a string.
 * The caller owns the returned string (g_free it).
 * Returns NULL on error or if the process cannot be spawned.
 */
static gchar *
acme_capture(const gchar *const *argv)
{
    GSubprocess *proc;
    gchar       *out = NULL;

    proc = g_subprocess_newv(argv,
                             G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                             G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                             NULL);
    if (proc == NULL)
        return NULL;

    if (!g_subprocess_communicate_utf8(proc, NULL, NULL, &out, NULL, NULL))
    {
        g_object_unref(proc);
        g_free(out);
        return NULL;
    }

    g_object_unref(proc);
    return out;
}

/* ------------------------------------------------------------------ */
/* Result helpers                                                     */
/* ------------------------------------------------------------------ */

static GVariant *
acme_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

/* ------------------------------------------------------------------ */
/* Handler dispatch                                                   */
/* ------------------------------------------------------------------ */

static gboolean
pod_acme_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodAcmeModule *self = POD_ACME_MODULE(handler);

    (void)event_data;
    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* -------------------------------------------------------------- */
    /* issue: acme_client --issue -d <domain> --standalone            */
    /* -------------------------------------------------------------- */
    if (g_strcmp0(event_name, "issue") == 0)
    {
        gchar       *domain = acme_string_arg(params, 0);
        const gchar *argv[6];
        gboolean     ok;

        if (domain == NULL || domain[0] == '\0')
        {
            g_warning("Acme: issue requires a domain");
            g_free(domain);
            return FALSE;
        }

        argv[0] = self->client;
        argv[1] = "--issue";
        argv[2] = "-d";
        argv[3] = domain;
        argv[4] = "--standalone";
        argv[5] = NULL;

        ok = acme_run(argv);
        g_free(domain);

        if (!ok)
        {
            g_warning("Acme: issue failed");
            return FALSE;
        }
        if (result != NULL)
            *result = acme_ok();
        return TRUE;
    }

    /* -------------------------------------------------------------- */
    /* renew: with domain -> --renew -d <domain>                      */
    /*        without    -> --renew-all                               */
    /* -------------------------------------------------------------- */
    if (g_strcmp0(event_name, "renew") == 0)
    {
        gchar       *domain = acme_string_arg(params, 0);
        const gchar *argv[5];
        gboolean     ok;

        if (domain != NULL && domain[0] != '\0')
        {
            argv[0] = self->client;
            argv[1] = "--renew";
            argv[2] = "-d";
            argv[3] = domain;
            argv[4] = NULL;
        }
        else
        {
            argv[0] = self->client;
            argv[1] = "--renew-all";
            argv[2] = NULL;
        }

        ok = acme_run(argv);
        g_free(domain);

        if (!ok)
        {
            g_warning("Acme: renew failed");
            return FALSE;
        }
        if (result != NULL)
            *result = acme_ok();
        return TRUE;
    }

    /* -------------------------------------------------------------- */
    /* revoke: acme_client --revoke -d <domain>                       */
    /* -------------------------------------------------------------- */
    if (g_strcmp0(event_name, "revoke") == 0)
    {
        gchar       *domain = acme_string_arg(params, 0);
        const gchar *argv[5];
        gboolean     ok;

        if (domain == NULL || domain[0] == '\0')
        {
            g_warning("Acme: revoke requires a domain");
            g_free(domain);
            return FALSE;
        }

        argv[0] = self->client;
        argv[1] = "--revoke";
        argv[2] = "-d";
        argv[3] = domain;
        argv[4] = NULL;

        ok = acme_run(argv);
        g_free(domain);

        if (!ok)
        {
            g_warning("Acme: revoke failed");
            return FALSE;
        }
        if (result != NULL)
            *result = acme_ok();
        return TRUE;
    }

    /* -------------------------------------------------------------- */
    /* get_expiry: openssl x509 -enddate -noout -in <cert_path>       */
    /* -------------------------------------------------------------- */
    if (g_strcmp0(event_name, "get_expiry") == 0)
    {
        gchar           *cert_path = acme_string_arg(params, 0);
        const gchar     *ssl_argv[7];
        gchar           *output    = NULL;
        const gchar     *p;
        gchar           *not_after = NULL;
        GVariantBuilder  rb;

        if (cert_path == NULL || cert_path[0] == '\0')
        {
            g_warning("Acme: get_expiry requires cert_path");
            g_free(cert_path);
            return FALSE;
        }

        ssl_argv[0] = "openssl";
        ssl_argv[1] = "x509";
        ssl_argv[2] = "-enddate";
        ssl_argv[3] = "-noout";
        ssl_argv[4] = "-in";
        ssl_argv[5] = cert_path;
        ssl_argv[6] = NULL;

        output = acme_capture(ssl_argv);

        if (output == NULL)
        {
            g_warning("Acme: get_expiry: openssl failed or cert not found: %s",
                      cert_path);
            g_free(cert_path);
            return FALSE;
        }

        /*
         * openssl prints: notAfter=<date>
         * Extract the date portion after the '=' sign.
         * If the output does not contain notAfter= the file is missing or
         * openssl could not parse it.
         */
        p = strstr(output, "notAfter=");
        if (p == NULL)
        {
            g_warning("Acme: get_expiry: openssl could not read cert: %s",
                      cert_path);
            g_free(output);
            g_free(cert_path);
            return FALSE;
        }
        p += strlen("notAfter=");

        /* Strip trailing whitespace */
        not_after = g_strdup(p);
        g_strstrip(not_after);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "cert_path",
                              g_variant_new_string(cert_path));
        g_variant_builder_add(&rb, "{sv}", "not_after",
                              g_variant_new_string(not_after));
        g_variant_builder_add(&rb, "{sv}", "ok",
                              g_variant_new_string("true"));

        g_free(not_after);
        g_free(output);
        g_free(cert_path);

        if (result != NULL)
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        return TRUE;
    }

    g_warning("Acme: unsupported handler event '%s'", event_name);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Introspection                                                      */
/* ------------------------------------------------------------------ */

static const gchar *const *
pod_acme_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_acme_module_get_handler_params(PodEventHandler *self,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    static const PodHandlerParamInfo domain_params[] = {
        { "domain", "string", "Domain name to operate on", TRUE }
    };
    static const PodHandlerParamInfo renew_params[] = {
        { "domain", "string", "Domain to renew (omit to renew all)", FALSE }
    };
    static const PodHandlerParamInfo expiry_params[] = {
        { "cert_path", "string", "Path to the PEM certificate file", TRUE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "issue") == 0 ||
        g_strcmp0(handler_name, "revoke") == 0)
    {
        *n_params = G_N_ELEMENTS(domain_params);
        return domain_params;
    }
    if (g_strcmp0(handler_name, "renew") == 0)
    {
        *n_params = G_N_ELEMENTS(renew_params);
        return renew_params;
    }
    if (g_strcmp0(handler_name, "get_expiry") == 0)
    {
        *n_params = G_N_ELEMENTS(expiry_params);
        return expiry_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_acme_module_get_handler_return_fields(PodEventHandler *self,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    static const PodHandlerReturnInfo expiry_fields[] = {
        { "cert_path",  "string", "Path to the certificate file" },
        { "not_after",  "string", "Raw expiry date string from openssl" },
        { "ok",         "string", "\"true\" on success" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "get_expiry") == 0)
    {
        *n_fields = G_N_ELEMENTS(expiry_fields);
        return expiry_fields;
    }
    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

/* ------------------------------------------------------------------ */
/* Interface init                                                     */
/* ------------------------------------------------------------------ */

void
pod_acme_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_acme_module_handle_event;
    iface->get_supported_handlers    = pod_acme_module_get_supported_handlers;
    iface->get_handler_params        = pod_acme_module_get_handler_params;
    iface->get_handler_return_fields = pod_acme_module_get_handler_return_fields;
}
