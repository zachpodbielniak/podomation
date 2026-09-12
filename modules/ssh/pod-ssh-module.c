/*
 * pod-ssh-module.c - GObject boilerplate, properties, SSH helpers, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <libssh2.h>
#include <libssh2_sftp.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <string.h>

#include "pod-ssh-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_HOST,
    PROP_PORT,
    PROP_USER,
    PROP_PASSWORD,
    PROP_PRIVATE_KEY_FILE,
    PROP_PUBLIC_KEY_FILE,
    PROP_KNOWN_HOSTS_FILE,
    PROP_STRICT_HOST_CHECKING,
    PROP_USE_AGENT,
    PROP_WATCH_COMMAND,
    PROP_LINE_MODE,
    PROP_AUTO_RECONNECT,
    PROP_RECONNECT_INTERVAL,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodSshModule, pod_ssh_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_ssh_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_ssh_module_event_handler_init))

/* --- Shared SSH helpers --- */

int
ssh_open_socket(const gchar *host,
                guint        port,
                GError     **error)
{
    struct addrinfo  hints;
    struct addrinfo *res;
    struct addrinfo *rp;
    gchar            port_str[16];
    int              sock;
    int              rc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    g_snprintf(port_str, sizeof(port_str), "%u", port);

    rc = getaddrinfo(host, port_str, &hints, &res);
    if (rc != 0)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NETWORK_UNREACHABLE,
                    "ssh: getaddrinfo(%s:%u): %s",
                    host, port, gai_strerror(rc));
        return -1;
    }

    sock = -1;
    for (rp = res; rp != NULL; rp = rp->ai_next)
    {
        sock = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (sock < 0)
            continue;

        if (connect(sock, rp->ai_addr, rp->ai_addrlen) == 0)
            break;

        close(sock);
        sock = -1;
    }

    freeaddrinfo(res);

    if (sock < 0)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED,
                    "ssh: could not connect to %s:%u", host, port);
        return -1;
    }

    return sock;
}

LIBSSH2_SESSION *
ssh_new_session(PodSshModule *self,
                int           sock,
                GError      **error)
{
    LIBSSH2_SESSION *session;
    int              rc;
    const gchar     *effective_user;

    libssh2_init(0);

    session = libssh2_session_init();
    if (session == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "ssh: libssh2_session_init() failed");
        return NULL;
    }

    /* Keep blocking mode for initial handshake and all handler calls */
    libssh2_session_set_blocking(session, 1);

    rc = libssh2_session_handshake(session, sock);
    if (rc != 0)
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "ssh: handshake failed (rc=%d)", rc);
        libssh2_session_free(session);
        return NULL;
    }

    /* Host key verification */
    if (self->strict_host_checking)
    {
        LIBSSH2_KNOWNHOSTS *hosts;
        const gchar        *key;
        gsize               key_len;
        int                 key_type;
        gchar               kh_path[512];
        int                 check;
        struct libssh2_knownhost *kh_entry;

        hosts = libssh2_knownhost_init(session);
        if (hosts == NULL)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "ssh: libssh2_knownhost_init() failed");
            libssh2_session_disconnect(session, "init failed");
            libssh2_session_free(session);
            return NULL;
        }

        if (self->known_hosts_file != NULL && self->known_hosts_file[0] != '\0')
        {
            g_strlcpy(kh_path, self->known_hosts_file, sizeof(kh_path));
        }
        else
        {
            g_snprintf(kh_path, sizeof(kh_path), "%s/.ssh/known_hosts",
                       g_get_home_dir());
        }

        libssh2_knownhost_readfile(hosts, kh_path,
                                   LIBSSH2_KNOWNHOST_FILE_OPENSSH);

        key = libssh2_session_hostkey(session, &key_len, &key_type);
        if (key == NULL)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "ssh: could not get server host key");
            libssh2_knownhost_free(hosts);
            libssh2_session_disconnect(session, "no host key");
            libssh2_session_free(session);
            return NULL;
        }

        check = libssh2_knownhost_checkp(hosts,
                                         self->host, (int)self->port,
                                         key, key_len,
                                         LIBSSH2_KNOWNHOST_TYPE_PLAIN |
                                         LIBSSH2_KNOWNHOST_KEYENC_RAW,
                                         &kh_entry);

        libssh2_knownhost_free(hosts);

        if (check != LIBSSH2_KNOWNHOST_CHECK_MATCH)
        {
            const gchar *reason;

            if (check == LIBSSH2_KNOWNHOST_CHECK_MISMATCH)
                reason = "host key mismatch (possible MITM)";
            else
                reason = "host key not found in known_hosts";

            g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                        "ssh: strict host checking failed for %s: %s",
                        self->host, reason);
            libssh2_session_disconnect(session, "host key check failed");
            libssh2_session_free(session);
            return NULL;
        }
    }

    /* Determine the effective username */
    effective_user = (self->user != NULL && self->user[0] != '\0')
                     ? self->user
                     : g_get_user_name();

    /* Authentication: try agent → private key → password */

    /* a) SSH agent */
    if (self->use_agent)
    {
        LIBSSH2_AGENT              *agent;
        struct libssh2_agent_publickey *identity;
        struct libssh2_agent_publickey *prev;
        int                         agent_ok;

        agent = libssh2_agent_init(session);
        if (agent != NULL)
        {
            if (libssh2_agent_connect(agent) == 0 &&
                libssh2_agent_list_identities(agent) == 0)
            {
                identity = NULL;
                prev     = NULL;
                agent_ok = 0;

                while (libssh2_agent_get_identity(agent, &identity, prev) == 1)
                {
                    if (libssh2_agent_userauth(agent, effective_user,
                                               identity) == 0)
                    {
                        agent_ok = 1;
                        break;
                    }
                    prev = identity;
                }

                if (agent_ok)
                {
                    libssh2_agent_disconnect(agent);
                    libssh2_agent_free(agent);
                    return session;
                }
            }

            libssh2_agent_disconnect(agent);
            libssh2_agent_free(agent);
        }
    }

    /* b) Private key file */
    if (self->private_key_file != NULL && self->private_key_file[0] != '\0')
    {
        gchar       *pubkey_path;
        const gchar *passphrase;
        int          auth_rc;

        /* Derive public key path if not explicitly provided */
        if (self->public_key_file != NULL && self->public_key_file[0] != '\0')
            pubkey_path = g_strdup(self->public_key_file);
        else
            pubkey_path = g_strdup_printf("%s.pub", self->private_key_file);

        passphrase = (self->password != NULL) ? self->password : "";

        auth_rc = libssh2_userauth_publickey_fromfile(
                      session, effective_user,
                      pubkey_path,
                      self->private_key_file,
                      passphrase);

        g_free(pubkey_path);

        if (auth_rc == 0)
            return session;
    }

    /* c) Password */
    if (self->password != NULL && self->password[0] != '\0')
    {
        if (libssh2_userauth_password(session, effective_user,
                                      self->password) == 0)
        {
            return session;
        }
    }

    g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                "ssh: authentication failed for %s@%s",
                effective_user, self->host);

    libssh2_session_disconnect(session, "authentication failed");
    libssh2_session_free(session);
    return NULL;
}

void
ssh_free_session(LIBSSH2_SESSION *session,
                 int              sock)
{
    libssh2_session_disconnect(session, "done");
    libssh2_session_free(session);
    close(sock);
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_ssh_module_get_name(PodModule *module)
{
    (void)module;
    return "ssh";
}

static const gchar *
pod_ssh_module_get_description(PodModule *module)
{
    (void)module;
    return "SSH remote command source and SFTP file handler";
}

static const gchar *
pod_ssh_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  ssh:\n"
        "    enabled: true\n"
        "    host: \"192.168.1.10\"\n"
        "    port: 22\n"
        "    user: \"deploy\"\n"
        "    private_key_file: \"/home/user/.ssh/id_ed25519\"\n"
        "    known_hosts_file: \"/home/user/.ssh/known_hosts\"\n"
        "    strict_host_checking: true\n"
        "    use_agent: true\n"
        "    watch_command: \"tail -f /var/log/app.log\"\n"
        "    line_mode: true\n"
        "    auto_reconnect: true\n"
        "    reconnect_interval_s: 10\n";
}

static const gchar *
pod_ssh_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  ssh:\n"
        "    enabled: true\n"
        "    host: \"192.168.1.10\"         # Remote hostname or IP (required)\n"
        "    port: 22                       # SSH port (default: 22)\n"
        "    user: \"deploy\"               # SSH username (default: current user)\n"
        "    password: \"\"                 # Password (optional; prefer key auth)\n"
        "    private_key_file: \"~/.ssh/id_ed25519\"  # Private key path\n"
        "    public_key_file: \"\"          # Public key (optional; derived from private if omitted)\n"
        "    known_hosts_file: \"\"         # known_hosts path (default: ~/.ssh/known_hosts)\n"
        "    strict_host_checking: true    # Reject unknown/mismatched host keys (recommended)\n"
        "    use_agent: true               # Try SSH agent before key/password auth\n"
        "    watch_command: \"tail -f /var/log/app.log\"  # Command to stream as events\n"
        "    line_mode: true               # Emit one event per line (false = per read chunk)\n"
        "    auto_reconnect: true          # Reconnect on connection loss\n"
        "    reconnect_interval_s: 10      # Seconds between reconnect attempts\n"
        "\n"
        "  DSL:\n"
        "    ssh->config(host: \"192.168.1.10\", port: 22, user: \"deploy\");\n"
        "    ssh->config_from_file(\"/etc/podomation/ssh.yaml\");\n"
        "\n"
        "  Authentication order: SSH agent -> private key -> password.\n"
        "  For strict_host_checking, add hosts first with ssh-keyscan or ssh(1).\n"
        "\n"
        "  The ssh: block supplies DEFAULTS for every ssh pod. Point each pod at\n"
        "  its own host with the constructor below -- the engine is not limited\n"
        "  to a single machine.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(host[, user[, port[, private_key_file]]])\n"
        "    host (string, required): remote host for THIS pod\n"
        "    user (string, optional): defaults to ssh.user\n"
        "    port (integer, optional): defaults to ssh.port (22)\n"
        "    private_key_file (string, optional): defaults to ssh.private_key_file\n"
        "\n"
        "    pod backup = ssh->new(\"nas-backup\");\n"
        "    pod hel    = ssh->new(\"nas-helsinki\", \"root\", 2222);\n"
        "    pod pub    = ssh->new(host: \"pub-apps\", user: \"deploy\");\n"
        "\n"
        "  Declare one pod per host, then bind through the POD name:\n"
        "    nightly->on_schedule => backup->run_command(\"zpool status\");\n"
        "\n"
        "EVENTS (source -- requires watch_command)\n"
        "  on_line           One line of command stdout (line_mode: true)\n"
        "    Data: line (string), host (string)\n"
        "\n"
        "  on_data           Raw stdout chunk (line_mode: false)\n"
        "    Data: data (string), size (int), host (string)\n"
        "\n"
        "  on_command_exit   watch_command exited\n"
        "    Data: exit_code (int), host (string)\n"
        "\n"
        "  on_connected      SSH session established\n"
        "    Data: host (string), user (string)\n"
        "\n"
        "  on_disconnected   SSH session lost\n"
        "    Data: host (string)\n"
        "\n"
        "  on_error          Connection or auth error\n"
        "    Data: message (string), host (string)\n"
        "\n"
        "HANDLERS\n"
        "  run_command       Run a remote command, return output\n"
        "    Params: command (string, required)\n"
        "    Result: stdout (string), stderr (string), exit_code (int), host (string)\n"
        "\n"
        "  upload_file       Upload a local file to the remote host via SFTP\n"
        "    Params: local_path (string, required), remote_path (string, required)\n"
        "    Result: remote_path (string), size (int), host (string)\n"
        "\n"
        "  download_file     Download a remote file to a local path via SFTP\n"
        "    Params: remote_path (string, required), local_path (string, required)\n"
        "    Result: local_path (string), size (int), host (string)\n"
        "\n"
        "  read_file         Read a remote file, return content as string\n"
        "    Params: remote_path (string, required)\n"
        "    Result: content (string), size (int), remote_path (string), host (string)\n"
        "\n"
        "  write_file        Write a string to a remote file via SFTP\n"
        "    Params: remote_path (string, required), content (string, required)\n"
        "            mode (int, optional, default 0644)\n"
        "    Result: remote_path (string), size (int), host (string)\n"
        "\n"
        "  restart_service   Restart a remote systemd service\n"
        "    Params: service (string, required)\n"
        "    Result: service (string), exit_code (int), host (string)\n"
        "\n"
        "  run_script        Upload and execute a shell script, return output\n"
        "    Params: script (string, required -- script content)\n"
        "            interpreter (string, optional, default \"bash\")\n"
        "    Result: stdout (string), stderr (string), exit_code (int), host (string)\n"
        "\n"
        "EXAMPLES\n"
        "  # Several hosts, one pod each. Bind through the POD name so the\n"
        "  # call reaches that host.\n"
        "  pod pub    = ssh->new(\"pub-apps\");\n"
        "  pod backup = ssh->new(\"nas-backup\", \"root\");\n"
        "  pod hel    = ssh->new(host: \"nas-helsinki\", port: 2222);\n"
        "\n"
        "  pod nightly = cron->new(\"0 3 * * *\");\n"
        "  nightly->on_schedule => backup->run_command(\"zfs snapshot tank@nightly\");\n"
        "  nightly->on_schedule => hel->run_command(\"zpool scrub tank\");\n"
        "\n"
        "  # Stream a remote log file, alert on ERROR lines\n"
        "  pod app_log = ssh->new(\"app-server\");\n"
        "  app_log->on_line where app_log->line =~ \"ERROR\"\n"
        "    => log->write_error(\"{app_log->host}: {app_log->line}\");\n"
        "\n"
        "  # Run a deploy script when main is pushed\n"
        "  pod repo = github->new();\n"
        "  res push := repo->on_push => pub->run_script(\"cd /opt/app && git pull\");\n"
        "\n"
        "  # Download a config file and log its content\n"
        "  pod ticker = timer->new(60000);\n"
        "  ticker->on_tick => pub->read_file(\"/etc/app/config.yaml\");\n"
        "\n"
        "  # Restart a service when an alert fires\n"
        "  pod alerts = alertmanager->new();\n"
        "  alerts->on_firing => pub->restart_service(\"nginx\");\n"
        "\n"
        "NOTES\n"
        "  - Each pod is an independent connection target. Declare one pod per\n"
        "    host and bind through the POD name (backup->run_command(...)).\n"
        "  - Binding through the MODULE name (ssh->run_command(...)) resolves to\n"
        "    whichever ssh pod was declared first, which is ambiguous once more\n"
        "    than one exists. Use the pod name.\n"
        "  - Constructor arguments override the module-level ssh: config, which\n"
        "    supplies the defaults. Declare shared credentials once in config and\n"
        "    give each pod only the host it talks to.\n"
        "  - No connection pooling: each handler call opens and closes its own SSH session.\n"
        "  - The source (watch_command) maintains a single persistent background connection.\n"
        "  - SFTP operations use libssh2's SFTP subsystem; no external sftp binary needed.\n"
        "  - run_script uploads the script via SFTP to /tmp/pod-ssh-<pid>.sh, executes it,\n"
        "    then removes it. Script content must be UTF-8 text.\n"
        "  - For large file transfers, upload_file/download_file are more efficient than\n"
        "    read_file/write_file since they stream without loading the entire file in memory.\n";
}

static gboolean
pod_ssh_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_ssh_module_deactivate(PodModule *module)
{
    PodSshModule *self = POD_SSH_MODULE(module);

    if (self->watch_thread != NULL)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_ssh_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodSshModule *self;
    PodConfig    *cfg;

    if (config == NULL)
        return;

    self = POD_SSH_MODULE(module);
    cfg  = POD_CONFIG(config);

    if (cfg->modules.ssh.host != NULL)
    {
        g_free(self->host);
        self->host = g_strdup(cfg->modules.ssh.host);
    }

    self->port = cfg->modules.ssh.port;

    if (cfg->modules.ssh.user != NULL)
    {
        g_free(self->user);
        self->user = g_strdup(cfg->modules.ssh.user);
    }

    if (cfg->modules.ssh.password != NULL)
    {
        g_free(self->password);
        self->password = g_strdup(cfg->modules.ssh.password);
    }

    if (cfg->modules.ssh.private_key_file != NULL)
    {
        g_free(self->private_key_file);
        self->private_key_file = g_strdup(cfg->modules.ssh.private_key_file);
    }

    if (cfg->modules.ssh.public_key_file != NULL)
    {
        g_free(self->public_key_file);
        self->public_key_file = g_strdup(cfg->modules.ssh.public_key_file);
    }

    if (cfg->modules.ssh.known_hosts_file != NULL)
    {
        g_free(self->known_hosts_file);
        self->known_hosts_file = g_strdup(cfg->modules.ssh.known_hosts_file);
    }

    self->strict_host_checking  = cfg->modules.ssh.strict_host_checking;
    self->use_agent             = cfg->modules.ssh.use_agent;

    if (cfg->modules.ssh.watch_command != NULL)
    {
        g_free(self->watch_command);
        self->watch_command = g_strdup(cfg->modules.ssh.watch_command);
    }

    self->line_mode            = cfg->modules.ssh.line_mode;
    self->auto_reconnect       = cfg->modules.ssh.auto_reconnect;
    self->reconnect_interval_s = cfg->modules.ssh.reconnect_interval_s;
}

/* --- GObject lifecycle --- */

static void
pod_ssh_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodSshModule *self = POD_SSH_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_value_set_string(value, self->host);
        break;
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    case PROP_USER:
        g_value_set_string(value, self->user);
        break;
    case PROP_PASSWORD:
        g_value_set_string(value, self->password);
        break;
    case PROP_PRIVATE_KEY_FILE:
        g_value_set_string(value, self->private_key_file);
        break;
    case PROP_PUBLIC_KEY_FILE:
        g_value_set_string(value, self->public_key_file);
        break;
    case PROP_KNOWN_HOSTS_FILE:
        g_value_set_string(value, self->known_hosts_file);
        break;
    case PROP_STRICT_HOST_CHECKING:
        g_value_set_boolean(value, self->strict_host_checking);
        break;
    case PROP_USE_AGENT:
        g_value_set_boolean(value, self->use_agent);
        break;
    case PROP_WATCH_COMMAND:
        g_value_set_string(value, self->watch_command);
        break;
    case PROP_LINE_MODE:
        g_value_set_boolean(value, self->line_mode);
        break;
    case PROP_AUTO_RECONNECT:
        g_value_set_boolean(value, self->auto_reconnect);
        break;
    case PROP_RECONNECT_INTERVAL:
        g_value_set_uint(value, self->reconnect_interval_s);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_ssh_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodSshModule *self = POD_SSH_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_free(self->host);
        self->host = g_value_dup_string(value);
        break;
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    case PROP_USER:
        g_free(self->user);
        self->user = g_value_dup_string(value);
        break;
    case PROP_PASSWORD:
        g_free(self->password);
        self->password = g_value_dup_string(value);
        break;
    case PROP_PRIVATE_KEY_FILE:
        g_free(self->private_key_file);
        self->private_key_file = g_value_dup_string(value);
        break;
    case PROP_PUBLIC_KEY_FILE:
        g_free(self->public_key_file);
        self->public_key_file = g_value_dup_string(value);
        break;
    case PROP_KNOWN_HOSTS_FILE:
        g_free(self->known_hosts_file);
        self->known_hosts_file = g_value_dup_string(value);
        break;
    case PROP_STRICT_HOST_CHECKING:
        self->strict_host_checking = g_value_get_boolean(value);
        break;
    case PROP_USE_AGENT:
        self->use_agent = g_value_get_boolean(value);
        break;
    case PROP_WATCH_COMMAND:
        g_free(self->watch_command);
        self->watch_command = g_value_dup_string(value);
        break;
    case PROP_LINE_MODE:
        self->line_mode = g_value_get_boolean(value);
        break;
    case PROP_AUTO_RECONNECT:
        self->auto_reconnect = g_value_get_boolean(value);
        break;
    case PROP_RECONNECT_INTERVAL:
        self->reconnect_interval_s = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_ssh_module_dispose(GObject *object)
{
    PodSshModule *self = POD_SSH_MODULE(object);

    /* Signal the thread to stop, then join */
    if (self->watch_thread != NULL)
    {
        g_atomic_int_set(&self->running, 0);
        g_thread_join(self->watch_thread);
        self->watch_thread = NULL;
    }

    g_mutex_clear(&self->mutex);

    G_OBJECT_CLASS(pod_ssh_module_parent_class)->dispose(object);
}

static void
pod_ssh_module_finalize(GObject *object)
{
    PodSshModule *self = POD_SSH_MODULE(object);

    g_free(self->host);
    g_free(self->user);
    g_free(self->password);
    g_free(self->private_key_file);
    g_free(self->public_key_file);
    g_free(self->known_hosts_file);
    g_free(self->watch_command);

    G_OBJECT_CLASS(pod_ssh_module_parent_class)->finalize(object);
}

/* --- Constructor parameter introspection --- */

/*
 * Per-pod connection settings.
 *
 * Only 'host' is required. Everything else falls back to the module-level
 * `ssh:` config block, so a deployment can declare shared credentials once
 * and give each pod nothing but the host it talks to.
 */
static const PodConstructorParamInfo ssh_constructor_params[] = {
    {
        "host",
        "string",
        "Remote hostname or IP address for this pod. Each pod may target "
        "a different host.",
        TRUE   /* required */
    },
    {
        "user",
        "string",
        "SSH username. Defaults to the module-level ssh.user.",
        FALSE
    },
    {
        "port",
        "integer",
        "SSH port. Defaults to the module-level ssh.port (22).",
        FALSE
    },
    {
        "private_key_file",
        "string",
        "Path to the private key. Defaults to the module-level "
        "ssh.private_key_file.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_ssh_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(ssh_constructor_params);
    return ssh_constructor_params;
}

/*
 * Copy connection and source settings from the template module onto a new
 * instance, so module-level `ssh:` config acts as the default for every
 * pod. Constructor arguments are applied on top of this.
 */
static void
ssh_inherit_config(PodSshModule *dst, PodSshModule *src)
{
    dst->port                 = src->port;
    dst->strict_host_checking = src->strict_host_checking;
    dst->use_agent            = src->use_agent;
    dst->line_mode            = src->line_mode;
    dst->auto_reconnect       = src->auto_reconnect;
    dst->reconnect_interval_s = src->reconnect_interval_s;

    g_free(dst->host);
    dst->host = g_strdup(src->host);

    g_free(dst->user);
    dst->user = g_strdup(src->user);

    g_free(dst->password);
    dst->password = g_strdup(src->password);

    g_free(dst->private_key_file);
    dst->private_key_file = g_strdup(src->private_key_file);

    g_free(dst->public_key_file);
    dst->public_key_file = g_strdup(src->public_key_file);

    g_free(dst->known_hosts_file);
    dst->known_hosts_file = g_strdup(src->known_hosts_file);

    g_free(dst->watch_command);
    dst->watch_command = g_strdup(src->watch_command);
}

/*
 * Unset optional constructor arguments arrive as empty strings (the engine
 * pads the positional list when mapping kwargs), so treat "" as absent
 * rather than as a deliberate override.
 */
static const gchar *
ssh_ctor_arg(GPtrArray *args, guint index)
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
 * pod_ssh_module_create_instance:
 *
 * Builds the per-pod instance behind `pod name = ssh->new("host", ...)`.
 *
 * Without this the base class default would return a bare instance and
 * silently discard the constructor arguments, so every pod inherited the
 * single module-level host -- the engine could address only one machine
 * no matter how many ssh pods were declared.
 *
 * Bind handlers through the POD name to reach a specific host:
 *
 *   pod nas = ssh->new("nas-backup");
 *   timer->on_tick => nas->run_command("zpool status");
 */
static PodModule *
pod_ssh_module_create_instance(PodModule   *self,
                               const gchar *constructor_name,
                               GPtrArray   *constructor_args)
{
    PodSshModule *instance;
    const gchar  *host;
    const gchar  *user;
    const gchar  *port;
    const gchar  *key_file;

    (void)constructor_name;

    instance = pod_ssh_module_new();

    /* Module-level config first, constructor arguments on top. */
    ssh_inherit_config(instance, POD_SSH_MODULE(self));

    host     = ssh_ctor_arg(constructor_args, 0);
    user     = ssh_ctor_arg(constructor_args, 1);
    port     = ssh_ctor_arg(constructor_args, 2);
    key_file = ssh_ctor_arg(constructor_args, 3);

    if (host != NULL)
    {
        g_free(instance->host);
        instance->host = g_strdup(host);
    }

    if (user != NULL)
    {
        g_free(instance->user);
        instance->user = g_strdup(user);
    }

    if (port != NULL)
    {
        guint64 parsed = g_ascii_strtoull(port, NULL, 10);

        if (parsed >= 1 && parsed <= 65535)
            instance->port = (guint)parsed;
        else
            g_warning("ssh: ignoring out-of-range port '%s' for host '%s'",
                      port, instance->host != NULL ? instance->host : "");
    }

    if (key_file != NULL)
    {
        g_free(instance->private_key_file);
        instance->private_key_file = g_strdup(key_file);
    }

    /*
     * A pod with no host at all connects nowhere. The validator cannot
     * catch this -- it does not check constructor arity -- so say so now
     * rather than at the first handler call.
     */
    if (instance->host == NULL || instance->host[0] == '\0')
    {
        g_warning("ssh: pod created with no host; set one with "
                  "ssh->new(\"hostname\") or a module-level ssh.host");
    }

    return POD_MODULE(instance);
}

/* --- Class and instance init --- */

static void
pod_ssh_module_class_init(PodSshModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_ssh_module_get_property;
    obj_class->set_property = pod_ssh_module_set_property;
    obj_class->dispose      = pod_ssh_module_dispose;
    obj_class->finalize     = pod_ssh_module_finalize;

    mod_class->get_name           = pod_ssh_module_get_name;
    mod_class->get_description    = pod_ssh_module_get_description;
    mod_class->get_config_example = pod_ssh_module_get_config_example;
    mod_class->get_help           = pod_ssh_module_get_help;
    mod_class->activate           = pod_ssh_module_activate;
    mod_class->deactivate         = pod_ssh_module_deactivate;
    mod_class->configure          = pod_ssh_module_configure_impl;
    mod_class->create_instance    = pod_ssh_module_create_instance;
    mod_class->get_constructor_params =
        pod_ssh_module_get_constructor_params;

    props[PROP_HOST] =
        g_param_spec_string("host", "Host",
                            "Remote hostname or IP address",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PORT] =
        g_param_spec_uint("port", "Port",
                          "SSH port number",
                          1, 65535, 22,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_USER] =
        g_param_spec_string("user", "User",
                            "SSH username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PASSWORD] =
        g_param_spec_string("password", "Password",
                            "SSH password or key passphrase",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PRIVATE_KEY_FILE] =
        g_param_spec_string("private-key-file", "Private Key File",
                            "Path to the SSH private key file",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PUBLIC_KEY_FILE] =
        g_param_spec_string("public-key-file", "Public Key File",
                            "Path to the SSH public key file (derived if NULL)",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_KNOWN_HOSTS_FILE] =
        g_param_spec_string("known-hosts-file", "Known Hosts File",
                            "Path to known_hosts file (default: ~/.ssh/known_hosts)",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_STRICT_HOST_CHECKING] =
        g_param_spec_boolean("strict-host-checking", "Strict Host Checking",
                             "Reject unknown or mismatched host keys",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_USE_AGENT] =
        g_param_spec_boolean("use-agent", "Use Agent",
                             "Try SSH agent before key/password auth",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_WATCH_COMMAND] =
        g_param_spec_string("watch-command", "Watch Command",
                            "Remote command to stream output from",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LINE_MODE] =
        g_param_spec_boolean("line-mode", "Line Mode",
                             "Emit one event per line instead of per chunk",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_AUTO_RECONNECT] =
        g_param_spec_boolean("auto-reconnect", "Auto Reconnect",
                             "Reconnect on connection loss",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_RECONNECT_INTERVAL] =
        g_param_spec_uint("reconnect-interval", "Reconnect Interval",
                          "Seconds between reconnect attempts",
                          1, 3600, 10,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_ssh_module_init(PodSshModule *self)
{
    self->host                 = NULL;
    self->port                 = 22;
    self->user                 = NULL;
    self->password             = NULL;
    self->private_key_file     = NULL;
    self->public_key_file      = NULL;
    self->known_hosts_file     = NULL;
    self->strict_host_checking = TRUE;
    self->use_agent            = TRUE;
    self->watch_command        = NULL;
    self->line_mode            = TRUE;
    self->auto_reconnect       = TRUE;
    self->reconnect_interval_s = 10;
    self->watch_thread         = NULL;
    self->main_context         = NULL;

    g_atomic_int_set(&self->running, 0);
    g_mutex_init(&self->mutex);
}

/* --- Public API --- */

PodSshModule *
pod_ssh_module_new(void)
{
    return g_object_new(POD_TYPE_SSH_MODULE, NULL);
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
    return POD_TYPE_SSH_MODULE;
}
