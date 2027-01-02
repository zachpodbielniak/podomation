/*
 * pod-auth-module.c - Auth module: GObject boilerplate + vtable
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tails `journalctl -f -n 0 -o json` and emits authentication events
 * (login, failed login, sudo, session open/close) from the entries of the
 * programs that can be believed about them.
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
        "  Spawns `journalctl -f -n 0 -o json` for the syslog entries of root\n"
        "  and of sudo, su and pkexec, and reads them asynchronously. A worker\n"
        "  thread reads each entry, classifies its whole MESSAGE by how it\n"
        "  begins, and drops what its _TRANSPORT, _UID, _EXE and\n"
        "  SYSLOG_IDENTIFIER do not allow. An entry past 64 KiB is ignored.\n"
        "  The logins of `sshd -e` are not seen; its PAM sessions are.\n"
        "  Requires read access to the systemd journal\n"
        "  (the invoking user must be in the `systemd-journal` group or be\n"
        "  root on some distributions).\n"
        "  If journalctl cannot be spawned the source degrades gracefully\n"
        "  (logs a g_message) and the pod remains idle.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_login          Successful SSH login (password/publickey/pam)\n"
        "    Data: user, ip. Only from _UID 0, under sshd's name, with an _EXE\n"
        "    that is sshd's.\n"
        "  on_failed_login   Failed SSH authentication attempt\n"
        "    Data: user, ip. Only from _UID 0, under sshd's name, with an _EXE\n"
        "    that is sshd's.\n"
        "  on_sudo           A user ran, or tried to run, a command via sudo\n"
        "    Data: user, command. Only from sudo, at any _UID. It fires when\n"
        "    sudo refuses too: message has the reason. command ends where sudo\n"
        "    cuts a long entry, and is empty if none of it was in the first,\n"
        "    or if sudo reported an error: message has the text.\n"
        "  on_session_open   PAM session opened for a user\n"
        "    Data: user\n"
        "  on_session_close  PAM session closed for a user\n"
        "    Data: user\n"
        "\n"
        "  Sessions: from _UID 0, or from sudo, su or pkexec for their own.\n"
        "\n"
        "  All events also carry: service (sshd/sudo/pam), message, uid (the\n"
        "  journal's _UID, an integer) and verified (a boolean). verified is\n"
        "  true when uid is 0 and journald saw the program (_EXE), which for\n"
        "  a session of sshd's must be sshd's. uid 0 alone is not verified.\n"
        "\n"
        "HANDLERS\n"
        "  (none -- use ntfy/firewall/log to respond to auth events)\n"
        "\n"
        "EXAMPLES\n"
        "  pod a = auth->new();\n"
        "\n"
        "  /* Alert on failed logins from a suspicious IP range */\n"
        "  a->on_failed_login\n"
        "      where event->ip =~ \"^10\\\\.0\\\\.1\\\\.\"\n"
        "      => ntfy->publish(\"Failed login {event->user} from {event->ip}\");\n"
        "\n"
        "  /* Log all successful logins */\n"
        "  a->on_login\n"
        "      => log->write_info(\"login {event->user} from {event->ip}\");\n"
        "\n"
        "  /* A record of what was written, not proof of what was run */\n"
        "  a->on_sudo\n"
        "      => log->write_warning(\"sudo {event->user}: {event->command}\");\n"
        "\n"
        "  /* Leave out what anybody can write */\n"
        "  a->on_session_open\n"
        "      where event->verified == \"true\"\n"
        "      => ntfy->publish(\"session opened for {event->user}\");\n"
        "\n"
        "NOTES\n"
        "  - Patterns are PCRE via GRegex; use =~ guards for IP filtering.\n"
        "  - An entry of a non-root process is ignored, except what sudo, su\n"
        "    and pkexec write as their caller. Such an event has verified\n"
        "    false, and so has a session of uid 0 without _EXE, or of sshd's\n"
        "    from another program. Nothing in such an event has to be true.\n"
        "    Use it for a log or a note, not for a ban, a command or a page.\n"
        "    event->uid does not tell a real one, because a user can make his\n"
        "    own program appear at the path of sudo.\n"
        "  - Sessions can still be made up: by any command that a user may\n"
        "    run as root by sudo and that prints text of his, by a root\n"
        "    script that hands foreign text to logger, and by a syslog relay\n"
        "    that runs as root. If the program still runs when journald looks,\n"
        "    verified is true, except for the service sshd.\n"
        "  - Not seen: logins without _EXE, and wrong keyboard-interactive\n"
        "    answers before the fourth of a connection. Set\n"
        "    KbdInteractiveAuthentication no where it is not needed.\n"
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
