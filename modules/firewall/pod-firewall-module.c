/*
 * pod-firewall-module.c - Firewall handler module: GObject boilerplate + vtable
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Manages an inet table named "podomation" in nftables (nft).
 * Handler logic: pod-firewall-handler.c
 */

#include <podomation.h>

#include "pod-firewall-private.h"

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodFirewallModule, pod_firewall_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_firewall_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* PodModule vtable                                                   */
/* ------------------------------------------------------------------ */

static const gchar *
pod_firewall_module_get_name(PodModule *module)
{
    (void)module;
    return "firewall";
}

static const gchar *
pod_firewall_module_get_description(PodModule *module)
{
    (void)module;
    return "nftables firewall handler: ban/unban IPs, block/allow ports, "
           "list and flush the podomation table";
}

static const gchar *
pod_firewall_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  firewall:\n"
        "    enabled: true\n";
}

static const gchar *
pod_firewall_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  firewall:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new()   Create a firewall handler (no arguments)\n"
        "\n"
        "BACKEND\n"
        "  All operations shell out to `nft` (nftables).  The module manages\n"
        "  a dedicated inet table named \"podomation\" with a named set \"banned\"\n"
        "  (type ipv4_addr, flags interval) and a drop chain for banned sources.\n"
        "  The table and its objects are created on first use (ban/block_port/\n"
        "  allow_port); they are NOT created at module activation time.\n"
        "\n"
        "HANDLERS\n"
        "  ban              Add an IP to the banned set\n"
        "    Params: ip (string, required): IPv4 address or CIDR range\n"
        "\n"
        "  unban            Remove an IP from the banned set\n"
        "    Params: ip (string, required): IPv4 address or CIDR range\n"
        "\n"
        "  block_port       Drop all incoming traffic on a port\n"
        "    Params: port (string, required): port number\n"
        "            proto (string, optional): \"tcp\" (default) or \"udp\"\n"
        "\n"
        "  allow_port       Accept all incoming traffic on a port\n"
        "    Params: port (string, required): port number\n"
        "            proto (string, optional): \"tcp\" (default) or \"udp\"\n"
        "\n"
        "  list             Print the full podomation table to a result string\n"
        "    Returns: {table: string}\n"
        "\n"
        "  flush            Flush (clear) all rules in the podomation table\n"
        "\n"
        "  All mutating handlers return: {ok: \"true\"} on success.\n"
        "\n"
        "EXAMPLES\n"
        "  pod fw  = firewall->new();\n"
        "  pod auth = auth->new();\n"
        "\n"
        "  /* Ban an IP when SSH login fails */\n"
        "  auth->on_failed_login\n"
        "      where event->ip != \"\" && event->verified == \"true\"\n"
        "      => firewall->ban(\"{event->ip}\");\n"
        "\n"
        "  /* Block an outbound attempt every midnight */\n"
        "  pod night = cron->new(\"0 0 * * *\");\n"
        "  night->on_tick => firewall->block_port(\"4444\", \"tcp\");\n"
        "\n"
        "NOTES\n"
        "  - Requires root (or CAP_NET_ADMIN) and nftables installed.\n"
        "  - ban, unban, block_port, allow_port, flush modify live nftables\n"
        "    rules and should only be used in a privileged context.\n"
        "  - The module manages only its own \"podomation\" table and will\n"
        "    not touch any other tables in the system ruleset.\n";
}

static gboolean
pod_firewall_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_firewall_module_deactivate(PodModule *module)
{
    (void)module;
}

static void
pod_firewall_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

/* ------------------------------------------------------------------ */
/* GObject class / instance init                                      */
/* ------------------------------------------------------------------ */

static void
pod_firewall_module_class_init(PodFirewallModuleClass *klass)
{
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    module_class->get_name           = pod_firewall_module_get_name;
    module_class->get_description    = pod_firewall_module_get_description;
    module_class->get_config_example = pod_firewall_module_get_config_example;
    module_class->get_help           = pod_firewall_module_get_help;
    module_class->activate           = pod_firewall_module_activate;
    module_class->deactivate         = pod_firewall_module_deactivate;
    module_class->configure          = pod_firewall_module_configure;
}

static void
pod_firewall_module_init(PodFirewallModule *self)
{
    (void)self;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                  */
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
    return POD_TYPE_FIREWALL_MODULE;
}
