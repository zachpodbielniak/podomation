/*
 * pod-auth-module.c - Auth module: GObject boilerplate + vtable
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tails `journalctl -f -o cat -n 0` and emits authentication events
 * (login, failed login, sudo, session open/close) parsed from journal lines.
 *
 * Source logic: pod-auth-source.c
 */

#include <podomation.h>

#include "pod-auth-private.h"

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodAuthModule, pod_auth_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_auth_module_event_source_init))

static const gchar *
pod_auth_module_get_name(PodModule *module)
{
    (void)module;
    return "auth";
}

static const gchar *
pod_auth_module_get_description(PodModule *module)
{
    (void)module;
    return "System authentication event source "
           "(login, sudo, session open/close via journalctl)";
}

static const gchar *
pod_auth_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  auth:\n"
        "    enabled: true\n";
}

static const gchar *
pod_auth_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  auth:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new()   Create an auth source (no arguments)\n"
        "\n"
        "BACKEND\n"
        "  Spawns `journalctl -f -o cat -n 0` as a subprocess and reads lines\n"
        "  asynchronously. Each line is classified on a worker thread by how\n"
        "  it begins, and matched lines become events. Of a line past 64 KiB\n"
        "  only the beginning is read. Requires read access to the systemd\n"
        "  journal (the invoking user must be in the `systemd-journal` group\n"
        "  or be root on some distributions).\n"
        "  If journalctl cannot be spawned the source degrades gracefully\n"
        "  (logs a g_message) and the pod remains idle.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_login          Successful SSH login (password/publickey/pam)\n"
        "    Data: user, ip\n"
        "  on_failed_login   Failed SSH authentication attempt\n"
        "    Data: user, ip\n"
        "  on_sudo           A user ran a command via sudo\n"
        "    Data: user, command\n"
        "  on_session_open   PAM session opened for a user\n"
        "    Data: user\n"
        "  on_session_close  PAM session closed for a user\n"
        "    Data: user\n"
        "\n"
        "  All events also carry: service (sshd/sudo/pam), message (raw line).\n"
        "\n"
        "HANDLERS\n"
        "  (none -- use ntfy/firewall/log to respond to auth events)\n"
        "\n"
        "EXAMPLES\n"
        "  pod a = auth->new();\n"
        "\n"
        "  /* Alert on failed logins from a suspicious IP range */\n"
        "  a->on_failed_login\n"
        "      where event->ip =~ \"^10\\.0\\.1\\.\"\n"
        "      => ntfy->publish(\"Failed login {event->user} from {event->ip}\");\n"
        "\n"
        "  /* Log all successful logins */\n"
        "  a->on_login\n"
        "      => log->write_info(\"login {event->user} from {event->ip}\");\n"
        "\n"
        "  /* Audit sudo usage */\n"
        "  a->on_sudo\n"
        "      => log->write_warning(\"sudo {event->user}: {event->command}\");\n"
        "\n"
        "NOTES\n"
        "  - Patterns are PCRE via GRegex; use =~ guards for IP filtering.\n"
        "  - Anybody who may log can write a line that looks like one of these\n"
        "    programs' own, with logger(1) for instance.\n"
        "  - The `message` field always carries the raw journal line.\n"
        "  - Unused data fields (e.g. ip on on_sudo) are set to empty string.\n"
        "  - ip on on_failed_login is empty when the name that was tried is\n"
        "    unknown and more than one address in the line could be the real\n"
        "    one. Leave out the empty one before blocking an address.\n"
        "  - Journal read access: add user to the `systemd-journal` group.\n";
}

static gboolean
pod_auth_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_auth_module_deactivate(PodModule *module)
{
    PodAuthModule *self = POD_AUTH_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_auth_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static void
pod_auth_module_dispose(GObject *object)
{
    PodAuthModule *self = POD_AUTH_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    G_OBJECT_CLASS(pod_auth_module_parent_class)->dispose(object);
}

static void
pod_auth_module_class_init(PodAuthModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose = pod_auth_module_dispose;

    module_class->get_name           = pod_auth_module_get_name;
    module_class->get_description    = pod_auth_module_get_description;
    module_class->get_config_example = pod_auth_module_get_config_example;
    module_class->get_help           = pod_auth_module_get_help;
    module_class->activate           = pod_auth_module_activate;
    module_class->deactivate         = pod_auth_module_deactivate;
    module_class->configure          = pod_auth_module_configure;
}

static void
pod_auth_module_init(PodAuthModule *self)
{
    self->monitoring = FALSE;
    self->context    = NULL;
    self->proc       = NULL;
    self->cancel     = NULL;
    self->reader     = NULL;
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
    return POD_TYPE_AUTH_MODULE;
}
