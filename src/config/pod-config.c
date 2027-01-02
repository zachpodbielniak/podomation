/*
 * pod-config.c - Main configuration GObject implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <string.h>

#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>
#include <yaml-glib.h>

#include "pod-config.h"
#include "pod-module-configs.h"
#include "../pod-error.h"
#include "../core/pod-subprocess.h"

/* ------------------------------------------------------------------ */
/* GObject boilerplate                                                 */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE(PodConfig, pod_config, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* Singleton                                                           */
/* ------------------------------------------------------------------ */

static PodConfig *default_config = NULL;

PodConfig *
pod_config_get_default(void)
{
	if (g_once_init_enter_pointer(&default_config)) {
		PodConfig *cfg = pod_config_new();
		g_once_init_leave_pointer(&default_config, cfg);
	}
	return default_config;
}

/* ------------------------------------------------------------------ */
/* Forward declarations for internal helpers                           */
/* ------------------------------------------------------------------ */

static void pod_config_set_defaults(PodConfig *self);
static void pod_config_clear_strings(PodConfig *self);
static gboolean pod_config_populate_from_root(PodConfig    *self,
                                              YamlMapping  *root,
                                              GError      **error);
static void pod_config_load_module_configs(PodConfig   *self,
                                           YamlMapping *modules_map);
static void pod_config_read_module_bool(YamlMapping *map,
                                        const gchar *key,
                                        gboolean    *field);
static void pod_config_read_module_string(YamlMapping  *map,
                                          const gchar  *key,
                                          gchar       **field);
static void pod_config_read_module_uint(YamlMapping *map,
                                        const gchar *key,
                                        guint       *field);
static void pod_config_read_module_double(YamlMapping *map,
                                          const gchar *key,
                                          gdouble     *field);

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

/* Every allocated setting, for dispose and for a reload to start from. */
static void
pod_config_clear_all(PodConfig *self)
{
	pod_config_clear_strings(self);

	g_clear_pointer(&self->config_path, g_free);
	g_clear_pointer(&self->log_level, g_free);
	g_clear_pointer(&self->module_paths, g_strfreev);
	g_clear_pointer(&self->pods_dsl, g_free);
	g_clear_pointer(&self->structured_logging_format, g_free);
	g_clear_pointer(&self->metrics_bind_address, g_free);
	g_clear_pointer(&self->admin_socket_path, g_free);
	g_clear_pointer(&self->secrets_provider, g_free);
	g_clear_pointer(&self->trace_level, g_free);
	g_clear_pointer(&self->trace_format, g_free);
	g_clear_pointer(&self->trace_filter, g_free);
	g_clear_pointer(&self->state_persistence_path, g_free);
	g_clear_pointer(&self->global_vars, g_hash_table_unref);
	g_clear_pointer(&self->pod_vars, g_hash_table_unref);
	g_clear_pointer(&self->module_settings, g_hash_table_unref);
	g_clear_pointer(&self->module_unresolved, g_hash_table_unref);
	g_clear_pointer(&self->module_fields, g_hash_table_unref);
	g_clear_pointer(&self->module_blocks, g_hash_table_unref);
}

static void
pod_config_dispose(GObject *object)
{
	PodConfig *self = POD_CONFIG(object);

	pod_config_clear_all(self);

	G_OBJECT_CLASS(pod_config_parent_class)->dispose(object);
}

static void
pod_config_class_init(PodConfigClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = pod_config_dispose;
}

static void
pod_config_init(PodConfig *self)
{
	pod_config_set_defaults(self);
}

/* ------------------------------------------------------------------ */
/* Internal: clear all heap-allocated string fields in module configs   */
/* ------------------------------------------------------------------ */

static void
pod_config_clear_strings(PodConfig *self)
{
	PodModuleConfigs *m = &self->modules;

	/* http */
	g_clear_pointer(&m->http.bind_address, g_free);
	g_clear_pointer(&m->http.auth_user, g_free);
	g_clear_pointer(&m->http.auth_pass, g_free);

	/* process */
	g_clear_pointer(&m->process.default_shell, g_free);

	/* email */
	g_clear_pointer(&m->email.smtp_server, g_free);
	g_clear_pointer(&m->email.smtp_protocol, g_free);
	g_clear_pointer(&m->email.smtp_user, g_free);
	g_clear_pointer(&m->email.smtp_pass, g_free);
	g_clear_pointer(&m->email.imap_server, g_free);
	g_clear_pointer(&m->email.imap_protocol, g_free);
	g_clear_pointer(&m->email.imap_user, g_free);
	g_clear_pointer(&m->email.imap_pass, g_free);
	g_clear_pointer(&m->email.imap_mailbox, g_free);
	g_clear_pointer(&m->email.tls_ca_file, g_free);

	/* network */
	g_clear_pointer(&m->network.default_user_agent, g_free);

	/* mqtt */
	g_clear_pointer(&m->mq_mqtt.broker_uri, g_free);
	g_clear_pointer(&m->mq_mqtt.client_id, g_free);

	/* gpio */
	g_clear_pointer(&m->gpio.chip_path, g_free);

	/* public_ip */
	g_clear_pointer(&m->public_ip.check_url, g_free);

	/* log */
	g_clear_pointer(&m->log.log_file, g_free);

	/* journal, socket, dns_monitor, matrix, metrics */
	g_clear_pointer(&m->journal.match_unit, g_free);
	g_clear_pointer(&m->journal.match_pattern, g_free);
	g_clear_pointer(&m->socket.default_address, g_free);
	g_clear_pointer(&m->socket.socket_type, g_free);
	g_clear_pointer(&m->dns_monitor.dns_server, g_free);
	g_clear_pointer(&m->matrix.homeserver, g_free);
	g_clear_pointer(&m->matrix.access_token, g_free);
	g_clear_pointer(&m->matrix.user_id, g_free);
	g_clear_pointer(&m->metrics.endpoint, g_free);
	g_clear_pointer(&m->metrics.protocol, g_free);

	/* container */
	g_clear_pointer(&m->container.runtime, g_free);
	g_clear_pointer(&m->container.socket_path, g_free);
	g_clear_pointer(&m->container.default_connection, g_free);

	/* fifo */
	g_clear_pointer(&m->mq_fifo.fifo_dir, g_free);

	/* mqueue */
	g_clear_pointer(&m->mq_mqueue.queue_prefix, g_free);

	/* ai_chat */
	g_clear_pointer(&m->ai_chat.provider, g_free);
	g_clear_pointer(&m->ai_chat.api_key, g_free);
	g_clear_pointer(&m->ai_chat.model, g_free);
	g_clear_pointer(&m->ai_chat.system_prompt, g_free);
	g_clear_pointer(&m->ai_chat.base_url, g_free);

	/* ai_claude_code */
	g_clear_pointer(&m->ai_claude_code.model, g_free);
	g_clear_pointer(&m->ai_claude_code.system_prompt, g_free);
	g_clear_pointer(&m->ai_claude_code.session_id, g_free);
	g_clear_pointer(&m->ai_claude_code.working_directory, g_free);

	/* ai_opencode */
	g_clear_pointer(&m->ai_opencode.model, g_free);
	g_clear_pointer(&m->ai_opencode.system_prompt, g_free);
	g_clear_pointer(&m->ai_opencode.session_id, g_free);
	g_clear_pointer(&m->ai_opencode.working_directory, g_free);
	/* ai_antigravity */
	g_clear_pointer(&m->ai_antigravity.model, g_free);
	g_clear_pointer(&m->ai_antigravity.system_prompt, g_free);
	g_clear_pointer(&m->ai_antigravity.session_id, g_free);
	g_clear_pointer(&m->ai_antigravity.working_directory, g_free);
	/* ai_cursor */
	g_clear_pointer(&m->ai_cursor.model, g_free);
	g_clear_pointer(&m->ai_cursor.system_prompt, g_free);
	g_clear_pointer(&m->ai_cursor.session_id, g_free);
	g_clear_pointer(&m->ai_cursor.working_directory, g_free);
	/* ai_codex_cli */
	g_clear_pointer(&m->ai_codex_cli.model, g_free);
	g_clear_pointer(&m->ai_codex_cli.system_prompt, g_free);
	g_clear_pointer(&m->ai_codex_cli.session_id, g_free);
	g_clear_pointer(&m->ai_codex_cli.working_directory, g_free);

	/* Provider option maps (see pod_config_read_module_options) */
	g_clear_pointer(&m->ai_chat.options, g_hash_table_unref);
	g_clear_pointer(&m->ai_claude_code.options, g_hash_table_unref);
	g_clear_pointer(&m->ai_opencode.options, g_hash_table_unref);
	g_clear_pointer(&m->ai_antigravity.options, g_hash_table_unref);
	g_clear_pointer(&m->ai_cursor.options, g_hash_table_unref);
	g_clear_pointer(&m->ai_codex_cli.options, g_hash_table_unref);
	g_clear_pointer(&m->ai_grok_build.options, g_hash_table_unref);

	/* ai_grok_build */
	g_clear_pointer(&m->ai_grok_build.model, g_free);
	g_clear_pointer(&m->ai_grok_build.system_prompt, g_free);
	g_clear_pointer(&m->ai_grok_build.session_id, g_free);
	g_clear_pointer(&m->ai_grok_build.permission_mode, g_free);
	g_clear_pointer(&m->ai_grok_build.allowed_tools, g_free);
	g_clear_pointer(&m->ai_grok_build.disallowed_tools, g_free);
	g_clear_pointer(&m->ai_grok_build.sandbox, g_free);
	g_clear_pointer(&m->ai_grok_build.agent, g_free);
	g_clear_pointer(&m->ai_grok_build.rules, g_free);
	g_clear_pointer(&m->ai_grok_build.effort, g_free);
	g_clear_pointer(&m->ai_grok_build.working_directory, g_free);

	/* dlq */
	g_clear_pointer(&m->dlq.store_path, g_free);

	/* event_store */
	g_clear_pointer(&m->event_store.store_path, g_free);

    /* state_store: release the configured path on reload and disposal. */
    g_clear_pointer(&m->state_store.db_path, g_free);

	/* db_sqlite, db_postgres */
	g_clear_pointer(&m->db_sqlite.db_path, g_free);
	g_clear_pointer(&m->db_postgres.connection_string, g_free);
	g_clear_pointer(&m->db_postgres.host, g_free);
	g_clear_pointer(&m->db_postgres.dbname, g_free);
	g_clear_pointer(&m->db_postgres.user, g_free);
	g_clear_pointer(&m->db_postgres.password, g_free);
	g_clear_pointer(&m->db_postgres.sslmode, g_free);

	/* homeassistant */
	g_clear_pointer(&m->homeassistant.url, g_free);
	g_clear_pointer(&m->homeassistant.access_token, g_free);
	g_strfreev(m->homeassistant.event_filters);
	m->homeassistant.event_filters = NULL;

	/* gotify */
	g_clear_pointer(&m->gotify.url, g_free);
	g_clear_pointer(&m->gotify.client_token, g_free);
	g_clear_pointer(&m->gotify.app_token, g_free);

	/* github */
	g_clear_pointer(&m->github.api_url, g_free);
	g_clear_pointer(&m->github.webhook_secret, g_free);
	g_clear_pointer(&m->github.access_token, g_free);
	g_clear_pointer(&m->github.webhook_path, g_free);
	g_clear_pointer(&m->github.bind_address, g_free);

	/* gitlab */
	g_clear_pointer(&m->gitlab.api_url, g_free);
	g_clear_pointer(&m->gitlab.webhook_secret, g_free);
	g_clear_pointer(&m->gitlab.access_token, g_free);
	g_clear_pointer(&m->gitlab.webhook_path, g_free);
	g_clear_pointer(&m->gitlab.bind_address, g_free);

	/* ntfy */
	g_clear_pointer(&m->ntfy.server_url, g_free);
	g_clear_pointer(&m->ntfy.access_token, g_free);
	g_clear_pointer(&m->ntfy.username, g_free);
	g_clear_pointer(&m->ntfy.password, g_free);

	/* redis */
	g_clear_pointer(&m->redis.host, g_free);
	g_clear_pointer(&m->redis.password, g_free);

	/* kubernetes */
	g_clear_pointer(&m->kubernetes.kubeconfig_path, g_free);
	g_clear_pointer(&m->kubernetes.api_server, g_free);
	g_clear_pointer(&m->kubernetes.token, g_free);
	g_clear_pointer(&m->kubernetes.ca_cert_path, g_free);
	g_clear_pointer(&m->kubernetes.namespace, g_free);

	/* gitea */
	g_clear_pointer(&m->gitea.api_url, g_free);
	g_clear_pointer(&m->gitea.access_token, g_free);
	g_clear_pointer(&m->gitea.webhook_secret, g_free);
	g_clear_pointer(&m->gitea.webhook_path, g_free);
	g_clear_pointer(&m->gitea.bind_address, g_free);

	/* forgejo */
	g_clear_pointer(&m->forgejo.api_url, g_free);
	g_clear_pointer(&m->forgejo.access_token, g_free);
	g_clear_pointer(&m->forgejo.webhook_secret, g_free);
	g_clear_pointer(&m->forgejo.webhook_path, g_free);
	g_clear_pointer(&m->forgejo.bind_address, g_free);

	/* forgejo_poll */
	g_clear_pointer(&m->forgejo_poll.api_url, g_free);
	g_clear_pointer(&m->forgejo_poll.access_token, g_free);

	/* alertmanager */
	g_clear_pointer(&m->alertmanager.api_url, g_free);
	g_clear_pointer(&m->alertmanager.webhook_path, g_free);
	g_clear_pointer(&m->alertmanager.bind_address, g_free);
	g_clear_pointer(&m->alertmanager.auth_user, g_free);
	g_clear_pointer(&m->alertmanager.auth_pass, g_free);

	/* slack */
	g_clear_pointer(&m->slack.bot_token, g_free);
	g_clear_pointer(&m->slack.signing_secret, g_free);
	g_clear_pointer(&m->slack.webhook_path, g_free);
	g_clear_pointer(&m->slack.bind_address, g_free);

	/* discord */
	g_clear_pointer(&m->discord.bot_token, g_free);
	g_clear_pointer(&m->discord.public_key, g_free);
	g_clear_pointer(&m->discord.application_id, g_free);
	g_clear_pointer(&m->discord.webhook_path, g_free);
	g_clear_pointer(&m->discord.bind_address, g_free);

	/* sentry */
	g_clear_pointer(&m->sentry.api_url, g_free);
	g_clear_pointer(&m->sentry.auth_token, g_free);
	g_clear_pointer(&m->sentry.organization, g_free);
	g_clear_pointer(&m->sentry.webhook_secret, g_free);
	g_clear_pointer(&m->sentry.webhook_path, g_free);
	g_clear_pointer(&m->sentry.bind_address, g_free);

	/* caldav */
	g_clear_pointer(&m->caldav.server_url, g_free);
	g_clear_pointer(&m->caldav.username, g_free);
	g_clear_pointer(&m->caldav.password, g_free);
	g_clear_pointer(&m->caldav.calendar_path, g_free);

	/* serial */
	g_clear_pointer(&m->serial.device, g_free);
	g_clear_pointer(&m->serial.parity, g_free);

	/* mastodon */
	g_clear_pointer(&m->mastodon.server_url, g_free);
	g_clear_pointer(&m->mastodon.access_token, g_free);

	/* astronomical */
	g_clear_pointer(&m->astronomical.timezone, g_free);

	/* vault */
	g_clear_pointer(&m->vault.address, g_free);
	g_clear_pointer(&m->vault.token, g_free);
	g_clear_pointer(&m->vault.role_id, g_free);
	g_clear_pointer(&m->vault.secret_id, g_free);
	g_clear_pointer(&m->vault.auth_method, g_free);
	g_clear_pointer(&m->vault.namespace, g_free);

	/* ssh */
	g_clear_pointer(&m->ssh.host, g_free);
	g_clear_pointer(&m->ssh.user, g_free);
	g_clear_pointer(&m->ssh.password, g_free);
	g_clear_pointer(&m->ssh.private_key_file, g_free);
	g_clear_pointer(&m->ssh.public_key_file, g_free);
	g_clear_pointer(&m->ssh.known_hosts_file, g_free);
	g_clear_pointer(&m->ssh.watch_command, g_free);

	/* shell */
	g_clear_pointer(&m->shell.executable, g_free);
	g_clear_pointer(&m->shell.flag, g_free);
	g_clear_pointer(&m->shell.on_error, g_free);

	/* qbittorrent */
	g_clear_pointer(&m->qbittorrent.url,      g_free);
	g_clear_pointer(&m->qbittorrent.username, g_free);
	g_clear_pointer(&m->qbittorrent.password, g_free);

	/* udev */
	g_clear_pointer(&m->udev.subsystem_filter, g_free);
	g_clear_pointer(&m->udev.devtype_filter,   g_free);

	/* fs_mount — no heap fields */

	/* fs_zfs */
	g_clear_pointer(&m->fs_zfs.zpool_path, g_free);
	g_clear_pointer(&m->fs_zfs.zfs_path,   g_free);

	/* fs_btrfs */
	g_clear_pointer(&m->fs_btrfs.btrfs_path, g_free);

	/* vm_proxmox */
	g_clear_pointer(&m->vm_proxmox.host,         g_free);
	g_clear_pointer(&m->vm_proxmox.token_id,     g_free);
	g_clear_pointer(&m->vm_proxmox.token_secret, g_free);

	/* vm_virtmanager */
	g_clear_pointer(&m->vm_virtmanager.uri, g_free);
}

/* ------------------------------------------------------------------ */
/* Internal: populate built-in defaults                                */
/* ------------------------------------------------------------------ */

static void
pod_config_set_defaults(PodConfig *self)
{
	PodModuleConfigs *m = &self->modules;

	/* Engine defaults */
	self->config_path              = NULL;
	self->log_level                = g_strdup("info");
	self->graceful_shutdown_timeout = 5;
	/* System-wide default paths, consistent with data/default-config.yaml */
	{
		const gchar *default_paths[] = {
			"/usr/lib64/podomation/modules",
			"/usr/lib/podomation/modules",
			NULL
		};
		self->module_paths = g_strdupv((gchar **)default_paths);
	}
	self->pods_dsl                 = NULL;
	self->interpolation_strict     = FALSE;
	self->handler_timeout_seconds  = 30;
	self->hot_reload_sighup        = TRUE;
	self->hot_reload_watch_config  = FALSE;
	self->structured_logging_enabled = FALSE;
	self->structured_logging_format  = g_strdup("json");
	self->metrics_enabled        = FALSE;
	self->metrics_bind_address   = g_strdup("127.0.0.1");
	self->metrics_port           = 9090;
	self->admin_enabled          = FALSE;
	/* Private to the user, not a fixed name in /tmp (VENTURE #897). */
	self->admin_socket_path      = g_build_filename(g_get_user_runtime_dir(),
	                                                "podomation", "admin.sock",
	                                                NULL);
	self->secrets_enabled        = FALSE;
	self->secrets_provider       = g_strdup("env");
	self->tracing_enabled        = FALSE;
	self->trace_level            = g_strdup("normal");
	self->trace_format           = g_strdup("pretty");
	self->trace_filter           = NULL;
	self->trace_redact           = TRUE;
	self->trace_max_payload      = 4096;
	self->state_persistence_enabled    = FALSE;
	self->state_persistence_path       = g_strdup("/var/lib/podomation/state.json");
	self->pod_failure_threshold         = 5;
	self->pod_recovery_interval_seconds = 60;
	self->global_vars = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                           g_free, g_free);
	self->pod_vars = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                        g_free,
	                                        (GDestroyNotify)g_hash_table_unref);

	/* Zero the whole modules struct first */
	memset(m, 0, sizeof(PodModuleConfigs));

	/* timer */
	m->timer.enabled = TRUE;

	/* cron */
	m->cron.enabled = TRUE;

	/* http */
	m->http.enabled             = TRUE;
	m->http.default_port        = 8080;
	/* bind_address stays NULL: loopback until auth_user is set. */
	m->http.auth_user           = NULL;
	m->http.auth_pass           = NULL;
	m->http.enable_body_parsing = FALSE;

	/* inotify */
	m->inotify.enabled   = TRUE;
	m->inotify.recursive = FALSE;

	/* process */
	m->process.enabled         = TRUE;
	m->process.default_shell   = g_strdup("/bin/sh");
	m->process.timeout_seconds = 30;

	/* email */
	m->email.enabled              = TRUE;
	m->email.smtp_server          = g_strdup("");
	m->email.smtp_port            = 587;
	m->email.smtp_protocol        = g_strdup("starttls");
	m->email.smtp_user            = g_strdup("");
	m->email.smtp_pass            = g_strdup("");
	m->email.imap_server          = g_strdup("");
	m->email.imap_port            = 993;
	m->email.imap_protocol        = g_strdup("ssl");
	m->email.imap_user            = g_strdup("");
	m->email.imap_pass            = g_strdup("");
	m->email.imap_mailbox         = g_strdup("INBOX");
	m->email.imap_poll_interval_ms = 30000;
	m->email.tls_ca_file          = g_strdup("");

	/* network */
	m->network.enabled            = TRUE;
	m->network.timeout_seconds    = 30;
	m->network.default_user_agent = g_strdup("Podomation/1.0");
	m->network.max_redirects      = 5;

	/* mqtt (disabled by default) */
	m->mq_mqtt.enabled           = FALSE;
	m->mq_mqtt.broker_uri        = g_strdup("mqtt://localhost:1883");
	m->mq_mqtt.client_id         = g_strdup("podomation");
	m->mq_mqtt.keepalive_seconds = 60;

	/* gpio (disabled by default) */
	m->gpio.enabled   = FALSE;
	m->gpio.chip_path = g_strdup("/dev/gpiochip0");

	/* public_ip */
	m->public_ip.enabled          = TRUE;
	m->public_ip.check_url        = g_strdup("https://api.ipify.org");
	m->public_ip.interval_seconds = 300;

	/* webhook */
	m->webhook.enabled         = TRUE;
	m->webhook.timeout_seconds = 30;

	/* print */
	m->print.enabled  = TRUE;
	m->print.colorize = TRUE;

	/* log */
	m->log.enabled  = TRUE;
	m->log.log_file = g_strdup("");

	/* system */
	m->system.enabled = TRUE;

	/* engine_event */
	m->engine_event.enabled = TRUE;

	/* container (disabled by default) */
	m->container.enabled            = FALSE;
	m->container.runtime            = g_strdup("podman");
	m->container.socket_path        = g_strdup("/run/podman/podman.sock");
	m->container.default_connection = NULL;
	m->container.reconnect_delay_ms = 5000;
	m->container.max_reconnects     = 0;
	m->container.request_timeout_seconds = 60;

	/* fifo (disabled by default) */
	m->mq_fifo.enabled             = FALSE;
	m->mq_fifo.fifo_dir            = g_strdup("/tmp/podomation-fifo");
	m->mq_fifo.line_delimited      = TRUE;
	m->mq_fifo.create_on_subscribe = TRUE;

	/* mqueue (disabled by default) */
	m->mq_mqueue.enabled             = FALSE;
	m->mq_mqueue.queue_prefix        = g_strdup("/podomation");
	m->mq_mqueue.max_msg_size        = 4096;
	m->mq_mqueue.max_msgs            = 10;
	m->mq_mqueue.create_on_subscribe = TRUE;

	/* ai_chat (disabled by default) */
	m->ai_chat.enabled       = FALSE;
	m->ai_chat.provider      = g_strdup("claude");
	m->ai_chat.api_key       = g_strdup("");
	m->ai_chat.model         = g_strdup("");
	m->ai_chat.system_prompt = g_strdup("");
	m->ai_chat.max_tokens    = 0;
	m->ai_chat.stream        = FALSE;
	m->ai_chat.base_url      = g_strdup("");

	/* Option maps stay NULL until a config supplies one, so a module with
	 * no `options:` block costs nothing. */
	m->ai_chat.options       = NULL;
	m->ai_claude_code.options = NULL;
	m->ai_opencode.options   = NULL;
	m->ai_antigravity.options   = NULL;
	m->ai_cursor.options   = NULL;
	m->ai_codex_cli.options   = NULL;
	m->ai_grok_build.options = NULL;

	/* ai_claude_code (disabled by default) */
	m->ai_claude_code.enabled           = FALSE;
	m->ai_claude_code.model             = g_strdup("sonnet");
	m->ai_claude_code.system_prompt     = g_strdup("");
	m->ai_claude_code.max_tokens        = 0;
	m->ai_claude_code.session_id        = g_strdup("");
	m->ai_claude_code.session_persist   = TRUE;
	m->ai_claude_code.skip_permissions  = TRUE;
	m->ai_claude_code.working_directory = g_strdup("");

	/* ai_opencode (disabled by default) */
	m->ai_opencode.enabled           = FALSE;
	m->ai_opencode.model             = g_strdup("anthropic/claude-sonnet-4-20250514");
	m->ai_opencode.system_prompt     = g_strdup("");
	m->ai_opencode.max_tokens        = 0;
	m->ai_opencode.session_id        = g_strdup("");
	m->ai_opencode.session_persist   = TRUE;
	m->ai_opencode.skip_permissions  = TRUE;
	m->ai_opencode.working_directory = g_strdup("");

	/* ai_antigravity (disabled by default) */
	m->ai_antigravity.enabled           = FALSE;
	m->ai_antigravity.model             = g_strdup("");
	m->ai_antigravity.system_prompt     = g_strdup("");
	m->ai_antigravity.session_id        = g_strdup("");
	m->ai_antigravity.session_persist   = TRUE;
	m->ai_antigravity.skip_permissions  = FALSE;
	m->ai_antigravity.working_directory = g_strdup("");

	/* ai_cursor (disabled by default) */
	m->ai_cursor.enabled           = FALSE;
	m->ai_cursor.model             = g_strdup("");
	m->ai_cursor.system_prompt     = g_strdup("");
	m->ai_cursor.session_id        = g_strdup("");
	m->ai_cursor.session_persist   = TRUE;
	m->ai_cursor.skip_permissions  = FALSE;
	m->ai_cursor.working_directory = g_strdup("");

	/* ai_codex_cli (disabled by default) */
	m->ai_codex_cli.enabled           = FALSE;
	m->ai_codex_cli.model             = g_strdup("");
	m->ai_codex_cli.system_prompt     = g_strdup("");
	m->ai_codex_cli.session_id        = g_strdup("");
	m->ai_codex_cli.session_persist   = TRUE;
	m->ai_codex_cli.skip_permissions  = FALSE;
	m->ai_codex_cli.working_directory = g_strdup("");

	/* ai_grok_build (disabled by default)
	 *
	 * skip_permissions defaults to FALSE here, unlike the other two CLI
	 * agents: grok's bypass mode also lifts the sandbox, so opting into it
	 * should be a decision rather than the default. */
	m->ai_grok_build.enabled            = FALSE;
	m->ai_grok_build.model              = g_strdup("grok-4.7");
	m->ai_grok_build.system_prompt      = g_strdup("");
	m->ai_grok_build.session_id         = g_strdup("");
	m->ai_grok_build.session_persist    = TRUE;
	m->ai_grok_build.skip_permissions   = FALSE;
	m->ai_grok_build.permission_mode    = g_strdup("");
	m->ai_grok_build.allowed_tools      = g_strdup("");
	m->ai_grok_build.disallowed_tools   = g_strdup("");
	m->ai_grok_build.sandbox            = g_strdup("");
	m->ai_grok_build.max_turns          = 0;
	m->ai_grok_build.agent              = g_strdup("");
	m->ai_grok_build.rules              = g_strdup("");
	m->ai_grok_build.disable_web_search = FALSE;
	m->ai_grok_build.effort             = g_strdup("");
	m->ai_grok_build.working_directory  = g_strdup("");

	/* dlq (disabled by default) */
	m->dlq.enabled    = FALSE;
	m->dlq.store_path = g_strdup("/var/lib/podomation/dlq.jsonl");

	/* event_store (disabled by default) */
	m->event_store.enabled    = FALSE;
	m->event_store.store_path = g_strdup("/var/lib/podomation/events.jsonl");
	m->event_store.recording  = FALSE;

	/* homeassistant (disabled by default) */
	m->homeassistant.enabled              = FALSE;
	m->homeassistant.url                  = g_strdup("ws://localhost:8123/api/websocket");
	m->homeassistant.access_token         = NULL;
	m->homeassistant.auto_reconnect       = TRUE;
	m->homeassistant.reconnect_interval_s = 10;
	m->homeassistant.event_filters        = NULL;

	/* gotify (disabled by default) */
	m->gotify.enabled              = FALSE;
	m->gotify.url                  = g_strdup("http://localhost:8080");
	m->gotify.client_token         = NULL;
	m->gotify.app_token            = NULL;
	m->gotify.auto_reconnect       = TRUE;
	m->gotify.reconnect_interval_s = 10;
	m->gotify.default_priority     = 5;

	/* regex (disabled by default) */
	m->regex.enabled = FALSE;

	/* git (disabled by default) */
	m->git.enabled        = FALSE;
	m->git.poll_interval  = 2000;

	/* github (disabled by default) */
	m->github.enabled        = FALSE;
	m->github.api_url        = g_strdup("https://api.github.com");
	m->github.webhook_secret = NULL;
	m->github.access_token   = NULL;
	m->github.webhook_path   = g_strdup("/github");
	m->github.listen_port    = 0;       /* no port, no listener */
	/* bind_address stays NULL: loopback until webhook_secret is set. */

	/* gitlab (disabled by default) */
	m->gitlab.enabled        = FALSE;
	m->gitlab.api_url        = g_strdup("https://gitlab.com");
	m->gitlab.webhook_secret = NULL;
	m->gitlab.access_token   = NULL;
	m->gitlab.webhook_path   = g_strdup("/gitlab");
	m->gitlab.listen_port    = 9877;    /* see its create_instance() */
	/* bind_address stays NULL: loopback until webhook_secret is set. */

	/* rss (disabled by default) */
	m->rss.enabled              = FALSE;
	m->rss.poll_interval_seconds = 300;
	m->rss.max_items_per_feed   = 50;

	/* ntfy (disabled by default) */
	m->ntfy.enabled              = FALSE;
	m->ntfy.server_url           = g_strdup("https://ntfy.sh");
	m->ntfy.access_token         = NULL;
	m->ntfy.username             = NULL;
	m->ntfy.password             = NULL;
	m->ntfy.auto_reconnect       = TRUE;
	m->ntfy.reconnect_interval_s = 10;

	/* redis (disabled by default) */
	m->redis.enabled             = FALSE;
	m->redis.host                = g_strdup("127.0.0.1");
	m->redis.port                = 6379;
	m->redis.password            = NULL;
	m->redis.db_index            = 0;
	m->redis.use_tls             = FALSE;
	m->redis.connect_timeout_ms  = 5000;

	/* kubernetes (disabled by default) */
	m->kubernetes.enabled               = FALSE;
	m->kubernetes.kubeconfig_path       = NULL;
	m->kubernetes.api_server            = NULL;
	m->kubernetes.token                 = NULL;
	m->kubernetes.ca_cert_path          = NULL;
	m->kubernetes.namespace             = g_strdup("");
	m->kubernetes.in_cluster            = FALSE;
	m->kubernetes.poll_interval_seconds = 15;

	/* gitea (disabled by default) */
	m->gitea.enabled        = FALSE;
	m->gitea.api_url        = NULL;
	m->gitea.access_token   = NULL;
	m->gitea.webhook_secret = NULL;
	m->gitea.webhook_path   = g_strdup("/gitea");
	m->gitea.listen_port    = 9878;
	/* bind_address stays NULL: loopback until webhook_secret is set. */

	/* forgejo (disabled by default) */
	m->forgejo.enabled        = FALSE;
	m->forgejo.api_url        = NULL;
	m->forgejo.access_token   = NULL;
	m->forgejo.webhook_secret = NULL;
	m->forgejo.webhook_path   = g_strdup("/forgejo");
	m->forgejo.listen_port    = 9880;
	/* bind_address stays NULL: loopback until webhook_secret is set. */

	/* forgejo_poll (disabled by default) */
	m->forgejo_poll.enabled              = FALSE;
	m->forgejo_poll.api_url              = NULL;
	m->forgejo_poll.access_token         = NULL;
	m->forgejo_poll.poll_interval_seconds = 60;

	/* bash (enabled by default) */
	m->bash.enabled = TRUE;

	/* bacon (enabled by default) */
	m->bacon.enabled = TRUE;

	/* systemd (enabled by default) */
	m->systemd.enabled  = TRUE;
	m->systemd.use_sudo = FALSE;

	/* alertmanager (disabled by default) */
	m->alertmanager.enabled      = FALSE;
	m->alertmanager.api_url      = g_strdup("http://localhost:9093");
	m->alertmanager.webhook_path = g_strdup("/alertmanager");
	m->alertmanager.listen_port  = 9879;
	/* bind_address stays NULL: loopback until auth_user is set. */
	m->alertmanager.auth_user    = NULL;
	m->alertmanager.auth_pass    = NULL;

	/* slack (disabled by default) */
	m->slack.enabled         = FALSE;
	m->slack.bot_token       = NULL;
	m->slack.signing_secret  = NULL;
	m->slack.webhook_path    = g_strdup("/slack");
	m->slack.listen_port     = 9880;
	/* bind_address stays NULL: loopback until signing_secret is set. */

	/* discord (disabled by default) */
	m->discord.enabled        = FALSE;
	m->discord.bot_token      = NULL;
	m->discord.public_key     = NULL;
	m->discord.application_id = NULL;
	m->discord.webhook_path   = g_strdup("/discord");
	m->discord.listen_port    = 9881;
	/* bind_address stays NULL: loopback until public_key is set. */

	/* sentry (disabled by default) */
	m->sentry.enabled         = FALSE;
	m->sentry.api_url         = g_strdup("https://sentry.io");
	m->sentry.auth_token      = NULL;
	m->sentry.organization    = NULL;
	m->sentry.webhook_secret  = NULL;
	m->sentry.webhook_path    = g_strdup("/sentry");
	m->sentry.listen_port     = 9882;
	/* bind_address stays NULL: loopback until webhook_secret is set. */

	/* caldav (disabled by default) */
	m->caldav.enabled                = FALSE;
	m->caldav.server_url             = NULL;
	m->caldav.username               = NULL;
	m->caldav.password               = NULL;
	m->caldav.calendar_path          = NULL;
	m->caldav.poll_interval_seconds  = 60;
	m->caldav.lookahead_minutes      = 15;

	/* serial (disabled by default) */
	m->serial.enabled          = FALSE;
	m->serial.device           = NULL;
	m->serial.baud_rate        = 9600;
	m->serial.data_bits        = 8;
	m->serial.stop_bits        = 1;
	m->serial.parity           = g_strdup("none");
	m->serial.line_mode        = TRUE;
	m->serial.read_timeout_ms  = 100;

	/* mastodon (disabled by default) */
	m->mastodon.enabled              = FALSE;
	m->mastodon.server_url           = g_strdup("https://mastodon.social");
	m->mastodon.access_token         = NULL;
	m->mastodon.auto_reconnect       = TRUE;
	m->mastodon.reconnect_interval_s = 10;

	/* astronomical (disabled by default) */
	m->astronomical.enabled                = FALSE;
	m->astronomical.latitude               = 0.0;
	m->astronomical.longitude              = 0.0;
	m->astronomical.elevation              = 0.0;
	m->astronomical.timezone               = g_strdup("UTC");
	m->astronomical.check_interval_seconds = 60;

	/* vault (disabled by default) */
	m->vault.enabled                  = FALSE;
	m->vault.address                  = g_strdup("http://127.0.0.1:8200");
	m->vault.token                    = NULL;
	m->vault.role_id                  = NULL;
	m->vault.secret_id                = NULL;
	m->vault.auth_method              = g_strdup("token");
	m->vault.namespace                = NULL;
	m->vault.auto_renew               = TRUE;
	m->vault.lease_watch_interval_s   = 60;

	/* ssh (disabled by default) */
	m->ssh.enabled                = FALSE;
	m->ssh.host                   = NULL;
	m->ssh.port                   = 22;
	m->ssh.user                   = NULL;
	m->ssh.password               = NULL;
	m->ssh.private_key_file       = NULL;
	m->ssh.public_key_file        = NULL;
	m->ssh.known_hosts_file       = NULL;
	m->ssh.strict_host_checking   = TRUE;
	m->ssh.use_agent              = TRUE;
	m->ssh.watch_command          = NULL;
	m->ssh.line_mode              = TRUE;
	m->ssh.auto_reconnect         = TRUE;
	m->ssh.reconnect_interval_s   = 10;

	/* shell */
	m->shell.enabled     = TRUE;
	m->shell.executable  = g_strdup("/bin/bash");
	m->shell.flag        = g_strdup("-c");
	m->shell.timeout_ms  = 5000;
	m->shell.on_error    = g_strdup("warn");

	/* qbittorrent */
	m->qbittorrent.enabled                  = FALSE;
	m->qbittorrent.url                      = g_strdup("http://localhost:8080");
	m->qbittorrent.username                 = g_strdup("admin");
	m->qbittorrent.password                 = NULL;
	m->qbittorrent.poll_interval_ms         = 5000;
	m->qbittorrent.stall_threshold_seconds  = 300;
	m->qbittorrent.free_space_threshold_gb    = 5;

	/*
	 * db_sqlite, db_postgres: the modules' own defaults, since their
	 * configure() takes every one of these as it stands.
	 */
	m->db_sqlite.enabled         = FALSE;
	m->db_sqlite.db_path         = NULL;
	m->db_sqlite.wal_mode        = TRUE;
	m->db_sqlite.busy_timeout_ms = 5000;
	m->db_sqlite.foreign_keys    = TRUE;

	m->db_postgres.enabled           = FALSE;
	m->db_postgres.connection_string = NULL;
	m->db_postgres.host              = NULL;
	m->db_postgres.port              = 5432;
	m->db_postgres.dbname            = NULL;
	m->db_postgres.user              = NULL;
	m->db_postgres.password          = NULL;
	m->db_postgres.sslmode           = NULL;

	/* udev */
	m->udev.enabled          = FALSE;
	m->udev.subsystem_filter = NULL;
	m->udev.devtype_filter   = NULL;
	m->udev.debounce_ms      = 0;

	/* fs_mount */
	m->fs_mount.enabled   = FALSE;
	m->fs_mount.watch_all = FALSE;

	/* fs_zfs */
	m->fs_zfs.enabled               = FALSE;
	m->fs_zfs.poll_interval_seconds = 60;
	m->fs_zfs.capacity_threshold    = 80;
	m->fs_zfs.zpool_path            = g_strdup("zpool");
	m->fs_zfs.zfs_path              = g_strdup("zfs");

	/* fs_btrfs */
	m->fs_btrfs.enabled               = FALSE;
	m->fs_btrfs.poll_interval_seconds = 60;
	m->fs_btrfs.capacity_threshold    = 80;
	m->fs_btrfs.btrfs_path            = g_strdup("btrfs");

	/* vm_proxmox */
	m->vm_proxmox.enabled                    = FALSE;
	m->vm_proxmox.host                       = NULL;
	m->vm_proxmox.token_id                   = NULL;
	m->vm_proxmox.token_secret               = NULL;
	m->vm_proxmox.verify_ssl                 = TRUE;
	m->vm_proxmox.poll_interval_seconds      = 30;
	m->vm_proxmox.resource_threshold_cpu     = 90;
	m->vm_proxmox.resource_threshold_memory  = 90;

	/* vm_virtmanager */
	m->vm_virtmanager.enabled              = FALSE;
	m->vm_virtmanager.uri                  = g_strdup("qemu:///system");
	m->vm_virtmanager.auto_reconnect       = TRUE;
	m->vm_virtmanager.reconnect_interval_s = 10;
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

PodConfig *
pod_config_new(void)
{
	return (PodConfig *)g_object_new(POD_TYPE_CONFIG, NULL);
}

/* ------------------------------------------------------------------ */
/* Loading: shared parser helper                                       */
/* ------------------------------------------------------------------ */

static gboolean
pod_config_parse_yaml(PodConfig    *self,
                      YamlParser   *parser,
                      GError      **error)
{
	YamlNode    *root_node;
	YamlMapping *root_map;

	root_node = yaml_parser_get_root(parser);
	if (root_node == NULL) {
		g_set_error_literal(error,
		                    POD_ERROR,
		                    POD_ERROR_CONFIG_PARSE,
		                    "YAML document has no root node");
		return FALSE;
	}

	root_map = yaml_node_get_mapping(root_node);
	if (root_map == NULL) {
		g_set_error_literal(error,
		                    POD_ERROR,
		                    POD_ERROR_CONFIG_PARSE,
		                    "YAML root is not a mapping");
		return FALSE;
	}

	return pod_config_populate_from_root(self, root_map, error);
}

/* ------------------------------------------------------------------ */
/* Loading: from file                                                  */
/* ------------------------------------------------------------------ */

gboolean
pod_config_load_from_file(PodConfig    *self,
                          const gchar  *path,
                          GError      **error)
{
	g_autoptr(YamlParser) parser = NULL;
	gboolean ok;

	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	parser = yaml_parser_new();

	ok = yaml_parser_load_from_file(parser, path, error);
	if (!ok)
		return FALSE;

	ok = pod_config_parse_yaml(self, parser, error);
	if (!ok)
		return FALSE;

	/* Remember the path for reload() */
	g_free(self->config_path);
	self->config_path = g_strdup(path);

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Loading: from string                                                */
/* ------------------------------------------------------------------ */

gboolean
pod_config_load_from_string(PodConfig    *self,
                            const gchar  *yaml_text,
                            GError      **error)
{
	g_autoptr(YamlParser) parser = NULL;
	gboolean ok;

	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(yaml_text != NULL, FALSE);

	parser = yaml_parser_new();

	ok = yaml_parser_load_from_data(parser, yaml_text, -1, error);
	if (!ok)
		return FALSE;

	return pod_config_parse_yaml(self, parser, error);
}

/* ------------------------------------------------------------------ */
/* Reload                                                              */
/* ------------------------------------------------------------------ */

gboolean
pod_config_reload(PodConfig  *self,
                  GError    **error)
{
	g_autoptr(PodConfig) fresh = NULL;

	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);

	if (self->config_path == NULL) {
		g_set_error_literal(error,
		                    POD_ERROR,
		                    POD_ERROR_CONFIG_INVALID,
		                    "No config file path set — nothing to reload");
		return FALSE;
	}

	/*
	 * Read the file into a config of its own: one that cannot be read, or
	 * is not a config, must leave the running settings as they are. Read
	 * once, since it may be another file the second time.
	 */
	fresh = pod_config_new();
	if (!pod_config_load_from_file(fresh, self->config_path, error))
		return FALSE;

	pod_config_exchange(self, fresh);
	return TRUE;
}

void
pod_config_exchange(PodConfig *self,
                    PodConfig *other)
{
	const gsize          from = G_STRUCT_OFFSET(PodConfig, modules);
	const gsize          size = sizeof(PodConfig) - from;
	g_autofree gpointer  held = NULL;

	g_return_if_fail(POD_IS_CONFIG(self));
	g_return_if_fail(POD_IS_CONFIG(other));

	/* Nothing but values and what they own, after the GObject. */
	held = g_memdup2((guint8 *)self + from, size);
	memcpy((guint8 *)self + from, (guint8 *)other + from, size);
	memcpy((guint8 *)other + from, held, size);
}

/* ------------------------------------------------------------------ */
/* Config search                                                       */
/* ------------------------------------------------------------------ */

gchar *
pod_config_find_yaml_config(void)
{
	const gchar *env_config;
	const gchar *xdg_config;
	gchar       *path;

	/* 1. $PODOMATION_CONFIG environment variable */
	env_config = g_getenv("PODOMATION_CONFIG");
	if (env_config != NULL && env_config[0] != '\0') {
		if (g_file_test(env_config, G_FILE_TEST_IS_REGULAR))
			return g_strdup(env_config);
	}

	/* 2. $XDG_CONFIG_HOME/podomation/config.yaml */
	xdg_config = g_get_user_config_dir();
	if (xdg_config != NULL) {
		path = g_build_filename(xdg_config, "podomation",
		                        "config.yaml", NULL);
		if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
			return path;
		g_free(path);
	}

	/* 3. /etc/podomation/config.yaml */
	path = g_strdup("/etc/podomation/config.yaml");
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

	/* 4. /usr/share/podomation/config.yaml */
	path = g_strdup("/usr/share/podomation/config.yaml");
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

	return NULL;
}

/* ------------------------------------------------------------------ */
/* Core settings getters / setters                                     */
/* ------------------------------------------------------------------ */

const gchar *
pod_config_get_log_level(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), "info");
	return self->log_level;
}

void
pod_config_set_log_level(PodConfig   *self,
                         const gchar *level)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->log_level);
	self->log_level = g_strdup(level);
}

guint
pod_config_get_graceful_shutdown_timeout(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), 5);
	return self->graceful_shutdown_timeout;
}

void
pod_config_set_graceful_shutdown_timeout(PodConfig *self,
                                         guint      seconds)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->graceful_shutdown_timeout = seconds;
}

const gchar *const *
pod_config_get_module_paths(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return (const gchar *const *)self->module_paths;
}

void
pod_config_set_module_paths(PodConfig           *self,
                            const gchar *const  *paths)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_strfreev(self->module_paths);
	self->module_paths = g_strdupv((gchar **)paths);
}

/* ------------------------------------------------------------------ */
/* DSL text                                                            */
/* ------------------------------------------------------------------ */

const gchar *
pod_config_get_pods_dsl(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return self->pods_dsl;
}

void
pod_config_set_pods_dsl(PodConfig   *self,
                        const gchar *dsl_text)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->pods_dsl);
	self->pods_dsl = g_strdup(dsl_text);
}

void
pod_config_append_pods_dsl(PodConfig   *self,
                           const gchar *dsl_text)
{
	gchar *combined;

	g_return_if_fail(POD_IS_CONFIG(self));
	g_return_if_fail(dsl_text != NULL);

	if (self->pods_dsl == NULL || self->pods_dsl[0] == '\0') {
		g_free(self->pods_dsl);
		self->pods_dsl = g_strdup(dsl_text);
	} else {
		combined = g_strconcat(self->pods_dsl, "\n", dsl_text, NULL);
		g_free(self->pods_dsl);
		self->pods_dsl = combined;
	}
}

/* ------------------------------------------------------------------ */
/* Module configs access                                               */
/* ------------------------------------------------------------------ */

PodModuleConfigs *
pod_config_get_modules(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return &self->modules;
}

/* ------------------------------------------------------------------ */
/* Config file path                                                    */
/* ------------------------------------------------------------------ */

const gchar *
pod_config_get_path(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return self->config_path;
}

/* ------------------------------------------------------------------ */
/* Validation                                                          */
/* ------------------------------------------------------------------ */

gboolean
pod_config_validate(PodConfig *self, GError **error)
{
	PodModuleConfigs *m;

	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);

	m = &self->modules;

	/* Email: enabled + NULL smtp_server */
	if (m->email.enabled && m->email.smtp_server == NULL)
	{
		g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
		                    "email module is enabled but smtp_server is NULL");
		return FALSE;
	}

	/* HTTP: enabled + port 0 */
	if (m->http.enabled && m->http.default_port == 0)
	{
		g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
		                    "http module is enabled but default_port is 0");
		return FALSE;
	}

	/* MQTT: enabled + NULL broker_uri */
	if (m->mq_mqtt.enabled && m->mq_mqtt.broker_uri == NULL)
	{
		g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
		                    "mqtt module is enabled but broker_uri is NULL");
		return FALSE;
	}

	/* GPIO: enabled + NULL chip_path */
	if (m->gpio.enabled && m->gpio.chip_path == NULL)
	{
		g_set_error_literal(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
		                    "gpio module is enabled but chip_path is NULL");
		return FALSE;
	}

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Engine settings                                                     */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_interpolation_strict(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->interpolation_strict;
}

void
pod_config_set_interpolation_strict(PodConfig *self, gboolean strict)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->interpolation_strict = strict;
}

guint
pod_config_get_handler_timeout_seconds(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), 30);
	return self->handler_timeout_seconds;
}

guint
pod_config_get_script_timeout_ms(PodConfig *self)
{
	guint seconds;

	g_return_val_if_fail(POD_IS_CONFIG(self), 30000);
	seconds = self->handler_timeout_seconds;
	if (seconds > 0)
		return (MIN(seconds, G_MAXUINT / 1000 - 2) + 1) * 1000;
	if (self->modules.process.timeout_seconds > 0)
		return MIN((guint)self->modules.process.timeout_seconds,
		           G_MAXUINT / 1000 - 1) * 1000;
	return POD_SUBPROCESS_NO_TIMEOUT;
}

void
pod_config_set_handler_timeout_seconds(PodConfig *self, guint seconds)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->handler_timeout_seconds = seconds;
}

/* ------------------------------------------------------------------ */
/* Hot reload                                                          */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_hot_reload_sighup(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), TRUE);
	return self->hot_reload_sighup;
}

void
pod_config_set_hot_reload_sighup(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->hot_reload_sighup = enabled;
}

gboolean
pod_config_get_hot_reload_watch_config(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->hot_reload_watch_config;
}

void
pod_config_set_hot_reload_watch_config(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->hot_reload_watch_config = enabled;
}

/* ------------------------------------------------------------------ */
/* Structured logging                                                  */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_structured_logging_enabled(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->structured_logging_enabled;
}

void
pod_config_set_structured_logging_enabled(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->structured_logging_enabled = enabled;
}

const gchar *
pod_config_get_structured_logging_format(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), "json");
	return self->structured_logging_format;
}

void
pod_config_set_structured_logging_format(PodConfig   *self,
                                         const gchar *format)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->structured_logging_format);
	self->structured_logging_format = g_strdup(format);
}

/* ------------------------------------------------------------------ */
/* Metrics export                                                      */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_metrics_enabled(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->metrics_enabled;
}

void
pod_config_set_metrics_enabled(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->metrics_enabled = enabled;
}

const gchar *
pod_config_get_metrics_bind_address(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), "127.0.0.1");
	return self->metrics_bind_address;
}

void
pod_config_set_metrics_bind_address(PodConfig   *self,
                                    const gchar *address)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->metrics_bind_address);
	self->metrics_bind_address = g_strdup(address);
}

guint16
pod_config_get_metrics_port(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), 9090);
	return self->metrics_port;
}

void
pod_config_set_metrics_port(PodConfig *self, guint16 port)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->metrics_port = port;
}

/* ------------------------------------------------------------------ */
/* Admin API                                                           */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_admin_enabled(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->admin_enabled;
}

void
pod_config_set_admin_enabled(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->admin_enabled = enabled;
}

const gchar *
pod_config_get_admin_socket_path(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return self->admin_socket_path;
}

void
pod_config_set_admin_socket_path(PodConfig   *self,
                                 const gchar *path)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->admin_socket_path);
	self->admin_socket_path = g_strdup(path);
}

/* ------------------------------------------------------------------ */
/* Secrets management                                                  */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_secrets_enabled(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->secrets_enabled;
}

void
pod_config_set_secrets_enabled(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->secrets_enabled = enabled;
}

const gchar *
pod_config_get_secrets_provider(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), "env");
	return self->secrets_provider;
}

void
pod_config_set_secrets_provider(PodConfig   *self,
                                const gchar *provider)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->secrets_provider);
	self->secrets_provider = g_strdup(provider);
}

/* ------------------------------------------------------------------ */
/* Variables                                                           */
/* ------------------------------------------------------------------ */

GHashTable *
pod_config_get_global_vars(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return self->global_vars;
}

GHashTable *
pod_config_get_pod_vars(PodConfig   *self,
                        const gchar *pod_name)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	g_return_val_if_fail(pod_name != NULL, NULL);

	if (self->pod_vars == NULL)
		return NULL;

	return g_hash_table_lookup(self->pod_vars, pod_name);
}

/* ------------------------------------------------------------------ */
/* Execution tracing                                                   */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_tracing_enabled(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->tracing_enabled;
}

void
pod_config_set_tracing_enabled(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->tracing_enabled = enabled;
}

/* ------------------------------------------------------------------ */
/* State persistence                                                   */
/* ------------------------------------------------------------------ */

gboolean
pod_config_get_state_persistence_enabled(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	return self->state_persistence_enabled;
}

void
pod_config_set_state_persistence_enabled(PodConfig *self, gboolean enabled)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->state_persistence_enabled = enabled;
}

const gchar *
pod_config_get_state_persistence_path(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return self->state_persistence_path;
}

void
pod_config_set_state_persistence_path(PodConfig *self, const gchar *path)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	g_free(self->state_persistence_path);
	self->state_persistence_path = g_strdup(path);
}

/* ------------------------------------------------------------------ */
/* Error recovery                                                      */
/* ------------------------------------------------------------------ */

guint
pod_config_get_pod_failure_threshold(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), 0);
	return self->pod_failure_threshold;
}

void
pod_config_set_pod_failure_threshold(PodConfig *self, guint threshold)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->pod_failure_threshold = threshold;
}

guint
pod_config_get_pod_recovery_interval_seconds(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), 0);
	return self->pod_recovery_interval_seconds;
}

void
pod_config_set_pod_recovery_interval_seconds(PodConfig *self, guint seconds)
{
	g_return_if_fail(POD_IS_CONFIG(self));
	self->pod_recovery_interval_seconds = seconds;
}

/* ------------------------------------------------------------------ */
/* Internal: foreach callbacks for YAML variables parsing              */
/* ------------------------------------------------------------------ */

/*
 * Callback for iterating variables.global: inserts each scalar
 * member as a string key-value pair into the GHashTable at user_data.
 */
static void
pod_config_load_vars_foreach(YamlMapping *mapping,
                             const gchar *member_name,
                             YamlNode    *member_node,
                             gpointer     user_data)
{
	GHashTable  *vars = (GHashTable *)user_data;
	const gchar *str_val;

	(void)mapping;

	str_val = yaml_node_get_string(member_node);
	if (str_val != NULL)
	{
		g_hash_table_insert(vars, g_strdup(member_name),
		                    g_strdup(str_val));
	}
}

/*
 * Callback for iterating variables.pods: each member is a pod name
 * whose value is a mapping of variable key-value pairs.
 */
static void
pod_config_load_pod_vars_foreach(YamlMapping *mapping,
                                 const gchar *member_name,
                                 YamlNode    *member_node,
                                 gpointer     user_data)
{
	GHashTable  *pod_vars = (GHashTable *)user_data;
	YamlMapping *pod_map;

	(void)mapping;

	pod_map = yaml_node_get_mapping(member_node);
	if (pod_map != NULL)
	{
		GHashTable *vars;

		vars = g_hash_table_new_full(g_str_hash, g_str_equal,
		                              g_free, g_free);
		yaml_mapping_foreach_member(pod_map,
		                             pod_config_load_vars_foreach,
		                             vars);
		g_hash_table_insert(pod_vars, g_strdup(member_name), vars);
	}
}

/* ------------------------------------------------------------------ */
/* Internal: populate config from a parsed YAML root mapping           */
/* ------------------------------------------------------------------ */

static gboolean
pod_config_populate_from_root(PodConfig    *self,
                              YamlMapping  *root,
                              GError      **error)
{
	YamlMapping  *engine_map;
	YamlMapping  *modules_map;
	YamlSequence *paths_seq;
	const gchar  *str_val;
	guint         i;
	guint         len;

	(void)error;  /* currently no error cases after parsing */

	/* ---- engine section ---- */
	engine_map = yaml_mapping_get_mapping_member(root, "engine");
	if (engine_map != NULL) {
		str_val = yaml_mapping_get_string_member(engine_map, "log_level");
		if (str_val != NULL) {
			g_free(self->log_level);
			self->log_level = g_strdup(str_val);
		}

		if (yaml_mapping_has_member(engine_map, "graceful_shutdown_timeout")) {
			self->graceful_shutdown_timeout =
				(guint)yaml_mapping_get_int_member(engine_map,
				                                   "graceful_shutdown_timeout");
		}

		pod_config_read_module_bool(engine_map, "interpolation_strict",
		                            &self->interpolation_strict);
		if (yaml_mapping_has_member(engine_map, "handler_timeout_seconds")) {
			self->handler_timeout_seconds =
				(guint)yaml_mapping_get_int_member(engine_map,
				                                   "handler_timeout_seconds");
		}

		/* hot_reload sub-section */
		{
			YamlMapping *hr_map;

			hr_map = yaml_mapping_get_mapping_member(engine_map, "hot_reload");
			if (hr_map != NULL) {
				pod_config_read_module_bool(hr_map, "sighup",
				                            &self->hot_reload_sighup);
				pod_config_read_module_bool(hr_map, "watch_config",
				                            &self->hot_reload_watch_config);
			}
		}

		/* structured_logging sub-section */
		{
			YamlMapping *sl_map;

			sl_map = yaml_mapping_get_mapping_member(engine_map,
			                                         "structured_logging");
			if (sl_map != NULL) {
				pod_config_read_module_bool(sl_map, "enabled",
				                            &self->structured_logging_enabled);
				pod_config_read_module_string(sl_map, "format",
				                              &self->structured_logging_format);
			}
		}

		/* metrics sub-section */
		{
			YamlMapping *mt_map;

			mt_map = yaml_mapping_get_mapping_member(engine_map, "metrics");
			if (mt_map != NULL) {
				pod_config_read_module_bool(mt_map, "enabled",
				                            &self->metrics_enabled);
				pod_config_read_module_string(mt_map, "bind_address",
				                              &self->metrics_bind_address);
				if (yaml_mapping_has_member(mt_map, "port")) {
					self->metrics_port =
						(guint16)yaml_mapping_get_int_member(mt_map,
						                                     "port");
				}
			}
		}

		/* admin sub-section */
		{
			YamlMapping *adm_map;

			adm_map = yaml_mapping_get_mapping_member(engine_map, "admin");
			if (adm_map != NULL) {
				pod_config_read_module_bool(adm_map, "enabled",
				                            &self->admin_enabled);
				pod_config_read_module_string(adm_map, "socket_path",
				                              &self->admin_socket_path);
			}
		}

		/* secrets sub-section */
		{
			YamlMapping *sec_map;

			sec_map = yaml_mapping_get_mapping_member(engine_map, "secrets");
			if (sec_map != NULL) {
				pod_config_read_module_bool(sec_map, "enabled",
				                            &self->secrets_enabled);
				pod_config_read_module_string(sec_map, "provider",
				                              &self->secrets_provider);
			}
		}

		/* tracing sub-section */
		pod_config_read_module_bool(engine_map, "tracing_enabled",
		                            &self->tracing_enabled);
		pod_config_read_module_string(engine_map, "trace_level",
		                              &self->trace_level);
		pod_config_read_module_string(engine_map, "trace_format",
		                              &self->trace_format);
		pod_config_read_module_string(engine_map, "trace_filter",
		                              &self->trace_filter);
		pod_config_read_module_bool(engine_map, "trace_redact",
		                            &self->trace_redact);
		{
			guint max_payload_uint = (guint)self->trace_max_payload;
			pod_config_read_module_uint(engine_map, "trace_max_payload",
			                            &max_payload_uint);
			self->trace_max_payload = (gsize)max_payload_uint;
		}

		/* state_persistence sub-section */
		{
			YamlMapping *sp_map;

			sp_map = yaml_mapping_get_mapping_member(engine_map,
			                                         "state_persistence");
			if (sp_map != NULL) {
				pod_config_read_module_bool(sp_map, "enabled",
				                            &self->state_persistence_enabled);
				pod_config_read_module_string(sp_map, "path",
				                              &self->state_persistence_path);
			}
		}

		/* error_recovery sub-section */
		{
			YamlMapping *er_map;

			er_map = yaml_mapping_get_mapping_member(engine_map,
			                                         "error_recovery");
			if (er_map != NULL) {
				pod_config_read_module_uint(er_map, "failure_threshold",
				                            &self->pod_failure_threshold);
				pod_config_read_module_uint(er_map, "recovery_interval_seconds",
				                            &self->pod_recovery_interval_seconds);
			}
		}
	}

	/*
	 * ---- module_paths section ----
	 *
	 * A configured list REPLACES the built-in system paths; it does not
	 * extend them. This used to append, which put /usr/lib64 and /usr/lib
	 * ahead of whatever the file named -- and
	 * pod_module_manager_register() refuses the second module of a given
	 * name, so first found wins. An installed copy therefore shadowed the
	 * configured or tree-built one every time, silently: the shadowed
	 * module is skipped with a debug line saying the name is "already
	 * registered", which reads like a duplicate in the configuration
	 * rather than like the wrong build being loaded.
	 *
	 * docs/configuration.org has said "setting module_paths in YAML
	 * replaces the default paths entirely" throughout, and --module-path
	 * has always replaced -- with the reason written out at that one call
	 * site in clients/cli/main.c. This is the same rule, where the value
	 * arrives.
	 */
	paths_seq = yaml_mapping_get_sequence_member(root, "module_paths");
	if (paths_seq != NULL)
	{
		len = yaml_sequence_get_length(paths_seq);
		if (len > 0)
		{
			gchar **replacement;

			replacement = g_new0(gchar *, len + 1);

			for (i = 0; i < len; i++)
			{
				str_val = yaml_sequence_get_string_element(paths_seq, i);
				replacement[i] = g_strdup(str_val);
			}
			replacement[len] = NULL;

			g_strfreev(self->module_paths);
			self->module_paths = replacement;
		}
	}

	/* ---- pods section (raw DSL text) ---- */
	str_val = yaml_mapping_get_string_member(root, "pods");
	if (str_val != NULL) {
		g_free(self->pods_dsl);
		self->pods_dsl = g_strdup(str_val);
	}

	/* ---- variables section ---- */
	{
		YamlMapping *vars_map;

		vars_map = yaml_mapping_get_mapping_member(root, "variables");
		if (vars_map != NULL)
		{
			YamlMapping *global_map;
			YamlMapping *pods_map;

			/* variables.global: flat key->value */
			global_map = yaml_mapping_get_mapping_member(vars_map,
			                                              "global");
			if (global_map != NULL)
			{
				yaml_mapping_foreach_member(
				    global_map,
				    pod_config_load_vars_foreach,
				    self->global_vars);
			}

			/* variables.pods: pod_name -> {key->value} */
			pods_map = yaml_mapping_get_mapping_member(vars_map,
			                                            "pods");
			if (pods_map != NULL)
			{
				yaml_mapping_foreach_member(
				    pods_map,
				    pod_config_load_pod_vars_foreach,
				    self->pod_vars);
			}
		}
	}

	/* ---- modules section ---- */
	modules_map = yaml_mapping_get_mapping_member(root, "modules");
	if (modules_map != NULL)
		pod_config_load_module_configs(self, modules_map);

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Internal: helper to read a single module's mapping into its struct  */
/* ------------------------------------------------------------------ */

/*
 * The keys the loader below has asked for, as "<map address>/<key>", on
 * the thread that is loading; NULL outside pod_config_load_module_configs().
 * Whatever is in a module's block and was never asked for is a key this
 * file does not know, which used to vanish without a word.
 */
static GPrivate module_keys_read = G_PRIVATE_INIT(NULL);

static void
pod_config_note_key(YamlMapping *map,
                    const gchar *key)
{
	GHashTable *read = g_private_get(&module_keys_read);

	if (read != NULL)
		g_hash_table_add(read, g_strdup_printf("%p/%s", (gpointer)map, key));
}

/**
 * pod_config_expand_env_vars:
 *
 * Expand `${VAR_NAME}` references in @input using g_getenv().
 * Unset variables expand to empty string, and set @unresolved (nullable),
 * as an empty one does. Returns a newly allocated string that the caller
 * must free with g_free().
 */
static gchar *
pod_config_expand_env_vars(const gchar *input,
                           gboolean    *unresolved)
{
	GString     *result;
	const gchar *p;
	const gchar *start;

	if (input == NULL)
		return NULL;

	/* Fast path: no env vars */
	if (strstr(input, "${") == NULL)
		return g_strdup(input);

	result = g_string_new(NULL);
	p = input;

	while (*p != '\0') {
		if (p[0] == '$' && p[1] == '{') {
			const gchar *close;
			const gchar *env_val;

			start = p + 2;
			close = strchr(start, '}');
			if (close != NULL && close > start) {
				g_autofree gchar *var_name = NULL;

				var_name = g_strndup(start, (gsize)(close - start));
				env_val  = g_getenv(var_name);
				if (env_val != NULL && *env_val != '\0')
					g_string_append(result, env_val);
				else if (unresolved != NULL)
					*unresolved = TRUE;
				p = close + 1;
			} else {
				g_string_append_c(result, *p);
				p++;
			}
		} else {
			g_string_append_c(result, *p);
			p++;
		}
	}

	return g_string_free(result, FALSE);
}

gboolean
pod_config_setting_is_inbound_credential(const gchar *name)
{
	static const gchar *const names[] = {
		"signing_secret", "webhook_secret", "public_key",
		"auth_user", "auth_pass", NULL
	};
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(name != NULL, FALSE);

	key = g_strdelimit(g_strdup(name), "-", '_');
	return g_strv_contains(names, key);
}

gchar *
pod_config_expand_setting(const gchar *name,
                          const gchar *value,
                          gboolean    *unresolved)
{
	g_autofree gchar *expanded = NULL;
	gboolean          missing = FALSE;

	g_return_val_if_fail(name != NULL, NULL);

	expanded = pod_config_expand_env_vars(value, &missing);
	if (unresolved != NULL)
		*unresolved = missing;

	if (missing && pod_config_setting_is_inbound_credential(name))
		return g_strdup("");

	return (gchar *)g_steal_pointer(&expanded);
}

/**
 * pod_config_read_module_string:
 *
 * If @key exists in @map, replace the target gchar** field.
 */
static void
pod_config_read_module_string(YamlMapping  *map,
                              const gchar  *key,
                              gchar       **field)
{
	const gchar *val;

	pod_config_note_key(map, key);
	val = yaml_mapping_get_string_member(map, key);
	if (val != NULL) {
		g_free(*field);
		*field = pod_config_expand_setting(key, val, NULL);
	}
}

/**
 * pod_config_read_module_uint:
 *
 * If @key exists in @map, write into @field.
 */
static void
pod_config_read_module_uint(YamlMapping *map,
                            const gchar *key,
                            guint       *field)
{
	pod_config_note_key(map, key);
	if (yaml_mapping_has_member(map, key))
		*field = (guint)yaml_mapping_get_int_member(map, key);
}

static void
pod_config_read_module_double(YamlMapping *map,
                              const gchar *key,
                              gdouble     *field)
{
	pod_config_note_key(map, key);
	if (yaml_mapping_has_member(map, key))
		*field = yaml_mapping_get_double_member(map, key);
}

/*
 * Collect one member of an `options:` mapping. Every value is kept as a
 * string; the consumer knows the target property's real type and converts
 * there, which is the only place that knowledge exists.
 */
static void
pod_config_collect_option(YamlMapping *mapping,
                          const gchar *member_name,
                          YamlNode    *member_node,
                          gpointer     user_data)
{
	GHashTable  *out = user_data;
	const gchar *scalar;

	(void)mapping;

	if (member_name == NULL || member_node == NULL)
		return;

	/* A nested mapping or sequence has no string form to hand a GObject
	 * property, so say so rather than storing something meaningless. */
	scalar = yaml_node_get_scalar(member_node);
	if (scalar == NULL) {
		g_warning("pod-config: options.%s is not a scalar; skipping",
		          member_name);
		return;
	}

	g_hash_table_insert(out,
	                    g_strdup(member_name),
	                    pod_config_expand_env_vars(scalar, NULL));
}

/**
 * pod_config_read_module_options:
 *
 * Reads an `options:` sub-mapping into @field as string key/value pairs.
 *
 * This is the escape hatch for provider settings that have no named key of
 * their own. The ai-glib clients expose every option they accept as a
 * GObject property, so a generic pass-through reaches all of them --
 * including the ones added after this code was written -- where a named
 * key per option would need editing on every upstream release.
 */
static void
pod_config_read_module_options(YamlMapping  *map,
                               GHashTable  **field)
{
	YamlMapping *opts;

	pod_config_note_key(map, "options");
	opts = yaml_mapping_get_mapping_member(map, "options");
	if (opts == NULL)
		return;

	if (*field == NULL)
		*field = g_hash_table_new_full(g_str_hash, g_str_equal,
		                               g_free, g_free);

	yaml_mapping_foreach_member(opts, pod_config_collect_option, *field);
}

/**
 * pod_config_read_module_bool:
 *
 * If @key exists in @map, write into @field.
 */
static void
pod_config_read_module_bool(YamlMapping *map,
                            const gchar *key,
                            gboolean    *field)
{
	pod_config_note_key(map, key);
	if (yaml_mapping_has_member(map, key))
		*field = yaml_mapping_get_boolean_member(map, key);
}

/* ------------------------------------------------------------------ */
/* Internal: load all module config sections                           */
/* ------------------------------------------------------------------ */

static void
pod_config_load_module_structs(PodConfig   *self,
                               YamlMapping *modules_map)
{
	YamlMapping      *mod;
	PodModuleConfigs *m = &self->modules;

	/* timer */
	mod = yaml_mapping_get_mapping_member(modules_map, "timer");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->timer.enabled);
	}

	/* cron */
	mod = yaml_mapping_get_mapping_member(modules_map, "cron");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->cron.enabled);
	}

	/* http */
	mod = yaml_mapping_get_mapping_member(modules_map, "http");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->http.enabled);
		pod_config_read_module_uint(mod, "default_port",
		                            &m->http.default_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->http.bind_address);
		pod_config_read_module_string(mod, "auth_user",
		                              &m->http.auth_user);
		pod_config_read_module_string(mod, "auth_pass",
		                              &m->http.auth_pass);
		pod_config_read_module_bool(mod, "enable_body_parsing",
		                            &m->http.enable_body_parsing);
	}

	/* inotify */
	mod = yaml_mapping_get_mapping_member(modules_map, "inotify");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->inotify.enabled);
	}

	/* process */
	mod = yaml_mapping_get_mapping_member(modules_map, "process");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->process.enabled);
		pod_config_read_module_uint(mod, "timeout_seconds",
		                            &m->process.timeout_seconds);
	}

	/* email */
	mod = yaml_mapping_get_mapping_member(modules_map, "email");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->email.enabled);
		pod_config_read_module_string(mod, "smtp_server",
		                              &m->email.smtp_server);
		pod_config_read_module_uint(mod, "smtp_port", &m->email.smtp_port);
		pod_config_read_module_string(mod, "smtp_protocol",
		                              &m->email.smtp_protocol);
		pod_config_read_module_string(mod, "smtp_user", &m->email.smtp_user);
		pod_config_read_module_string(mod, "smtp_pass", &m->email.smtp_pass);
		pod_config_read_module_string(mod, "imap_server",
		                              &m->email.imap_server);
		pod_config_read_module_uint(mod, "imap_port", &m->email.imap_port);
		pod_config_read_module_string(mod, "imap_protocol",
		                              &m->email.imap_protocol);
		pod_config_read_module_string(mod, "imap_user", &m->email.imap_user);
		pod_config_read_module_string(mod, "imap_pass", &m->email.imap_pass);
		pod_config_read_module_string(mod, "imap_mailbox",
		                              &m->email.imap_mailbox);
		pod_config_read_module_uint(mod, "imap_poll_interval_ms",
		                            &m->email.imap_poll_interval_ms);
		pod_config_read_module_string(mod, "tls_ca_file",
		                              &m->email.tls_ca_file);
	}

	/* network */
	mod = yaml_mapping_get_mapping_member(modules_map, "network");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->network.enabled);
		pod_config_read_module_uint(mod, "timeout_seconds",
		                            &m->network.timeout_seconds);
		pod_config_read_module_string(mod, "default_user_agent",
		                              &m->network.default_user_agent);
		pod_config_read_module_uint(mod, "max_redirects",
		                            &m->network.max_redirects);
	}

	/* mqtt */
	mod = yaml_mapping_get_mapping_member(modules_map, "mq_mqtt");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->mq_mqtt.enabled);
		pod_config_read_module_string(mod, "broker_uri",
		                              &m->mq_mqtt.broker_uri);
		pod_config_read_module_string(mod, "client_id",
		                              &m->mq_mqtt.client_id);
		pod_config_read_module_uint(mod, "keepalive_seconds",
		                            &m->mq_mqtt.keepalive_seconds);
	}

	/* gpio */
	mod = yaml_mapping_get_mapping_member(modules_map, "gpio");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->gpio.enabled);
	}

	/* public_ip */
	mod = yaml_mapping_get_mapping_member(modules_map, "public_ip");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->public_ip.enabled);
		pod_config_read_module_string(mod, "check_url",
		                              &m->public_ip.check_url);
		pod_config_read_module_uint(mod, "interval_seconds",
		                            &m->public_ip.interval_seconds);
	}

	/* webhook */
	mod = yaml_mapping_get_mapping_member(modules_map, "webhook");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->webhook.enabled);
		pod_config_read_module_uint(mod, "timeout_seconds",
		                            &m->webhook.timeout_seconds);
	}

	/* print */
	mod = yaml_mapping_get_mapping_member(modules_map, "print");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->print.enabled);
	}

	/* log */
	mod = yaml_mapping_get_mapping_member(modules_map, "log");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->log.enabled);
	}

	/* system */
	mod = yaml_mapping_get_mapping_member(modules_map, "system");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->system.enabled);
	}

	/* engine_event */
	mod = yaml_mapping_get_mapping_member(modules_map, "engine_event");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->engine_event.enabled);
	}

	/* dbus */
	mod = yaml_mapping_get_mapping_member(modules_map, "dbus");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->dbus.enabled);
		pod_config_read_module_bool(mod, "use_system_bus",
		                            &m->dbus.use_system_bus);
	}

	/* journal */
	mod = yaml_mapping_get_mapping_member(modules_map, "journal");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->journal.enabled);
		pod_config_read_module_string(mod, "match_unit",
		                              &m->journal.match_unit);
		pod_config_read_module_string(mod, "match_pattern",
		                              &m->journal.match_pattern);
	}

	/* exec_pipe */
	mod = yaml_mapping_get_mapping_member(modules_map, "exec_pipe");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->exec_pipe.enabled);
		pod_config_read_module_uint(mod, "max_line_length",
		                            &m->exec_pipe.max_line_length);
	}

	/* socket */
	mod = yaml_mapping_get_mapping_member(modules_map, "socket");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->socket.enabled);
		pod_config_read_module_string(mod, "default_address",
		                              &m->socket.default_address);
		pod_config_read_module_uint(mod, "default_port",
		                            &m->socket.default_port);
	}

	/* cert_monitor */
	mod = yaml_mapping_get_mapping_member(modules_map, "cert_monitor");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->cert_monitor.enabled);
		pod_config_read_module_uint(mod, "warning_days",
		                            &m->cert_monitor.warning_days);
		pod_config_read_module_uint(mod, "check_interval_seconds",
		                            &m->cert_monitor.check_interval_seconds);
	}

	/* dns_monitor */
	mod = yaml_mapping_get_mapping_member(modules_map, "dns_monitor");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->dns_monitor.enabled);
		pod_config_read_module_uint(mod, "check_interval_seconds",
		                            &m->dns_monitor.check_interval_seconds);
	}

	/* state_store */
	mod = yaml_mapping_get_mapping_member(modules_map, "state_store");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->state_store.enabled);
		pod_config_read_module_string(mod, "db_path",
		                              &m->state_store.db_path);
	}

	/* rate_limiter */
	mod = yaml_mapping_get_mapping_member(modules_map, "rate_limiter");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->rate_limiter.enabled);
		pod_config_read_module_uint(mod, "default_max_events",
		                            &m->rate_limiter.default_max_events);
		pod_config_read_module_uint(mod, "default_window_seconds",
		                            &m->rate_limiter.default_window_seconds);
	}

	/* aggregate */
	mod = yaml_mapping_get_mapping_member(modules_map, "aggregate");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->aggregate.enabled);
		pod_config_read_module_uint(mod, "default_window_ms",
		                            &m->aggregate.default_window_ms);
		pod_config_read_module_uint(mod, "default_max_events",
		                            &m->aggregate.default_max_events);
	}

	/* transform */
	mod = yaml_mapping_get_mapping_member(modules_map, "transform");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->transform.enabled);
	}

	/* container */
	mod = yaml_mapping_get_mapping_member(modules_map, "container");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->container.enabled);
		pod_config_read_module_string(mod, "socket_path",
		                              &m->container.socket_path);
		pod_config_read_module_string(mod, "default_connection",
		                              &m->container.default_connection);
		pod_config_read_module_uint(mod, "reconnect_delay_ms",
		                            (guint *)&m->container.reconnect_delay_ms);
		pod_config_read_module_uint(mod, "max_reconnects",
		                            (guint *)&m->container.max_reconnects);
		pod_config_read_module_uint(mod, "request_timeout_seconds",
		                            (guint *)&m->container.request_timeout_seconds);
	}

	/* matrix */
	mod = yaml_mapping_get_mapping_member(modules_map, "matrix");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->matrix.enabled);
		pod_config_read_module_string(mod, "homeserver",
		                              &m->matrix.homeserver);
		pod_config_read_module_string(mod, "access_token",
		                              &m->matrix.access_token);
		pod_config_read_module_string(mod, "user_id", &m->matrix.user_id);
	}

	/* metrics */
	mod = yaml_mapping_get_mapping_member(modules_map, "metrics");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->metrics.enabled);
		pod_config_read_module_string(mod, "endpoint", &m->metrics.endpoint);
		pod_config_read_module_string(mod, "protocol", &m->metrics.protocol);
		pod_config_read_module_uint(mod, "flush_interval_seconds",
		                            &m->metrics.flush_interval_seconds);
	}

	/* healthcheck */
	mod = yaml_mapping_get_mapping_member(modules_map, "healthcheck");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->healthcheck.enabled);
		pod_config_read_module_uint(mod, "default_interval_seconds",
		                            &m->healthcheck.default_interval_seconds);
		pod_config_read_module_uint(mod, "default_timeout_seconds",
		                            &m->healthcheck.default_timeout_seconds);
		pod_config_read_module_uint(mod, "consecutive_failures",
		                            &m->healthcheck.consecutive_failures);
	}

	/* mq_fifo */
	mod = yaml_mapping_get_mapping_member(modules_map, "mq_fifo");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->mq_fifo.enabled);
		pod_config_read_module_string(mod, "fifo_dir",
		                              &m->mq_fifo.fifo_dir);
		pod_config_read_module_bool(mod, "line_delimited",
		                            &m->mq_fifo.line_delimited);
		pod_config_read_module_bool(mod, "create_on_subscribe",
		                            &m->mq_fifo.create_on_subscribe);
	}

	/* mq_mqueue */
	mod = yaml_mapping_get_mapping_member(modules_map, "mq_mqueue");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->mq_mqueue.enabled);
		pod_config_read_module_string(mod, "queue_prefix",
		                              &m->mq_mqueue.queue_prefix);
		pod_config_read_module_uint(mod, "max_msg_size",
		                            &m->mq_mqueue.max_msg_size);
		pod_config_read_module_uint(mod, "max_msgs",
		                            &m->mq_mqueue.max_msgs);
		pod_config_read_module_bool(mod, "create_on_subscribe",
		                            &m->mq_mqueue.create_on_subscribe);
	}

	/* ai_chat */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_chat");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->ai_chat.enabled);
		pod_config_read_module_string(mod, "provider",
		                              &m->ai_chat.provider);
		pod_config_read_module_string(mod, "api_key",
		                              &m->ai_chat.api_key);
		pod_config_read_module_string(mod, "model", &m->ai_chat.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_chat.system_prompt);
		pod_config_read_module_uint(mod, "max_tokens",
		                            &m->ai_chat.max_tokens);
		pod_config_read_module_bool(mod, "stream", &m->ai_chat.stream);
		pod_config_read_module_string(mod, "base_url",
		                              &m->ai_chat.base_url);
		pod_config_read_module_options(mod, &m->ai_chat.options);
	}

	/* ai_claude_code */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_claude_code");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->ai_claude_code.enabled);
		pod_config_read_module_string(mod, "model",
		                              &m->ai_claude_code.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_claude_code.system_prompt);
		pod_config_read_module_uint(mod, "max_tokens",
		                            &m->ai_claude_code.max_tokens);
		pod_config_read_module_string(mod, "session_id",
		                              &m->ai_claude_code.session_id);
		pod_config_read_module_bool(mod, "session_persist",
		                            &m->ai_claude_code.session_persist);
		pod_config_read_module_bool(mod, "skip_permissions",
		                            &m->ai_claude_code.skip_permissions);
		pod_config_read_module_string(mod, "working_directory",
		                              &m->ai_claude_code.working_directory);
		pod_config_read_module_options(mod, &m->ai_claude_code.options);
	}

	/* ai_opencode */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_opencode");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->ai_opencode.enabled);
		pod_config_read_module_string(mod, "model",
		                              &m->ai_opencode.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_opencode.system_prompt);
		pod_config_read_module_uint(mod, "max_tokens",
		                            &m->ai_opencode.max_tokens);
		pod_config_read_module_string(mod, "session_id",
		                              &m->ai_opencode.session_id);
		pod_config_read_module_bool(mod, "session_persist",
		                            &m->ai_opencode.session_persist);
		pod_config_read_module_bool(mod, "skip_permissions",
		                            &m->ai_opencode.skip_permissions);
		pod_config_read_module_string(mod, "working_directory",
		                              &m->ai_opencode.working_directory);
		pod_config_read_module_options(mod, &m->ai_opencode.options);
	}
	/* ai_antigravity */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_antigravity");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->ai_antigravity.enabled);
		pod_config_read_module_string(mod, "model",
		                              &m->ai_antigravity.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_antigravity.system_prompt);
		pod_config_read_module_string(mod, "session_id",
		                              &m->ai_antigravity.session_id);
		pod_config_read_module_bool(mod, "session_persist",
		                            &m->ai_antigravity.session_persist);
		pod_config_read_module_bool(mod, "skip_permissions",
		                            &m->ai_antigravity.skip_permissions);
		pod_config_read_module_string(mod, "working_directory",
		                              &m->ai_antigravity.working_directory);
		pod_config_read_module_options(mod, &m->ai_antigravity.options);
	}
	/* ai_cursor */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_cursor");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->ai_cursor.enabled);
		pod_config_read_module_string(mod, "model",
		                              &m->ai_cursor.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_cursor.system_prompt);
		pod_config_read_module_string(mod, "session_id",
		                              &m->ai_cursor.session_id);
		pod_config_read_module_bool(mod, "session_persist",
		                            &m->ai_cursor.session_persist);
		pod_config_read_module_bool(mod, "skip_permissions",
		                            &m->ai_cursor.skip_permissions);
		pod_config_read_module_string(mod, "working_directory",
		                              &m->ai_cursor.working_directory);
		pod_config_read_module_options(mod, &m->ai_cursor.options);
	}
	/* ai_codex_cli */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_codex_cli");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->ai_codex_cli.enabled);
		pod_config_read_module_string(mod, "model",
		                              &m->ai_codex_cli.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_codex_cli.system_prompt);
		pod_config_read_module_string(mod, "session_id",
		                              &m->ai_codex_cli.session_id);
		pod_config_read_module_bool(mod, "session_persist",
		                            &m->ai_codex_cli.session_persist);
		pod_config_read_module_bool(mod, "skip_permissions",
		                            &m->ai_codex_cli.skip_permissions);
		pod_config_read_module_string(mod, "working_directory",
		                              &m->ai_codex_cli.working_directory);
		pod_config_read_module_options(mod, &m->ai_codex_cli.options);
	}

	/* ai_grok_build */
	mod = yaml_mapping_get_mapping_member(modules_map, "ai_grok_build");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->ai_grok_build.enabled);
		pod_config_read_module_string(mod, "model",
		                              &m->ai_grok_build.model);
		pod_config_read_module_string(mod, "system_prompt",
		                              &m->ai_grok_build.system_prompt);
		pod_config_read_module_string(mod, "session_id",
		                              &m->ai_grok_build.session_id);
		pod_config_read_module_bool(mod, "session_persist",
		                            &m->ai_grok_build.session_persist);
		pod_config_read_module_bool(mod, "skip_permissions",
		                            &m->ai_grok_build.skip_permissions);
		pod_config_read_module_string(mod, "permission_mode",
		                              &m->ai_grok_build.permission_mode);
		pod_config_read_module_string(mod, "allowed_tools",
		                              &m->ai_grok_build.allowed_tools);
		pod_config_read_module_string(mod, "disallowed_tools",
		                              &m->ai_grok_build.disallowed_tools);
		pod_config_read_module_string(mod, "sandbox",
		                              &m->ai_grok_build.sandbox);
		pod_config_read_module_uint(mod, "max_turns",
		                            &m->ai_grok_build.max_turns);
		pod_config_read_module_string(mod, "agent",
		                              &m->ai_grok_build.agent);
		pod_config_read_module_string(mod, "rules",
		                              &m->ai_grok_build.rules);
		pod_config_read_module_bool(mod, "disable_web_search",
		                            &m->ai_grok_build.disable_web_search);
		pod_config_read_module_string(mod, "effort",
		                              &m->ai_grok_build.effort);
		pod_config_read_module_string(mod, "working_directory",
		                              &m->ai_grok_build.working_directory);
		pod_config_read_module_options(mod, &m->ai_grok_build.options);
	}

	/* dlq */
	mod = yaml_mapping_get_mapping_member(modules_map, "dlq");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->dlq.enabled);
		pod_config_read_module_string(mod, "store_path",
		                              &m->dlq.store_path);
	}

	/* event_store */
	mod = yaml_mapping_get_mapping_member(modules_map, "event_store");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->event_store.enabled);
		pod_config_read_module_string(mod, "store_path",
		                              &m->event_store.store_path);
		pod_config_read_module_bool(mod, "recording",
		                            &m->event_store.recording);
	}

	/* homeassistant */
	mod = yaml_mapping_get_mapping_member(modules_map, "homeassistant");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->homeassistant.enabled);
		pod_config_read_module_string(mod, "url",
		                              &m->homeassistant.url);
		pod_config_read_module_string(mod, "access_token",
		                              &m->homeassistant.access_token);
		pod_config_read_module_bool(mod, "auto_reconnect",
		                            &m->homeassistant.auto_reconnect);
		pod_config_read_module_uint(mod, "reconnect_interval_s",
		                            &m->homeassistant.reconnect_interval_s);

		{
			YamlSequence *filters;

			pod_config_note_key(mod, "event_filters");
			filters = yaml_mapping_get_sequence_member(mod, "event_filters");
			if (filters != NULL) {
				guint i;
				guint len;
				GPtrArray *arr;

				len = yaml_sequence_get_length(filters);
				arr = g_ptr_array_new();
				for (i = 0; i < len; i++) {
					const gchar *val;

					val = yaml_sequence_get_string_element(filters, i);
					if (val != NULL)
						g_ptr_array_add(arr, g_strdup(val));
				}
				g_ptr_array_add(arr, NULL);
				g_strfreev(m->homeassistant.event_filters);
				m->homeassistant.event_filters = (GStrv)g_ptr_array_free(arr, FALSE);
			}
		}
	}

	/* gotify */
	mod = yaml_mapping_get_mapping_member(modules_map, "gotify");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->gotify.enabled);
		pod_config_read_module_string(mod, "url",
		                              &m->gotify.url);
		pod_config_read_module_string(mod, "client_token",
		                              &m->gotify.client_token);
		pod_config_read_module_string(mod, "app_token",
		                              &m->gotify.app_token);
		pod_config_read_module_bool(mod, "auto_reconnect",
		                            &m->gotify.auto_reconnect);
		pod_config_read_module_uint(mod, "reconnect_interval_s",
		                            &m->gotify.reconnect_interval_s);

		{
			const gchar *prio_str;

			pod_config_note_key(mod, "default_priority");
			prio_str = yaml_mapping_get_string_member(mod,
			                                          "default_priority");
			if (prio_str != NULL)
				m->gotify.default_priority = g_ascii_strtoll(
				    prio_str, NULL, 10);
		}
	}

	/* regex */
	mod = yaml_mapping_get_mapping_member(modules_map, "regex");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->regex.enabled);
	}

	/* git */
	mod = yaml_mapping_get_mapping_member(modules_map, "git");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->git.enabled);
		pod_config_read_module_uint(mod, "poll_interval",
		                            &m->git.poll_interval);
	}

	/* github */
	mod = yaml_mapping_get_mapping_member(modules_map, "github");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->github.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->github.api_url);
		pod_config_read_module_string(mod, "webhook_secret",
		                              &m->github.webhook_secret);
		pod_config_read_module_string(mod, "access_token",
		                              &m->github.access_token);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->github.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->github.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->github.bind_address);
	}

	/* gitlab */
	mod = yaml_mapping_get_mapping_member(modules_map, "gitlab");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->gitlab.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->gitlab.api_url);
		pod_config_read_module_string(mod, "webhook_secret",
		                              &m->gitlab.webhook_secret);
		pod_config_read_module_string(mod, "access_token",
		                              &m->gitlab.access_token);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->gitlab.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->gitlab.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->gitlab.bind_address);
	}

	/* rss */
	mod = yaml_mapping_get_mapping_member(modules_map, "rss");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->rss.enabled);
		pod_config_read_module_uint(mod, "poll_interval_seconds",
		                            &m->rss.poll_interval_seconds);
		pod_config_read_module_uint(mod, "max_items_per_feed",
		                            &m->rss.max_items_per_feed);
	}

	/* ntfy */
	mod = yaml_mapping_get_mapping_member(modules_map, "ntfy");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->ntfy.enabled);
		pod_config_read_module_string(mod, "server_url",
		                              &m->ntfy.server_url);
		pod_config_read_module_string(mod, "access_token",
		                              &m->ntfy.access_token);
		pod_config_read_module_string(mod, "username", &m->ntfy.username);
		pod_config_read_module_string(mod, "password", &m->ntfy.password);
		pod_config_read_module_bool(mod, "auto_reconnect",
		                            &m->ntfy.auto_reconnect);
		pod_config_read_module_uint(mod, "reconnect_interval_s",
		                            &m->ntfy.reconnect_interval_s);
	}

	/* redis */
	mod = yaml_mapping_get_mapping_member(modules_map, "redis");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->redis.enabled);
		pod_config_read_module_string(mod, "host", &m->redis.host);
		pod_config_read_module_uint(mod, "port", &m->redis.port);
		pod_config_read_module_string(mod, "password", &m->redis.password);
		pod_config_read_module_uint(mod, "db_index", &m->redis.db_index);
		pod_config_read_module_bool(mod, "use_tls", &m->redis.use_tls);
		pod_config_read_module_uint(mod, "connect_timeout_ms",
		                            &m->redis.connect_timeout_ms);
	}

	/* kubernetes */
	mod = yaml_mapping_get_mapping_member(modules_map, "kubernetes");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->kubernetes.enabled);
		pod_config_read_module_string(mod, "kubeconfig_path",
		                              &m->kubernetes.kubeconfig_path);
		pod_config_read_module_string(mod, "api_server",
		                              &m->kubernetes.api_server);
		pod_config_read_module_string(mod, "token", &m->kubernetes.token);
		pod_config_read_module_string(mod, "ca_cert_path",
		                              &m->kubernetes.ca_cert_path);
		pod_config_read_module_string(mod, "namespace",
		                              &m->kubernetes.namespace);
		pod_config_read_module_bool(mod, "in_cluster",
		                            &m->kubernetes.in_cluster);
		pod_config_read_module_uint(mod, "poll_interval_seconds",
		                            &m->kubernetes.poll_interval_seconds);
	}

	/* gitea */
	mod = yaml_mapping_get_mapping_member(modules_map, "gitea");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->gitea.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->gitea.api_url);
		pod_config_read_module_string(mod, "access_token",
		                              &m->gitea.access_token);
		pod_config_read_module_string(mod, "webhook_secret",
		                              &m->gitea.webhook_secret);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->gitea.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->gitea.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->gitea.bind_address);
	}

	/* forgejo */
	mod = yaml_mapping_get_mapping_member(modules_map, "forgejo");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->forgejo.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->forgejo.api_url);
		pod_config_read_module_string(mod, "access_token",
		                              &m->forgejo.access_token);
		pod_config_read_module_string(mod, "webhook_secret",
		                              &m->forgejo.webhook_secret);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->forgejo.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->forgejo.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->forgejo.bind_address);
	}

	/* forgejo_poll */
	mod = yaml_mapping_get_mapping_member(modules_map, "forgejo_poll");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->forgejo_poll.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->forgejo_poll.api_url);
		pod_config_read_module_string(mod, "access_token",
		                              &m->forgejo_poll.access_token);
		pod_config_read_module_uint(mod, "poll_interval_seconds",
		                            &m->forgejo_poll.poll_interval_seconds);
	}

	/* bash */
	mod = yaml_mapping_get_mapping_member(modules_map, "bash");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->bash.enabled);
	}

	/* bacon */
	mod = yaml_mapping_get_mapping_member(modules_map, "bacon");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->bacon.enabled);
	}

	/* systemd */
	mod = yaml_mapping_get_mapping_member(modules_map, "systemd");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",  &m->systemd.enabled);
		pod_config_read_module_bool(mod, "use_sudo", &m->systemd.use_sudo);
	}

	/* alertmanager */
	mod = yaml_mapping_get_mapping_member(modules_map, "alertmanager");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->alertmanager.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->alertmanager.api_url);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->alertmanager.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->alertmanager.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->alertmanager.bind_address);
		pod_config_read_module_string(mod, "auth_user",
		                              &m->alertmanager.auth_user);
		pod_config_read_module_string(mod, "auth_pass",
		                              &m->alertmanager.auth_pass);
	}

	/* slack */
	mod = yaml_mapping_get_mapping_member(modules_map, "slack");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->slack.enabled);
		pod_config_read_module_string(mod, "bot_token",
		                              &m->slack.bot_token);
		pod_config_read_module_string(mod, "signing_secret",
		                              &m->slack.signing_secret);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->slack.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->slack.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->slack.bind_address);
	}

	/* discord */
	mod = yaml_mapping_get_mapping_member(modules_map, "discord");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->discord.enabled);
		pod_config_read_module_string(mod, "bot_token",
		                              &m->discord.bot_token);
		pod_config_read_module_string(mod, "public_key",
		                              &m->discord.public_key);
		pod_config_read_module_string(mod, "application_id",
		                              &m->discord.application_id);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->discord.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->discord.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->discord.bind_address);
	}

	/* sentry */
	mod = yaml_mapping_get_mapping_member(modules_map, "sentry");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->sentry.enabled);
		pod_config_read_module_string(mod, "api_url",
		                              &m->sentry.api_url);
		pod_config_read_module_string(mod, "auth_token",
		                              &m->sentry.auth_token);
		pod_config_read_module_string(mod, "organization",
		                              &m->sentry.organization);
		pod_config_read_module_string(mod, "webhook_secret",
		                              &m->sentry.webhook_secret);
		pod_config_read_module_string(mod, "webhook_path",
		                              &m->sentry.webhook_path);
		pod_config_read_module_uint(mod, "listen_port",
		                            &m->sentry.listen_port);
		pod_config_read_module_string(mod, "bind_address",
		                              &m->sentry.bind_address);
	}

	/* caldav */
	mod = yaml_mapping_get_mapping_member(modules_map, "caldav");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->caldav.enabled);
		pod_config_read_module_string(mod, "server_url",
		                              &m->caldav.server_url);
		pod_config_read_module_string(mod, "username",
		                              &m->caldav.username);
		pod_config_read_module_string(mod, "password",
		                              &m->caldav.password);
		pod_config_read_module_string(mod, "calendar_path",
		                              &m->caldav.calendar_path);
		pod_config_read_module_uint(mod, "poll_interval_seconds",
		                            &m->caldav.poll_interval_seconds);
		pod_config_read_module_uint(mod, "lookahead_minutes",
		                            &m->caldav.lookahead_minutes);
	}

	/* serial */
	mod = yaml_mapping_get_mapping_member(modules_map, "serial");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->serial.enabled);
		pod_config_read_module_string(mod, "device", &m->serial.device);
		pod_config_read_module_uint(mod, "baud_rate",
		                            &m->serial.baud_rate);
		pod_config_read_module_uint(mod, "data_bits",
		                            &m->serial.data_bits);
		pod_config_read_module_uint(mod, "stop_bits",
		                            &m->serial.stop_bits);
		pod_config_read_module_string(mod, "parity", &m->serial.parity);
		pod_config_read_module_bool(mod, "line_mode",
		                            &m->serial.line_mode);
		pod_config_read_module_uint(mod, "read_timeout_ms",
		                            &m->serial.read_timeout_ms);
	}

	/* mastodon */
	mod = yaml_mapping_get_mapping_member(modules_map, "mastodon");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->mastodon.enabled);
		pod_config_read_module_string(mod, "server_url",
		                              &m->mastodon.server_url);
		pod_config_read_module_string(mod, "access_token",
		                              &m->mastodon.access_token);
		pod_config_read_module_bool(mod, "auto_reconnect",
		                            &m->mastodon.auto_reconnect);
		pod_config_read_module_uint(mod, "reconnect_interval_s",
		                            &m->mastodon.reconnect_interval_s);
	}

	/* astronomical */
	mod = yaml_mapping_get_mapping_member(modules_map, "astronomical");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->astronomical.enabled);
		pod_config_read_module_double(mod, "latitude",
		                              &m->astronomical.latitude);
		pod_config_read_module_double(mod, "longitude",
		                              &m->astronomical.longitude);
		pod_config_read_module_double(mod, "elevation",
		                              &m->astronomical.elevation);
		pod_config_read_module_uint(mod, "check_interval_seconds",
		                            &m->astronomical.check_interval_seconds);
		pod_config_read_module_string(mod, "timezone",
		                              &m->astronomical.timezone);
	}

	/* vault */
	mod = yaml_mapping_get_mapping_member(modules_map, "vault");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->vault.enabled);
		pod_config_read_module_string(mod, "address",
		                              &m->vault.address);
		pod_config_read_module_string(mod, "token", &m->vault.token);
		pod_config_read_module_string(mod, "role_id",
		                              &m->vault.role_id);
		pod_config_read_module_string(mod, "secret_id",
		                              &m->vault.secret_id);
		pod_config_read_module_string(mod, "auth_method",
		                              &m->vault.auth_method);
		pod_config_read_module_string(mod, "namespace",
		                              &m->vault.namespace);
		pod_config_read_module_bool(mod, "auto_renew",
		                            &m->vault.auto_renew);
		pod_config_read_module_uint(mod, "lease_watch_interval_s",
		                            &m->vault.lease_watch_interval_s);
	}

	/* ssh */
	mod = yaml_mapping_get_mapping_member(modules_map, "ssh");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->ssh.enabled);
		pod_config_read_module_string(mod, "host", &m->ssh.host);
		pod_config_read_module_uint(mod, "port", &m->ssh.port);
		pod_config_read_module_string(mod, "user", &m->ssh.user);
		pod_config_read_module_string(mod, "password",
		                              &m->ssh.password);
		pod_config_read_module_string(mod, "private_key_file",
		                              &m->ssh.private_key_file);
		pod_config_read_module_string(mod, "public_key_file",
		                              &m->ssh.public_key_file);
		pod_config_read_module_string(mod, "known_hosts_file",
		                              &m->ssh.known_hosts_file);
		pod_config_read_module_bool(mod, "strict_host_checking",
		                            &m->ssh.strict_host_checking);
		pod_config_read_module_bool(mod, "use_agent",
		                            &m->ssh.use_agent);
		pod_config_read_module_string(mod, "watch_command",
		                              &m->ssh.watch_command);
		pod_config_read_module_bool(mod, "line_mode",
		                            &m->ssh.line_mode);
		pod_config_read_module_bool(mod, "auto_reconnect",
		                            &m->ssh.auto_reconnect);
		pod_config_read_module_uint(mod, "reconnect_interval_s",
		                            &m->ssh.reconnect_interval_s);
	}

	/* shell */
	mod = yaml_mapping_get_mapping_member(modules_map, "shell");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled", &m->shell.enabled);
		pod_config_read_module_string(mod, "executable",
		                              &m->shell.executable);
		pod_config_read_module_string(mod, "flag",
		                              &m->shell.flag);
		pod_config_read_module_uint(mod, "timeout_ms",
		                            &m->shell.timeout_ms);
		pod_config_read_module_string(mod, "on_error",
		                              &m->shell.on_error);
	}

	/* qbittorrent */
	mod = yaml_mapping_get_mapping_member(modules_map, "qbittorrent");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->qbittorrent.enabled);
		pod_config_read_module_string(mod, "url",
		                              &m->qbittorrent.url);
		pod_config_read_module_string(mod, "username",
		                              &m->qbittorrent.username);
		pod_config_read_module_string(mod, "password",
		                              &m->qbittorrent.password);
		pod_config_read_module_uint(mod,   "poll_interval_ms",
		                            &m->qbittorrent.poll_interval_ms);
		pod_config_read_module_uint(mod,   "stall_threshold_seconds",
		                            &m->qbittorrent.stall_threshold_seconds);
		pod_config_read_module_uint(mod,   "free_space_threshold_gb",
		                            &m->qbittorrent.free_space_threshold_gb);
	}

	/* db_sqlite */
	mod = yaml_mapping_get_mapping_member(modules_map, "db_sqlite");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->db_sqlite.enabled);
		pod_config_read_module_string(mod, "db_path",
		                              &m->db_sqlite.db_path);
		pod_config_read_module_bool(mod,   "wal_mode",
		                            &m->db_sqlite.wal_mode);
		pod_config_read_module_uint(mod,   "busy_timeout_ms",
		                            &m->db_sqlite.busy_timeout_ms);
		pod_config_read_module_bool(mod,   "foreign_keys",
		                            &m->db_sqlite.foreign_keys);
	}

	/* db_postgres */
	mod = yaml_mapping_get_mapping_member(modules_map, "db_postgres");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->db_postgres.enabled);
		pod_config_read_module_string(mod, "connection_string",
		                              &m->db_postgres.connection_string);
		pod_config_read_module_string(mod, "host",
		                              &m->db_postgres.host);
		pod_config_read_module_uint(mod,   "port",
		                            &m->db_postgres.port);
		pod_config_read_module_string(mod, "dbname",
		                              &m->db_postgres.dbname);
		pod_config_read_module_string(mod, "user",
		                              &m->db_postgres.user);
		pod_config_read_module_string(mod, "password",
		                              &m->db_postgres.password);
		pod_config_read_module_string(mod, "sslmode",
		                              &m->db_postgres.sslmode);
	}

	/* udev */
	mod = yaml_mapping_get_mapping_member(modules_map, "udev");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->udev.enabled);
		pod_config_read_module_string(mod, "subsystem_filter",
		                              &m->udev.subsystem_filter);
		pod_config_read_module_string(mod, "devtype_filter",
		                              &m->udev.devtype_filter);
	}

	/* fs_mount */
	mod = yaml_mapping_get_mapping_member(modules_map, "fs_mount");
	if (mod != NULL) {
		pod_config_read_module_bool(mod, "enabled",
		                            &m->fs_mount.enabled);
	}

	/* fs_zfs */
	mod = yaml_mapping_get_mapping_member(modules_map, "fs_zfs");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->fs_zfs.enabled);
		pod_config_read_module_uint(mod,   "poll_interval_seconds",
		                            &m->fs_zfs.poll_interval_seconds);
		pod_config_read_module_uint(mod,   "capacity_threshold",
		                            &m->fs_zfs.capacity_threshold);
	}

	/* fs_btrfs */
	mod = yaml_mapping_get_mapping_member(modules_map, "fs_btrfs");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->fs_btrfs.enabled);
		pod_config_read_module_uint(mod,   "poll_interval_seconds",
		                            &m->fs_btrfs.poll_interval_seconds);
		pod_config_read_module_uint(mod,   "capacity_threshold",
		                            &m->fs_btrfs.capacity_threshold);
	}

	/* vm_proxmox */
	mod = yaml_mapping_get_mapping_member(modules_map, "vm_proxmox");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->vm_proxmox.enabled);
		pod_config_read_module_string(mod, "host",
		                              &m->vm_proxmox.host);
		pod_config_read_module_string(mod, "token_id",
		                              &m->vm_proxmox.token_id);
		pod_config_read_module_string(mod, "token_secret",
		                              &m->vm_proxmox.token_secret);
		pod_config_read_module_bool(mod,   "verify_ssl",
		                            &m->vm_proxmox.verify_ssl);
		pod_config_read_module_uint(mod,   "poll_interval_seconds",
		                            &m->vm_proxmox.poll_interval_seconds);
		pod_config_read_module_uint(mod,   "resource_threshold_cpu",
		                            &m->vm_proxmox.resource_threshold_cpu);
		pod_config_read_module_uint(mod,   "resource_threshold_memory",
		                            &m->vm_proxmox.resource_threshold_memory);
	}

	/* vm_virtmanager */
	mod = yaml_mapping_get_mapping_member(modules_map, "vm_virtmanager");
	if (mod != NULL) {
		pod_config_read_module_bool(mod,   "enabled",
		                            &m->vm_virtmanager.enabled);
		pod_config_read_module_string(mod, "uri",
		                              &m->vm_virtmanager.uri);
		pod_config_read_module_bool(mod,   "auto_reconnect",
		                            &m->vm_virtmanager.auto_reconnect);
		pod_config_read_module_uint(mod,   "reconnect_interval_s",
		                            &m->vm_virtmanager.reconnect_interval_s);
	}
}

/* ------------------------------------------------------------------ */
/* Internal: what a module's block says that no struct field holds     */
/* ------------------------------------------------------------------ */

/* Where pod_config_collect_module() has got to. */
typedef struct
{
	PodConfig   *config;
	const gchar *module_name;
	GHashTable  *read;
} ModuleCollect;

/* @table's entry for @module_name, made when there is none. */
static GHashTable *
pod_config_module_table(GHashTable  **table,
                        const gchar  *module_name)
{
	GHashTable *inner;

	if (*table == NULL)
		*table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
		                               (GDestroyNotify)g_hash_table_unref);

	inner = g_hash_table_lookup(*table, module_name);
	if (inner == NULL)
	{
		inner = g_hash_table_new_full(g_str_hash, g_str_equal,
		                              g_free, g_free);
		g_hash_table_insert(*table, g_strdup(module_name), inner);
	}

	return inner;
}

static void
pod_config_collect_key(YamlMapping *mapping,
                       const gchar *key,
                       YamlNode    *node,
                       gpointer     user_data)
{
	ModuleCollect    *collect = user_data;
	g_autofree gchar *read_as = NULL;
	g_autofree gchar *value = NULL;
	const gchar      *scalar = NULL;
	gboolean          unresolved = FALSE;
	gboolean          known;

	if (key == NULL || node == NULL)
		return;

	read_as = g_strdup_printf("%p/%s", (gpointer)mapping, key);
	known = g_strcmp0(key, "enabled") == 0 ||
	        g_hash_table_contains(collect->read, read_as);

	if (yaml_node_get_node_type(node) == YAML_NODE_SCALAR)
		scalar = yaml_node_get_scalar(node);

	if (scalar == NULL)
	{
		gboolean empty = yaml_node_get_node_type(node) == YAML_NODE_NULL;

		/* Kept for a listener, to which a secret that came to nothing is
		 * not the same as none. */
		if (!known || pod_config_setting_is_inbound_credential(key))
			g_hash_table_insert(
				pod_config_module_table(&collect->config->module_unresolved,
				                        collect->module_name),
				g_strdup(key),
				g_strdup(empty ? "has no value"
				               : "is not a single value"));

		/* A null is a key left blank, not a setting. */
		if (!known && yaml_node_get_node_type(node) != YAML_NODE_NULL)
			g_warning("pod-config: modules.%s.%s is not a setting this "
			          "version knows; it is ignored",
			          collect->module_name, key);
		return;
	}

	value = pod_config_expand_setting(key, scalar, &unresolved);
	if (g_strcmp0(key, "enabled") == 0)
		return;

	if (unresolved)
		g_hash_table_insert(
			pod_config_module_table(&collect->config->module_unresolved,
			                        collect->module_name),
			g_strdup(key), g_strdup(POD_CONFIG_VARIABLE_NOT_SET));

	/* One with a field is kept as well, for a module that never looks at
	 * its fields. */
	g_hash_table_insert(
		pod_config_module_table(known ? &collect->config->module_fields
		                              : &collect->config->module_settings,
		                        collect->module_name),
		g_strdup(key), g_steal_pointer(&value));
}

static void
pod_config_collect_module(YamlMapping *mapping,
                          const gchar *module_name,
                          YamlNode    *node,
                          gpointer     user_data)
{
	ModuleCollect *collect = user_data;
	YamlMapping   *block;

	(void)mapping;

	if (module_name == NULL || node == NULL ||
	    yaml_node_get_node_type(node) != YAML_NODE_MAPPING)
		return;

	block = yaml_node_get_mapping(node);
	if (block == NULL)
		return;

	/* A second load into the same config says these again, or not at all. */
	if (collect->config->module_settings != NULL)
		g_hash_table_remove(collect->config->module_settings, module_name);
	if (collect->config->module_fields != NULL)
		g_hash_table_remove(collect->config->module_fields, module_name);
	if (collect->config->module_unresolved != NULL)
		g_hash_table_remove(collect->config->module_unresolved, module_name);

	if (!yaml_mapping_has_member(block, "enabled") ||
	    yaml_mapping_get_boolean_member(block, "enabled"))
	{
		if (collect->config->module_blocks == NULL)
			collect->config->module_blocks = g_hash_table_new_full(
				g_str_hash, g_str_equal, g_free, NULL);
		g_hash_table_add(collect->config->module_blocks,
		                 g_strdup(module_name));
	}

	collect->module_name = module_name;
	yaml_mapping_foreach_member(block, pod_config_collect_key, collect);
}

static void
pod_config_load_module_configs(PodConfig   *self,
                               YamlMapping *modules_map)
{
	g_autoptr(GHashTable) read = NULL;
	ModuleCollect         collect = { NULL, NULL, NULL };

	read = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	g_private_set(&module_keys_read, read);
	pod_config_load_module_structs(self, modules_map);
	g_private_set(&module_keys_read, NULL);

	collect.config = self;
	collect.read   = read;
	yaml_mapping_foreach_member(modules_map, pod_config_collect_module,
	                            &collect);
}

GHashTable *
pod_config_get_module_settings(PodConfig   *self,
                               const gchar *module_name)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	g_return_val_if_fail(module_name != NULL, NULL);

	if (self->module_settings == NULL)
		return NULL;
	return g_hash_table_lookup(self->module_settings, module_name);
}

GHashTable *
pod_config_get_module_fields(PodConfig   *self,
                             const gchar *module_name)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	g_return_val_if_fail(module_name != NULL, NULL);

	if (self->module_fields == NULL)
		return NULL;
	return g_hash_table_lookup(self->module_fields, module_name);
}

GHashTable *
pod_config_get_module_blocks(PodConfig *self)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	return self->module_blocks;
}

GHashTable *
pod_config_get_unresolved_settings(PodConfig   *self,
                                   const gchar *module_name)
{
	g_return_val_if_fail(POD_IS_CONFIG(self), NULL);
	g_return_val_if_fail(module_name != NULL, NULL);

	if (self->module_unresolved == NULL)
		return NULL;
	return g_hash_table_lookup(self->module_unresolved, module_name);
}

gboolean
pod_config_load_module_file(PodConfig    *self,
                            const gchar  *module_name,
                            const gchar  *path,
                            GError      **error)
{
	static const gchar *const sections[] = {
		"modules", "engine", "pods", "variables", "module_paths", NULL
	};
	g_autoptr(YamlParser) parser = NULL;
	YamlNode    *root_node;
	YamlMapping *root = NULL;
	YamlMapping *modules_map;
	guint        i;

	g_return_val_if_fail(POD_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(module_name != NULL, FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_file(parser, path, error))
		return FALSE;

	root_node = yaml_parser_get_root(parser);
	if (root_node != NULL &&
	    yaml_node_get_node_type(root_node) == YAML_NODE_MAPPING)
		root = yaml_node_get_mapping(root_node);

	if (root == NULL)
	{
		g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_PARSE,
		            "'%s' is not a YAML mapping", path);
		return FALSE;
	}

	modules_map = yaml_mapping_get_mapping_member(root, "modules");
	if (modules_map != NULL &&
	    yaml_mapping_get_mapping_member(modules_map, module_name) != NULL)
		return pod_config_populate_from_root(self, root, error);

	for (i = 0; sections[i] != NULL; i++)
	{
		if (yaml_mapping_has_member(root, sections[i]))
		{
			g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
			            "'%s' has no modules.%s section", path, module_name);
			return FALSE;
		}
	}

	/* The module's own block, with nothing round it. */
	{
		g_autoptr(YamlMapping) wrapped = yaml_mapping_new();

		yaml_mapping_set_mapping_member(wrapped, module_name, root);
		pod_config_load_module_configs(self, wrapped);
	}

	return TRUE;
}
