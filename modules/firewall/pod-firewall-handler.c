/*
 * pod-firewall-handler.c - Firewall PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handler actions via `nft` (nftables).  The module manages a dedicated
 * inet table named "podomation" with a named set "banned" (type ipv4_addr,
 * flags interval) and a chain that drops banned source addresses.
 */

#include <podomation.h>
#include <string.h>

#include "pod-firewall-private.h"

/* ------------------------------------------------------------------ */
/* Supported handlers                                                 */
/* ------------------------------------------------------------------ */

static const gchar *const supported_handlers[] = {
    "ban",
    "unban",
    "block_port",
    "allow_port",
    "list",
    "flush",
    NULL
};

/* ------------------------------------------------------------------ */
/* Shell-out helpers                                                  */
/* ------------------------------------------------------------------ */

/*
 * firewall_run:
 * @argv: NULL-terminated argv array (first element is the program)
 *
 * Spawn the program, wait for it to exit, and return TRUE if it exited
 * with status 0.  Both stdout and stderr are silenced.
 */
static gboolean
firewall_run(const gchar *const *argv)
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
 * firewall_capture:
 * @argv: NULL-terminated argv array
 *
 * Like firewall_run() but captures stdout and returns it as a newly
 * allocated string (caller must g_free).  Returns NULL on error.
 */
static gchar *
firewall_capture(const gchar *const *argv)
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

/*
 * firewall_ensure:
 *
 * Idempotently create the podomation inet table, the "banned" set, an
 * input chain hooked at priority -10, and a rule that drops packets whose
 * source address appears in the banned set.
 *
 * Each nft sub-command is issued as a separate exec (no shell involved).
 * Failures are intentionally ignored -- the objects may already exist.
 */
static void
firewall_ensure(void)
{
    /* nft add table inet podomation */
    {
        const gchar *argv[] = {
            "nft", "add", "table", "inet", "podomation", NULL
        };
        firewall_run(argv);
    }

    /* nft add set inet podomation banned { type ipv4_addr; flags interval; } */
    {
        const gchar *argv[] = {
            "nft", "add", "set", "inet", "podomation", "banned",
            "{ type ipv4_addr; flags interval; }",
            NULL
        };
        firewall_run(argv);
    }

    /* nft add chain inet podomation input { type filter hook input priority -10; } */
    {
        const gchar *argv[] = {
            "nft", "add", "chain", "inet", "podomation", "input",
            "{ type filter hook input priority -10; }",
            NULL
        };
        firewall_run(argv);
    }

    /* nft add rule inet podomation input ip saddr @banned drop */
    {
        const gchar *argv[] = {
            "nft", "add", "rule", "inet", "podomation", "input",
            "ip", "saddr", "@banned", "drop",
            NULL
        };
        firewall_run(argv);
    }
}

/* ------------------------------------------------------------------ */
/* Helpers for extracting string params                               */
/* ------------------------------------------------------------------ */

static gchar *
firewall_string_arg(GVariant *params, gsize index)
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

static GVariant *
firewall_ok(void)
{
    GVariantBuilder rb;
    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "ok", g_variant_new_string("true"));
    return g_variant_ref_sink(g_variant_builder_end(&rb));
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface implementation                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_firewall_module_handle_event(PodEventHandler  *handler,
                                 const gchar      *event_name,
                                 GVariant         *event_data,
                                 GVariant         *params,
                                 GVariant        **result)
{
    (void)handler;
    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    /* ---- ban ---- */
    if (g_strcmp0(event_name, "ban") == 0)
    {
        gchar *ip = firewall_string_arg(params, 0);
        gchar *set_elem;
        const gchar *argv[8];
        gboolean ok;

        if (ip == NULL || ip[0] == '\0')
        {
            g_warning("Firewall: ban requires an ip argument");
            g_free(ip);
            return FALSE;
        }

        firewall_ensure();

        set_elem = g_strdup_printf("{ %s }", ip);
        argv[0] = "nft"; argv[1] = "add"; argv[2] = "element";
        argv[3] = "inet"; argv[4] = "podomation"; argv[5] = "banned";
        argv[6] = set_elem; argv[7] = NULL;
        ok = firewall_run(argv);
        g_free(set_elem);
        g_free(ip);

        if (!ok)
        {
            g_warning("Firewall: ban failed");
            return FALSE;
        }
        if (result != NULL)
            *result = firewall_ok();
        return TRUE;
    }

    /* ---- unban ---- */
    if (g_strcmp0(event_name, "unban") == 0)
    {
        gchar *ip = firewall_string_arg(params, 0);
        gchar *set_elem;
        const gchar *argv[8];
        gboolean ok;

        if (ip == NULL || ip[0] == '\0')
        {
            g_warning("Firewall: unban requires an ip argument");
            g_free(ip);
            return FALSE;
        }

        set_elem = g_strdup_printf("{ %s }", ip);
        argv[0] = "nft"; argv[1] = "delete"; argv[2] = "element";
        argv[3] = "inet"; argv[4] = "podomation"; argv[5] = "banned";
        argv[6] = set_elem; argv[7] = NULL;
        ok = firewall_run(argv);
        g_free(set_elem);
        g_free(ip);

        if (!ok)
        {
            g_warning("Firewall: unban failed");
            return FALSE;
        }
        if (result != NULL)
            *result = firewall_ok();
        return TRUE;
    }

    /* ---- block_port ---- */
    if (g_strcmp0(event_name, "block_port") == 0)
    {
        gchar *port  = firewall_string_arg(params, 0);
        gchar *proto = firewall_string_arg(params, 1);
        const gchar *proto_str;
        const gchar *argv[11];
        gboolean ok;

        if (port == NULL || port[0] == '\0')
        {
            g_warning("Firewall: block_port requires a port argument");
            g_free(port);
            g_free(proto);
            return FALSE;
        }

        proto_str = (proto != NULL && proto[0] != '\0') ? proto : "tcp";

        firewall_ensure();

        argv[0] = "nft"; argv[1] = "add"; argv[2] = "rule";
        argv[3] = "inet"; argv[4] = "podomation"; argv[5] = "input";
        argv[6] = proto_str; argv[7] = "dport"; argv[8] = port;
        argv[9] = "drop"; argv[10] = NULL;
        ok = firewall_run(argv);
        g_free(port);
        g_free(proto);

        if (!ok)
        {
            g_warning("Firewall: block_port failed");
            return FALSE;
        }
        if (result != NULL)
            *result = firewall_ok();
        return TRUE;
    }

    /* ---- allow_port ---- */
    if (g_strcmp0(event_name, "allow_port") == 0)
    {
        gchar *port  = firewall_string_arg(params, 0);
        gchar *proto = firewall_string_arg(params, 1);
        const gchar *proto_str;
        const gchar *argv[11];
        gboolean ok;

        if (port == NULL || port[0] == '\0')
        {
            g_warning("Firewall: allow_port requires a port argument");
            g_free(port);
            g_free(proto);
            return FALSE;
        }

        proto_str = (proto != NULL && proto[0] != '\0') ? proto : "tcp";

        firewall_ensure();

        argv[0] = "nft"; argv[1] = "add"; argv[2] = "rule";
        argv[3] = "inet"; argv[4] = "podomation"; argv[5] = "input";
        argv[6] = proto_str; argv[7] = "dport"; argv[8] = port;
        argv[9] = "accept"; argv[10] = NULL;
        ok = firewall_run(argv);
        g_free(port);
        g_free(proto);

        if (!ok)
        {
            g_warning("Firewall: allow_port failed");
            return FALSE;
        }
        if (result != NULL)
            *result = firewall_ok();
        return TRUE;
    }

    /* ---- list ---- */
    if (g_strcmp0(event_name, "list") == 0)
    {
        const gchar *argv[] = {
            "nft", "list", "table", "inet", "podomation", NULL
        };
        gchar *out = firewall_capture(argv);

        if (result != NULL)
        {
            GVariantBuilder rb;
            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "table",
                                  g_variant_new_string(out != NULL ? out : ""));
            *result = g_variant_ref_sink(g_variant_builder_end(&rb));
        }
        g_free(out);
        return TRUE;
    }

    /* ---- flush ---- */
    if (g_strcmp0(event_name, "flush") == 0)
    {
        const gchar *argv[] = {
            "nft", "flush", "table", "inet", "podomation", NULL
        };
        gboolean ok = firewall_run(argv);

        if (!ok)
        {
            g_warning("Firewall: flush failed");
            return FALSE;
        }
        if (result != NULL)
            *result = firewall_ok();
        return TRUE;
    }

    g_warning("Firewall: unsupported handler event '%s'", event_name);
    return FALSE;
}

static const gchar *const *
pod_firewall_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return supported_handlers;
}

static const PodHandlerParamInfo *
pod_firewall_module_get_handler_params(PodEventHandler *self,
                                       const gchar     *handler_name,
                                       guint           *n_params)
{
    static const PodHandlerParamInfo ban_params[] = {
        { "ip", "string", "IPv4 address or CIDR range to ban", TRUE }
    };
    static const PodHandlerParamInfo unban_params[] = {
        { "ip", "string", "IPv4 address or CIDR range to unban", TRUE }
    };
    static const PodHandlerParamInfo port_params[] = {
        { "port",  "string", "Port number",                          TRUE  },
        { "proto", "string", "Protocol: \"tcp\" (default) or \"udp\"", FALSE }
    };

    (void)self;

    if (g_strcmp0(handler_name, "ban") == 0)
    {
        *n_params = G_N_ELEMENTS(ban_params);
        return ban_params;
    }
    if (g_strcmp0(handler_name, "unban") == 0)
    {
        *n_params = G_N_ELEMENTS(unban_params);
        return unban_params;
    }
    if (g_strcmp0(handler_name, "block_port") == 0 ||
        g_strcmp0(handler_name, "allow_port") == 0)
    {
        *n_params = G_N_ELEMENTS(port_params);
        return port_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_firewall_module_get_handler_return_fields(PodEventHandler *self,
                                              const gchar     *handler_name,
                                              guint           *n_fields)
{
    static const PodHandlerReturnInfo list_fields[] = {
        { "table", "string", "Full nft table listing" }
    };
    static const PodHandlerReturnInfo ok_fields[] = {
        { "ok", "string", "\"true\" on success" }
    };

    (void)self;

    if (g_strcmp0(handler_name, "list") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_fields);
        return list_fields;
    }

    *n_fields = G_N_ELEMENTS(ok_fields);
    return ok_fields;
}

void
pod_firewall_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_firewall_module_handle_event;
    iface->get_supported_handlers    = pod_firewall_module_get_supported_handlers;
    iface->get_handler_params        = pod_firewall_module_get_handler_params;
    iface->get_handler_return_fields = pod_firewall_module_get_handler_return_fields;
}
