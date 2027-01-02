/*
 * pod-auth-source.c - Auth PodEventSource implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Spawns `journalctl -f -n 0 -o json`, reads lines asynchronously, and on a
 * worker thread reads each entry, classifies its message, decides by who
 * wrote it whether to believe it, and emits authentication events.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "core/pod-line-reader-private.h"
#include "pod-auth-private.h"

static const gchar *const supported_events[] = {
    "on_login",
    "on_failed_login",
    "on_sudo",
    "on_session_open",
    "on_session_close",
    NULL
};

/*
 * How much of an entry is read. journalctl has null for a field of 4 KiB or
 * more and writes a byte in six characters at most, so an entry with the
 * fields asked for is far from this unless one was logged many times over.
 * Of a longer one nothing is made: half an entry is no JSON. The main loop
 * only looks for the end of the line and copies up to this much of it.
 */
#define AUTH_LINE_MAX (64 * 1024)

/*
 * The programs that log as whoever runs them: they are setuid, and the
 * journal's _UID is the caller's. What they write is believed at any _UID,
 * of the PAM services listed here and, for sudo, of the commands it ran.
 * That is a weak check: a user can make his own program appear at one of
 * these paths, and _EXE then names it. So an entry that is believed only
 * for its _EXE proves nothing, and its event has "verified" FALSE.
 * The paths are where distributions have them; Ubuntu has sudo-rs in
 * /usr/lib/cargo/bin and the other sudo as sudo.ws.
 */
typedef struct
{
    const gchar *exe;
    const gchar *program;
} AuthCaller;

static const AuthCaller auth_callers[] = {
    { "/usr/bin/sudo",           "sudo" },
    { "/usr/sbin/sudo",          "sudo" },
    { "/bin/sudo",               "sudo" },
    { "/usr/local/bin/sudo",     "sudo" },
    { "/usr/bin/sudo.ws",        "sudo" },
    { "/usr/lib/cargo/bin/sudo", "sudo" },
    { "/usr/bin/su",             "su" },
    { "/bin/su",                 "su" },
    { "/usr/bin/pkexec",         "pkexec" }
};

/* The PAM services that each of them opens sessions as. */
static const struct
{
    const gchar *program;
    const gchar *service;
} auth_caller_services[] = {
    { "sudo",   "sudo" },
    { "sudo",   "sudo-i" },
    { "su",     "su" },
    { "su",     "su-l" },
    { "pkexec", "polkit-1" }
};

/* ------------------------------------------------------------------ */
/* Line classifier                                                    */
/* ------------------------------------------------------------------ */

/* Whether @c can be in a user's name, as far as it is reported. */
static gboolean
auth_is_name(gunichar c)
{
    return g_unichar_isalnum(c) || c == '_' || c == '.' || c == '-';
}

/*
 * auth_find_sudo:
 * @message: what was logged
 * @user:    (out): who ran it, caller frees
 * @command: (out): what was run, caller frees
 *
 * Takes apart what sudo writes:
 *
 *   "user : TTY=tty ; PWD=directory ; USER=target ; COMMAND=command"
 *
 * with a reason before TTY= if it refuses. Who runs sudo chooses the
 * directory and the command, and can have all of this in either. So the
 * command is everything behind the first COMMAND= that follows a USER=, and
 * may begin with a piece of the directory.
 *
 * sudo cuts what it logs at about 960 bytes and writes the rest as
 * "user : (command continued) rest", and sudo-rs as "[...] rest", each part
 * an entry of its own. A later part never makes an event, and the parts are not joined: the command ends
 * where sudo cut it. A first part of which the command is not there at all
 * still makes one, with an empty command. It is known by its TTY= or PWD=:
 * with a terminal and a long directory it can end behind "TTY=pts/0 ;".
 *
 * Returns: whether @message is that
 */
static gboolean
auth_find_sudo(const gchar  *message,
               gchar       **user,
               gchar       **command)
{
    const gchar *start;
    const gchar *end;
    const gchar *name;
    const gchar *p;

    /* One word, which sudo pads to eight columns, and a colon. */
    while (*message == ' ')
        message++;
    if (g_str_has_prefix(message, "[...]"))
        return FALSE;
    start = message;
    while (*message != '\0' && *message != ':' && !g_ascii_isspace(*message))
        message++;
    end = message;
    while (g_ascii_isspace(*message))
        message++;
    if (end == start || *message != ':')
        return FALSE;
    p = message + 1;
    while (*p == ' ')
        p++;
    if (g_str_has_prefix(p, "(command continued)"))
        return FALSE;

    p = strstr(message, "USER=");
    if (p != NULL)
        p = strstr(p, "COMMAND=");
    if (p != NULL && p[strlen("COMMAND=")] != '\0')
        *command = g_strdup(p + strlen("COMMAND="));
    else if (strstr(message, "PWD=") != NULL ||
             strstr(message, "TTY=") != NULL)
        *command = g_strdup("");
    else
        return FALSE;

    /* "DOMAIN\user" and the like are reported without what is before. */
    name = end;
    while (name > start)
    {
        p = g_utf8_prev_char(name);
        if (!auth_is_name(g_utf8_get_char(p)))
            break;
        name = p;
    }
    while (name < end && !g_ascii_isalpha(*name) && *name != '_')
        name = g_utf8_next_char(name);
    if (name == end)
        name = start;
    *user = g_strndup(name, (gsize)(end - name));
    return TRUE;
}

#define UNKNOWN_PASSWORD "Failed password for invalid user "
#define UNKNOWN_KEYBOARD \
    "Failed keyboard-interactive/pam for invalid user "
#define UNKNOWN_KEY      "Failed publickey for invalid user "

/*
 * auth_find_unknown:
 * @message: what was logged
 * @user:    (out): the name that was tried, caller frees
 * @ip:      (out): the address it came from, caller frees; %NULL if that
 *   cannot be told
 *
 * Takes apart what sshd writes of a login with a name that it does not know:
 *
 *   "Failed method for invalid user name from address port number ssh2"
 *
 * The name is there as it was sent, and may have all of this in it. The
 * address is then the last one, if the message ends with it: nothing comes
 * behind it when a password was tried, or PAM was asked for one. With a key its details can, and a
 * certificate's are free text too, which sshd itself cuts off at about a
 * kilobyte: then even the end of the line may be somebody's choice.
 *
 * Whatever does not end like that has an address only if there is no other
 * that could be it. Somebody else's is worse than none.
 *
 * Returns: whether @message is that
 */
static gboolean
auth_find_unknown(const gchar  *message,
                  gchar       **user,
                  gchar       **ip)
{
    const gchar *name;
    const gchar *from = NULL;
    const gchar *p;
    guint        addresses = 0;

    if (g_str_has_prefix(message, UNKNOWN_PASSWORD) ||
        g_str_has_prefix(message, UNKNOWN_KEYBOARD))
    {
        g_autoptr(GRegex)     re = NULL;
        g_autoptr(GMatchInfo) match = NULL;

        name = message + strlen(g_str_has_prefix(message, UNKNOWN_PASSWORD)
                                ? UNKNOWN_PASSWORD : UNKNOWN_KEYBOARD);
        re = g_regex_new("(?s)\\A(.*) from (\\S+) port \\d+ ssh2\\z",
                         0, 0, NULL);
        if (g_regex_match(re, name, 0, &match))
        {
            *user = g_match_info_fetch(match, 1);
            *ip   = g_match_info_fetch(match, 2);
            return TRUE;
        }
    }
    else if (g_str_has_prefix(message, UNKNOWN_KEY))
        name = message + strlen(UNKNOWN_KEY);
    else
        return FALSE;

    /* One may begin with the space that another ends with. */
    for (p = name; addresses < 2 && (p = strstr(p, " from ")) != NULL; p++)
    {
        const gchar *address = p + strlen(" from ");

        if (*address == '\0' || g_ascii_isspace(*address))
            continue;
        if (addresses++ == 0)
            from = p;
    }
    if (from == NULL)
        return FALSE;

    /* The name is at least what is before the first. */
    *user = g_strndup(name, (gsize)(from - name));
    from += strlen(" from ");
    if (addresses == 1)
        *ip = g_strndup(from, strcspn(from, " \t\v\f\r\n"));
    return TRUE;
}

/*
 * What the others write, from its beginning: behind that there is text that
 * somebody else chose. They are matched against every line of the journal,
 * and take time in proportion to it whatever is in it.
 *
 * Here sshd names an account that there is, which is one word, and the
 * address is what follows it: behind the port there can be the ID of a
 * certificate, in which there may be anything.
 */
static const struct
{
    const gchar *event_name;
    const gchar *pattern;
} auth_patterns[] = {
    { "on_login",
      "^Accepted (?:password|publickey|keyboard-interactive/pam)"
      " for (?P<user>\\S+) from (?P<ip>\\S+)" },
    { "on_failed_login",
      "^Failed (?:password|publickey|keyboard-interactive/pam)"
      " for (?P<user>\\S+) from (?P<ip>\\S+)" },
    { "on_session_open",
      "^pam_\\w+\\((?P<pam>[^):]*+)[^)]*+\\): session opened for user"
      " (?P<user>[^\\s(]++)" },
    { "on_session_close",
      "^pam_\\w+\\((?P<pam>[^):]*+)[^)]*+\\): session closed for user"
      " (?P<user>[^\\s(]++)" }
};

/*
 * pod_auth_classify_line:
 * @message:    what was logged, in UTF-8: the whole MESSAGE of an entry,
 *   of which nothing after a newline counts as a beginning
 * @event_name: (out): event name, caller frees; NULL on no match
 * @user:       (out): matched user, caller frees; NULL if unused
 * @ip:         (out): matched IP, caller frees; NULL if unused, or if it
 *   cannot be told which it is
 * @command:    (out): matched command, caller frees; NULL if unused
 * @pam:        (out): the PAM service of a session line, caller frees;
 *   NULL otherwise
 *
 * Pure classifier: no side effects, no GObject access. It says what the
 * text claims, not whether to believe it. Anybody can write a message:
 * whatever is in @message, this must take time in proportion to its
 * length, and must not take the line of one program for that of another
 * because of what somebody had it log.
 * Returns TRUE when a match is found.
 */
gboolean
pod_auth_classify_line(const gchar  *message,
                       gchar       **event_name,
                       gchar       **user,
                       gchar       **ip,
                       gchar       **command,
                       gchar       **pam)
{
    guint i;

    if (message == NULL)
        return FALSE;

    *event_name = NULL;
    *user       = NULL;
    *ip         = NULL;
    *command    = NULL;
    *pam        = NULL;

    if (auth_find_sudo(message, user, command))
    {
        *event_name = g_strdup("on_sudo");
        return TRUE;
    }
    if (auth_find_unknown(message, user, ip))
    {
        *event_name = g_strdup("on_failed_login");
        return TRUE;
    }

    for (i = 0; i < G_N_ELEMENTS(auth_patterns); i++)
    {
        g_autoptr(GRegex)     re = NULL;
        g_autoptr(GMatchInfo) match = NULL;

        /* Most lines are none of these. */
        if (strncmp(message, auth_patterns[i].pattern + 1, 4) != 0)
            continue;
        re = g_regex_new(auth_patterns[i].pattern, 0, 0, NULL);
        if (re == NULL || !g_regex_match(re, message, 0, &match))
            continue;

        *event_name = g_strdup(auth_patterns[i].event_name);
        *user       = g_match_info_fetch_named(match, "user");
        *ip         = g_match_info_fetch_named(match, "ip");
        *pam        = g_match_info_fetch_named(match, "pam");
        /* A pattern without the group gives "" or NULL. */
        if (*pam != NULL && **pam == '\0')
            g_clear_pointer(pam, g_free);
        return TRUE;
    }

    return FALSE;
}

/* ------------------------------------------------------------------ */
/* A line, from the pipe to the event                                 */
/* ------------------------------------------------------------------ */

/* A line that a worker reads. */
typedef struct
{
    gchar    *logged;
    gboolean  cut;          /* whether there was more of it */
    gchar    *event_name;   /* (out): or NULL if it is none of ours */
    GVariant *data;         /* (out): likewise */
} AuthLine;

static void
auth_line_free(gpointer data)
{
    AuthLine *line = data;

    g_free(line->logged);
    g_free(line->event_name);
    g_clear_pointer(&line->data, g_variant_unref);
    g_free(line);
}

/*
 * auth_entry_string:
 *
 * Returns: (nullable): the field as it is, or %NULL if the entry has none or
 *   it is not one string: null, a list of bytes, or logged twice
 */
static const gchar *
auth_entry_string(JsonObject  *entry,
                  const gchar *name)
{
    JsonNode *node = json_object_get_member(entry, name);

    if (node == NULL || !JSON_NODE_HOLDS_VALUE(node) ||
        json_node_get_value_type(node) != G_TYPE_STRING)
        return NULL;
    return json_node_get_string(node);
}

/*
 * auth_entry_message:
 *
 * journalctl has MESSAGE as a string, as a list of bytes if it is not
 * printable UTF-8, and as null if it is large. Logged twice it is a list of
 * those, and it cannot be told which was meant.
 *
 * Returns: (transfer full) (nullable): the message in UTF-8, or %NULL if the
 *   entry has not exactly one
 */
static gchar *
auth_entry_message(JsonObject *entry)
{
    JsonNode          *node = json_object_get_member(entry, "MESSAGE");
    g_autoptr(GString) bytes = NULL;
    const gchar       *text;
    JsonArray         *array;
    guint              i;

    text = auth_entry_string(entry, "MESSAGE");
    if (text != NULL)
        return g_strdup(text);
    if (node == NULL || !JSON_NODE_HOLDS_ARRAY(node))
        return NULL;

    array = json_node_get_array(node);
    bytes = g_string_new(NULL);
    for (i = 0; i < json_array_get_length(array); i++)
    {
        JsonNode *element = json_array_get_element(array, i);
        gint64    byte;

        if (!JSON_NODE_HOLDS_VALUE(element) ||
            json_node_get_value_type(element) != G_TYPE_INT64)
            return NULL;
        byte = json_node_get_int(element);
        if (byte < 0 || byte > 255)
            return NULL;
        g_string_append_c(bytes, (gchar)byte);
    }
    /* With a length given, this replaces a NUL too, which would otherwise
     * end the text before its end. */
    return g_utf8_make_valid(bytes->str, (gssize)bytes->len);
}

/* What sshd logs as, and is called. */
static const gchar *const auth_sshd_names[] = {
    "sshd", "sshd-session", "sshd-auth", NULL
};

/* Whether @exe is there and is called as sshd is. */
static gboolean
auth_is_sshd_exe(const gchar *exe)
{
    const gchar *base;

    if (exe == NULL)
        return FALSE;
    base = strrchr(exe, '/');
    return g_strv_contains(auth_sshd_names, base != NULL ? base + 1 : exe);
}

/*
 * auth_is_believed:
 * @event_name: what the message claims
 * @transport:  (nullable): how the entry got to the journal
 * @identifier: (nullable): the name it was logged under
 * @uid:        who wrote it
 * @exe:        (nullable): with which program, if the journal could tell
 * @pam:        (nullable): the PAM service of a session line
 *
 * Only syslog is believed, which is where sshd, PAM and sudo log: what comes
 * by stdout or the native protocol can be any text that a root program
 * passes on. journalctl is asked for no other, and it is checked here again.
 *
 * Root's sessions are believed by _UID: _EXE is missing when the process was
 * gone before journald looked. A login needs sshd's name and an _EXE that
 * says sshd: without that, whoever may run one command as root that prints
 * text of his could make one up. A program that logs as its caller
 * is known by _EXE, and only for what it writes itself. _EXE does not prove
 * which program that was (see auth_callers): it keeps out what is logged by
 * accident or without that effort, and no more. What is verified is decided
 * by auth_is_verified().
 *
 * Returns: whether to make an event of it
 */
static gboolean
auth_is_believed(const gchar *event_name,
                 const gchar *transport,
                 const gchar *identifier,
                 guint32      uid,
                 const gchar *exe,
                 const gchar *pam)
{
    const gchar *program = NULL;
    guint        i;

    if (g_strcmp0(transport, "syslog") != 0)
        return FALSE;

    if (g_strcmp0(event_name, "on_login") == 0 ||
        g_strcmp0(event_name, "on_failed_login") == 0)
    {
        if (identifier == NULL ||
            !g_strv_contains(auth_sshd_names, identifier) ||
            !auth_is_sshd_exe(exe))
            return FALSE;
    }

    for (i = 0; i < G_N_ELEMENTS(auth_callers); i++)
        if (g_strcmp0(exe, auth_callers[i].exe) == 0)
            program = auth_callers[i].program;

    if (g_strcmp0(event_name, "on_sudo") == 0)
        return g_strcmp0(program, "sudo") == 0;
    if (uid == 0)
        return TRUE;
    if (program == NULL || pam == NULL)
        return FALSE;

    for (i = 0; i < G_N_ELEMENTS(auth_caller_services); i++)
        if (strcmp(program, auth_caller_services[i].program) == 0 &&
            strcmp(pam, auth_caller_services[i].service) == 0)
            return TRUE;
    return FALSE;
}

/*
 * auth_is_verified:
 * @uid: who wrote the entry
 * @exe: (nullable): with which program, if the journal could tell
 * @pam: (nullable): the PAM service of a session line
 *
 * For an entry that is believed. Root wrote it, journald saw the program
 * that did, and that of a session of sshd's is sshd. This narrows what can
 * be made up and does not close it: a program that still runs when journald
 * looks has an _EXE, whoever chose its text.
 *
 * Returns: the event's "verified"
 */
static gboolean
auth_is_verified(guint32      uid,
                 const gchar *exe,
                 const gchar *pam)
{
    if (uid != 0 || exe == NULL)
        return FALSE;
    return g_strcmp0(pam, "sshd") != 0 || auth_is_sshd_exe(exe);
}

/* Reads the entry in @line and makes the event's data of it. */
static void
auth_line_read(AuthLine *line)
{
    g_autoptr(JsonParser) parser  = NULL;
    g_autoptr(GError)     error   = NULL;
    g_autofree gchar     *text    = NULL;
    g_autofree gchar     *name    = NULL;
    g_autofree gchar     *user    = NULL;
    g_autofree gchar     *ip      = NULL;
    g_autofree gchar     *command = NULL;
    g_autofree gchar     *pam     = NULL;
    const gchar          *logged_uid;
    const gchar          *service;
    const gchar          *exe;
    JsonNode             *root;
    JsonObject           *entry;
    guint64               uid;
    GVariantBuilder       b;

    if (line->cut)
        return;

    if (!pod_json_check(line->logged, &error))
    {
        g_debug("Auth: an entry is ignored: %s", error->message);
        return;
    }
    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, line->logged, -1, NULL))
        return;
    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        return;
    entry = json_node_get_object(root);

    /* Without a _UID nothing is known of who wrote it. */
    logged_uid = auth_entry_string(entry, "_UID");
    if (logged_uid == NULL ||
        !g_ascii_string_to_unsigned(logged_uid, 10, 0, G_MAXUINT32 - 1, &uid,
                                    NULL))
        return;

    /* A list or bytes counts as missing. */
    exe = auth_entry_string(entry, "_EXE");

    text = auth_entry_message(entry);
    if (text == NULL ||
        !pod_auth_classify_line(text, &name, &user, &ip, &command, &pam) ||
        !auth_is_believed(name,
                          auth_entry_string(entry, "_TRANSPORT"),
                          auth_entry_string(entry, "SYSLOG_IDENTIFIER"),
                          (guint32)uid, exe, pam))
        return;
    line->event_name = g_steal_pointer(&name);

    /* The service label says what kind of event it is. */
    if (g_strcmp0(line->event_name, "on_sudo") == 0)
        service = "sudo";
    else if (g_strcmp0(line->event_name, "on_login") == 0 ||
             g_strcmp0(line->event_name, "on_failed_login") == 0)
        service = "sshd";
    else
        service = "pam";

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "user",
                          pod_variant_new_string_lossy(user));
    g_variant_builder_add(&b, "{sv}", "ip",
                          pod_variant_new_string_lossy(ip));
    g_variant_builder_add(&b, "{sv}", "command",
                          pod_variant_new_string_lossy(command));
    g_variant_builder_add(&b, "{sv}", "service",
                          pod_variant_new_string_lossy(service));
    g_variant_builder_add(&b, "{sv}", "message",
                          pod_variant_new_string_lossy(text));
    g_variant_builder_add(&b, "{sv}", "uid",
                          g_variant_new_int64((gint64)uid));
    g_variant_builder_add(&b, "{sv}", "verified",
                          g_variant_new_boolean(
                              auth_is_verified((guint32)uid, exe, pam)));
    line->data = g_variant_ref_sink(g_variant_builder_end(&b));
}

static void auth_read_line(PodAuthModule *self);

/* On a worker. */
static void
auth_line_thread(GTask        *task,
                 gpointer      source,
                 gpointer      data,
                 GCancellable *cancellable)
{
    (void)source;
    (void)cancellable;

    auth_line_read(data);
    g_task_return_boolean(task, TRUE);
}

static void
auth_line_done(GObject *source, GAsyncResult *result, gpointer user_data)
{
    PodAuthModule *self = POD_AUTH_MODULE(source);
    AuthLine      *line = g_task_get_task_data(G_TASK(result));

    (void)user_data;

    /* Stopped meanwhile: nobody waits for this line or the next. */
    if (!g_task_propagate_boolean(G_TASK(result), NULL))
        return;

    if (line->event_name != NULL)
        g_signal_emit_by_name(self, "event-fired", line->event_name,
                              line->data);
    auth_read_line(self);
}

static void
auth_line_ready(GObject *source, GAsyncResult *result, gpointer user_data)
{
    PodAuthModule    *self  = POD_AUTH_MODULE(source);
    g_autoptr(GError) error = NULL;
    AuthLine         *line;
    GTask            *task;
    gchar            *logged;
    gboolean          cut;

    (void)user_data;

    logged = pod_line_reader_read_finish(result, &cut, &error);
    if (error != NULL)
        return;
    if (logged == NULL)
    {
        g_message("Auth: journalctl has ended");
        return;
    }

    /* One at a time, so that events come in the order of the lines. */
    line         = g_new0(AuthLine, 1);
    line->logged = logged;
    line->cut    = cut;
    task = g_task_new(self, self->cancel, auth_line_done, NULL);
    g_task_set_task_data(task, line, auth_line_free);
    g_task_run_in_thread(task, auth_line_thread);
    g_object_unref(task);
}

static void
auth_read_line(PodAuthModule *self)
{
    if (self->reader != NULL)
        pod_line_reader_read_async(self->reader, self, self->cancel,
                                   auth_line_ready, NULL);
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_auth_module_start(PodEventSource  *source,
                      GMainContext    *context,
                      GError         **error)
{
    PodAuthModule       *self = POD_AUTH_MODULE(source);
    g_autoptr(GPtrArray) argv = g_ptr_array_new_with_free_func(g_free);
    static const gchar *const fixed[] = {
        "journalctl", "-f", "-n", "0", "-o", "json",
        "--output-fields=MESSAGE,_UID,_EXE,SYSLOG_IDENTIFIER,_TRANSPORT",
        /* Syslog entries of root, or of the programs that log as a caller:
         * nothing else is believed, so nothing else needs to be read. */
        "_TRANSPORT=syslog", "_UID=0", "+", "_TRANSPORT=syslog"
    };
    GInputStream *stdout_stream;
    guint         i;

    (void)error;

    if (self->monitoring)
        return TRUE;

    self->context = context;

    for (i = 0; i < G_N_ELEMENTS(fixed); i++)
        g_ptr_array_add(argv, g_strdup(fixed[i]));
    for (i = 0; i < G_N_ELEMENTS(auth_callers); i++)
        g_ptr_array_add(argv, g_strconcat("_EXE=", auth_callers[i].exe, NULL));
    g_ptr_array_add(argv, NULL);

    self->proc = g_subprocess_newv(
        (const gchar *const *)argv->pdata,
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
    self->reader     = pod_line_reader_new(stdout_stream, AUTH_LINE_MAX);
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
    g_clear_pointer(&self->reader, pod_line_reader_unref);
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
        { "ip",      "string", "Remote IP address (empty for local events, or if unclear)" },
        { "command", "string",
          "sudo's command, up to where sudo cuts it (may be empty)" },
        { "service", "string", "Source service: sshd, sudo, or pam" },
        { "message", "string", "The entry's whole MESSAGE" },
        { "uid",     "integer", "The journal's _UID: who wrote the entry" },
        { "verified", "boolean",
          "Logged by root through syslog, by a program that journald saw; "
          "if false, nothing has to be true" }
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
