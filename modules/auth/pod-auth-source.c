/*
 * pod-auth-source.c - Auth PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Spawns `journalctl -f -o cat -n 0`, reads lines asynchronously, classifies
 * each line with GRegex, and emits authentication events.
 */

#include <podomation.h>
#include <string.h>

#include "pod-auth-private.h"

static const gchar *const supported_events[] = {
    "on_login",
    "on_failed_login",
    "on_sudo",
    "on_session_open",
    "on_session_close",
    NULL
};

/* ------------------------------------------------------------------ */
/* Line classifier                                                    */
/* ------------------------------------------------------------------ */

/*
 * auth_find_sudo:
 * @line:    a line with "COMMAND=" in it
 * @user:    (out): who ran it, caller frees
 * @command: (out): what was run, caller frees
 *
 * Finds "user : ... COMMAND=command": the first word with a colon behind
 * it, and what follows the last "COMMAND=". One pass over the line: the
 * regular expression this was took minutes over a line of a few kilobytes
 * that anybody can write with logger(1), and dropped it afterwards.
 *
 * Returns: whether both are there
 */
static gboolean
auth_find_sudo(const gchar  *line,
               gchar       **user,
               gchar       **command)
{
    const gchar *last  = NULL;
    const gchar *start = NULL;   /* of the word being read */
    const gchar *end   = NULL;   /* of that word, in the space behind it */
    const gchar *p;

    for (p = strstr(line, "COMMAND="); p != NULL; p = strstr(p + 1, "COMMAND="))
    {
        if (p[strlen("COMMAND=")] != '\0')
            last = p;
    }

    for (p = line; last != NULL && p < last; p = g_utf8_next_char(p))
    {
        gunichar c = g_utf8_get_char(p);

        if (c == ':' && start != NULL)
        {
            *user    = g_strndup(start, (gsize)((end != NULL ? end : p) - start));
            *command = g_strdup(last + strlen("COMMAND="));
            return TRUE;
        }

        if (g_unichar_isalnum(c) || c == '_' || c == '.' || c == '-')
        {
            if (end != NULL)
                start = end = NULL;
            /* It begins with a letter; what is before that is not in it. */
            if (start == NULL && (c == '_' || (c < 0x80 && g_ascii_isalpha(c))))
                start = p;
        }
        else if (g_unichar_isspace(c))
        {
            if (start != NULL && end == NULL)
                end = p;
        }
        else
        {
            start = end = NULL;
        }
    }

    return FALSE;
}

/*
 * pod_auth_classify_line:
 * @line:       a raw journal/syslog line, in UTF-8
 * @event_name: (out): event name, caller frees; NULL on no match
 * @user:       (out): matched user, caller frees; NULL if unused
 * @ip:         (out): matched IP, caller frees; NULL if unused
 * @command:    (out): matched command, caller frees; NULL if unused
 *
 * Pure classifier: no side effects, no GObject access. It runs on the main
 * loop for every line of the journal, and anybody can write one: whatever
 * is in @line, it must take time in proportion to its length. The patterns
 * here do. Each begins with fixed words, and what repeats in it cannot run
 * over them.
 * Returns TRUE when a match is found.
 */
gboolean
pod_auth_classify_line(const gchar  *line,
                       gchar       **event_name,
                       gchar       **user,
                       gchar       **ip,
                       gchar       **command)
{
    GRegex      *re;
    GMatchInfo  *mi;
    gboolean     matched;

    if (line == NULL)
        return FALSE;

    *event_name = NULL;
    *user       = NULL;
    *ip         = NULL;
    *command    = NULL;

    /* ----- sshd: Accepted (password|publickey|keyboard-interactive/pam) ----- */
    if (strstr(line, "Accepted ") != NULL)
    {
        re = g_regex_new(
            "Accepted (?:password|publickey|keyboard-interactive/pam)"
            " for (?P<user>\\S+) from (?P<ip>\\S+)",
            0, 0, NULL);
        if (re != NULL)
        {
            matched = g_regex_match(re, line, 0, &mi);
            if (matched)
            {
                *event_name = g_strdup("on_login");
                *user       = g_match_info_fetch_named(mi, "user");
                *ip         = g_match_info_fetch_named(mi, "ip");
            }
            g_match_info_free(mi);
            g_regex_unref(re);
            if (matched)
                return TRUE;
        }
    }

    /* ----- sshd: Failed (password|publickey) ----- */
    if (strstr(line, "Failed ") != NULL && strstr(line, " from ") != NULL)
    {
        re = g_regex_new(
            "Failed (?:password|publickey) for (?:invalid user )?"
            "(?P<user>\\S+) from (?P<ip>\\S+)",
            0, 0, NULL);
        if (re != NULL)
        {
            matched = g_regex_match(re, line, 0, &mi);
            if (matched)
            {
                *event_name = g_strdup("on_failed_login");
                *user       = g_match_info_fetch_named(mi, "user");
                *ip         = g_match_info_fetch_named(mi, "ip");
            }
            g_match_info_free(mi);
            g_regex_unref(re);
            if (matched)
                return TRUE;
        }
    }

    /* ----- sudo: COMMAND= ----- */
    if (strstr(line, "COMMAND=") != NULL &&
        auth_find_sudo(line, user, command))
    {
        *event_name = g_strdup("on_sudo");
        return TRUE;
    }

    /* ----- pam: session opened ----- */
    if (strstr(line, "pam") != NULL && strstr(line, "session opened") != NULL)
    {
        re = g_regex_new(
            "session opened for user (?P<user>\\S+)",
            0, 0, NULL);
        if (re != NULL)
        {
            matched = g_regex_match(re, line, 0, &mi);
            if (matched)
            {
                *event_name = g_strdup("on_session_open");
                *user       = g_match_info_fetch_named(mi, "user");
            }
            g_match_info_free(mi);
            g_regex_unref(re);
            if (matched)
                return TRUE;
        }
    }

    /* ----- pam: session closed ----- */
    if (strstr(line, "pam") != NULL && strstr(line, "session closed") != NULL)
    {
        re = g_regex_new(
            "session closed for user (?P<user>\\S+)",
            0, 0, NULL);
        if (re != NULL)
        {
            matched = g_regex_match(re, line, 0, &mi);
            if (matched)
            {
                *event_name = g_strdup("on_session_close");
                *user       = g_match_info_fetch_named(mi, "user");
            }
            g_match_info_free(mi);
            g_regex_unref(re);
            if (matched)
                return TRUE;
        }
    }

    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Event emission                                                     */
/* ------------------------------------------------------------------ */

/*
 * pod_auth_handle_line:
 *
 * Classifies the line @logged; on a match builds an a{sv} payload and emits
 * "event-fired" on @self.
 */
static void
pod_auth_handle_line(PodAuthModule *self, const gchar *logged)
{
    g_autofree gchar *line = NULL;
    gchar           *event_name = NULL;
    gchar           *user       = NULL;
    gchar           *ip         = NULL;
    gchar           *command    = NULL;
    GVariantBuilder  b;
    GVariant        *data;
    const gchar     *service;

    /* journalctl -o cat passes on whatever bytes were logged, and no pattern
     * matches in a line with a bad one. */
    line = g_utf8_make_valid(logged, -1);

    if (!pod_auth_classify_line(line, &event_name, &user, &ip, &command))
        return;

    /* Determine the service label from the classified event (journalctl -o
     * cat strips the syslog identifier, so infer it from the event). */
    if (g_strcmp0(event_name, "on_sudo") == 0)
        service = "sudo";
    else if (g_strcmp0(event_name, "on_login") == 0 ||
             g_strcmp0(event_name, "on_failed_login") == 0)
        service = "sshd";
    else if (g_strcmp0(event_name, "on_session_open") == 0 ||
             g_strcmp0(event_name, "on_session_close") == 0)
        service = "pam";
    else
        service = "";

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "user",
                          pod_variant_new_string_lossy(user    != NULL ? user    : ""));
    g_variant_builder_add(&b, "{sv}", "ip",
                          pod_variant_new_string_lossy(ip      != NULL ? ip      : ""));
    g_variant_builder_add(&b, "{sv}", "command",
                          pod_variant_new_string_lossy(command != NULL ? command : ""));
    g_variant_builder_add(&b, "{sv}", "service",
                          pod_variant_new_string_lossy(service));
    g_variant_builder_add(&b, "{sv}", "message",
                          pod_variant_new_string_lossy(line));
    data = g_variant_ref_sink(g_variant_builder_end(&b));

    g_signal_emit_by_name(self, "event-fired", event_name, data);

    g_variant_unref(data);
    g_free(event_name);
    g_free(user);
    g_free(ip);
    g_free(command);
}

/* ------------------------------------------------------------------ */
/* Subprocess line reader                                             */
/* ------------------------------------------------------------------ */

static void auth_read_line(PodAuthModule *self);

static void
auth_line_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    PodAuthModule *self  = POD_AUTH_MODULE(user_data);
    GError        *error = NULL;
    gchar         *line;

    line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source),
                                                result, NULL, &error);
    if (error != NULL)
    {
        g_clear_error(&error);
        return;
    }
    if (line == NULL)
        return;   /* EOF: journalctl exited */

    if (self->monitoring)
        pod_auth_handle_line(self, line);
    g_free(line);

    if (self->monitoring)
        auth_read_line(self);
}

static void
auth_read_line(PodAuthModule *self)
{
    if (self->stream == NULL)
        return;
    g_data_input_stream_read_line_async(self->stream, G_PRIORITY_DEFAULT,
                                        self->cancel, auth_line_ready, self);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_auth_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodAuthModule      *self = POD_AUTH_MODULE(source);
    static const gchar *const argv[] = {
        "journalctl", "-f", "-o", "cat", "-n", "0", NULL
    };
    GInputStream *stdout_stream;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    self->proc = g_subprocess_newv(
        argv,
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
        NULL);
    if (self->proc == NULL)
    {
        g_message("Auth: `journalctl` unavailable; source idle");
        self->monitoring = TRUE;
        return TRUE;
    }

    stdout_stream    = g_subprocess_get_stdout_pipe(self->proc);
    self->cancel     = g_cancellable_new();
    self->stream     = g_data_input_stream_new(stdout_stream);
    self->monitoring = TRUE;
    auth_read_line(self);

    g_message("Auth: monitoring journal for authentication events");
    return TRUE;
}

static void
pod_auth_module_stop(PodEventSource *source)
{
    PodAuthModule *self = POD_AUTH_MODULE(source);

    if (!self->monitoring)
        return;

    self->monitoring = FALSE;

    if (self->cancel != NULL)
    {
        g_cancellable_cancel(self->cancel);
        g_clear_object(&self->cancel);
    }
    g_clear_object(&self->stream);
    if (self->proc != NULL)
    {
        g_subprocess_force_exit(self->proc);
        g_clear_object(&self->proc);
    }
    g_message("Auth: stopped monitoring");
}

static PodEventKind
pod_auth_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_AUTH;
}

static const gchar *const *
pod_auth_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return supported_events;
}

static const PodEventDataFieldInfo *
pod_auth_module_get_event_data_fields(PodEventSource *source,
                                      const gchar    *event_name,
                                      guint          *n_fields)
{
    static const PodEventDataFieldInfo fields[] = {
        { "user",    "string", "Authenticated or acting user name" },
        { "ip",      "string", "Remote IP address (empty for local events)" },
        { "command", "string", "Command executed via sudo (empty otherwise)" },
        { "service", "string", "Source service: sshd, sudo, or pam" },
        { "message", "string", "Full raw journal line" }
    };
    (void)source;
    (void)event_name;
    *n_fields = G_N_ELEMENTS(fields);
    return fields;
}

void
pod_auth_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                 = pod_auth_module_start;
    iface->stop                  = pod_auth_module_stop;
    iface->get_event_kind        = pod_auth_module_get_event_kind;
    iface->get_supported_events  = pod_auth_module_get_supported_events;
    iface->get_event_data_fields = pod_auth_module_get_event_data_fields;
}
