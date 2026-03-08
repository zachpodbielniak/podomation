/*
 * pod-module-configs.h - Per-module configuration structs for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Plain C structs for each module's configuration, plus a container
 * struct that aggregates them all.  Users interact with these directly:
 *
 *   PodConfig *cfg = pod_config_get_default();
 *   cfg->modules.http.default_port = 9090;
 *   POD_CONFIG_SET_STRING(cfg->modules.http.bind_address, "127.0.0.1");
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/**
 * POD_CONFIG_SET_STRING:
 * @field: the gchar* field to assign
 * @val: the new value (copied via g_strdup)
 *
 * Helper macro for safe string field assignment.
 * Frees the old value, then duplicates the new one.
 */
#define POD_CONFIG_SET_STRING(field, val) \
	do { g_free(field); (field) = g_strdup(val); } while (0)

/* ------------------------------------------------------------------ */
/* Per-module config structs                                          */
/* ------------------------------------------------------------------ */

/**
 * PodTimerConfig:
 * @enabled: whether the timer module is loaded
 *
 * Configuration for the timer event source module.
 */
typedef struct _PodTimerConfig {
	gboolean enabled;
} PodTimerConfig;

/**
 * PodCronConfig:
 * @enabled: whether the cron module is loaded
 *
 * Configuration for the cron scheduler module.
 */
typedef struct _PodCronConfig {
	gboolean enabled;
} PodCronConfig;

/**
 * PodHttpConfig:
 * @enabled: whether the HTTP module is loaded
 * @default_port: TCP port for the built-in HTTP server
 * @bind_address: interface to bind (e.g. "0.0.0.0" or "127.0.0.1")
 * @auth_user: HTTP basic-auth username (NULL = auth disabled)
 * @auth_pass: HTTP basic-auth password
 * @enable_body_parsing: parse JSON request body into event_data
 *
 * Configuration for the HTTP event source / handler module.
 */
typedef struct _PodHttpConfig {
	gboolean  enabled;
	guint     default_port;
	gchar    *bind_address;
	gchar    *auth_user;
	gchar    *auth_pass;
	gboolean  enable_body_parsing;
} PodHttpConfig;

/**
 * PodInotifyConfig:
 * @enabled: whether the inotify module is loaded
 * @recursive: watch directories recursively
 *
 * Configuration for the inotify filesystem-watch module.
 */
typedef struct _PodInotifyConfig {
	gboolean enabled;
	gboolean recursive;
} PodInotifyConfig;

/**
 * PodProcessConfig:
 * @enabled: whether the process module is loaded
 * @default_shell: shell used for command execution
 * @timeout_seconds: default child-process timeout
 *
 * Configuration for the process spawn / management module.
 */
typedef struct _PodProcessConfig {
	gboolean  enabled;
	gchar    *default_shell;
	guint     timeout_seconds;
} PodProcessConfig;

/**
 * PodEmailConfig:
 * @enabled: whether the email module is loaded
 * @smtp_server: SMTP server hostname
 * @smtp_port: SMTP server port
 * @smtp_protocol: one of "plain", "starttls", "ssl"
 * @smtp_user: SMTP authentication username
 * @smtp_pass: SMTP authentication password
 *
 * Configuration for the email handler module.
 */
typedef struct _PodEmailConfig {
	gboolean  enabled;
	gchar    *smtp_server;
	guint     smtp_port;
	gchar    *smtp_protocol;
	gchar    *smtp_user;
	gchar    *smtp_pass;
} PodEmailConfig;

/**
 * PodNetworkConfig:
 * @enabled: whether the network module is loaded
 * @timeout_seconds: default request timeout
 *
 * Configuration for the network (HTTP client) handler module.
 */
typedef struct _PodNetworkConfig {
	gboolean enabled;
	guint    timeout_seconds;
} PodNetworkConfig;

/**
 * PodMqttConfig:
 * @enabled: whether the MQTT module is loaded
 * @broker_uri: MQTT broker URI (e.g. "mqtt://localhost:1883")
 * @client_id: MQTT client identifier
 * @keepalive_seconds: keep-alive interval
 *
 * Configuration for the MQTT pub/sub module.
 */
typedef struct _PodMqttConfig {
	gboolean  enabled;
	gchar    *broker_uri;
	gchar    *client_id;
	guint     keepalive_seconds;
} PodMqttConfig;

/**
 * PodGpioConfig:
 * @enabled: whether the GPIO module is loaded
 * @chip_path: path to the GPIO chip device (e.g. "/dev/gpiochip0")
 *
 * Configuration for the GPIO event source module.
 */
typedef struct _PodGpioConfig {
	gboolean  enabled;
	gchar    *chip_path;
} PodGpioConfig;

/**
 * PodPublicIpConfig:
 * @enabled: whether the public-IP module is loaded
 * @check_url: URL used to query the external IP address
 * @interval_seconds: polling interval
 *
 * Configuration for the public-IP change detection module.
 */
typedef struct _PodPublicIpConfig {
	gboolean  enabled;
	gchar    *check_url;
	guint     interval_seconds;
} PodPublicIpConfig;

/**
 * PodWebhookConfig:
 * @enabled: whether the webhook module is loaded
 * @timeout_seconds: outgoing webhook request timeout
 *
 * Configuration for the webhook handler module.
 */
typedef struct _PodWebhookConfig {
	gboolean enabled;
	guint    timeout_seconds;
} PodWebhookConfig;

/**
 * PodPrintConfig:
 * @enabled: whether the print module is loaded
 * @colorize: enable ANSI colour output
 *
 * Configuration for the print handler module.
 */
typedef struct _PodPrintConfig {
	gboolean enabled;
	gboolean colorize;
} PodPrintConfig;

/**
 * PodLogConfig:
 * @enabled: whether the log module is loaded
 * @log_file: path to the log file (empty string = stdout)
 *
 * Configuration for the log handler module.
 */
typedef struct _PodLogConfig {
	gboolean  enabled;
	gchar    *log_file;
} PodLogConfig;

/**
 * PodSystemConfig:
 * @enabled: whether the system module is loaded
 *
 * Configuration for the system handler module.
 */
typedef struct _PodSystemConfig {
	gboolean enabled;
} PodSystemConfig;

/**
 * PodEngineEventConfig:
 * @enabled: whether the engine_event module is loaded
 *
 * Configuration for the engine lifecycle event source / handler module.
 */
typedef struct _PodEngineEventConfig {
	gboolean enabled;
} PodEngineEventConfig;

typedef struct _PodDbusConfig {
	gboolean  enabled;
	gboolean  use_system_bus;
} PodDbusConfig;

typedef struct _PodJournalConfig {
	gboolean  enabled;
	gchar    *match_unit;
	gchar    *match_pattern;
	guint     poll_interval_ms;
} PodJournalConfig;

typedef struct _PodExecPipeConfig {
	gboolean  enabled;
	guint     max_line_length;
} PodExecPipeConfig;

typedef struct _PodSocketConfig {
	gboolean  enabled;
	gchar    *default_address;
	guint     default_port;
	gchar    *socket_type;
} PodSocketConfig;

typedef struct _PodCertMonitorConfig {
	gboolean  enabled;
	guint     warning_days;
	guint     check_interval_seconds;
} PodCertMonitorConfig;

typedef struct _PodDnsMonitorConfig {
	gboolean  enabled;
	gchar    *dns_server;
	guint     check_interval_seconds;
} PodDnsMonitorConfig;

typedef struct _PodStateStoreConfig {
	gboolean  enabled;
	gchar    *db_path;
} PodStateStoreConfig;

typedef struct _PodRateLimiterConfig {
	gboolean  enabled;
	guint     default_max_events;
	guint     default_window_seconds;
} PodRateLimiterConfig;

typedef struct _PodAggregateConfig {
	gboolean  enabled;
	guint     default_window_ms;
	guint     default_max_events;
} PodAggregateConfig;

typedef struct _PodTransformConfig {
	gboolean  enabled;
} PodTransformConfig;

typedef struct _PodContainerConfig {
	gboolean  enabled;
	gchar    *runtime;
	gchar    *socket_path;
} PodContainerConfig;

typedef struct _PodChatConfig {
	gboolean  enabled;
	gchar    *homeserver;
	gchar    *access_token;
	gchar    *user_id;
} PodChatConfig;

typedef struct _PodMetricsConfig {
	gboolean  enabled;
	gchar    *endpoint;
	gchar    *protocol;
	guint     flush_interval_seconds;
} PodMetricsConfig;

typedef struct _PodHealthcheckConfig {
	gboolean  enabled;
	guint     default_interval_seconds;
	guint     default_timeout_seconds;
	guint     consecutive_failures;
} PodHealthcheckConfig;

/**
 * PodSqliteConfig:
 * @enabled: whether the SQLite database module is loaded
 * @db_path: path to the SQLite database file
 * @wal_mode: enable WAL journal mode for concurrent reads
 * @busy_timeout_ms: milliseconds to wait on a locked database
 * @foreign_keys: enable PRAGMA foreign_keys enforcement
 *
 * Configuration for the SQLite database module.
 */
typedef struct _PodSqliteConfig {
	gboolean  enabled;
	gchar    *db_path;
	gboolean  wal_mode;
	guint     busy_timeout_ms;
	gboolean  foreign_keys;
} PodSqliteConfig;

/**
 * PodPostgresConfig:
 * @enabled: whether the PostgreSQL database module is loaded
 * @connection_string: full libpq connection string (overrides individual fields)
 * @host: PostgreSQL server hostname
 * @port: PostgreSQL server port
 * @dbname: database name
 * @user: authentication username
 * @password: authentication password
 * @sslmode: SSL connection mode (e.g. "prefer", "require", "disable")
 *
 * Configuration for the PostgreSQL database module.
 */
typedef struct _PodPostgresConfig {
	gboolean  enabled;
	gchar    *connection_string;
	gchar    *host;
	guint     port;
	gchar    *dbname;
	gchar    *user;
	gchar    *password;
	gchar    *sslmode;
} PodPostgresConfig;

/**
 * PodFifoConfig:
 * @enabled: whether the FIFO message queue module is loaded
 * @fifo_dir: directory where named pipes are created
 * @line_delimited: treat each line as a separate message
 * @create_on_subscribe: create the FIFO if it does not exist
 *
 * Configuration for the Unix FIFO (named pipe) message queue module.
 */
typedef struct _PodFifoConfig {
	gboolean  enabled;
	gchar    *fifo_dir;
	gboolean  line_delimited;
	gboolean  create_on_subscribe;
} PodFifoConfig;

/**
 * PodMqueueConfig:
 * @enabled: whether the POSIX mqueue module is loaded
 * @queue_prefix: prefix for mqueue names (e.g. "/podomation")
 * @max_msg_size: maximum message size in bytes
 * @max_msgs: maximum number of messages in the queue
 * @create_on_subscribe: create the queue if it does not exist
 *
 * Configuration for the POSIX message queue module.
 */
typedef struct _PodMqueueConfig {
	gboolean  enabled;
	gchar    *queue_prefix;
	guint     max_msg_size;
	guint     max_msgs;
	gboolean  create_on_subscribe;
} PodMqueueConfig;

/**
 * PodAiChatConfig:
 * @enabled: whether the ai_chat module is loaded
 * @provider: AI provider name ("claude", "openai", "gemini", "grok", "ollama")
 * @api_key: API key for the provider
 * @model: model identifier (provider-specific)
 * @system_prompt: default system prompt
 * @max_tokens: maximum response tokens (0 = provider default)
 * @stream: enable streaming responses
 * @base_url: custom API base URL (empty = provider default)
 *
 * Configuration for the AI chat (HTTP API) module.
 */
typedef struct _PodAiChatConfig {
	gboolean  enabled;
	gchar    *provider;
	gchar    *api_key;
	gchar    *model;
	gchar    *system_prompt;
	guint     max_tokens;
	gboolean  stream;
	gchar    *base_url;
} PodAiChatConfig;

/**
 * PodAiClaudeCodeConfig:
 * @enabled: whether the ai_claude_code module is loaded
 * @model: Claude Code model ("opus", "sonnet", "haiku")
 * @system_prompt: system prompt for conversations
 * @max_tokens: maximum response tokens (0 = default)
 * @session_id: session ID for resume (empty = new session)
 * @session_persist: persist sessions across invocations
 * @skip_permissions: skip interactive permission prompts
 * @working_directory: working directory for Claude Code
 *
 * Configuration for the Claude Code CLI agent module.
 */
typedef struct _PodAiClaudeCodeConfig {
	gboolean  enabled;
	gchar    *model;
	gchar    *system_prompt;
	guint     max_tokens;
	gchar    *session_id;
	gboolean  session_persist;
	gboolean  skip_permissions;
	gchar    *working_directory;
} PodAiClaudeCodeConfig;

/**
 * PodAiOpenCodeConfig:
 * @enabled: whether the ai_opencode module is loaded
 * @model: OpenCode model (e.g. "anthropic/claude-sonnet-4-20250514")
 * @system_prompt: system prompt for conversations
 * @max_tokens: maximum response tokens (0 = default)
 * @session_id: session ID for resume (empty = new session)
 * @session_persist: persist sessions across invocations
 * @skip_permissions: skip interactive permission prompts
 * @working_directory: working directory for OpenCode
 *
 * Configuration for the OpenCode CLI agent module.
 */
typedef struct _PodAiOpenCodeConfig {
	gboolean  enabled;
	gchar    *model;
	gchar    *system_prompt;
	guint     max_tokens;
	gchar    *session_id;
	gboolean  session_persist;
	gboolean  skip_permissions;
	gchar    *working_directory;
} PodAiOpenCodeConfig;

/**
 * PodDlqConfig:
 * @enabled: whether the dead letter queue module is loaded
 * @store_path: path to the JSONL file for failed events
 *
 * Configuration for the dead letter queue module.
 */
typedef struct _PodDlqConfig {
	gboolean  enabled;
	gchar    *store_path;
} PodDlqConfig;

/**
 * PodEventStoreConfig:
 * @enabled: whether the event store module is loaded
 * @store_path: path to the JSONL file for event recording
 * @recording: whether recording is enabled at startup
 *
 * Configuration for the event store (recording/replay) module.
 */
typedef struct _PodEventStoreConfig {
	gboolean  enabled;
	gchar    *store_path;
	gboolean  recording;
} PodEventStoreConfig;

/**
 * PodHomeassistantConfig:
 * @enabled: whether the homeassistant module is loaded
 * @url: WebSocket URL (e.g. "ws://192.168.1.100:8123")
 * @access_token: long-lived access token for authentication
 * @auto_reconnect: reconnect on connection loss
 * @reconnect_interval_s: seconds between reconnect attempts
 * @event_filters: NULL-terminated list of HA event types to subscribe
 *
 * Configuration for the Home Assistant event source / handler module.
 */
typedef struct _PodHomeassistantConfig {
	gboolean  enabled;
	gchar    *url;
	gchar    *access_token;
	gboolean  auto_reconnect;
	guint     reconnect_interval_s;
	GStrv     event_filters;
} PodHomeassistantConfig;

/**
 * PodGotifyConfig:
 * @enabled: whether the gotify module is loaded
 * @url: Gotify server URL (e.g. "http://gotify.local:8080")
 * @client_token: client token for receiving messages via /stream
 * @app_token: application token for sending messages
 * @auto_reconnect: reconnect on connection loss
 * @reconnect_interval_s: seconds between reconnect attempts
 * @default_priority: default message priority (0-10)
 *
 * Configuration for the Gotify push notification module.
 */
typedef struct _PodGotifyConfig {
	gboolean  enabled;
	gchar    *url;
	gchar    *client_token;
	gchar    *app_token;
	gboolean  auto_reconnect;
	guint     reconnect_interval_s;
	gint64    default_priority;
} PodGotifyConfig;

/**
 * PodRegexConfig:
 * @enabled: whether the regex handler module is loaded
 *
 * Configuration for the regex handler module.
 */
typedef struct _PodRegexConfig {
	gboolean enabled;
} PodRegexConfig;

/**
 * PodGitLocalConfig:
 * @enabled: whether the git_local module is loaded
 * @poll_interval: debounce interval in milliseconds for coalescing
 *   rapid filesystem change events (default 2000)
 *
 * Configuration for the local git repository monitor module.
 */
typedef struct _PodGitLocalConfig {
	gboolean  enabled;
	guint     poll_interval;
} PodGitLocalConfig;

/**
 * PodGithubConfig:
 * @enabled: whether the github module is loaded
 * @api_url: GitHub API base URL (default "https://api.github.com")
 * @webhook_secret: HMAC-SHA256 secret for webhook verification
 * @access_token: personal access token or OAuth token
 * @webhook_path: URL path for the webhook endpoint (default "/github")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: interface to bind (default "0.0.0.0")
 *
 * Configuration for the GitHub webhook source and API handler module.
 */
typedef struct _PodGithubConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *webhook_secret;
	gchar    *access_token;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodGithubConfig;

/**
 * PodGitlabConfig:
 * @enabled: whether the gitlab module is loaded
 * @api_url: GitLab instance URL (default "https://gitlab.com")
 * @webhook_secret: X-Gitlab-Token value for webhook verification
 * @access_token: personal or project access token
 * @webhook_path: URL path for the webhook endpoint (default "/gitlab")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: interface to bind (default "0.0.0.0")
 *
 * Configuration for the GitLab webhook source and API handler module.
 */
typedef struct _PodGitlabConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *webhook_secret;
	gchar    *access_token;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodGitlabConfig;

/* ------------------------------------------------------------------ */
/* Container struct                                                    */
/* ------------------------------------------------------------------ */

/**
 * PodModuleConfigs:
 *
 * Aggregates the per-module configuration structs.
 * Embedded directly in #PodConfig so users can write:
 *
 *   config->modules.timer.enabled = FALSE;
 *   config->modules.http.default_port = 9090;
 */
typedef struct _PodModuleConfigs {
	PodTimerConfig     timer;
	PodCronConfig      cron;
	PodHttpConfig      http;
	PodInotifyConfig   inotify;
	PodProcessConfig   process;
	PodEmailConfig     email;
	PodNetworkConfig   network;
	PodMqttConfig      mq_mqtt;
	PodGpioConfig      gpio;
	PodPublicIpConfig  public_ip;
	PodWebhookConfig   webhook;
	PodPrintConfig     print;
	PodLogConfig       log;
	PodSystemConfig       system;
	PodEngineEventConfig  engine_event;
	PodDbusConfig         dbus;
	PodJournalConfig      journal;
	PodExecPipeConfig     exec_pipe;
	PodSocketConfig       socket;
	PodCertMonitorConfig  cert_monitor;
	PodDnsMonitorConfig   dns_monitor;
	PodStateStoreConfig   state_store;
	PodRateLimiterConfig  rate_limiter;
	PodAggregateConfig    aggregate;
	PodTransformConfig    transform;
	PodContainerConfig    container;
	PodChatConfig         chat;
	PodMetricsConfig      metrics;
	PodHealthcheckConfig  healthcheck;
	PodSqliteConfig       db_sqlite;
	PodPostgresConfig     db_postgres;
	PodFifoConfig         mq_fifo;
	PodMqueueConfig       mq_mqueue;
	PodAiChatConfig       ai_chat;
	PodAiClaudeCodeConfig ai_claude_code;
	PodAiOpenCodeConfig   ai_opencode;
	PodDlqConfig          dlq;
	PodEventStoreConfig   event_store;
	PodHomeassistantConfig homeassistant;
	PodGotifyConfig       gotify;
	PodRegexConfig        regex;
	PodGitLocalConfig     git_local;
	PodGithubConfig       github;
	PodGitlabConfig       gitlab;
} PodModuleConfigs;

G_END_DECLS
