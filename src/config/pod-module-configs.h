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
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   127.0.0.1 until auth_user is set, and every interface once it is.
 *   "0.0.0.0" and "::" listen on every interface. Any other set value
 *   is used as given.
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
 * @imap_server: IMAP server hostname (for receiving)
 * @imap_port: IMAP server port (default 993)
 * @imap_protocol: one of "plain", "starttls", "ssl"
 * @imap_user: IMAP authentication username
 * @imap_pass: IMAP authentication password
 * @imap_mailbox: mailbox to monitor (default "INBOX")
 * @imap_poll_interval_ms: polling interval in milliseconds (default 30000)
 * @tls_ca_file: PEM certificates to trust besides the system's, for a
 *   server whose certificate no public CA signed
 *
 * Configuration for the email combined source/handler module.
 */
typedef struct _PodEmailConfig {
	gboolean  enabled;
	/* SMTP (handler — outbound) */
	gchar    *smtp_server;
	guint     smtp_port;
	gchar    *smtp_protocol;
	gchar    *smtp_user;
	gchar    *smtp_pass;
	/* IMAP (source — inbound) */
	gchar    *imap_server;
	guint     imap_port;
	gchar    *imap_protocol;
	gchar    *imap_user;
	gchar    *imap_pass;
	gchar    *imap_mailbox;
	guint     imap_poll_interval_ms;
	/* both */
	gchar    *tls_ca_file;
} PodEmailConfig;

/**
 * PodNetworkConfig:
 * @enabled: whether the network module is loaded
 * @timeout_seconds: default request timeout
 * @default_user_agent: default User-Agent header
 * @max_redirects: maximum number of redirects to follow
 *
 * Configuration for the network (HTTP client) handler module.
 */
typedef struct _PodNetworkConfig {
	gboolean  enabled;
	guint     timeout_seconds;
	gchar    *default_user_agent;
	guint     max_redirects;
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
	gchar    *runtime;              /* "podman" or "docker" — subprocess fallback only */
	gchar    *socket_path;          /* default unix socket path */
	gchar    *default_connection;   /* default Podman named connection (overrides socket_path) */
	gint      reconnect_delay_ms;   /* delay between event stream reconnects (ms) */
	gint      max_reconnects;       /* 0 = unlimited */
	gint      request_timeout_seconds; /* silence on the API socket before a read fails; 0 = wait for ever */
} PodContainerConfig;

typedef struct _PodMatrixConfig {
	gboolean  enabled;
	gchar    *homeserver;
	gchar    *access_token;
	gchar    *user_id;
} PodMatrixConfig;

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
 * @provider: ai-glib provider name or alias (HTTP or CLI)
 * @api_key: API key for the provider
 * @model: model identifier (provider-specific)
 * @system_prompt: default system prompt
 * @max_tokens: maximum response tokens (0 = provider default)
 * @stream: enable streaming responses
 * @base_url: custom API base URL (empty = provider default)
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
 *
 * Configuration for the AI chat (HTTP and CLI) module.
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
	GHashTable *options;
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
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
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
	GHashTable *options;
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
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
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
	GHashTable *options;
} PodAiOpenCodeConfig;

/**
 * PodAiCodexCliConfig:
 * @enabled: whether the ai_codex_cli module is loaded
 * @model: model identifier (empty = ai-glib provider default)
 * @system_prompt: system prompt for conversations
 * @session_id: session ID for resume (empty = new session)
 * @session_persist: persist sessions across invocations
 * @skip_permissions: skip interactive permission prompts
 * @working_directory: working directory for Codex CLI
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
 *
 * Configuration for the Codex CLI agent module.
 */
typedef struct _PodAiCodexCliConfig {
	gboolean  enabled;
	gchar    *model;
	gchar    *system_prompt;
	gchar    *session_id;
	gboolean  session_persist;
	gboolean  skip_permissions;
	gchar    *working_directory;
	GHashTable *options;
} PodAiCodexCliConfig;

/**
 * PodAiCursorConfig:
 * @enabled: whether the ai_cursor module is loaded
 * @model: model identifier (empty = ai-glib provider default)
 * @system_prompt: system prompt for conversations
 * @session_id: session ID for resume (empty = new session)
 * @session_persist: persist sessions across invocations
 * @skip_permissions: skip interactive permission prompts
 * @working_directory: working directory for Cursor
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
 *
 * Configuration for the Cursor CLI agent module.
 */
typedef struct _PodAiCursorConfig {
	gboolean  enabled;
	gchar    *model;
	gchar    *system_prompt;
	gchar    *session_id;
	gboolean  session_persist;
	gboolean  skip_permissions;
	gchar    *working_directory;
	GHashTable *options;
} PodAiCursorConfig;

/**
 * PodAiAntigravityConfig:
 * @enabled: whether the ai_antigravity module is loaded
 * @model: model identifier (empty = ai-glib provider default)
 * @system_prompt: system prompt for conversations
 * @session_id: session ID for resume (empty = new session)
 * @session_persist: persist sessions across invocations
 * @skip_permissions: skip interactive permission prompts
 * @working_directory: working directory for Antigravity
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
 *
 * Configuration for the Antigravity CLI agent module.
 */
typedef struct _PodAiAntigravityConfig {
	gboolean  enabled;
	gchar    *model;
	gchar    *system_prompt;
	gchar    *session_id;
	gboolean  session_persist;
	gboolean  skip_permissions;
	gchar    *working_directory;
	GHashTable *options;
} PodAiAntigravityConfig;

/**
 * PodAiGrokBuildConfig:
 * @enabled: whether the ai_grok_build module is loaded
 * @model: Grok Build model (e.g. "grok-4.7")
 * @system_prompt: system prompt, sent only on a fresh session
 * @session_id: session ID to resume (empty = new session)
 * @session_persist: capture and resume sessions across calls
 * @skip_permissions: bypass tool approval entirely
 * @permission_mode: narrower approval mode when not bypassing
 * @allowed_tools: comma-separated allow rules
 * @disallowed_tools: comma-separated deny rules
 * @sandbox: sandbox profile name from ~/.grok/sandbox.toml
 * @max_turns: agent turn budget (0 = let the CLI decide)
 * @agent: agent profile name
 * @rules: extra instructions passed as --rules
 * @disable_web_search: turn off the agent's web search tool
 * @effort: reasoning effort — "low", "medium", "high" or "xhigh"
 * @working_directory: the child's cwd, and the real bound on tool reach
 * @options: (element-type utf8 utf8) (nullable): extra provider settings,
 *   applied to the ai-glib client as GObject properties by name. Covers
 *   every option the provider exposes, including ones with no named key
 *   above and ones ai-glib adds later.
 *
 * Configuration for the Grok Build CLI agent module.
 *
 * There is deliberately no max_tokens: the grok CLI has no such flag, so a
 * value here would be accepted and then ignored.
 */
typedef struct _PodAiGrokBuildConfig {
	gboolean  enabled;
	gchar    *model;
	gchar    *system_prompt;
	gchar    *session_id;
	gboolean  session_persist;
	gboolean  skip_permissions;
	gchar    *permission_mode;
	gchar    *allowed_tools;
	gchar    *disallowed_tools;
	gchar    *sandbox;
	guint     max_turns;
	gchar    *agent;
	gchar    *rules;
	gboolean  disable_web_search;
	gchar    *effort;
	gchar    *working_directory;
	GHashTable *options;
} PodAiGrokBuildConfig;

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
 * PodGitConfig:
 * @enabled: whether the git module is loaded
 * @poll_interval: debounce interval in milliseconds for coalescing
 *   rapid filesystem change events (default 2000)
 *
 * Configuration for the local git repository monitor module.
 */
typedef struct _PodGitConfig {
	gboolean  enabled;
	guint     poll_interval;
} PodGitConfig;

/**
 * PodGithubConfig:
 * @enabled: whether the github module is loaded
 * @api_url: GitHub API base URL (default "https://api.github.com")
 * @webhook_secret: HMAC-SHA256 secret for webhook verification
 * @access_token: personal access token or OAuth token
 * @webhook_path: URL path for the webhook endpoint (default "/github")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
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
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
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

/**
 * PodRssConfig:
 * @enabled: whether the rss module is loaded
 * @poll_interval_seconds: how often to check feeds for new items (default 300)
 * @max_items_per_feed: maximum items to emit per poll cycle (default 50)
 *
 * Configuration for the RSS/Atom feed source module.
 */
typedef struct _PodRssConfig {
	gboolean  enabled;
	guint     poll_interval_seconds;
	guint     max_items_per_feed;
} PodRssConfig;

/**
 * PodNtfyConfig:
 * @enabled: whether the ntfy module is loaded
 * @server_url: ntfy server base URL (default "https://ntfy.sh")
 * @access_token: optional Bearer token for authentication
 * @username: optional username for basic auth
 * @password: optional password for basic auth
 * @auto_reconnect: reconnect on connection loss
 * @reconnect_interval_s: seconds between reconnect attempts (default 10)
 *
 * Configuration for the ntfy pub/sub notification module.
 */
typedef struct _PodNtfyConfig {
	gboolean  enabled;
	gchar    *server_url;
	gchar    *access_token;
	gchar    *username;
	gchar    *password;
	gboolean  auto_reconnect;
	guint     reconnect_interval_s;
} PodNtfyConfig;

/**
 * PodRedisConfig:
 * @enabled: whether the redis module is loaded
 * @host: Redis server hostname (default "127.0.0.1")
 * @port: Redis server port (default 6379)
 * @password: optional AUTH password
 * @db_index: Redis database index (default 0)
 * @use_tls: connect via TLS
 * @connect_timeout_ms: connection timeout in milliseconds (default 5000)
 *
 * Configuration for the Redis pub/sub source and command handler module.
 */
typedef struct _PodRedisConfig {
	gboolean  enabled;
	gchar    *host;
	guint     port;
	gchar    *password;
	guint     db_index;
	gboolean  use_tls;
	guint     connect_timeout_ms;
} PodRedisConfig;

/**
 * PodKubernetesConfig:
 * @enabled: whether the kubernetes module is loaded
 * @kubeconfig_path: path to kubeconfig file (NULL = in-cluster or default)
 * @api_server: API server URL override (NULL = from kubeconfig)
 * @token: Bearer token override (NULL = from kubeconfig or service account)
 * @ca_cert_path: CA certificate path (NULL = system trust store)
 * @namespace: namespace to watch ("" or NULL = all namespaces)
 * @in_cluster: use in-cluster service account credentials
 * @poll_interval_seconds: event poll interval (default 15)
 *
 * Configuration for the Kubernetes event source and API handler module.
 */
typedef struct _PodKubernetesConfig {
	gboolean  enabled;
	gchar    *kubeconfig_path;
	gchar    *api_server;
	gchar    *token;
	gchar    *ca_cert_path;
	gchar    *namespace;
	gboolean  in_cluster;
	guint     poll_interval_seconds;
} PodKubernetesConfig;

/**
 * PodGiteaConfig:
 * @enabled: whether the gitea module is loaded
 * @api_url: Gitea/Forgejo instance base URL
 * @access_token: personal access token for API calls
 * @webhook_secret: HMAC-SHA256 secret for webhook verification
 * @webhook_path: URL path for the webhook endpoint (default "/gitea")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
 *
 * Configuration for the Gitea/Forgejo webhook source and API handler module.
 */
typedef struct _PodGiteaConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *access_token;
	gchar    *webhook_secret;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodGiteaConfig;

/**
 * PodForgejoConfig:
 * @enabled: whether the forgejo module is loaded
 * @api_url: Forgejo instance base URL (e.g. "https://codeberg.org")
 * @access_token: personal access token for API calls
 * @webhook_secret: HMAC-SHA256 secret for webhook verification
 * @webhook_path: URL path for the webhook endpoint (default "/forgejo")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
 *
 * Configuration for the Forgejo webhook source and API handler module.
 * Forgejo is a hard fork of Gitea with its own webhook headers
 * (X-Forgejo-Event, X-Forgejo-Signature).
 */
typedef struct _PodForgejoConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *access_token;
	gchar    *webhook_secret;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodForgejoConfig;

/**
 * PodForgejoPollConfig:
 * @enabled: whether the forgejo_poll module is loaded
 * @api_url: Forgejo instance base URL
 * @access_token: personal access token for API calls
 * @poll_interval_seconds: polling interval (default 60)
 *
 * Configuration for the Forgejo API polling event source module.
 */
typedef struct _PodForgejoPollConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *access_token;
	guint     poll_interval_seconds;
} PodForgejoPollConfig;

/**
 * PodAlertmanagerConfig:
 * @enabled: whether the alertmanager module is loaded
 * @api_url: Prometheus AlertManager API URL (default "http://localhost:9093")
 * @webhook_path: URL path for receiving AM webhooks (default "/alertmanager")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
 * @auth_user: optional HTTP basic auth username for incoming webhooks
 * @auth_pass: optional HTTP basic auth password for incoming webhooks
 *
 * Configuration for the Prometheus AlertManager webhook source and silence handler.
 */
typedef struct _PodAlertmanagerConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
	gchar    *auth_user;
	gchar    *auth_pass;
} PodAlertmanagerConfig;

/**
 * PodSlackConfig:
 * @enabled: whether the slack module is loaded
 * @bot_token: Bot User OAuth token (xoxb-...)
 * @signing_secret: signing secret for webhook event verification
 * @webhook_path: URL path for Slack Events API webhooks (default "/slack")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
 *
 * Configuration for the Slack Events API source and message handler module.
 */
typedef struct _PodSlackConfig {
	gboolean  enabled;
	gchar    *bot_token;
	gchar    *signing_secret;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodSlackConfig;

/**
 * PodDiscordConfig:
 * @enabled: whether the discord module is loaded
 * @bot_token: Bot token for Discord API (Bot xxxxx)
 * @public_key: Ed25519 public key for interaction webhook verification
 * @application_id: Discord application/client ID
 * @webhook_path: URL path for Discord interaction webhooks (default "/discord")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
 *
 * Configuration for the Discord interaction source and message handler module.
 */
typedef struct _PodDiscordConfig {
	gboolean  enabled;
	gchar    *bot_token;
	gchar    *public_key;
	gchar    *application_id;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodDiscordConfig;

/**
 * PodSentryConfig:
 * @enabled: whether the sentry module is loaded
 * @api_url: Sentry API base URL (default "https://sentry.io")
 * @auth_token: API auth token for Sentry REST API
 * @organization: Sentry organization slug
 * @webhook_secret: HMAC-SHA256 secret for sentry-hook-signature verification
 * @webhook_path: URL path for Sentry webhooks (default "/sentry")
 * @listen_port: TCP port for the webhook HTTP listener (0 = disabled)
 * @bind_address: address to listen on, or %NULL. %NULL and "" are
 *   loopback until senders are verified. "0.0.0.0" and "::" are every
 *   interface. Any other set value is used as given.
 *
 * Configuration for the Sentry issue webhook source and API handler module.
 */
typedef struct _PodSentryConfig {
	gboolean  enabled;
	gchar    *api_url;
	gchar    *auth_token;
	gchar    *organization;
	gchar    *webhook_secret;
	gchar    *webhook_path;
	guint     listen_port;
	gchar    *bind_address;
} PodSentryConfig;

/**
 * PodCaldavConfig:
 * @enabled: whether the caldav module is loaded
 * @server_url: CalDAV server base URL
 * @username: authentication username
 * @password: authentication password
 * @calendar_path: path to the calendar collection (e.g. "/dav/calendars/user/calendar/")
 * @poll_interval_seconds: how often to check for new/updated events (default 60)
 * @lookahead_minutes: fire event N minutes before event start (default 15)
 *
 * Configuration for the CalDAV calendar event source and creation handler module.
 */
typedef struct _PodCaldavConfig {
	gboolean  enabled;
	gchar    *server_url;
	gchar    *username;
	gchar    *password;
	gchar    *calendar_path;
	guint     poll_interval_seconds;
	guint     lookahead_minutes;
} PodCaldavConfig;

/**
 * PodSerialConfig:
 * @enabled: whether the serial module is loaded
 * @device: serial port device path (e.g. "/dev/ttyUSB0")
 * @baud_rate: communication baud rate (default 9600)
 * @data_bits: data bits per frame (default 8)
 * @stop_bits: stop bits (default 1)
 * @parity: parity mode — "none", "even", or "odd" (default "none")
 * @line_mode: emit one event per line rather than per read() (default true)
 * @read_timeout_ms: read timeout in milliseconds (default 100)
 *
 * Configuration for the serial port event source and write handler module.
 */
typedef struct _PodSerialConfig {
	gboolean  enabled;
	gchar    *device;
	guint     baud_rate;
	guint     data_bits;
	guint     stop_bits;
	gchar    *parity;
	gboolean  line_mode;
	guint     read_timeout_ms;
} PodSerialConfig;

/**
 * PodMastodonConfig:
 * @enabled: whether the mastodon module is loaded
 * @server_url: Mastodon instance base URL (e.g. "https://mastodon.social")
 * @access_token: OAuth access token
 * @auto_reconnect: reconnect streaming on connection loss
 * @reconnect_interval_s: seconds between reconnect attempts (default 10)
 *
 * Configuration for the Mastodon streaming source and post handler module.
 */
typedef struct _PodMastodonConfig {
	gboolean  enabled;
	gchar    *server_url;
	gchar    *access_token;
	gboolean  auto_reconnect;
	guint     reconnect_interval_s;
} PodMastodonConfig;

/**
 * PodAstronomicalConfig:
 * @enabled: whether the astronomical module is loaded
 * @latitude: observer latitude in decimal degrees (positive = north)
 * @longitude: observer longitude in decimal degrees (positive = east)
 * @elevation: observer elevation in meters above sea level
 * @timezone: IANA timezone name (e.g. "America/New_York"); NULL = UTC
 * @check_interval_seconds: how often to poll for upcoming events (default 60)
 *
 * Configuration for the astronomical event source module (sunrise, sunset, etc.).
 */
typedef struct _PodAstronomicalConfig {
	gboolean  enabled;
	gdouble   latitude;
	gdouble   longitude;
	gdouble   elevation;
	gchar    *timezone;
	guint     check_interval_seconds;
} PodAstronomicalConfig;

/**
 * PodSshConfig:
 * @enabled: whether the ssh module is loaded
 * @host: remote hostname or IP address
 * @port: SSH port (default 22)
 * @user: SSH username (NULL = current user)
 * @password: password for authentication (optional; prefer key auth)
 * @private_key_file: path to private key file (e.g. "~/.ssh/id_ed25519")
 * @public_key_file: path to public key file (NULL = derived from private_key_file)
 * @known_hosts_file: path to known_hosts file (NULL = ~/.ssh/known_hosts)
 * @strict_host_checking: reject unknown or mismatched host keys (default true)
 * @use_agent: try SSH agent before key/password auth (default true)
 * @watch_command: remote command to stream as events (event source)
 * @line_mode: emit one event per line rather than per read chunk (default true)
 * @auto_reconnect: reconnect the watch_command stream on disconnect (default true)
 * @reconnect_interval_s: seconds between reconnect attempts (default 10)
 *
 * Configuration for the SSH remote command source and SFTP file handler module.
 */
typedef struct _PodSshConfig {
	gboolean  enabled;
	gchar    *host;
	guint     port;
	gchar    *user;
	gchar    *password;
	gchar    *private_key_file;
	gchar    *public_key_file;
	gchar    *known_hosts_file;
	gboolean  strict_host_checking;
	gboolean  use_agent;
	gchar    *watch_command;
	gboolean  line_mode;
	gboolean  auto_reconnect;
	guint     reconnect_interval_s;
} PodSshConfig;

/**
 * PodVaultConfig:
 * @enabled: whether the vault module is loaded
 * @address: Vault server address (default "http://127.0.0.1:8200")
 * @token: Vault token for authentication
 * @role_id: AppRole role ID (alternative to token)
 * @secret_id: AppRole secret ID (alternative to token)
 * @auth_method: authentication method — "token", "approle" (default "token")
 * @namespace: Vault Enterprise namespace (NULL = root namespace)
 * @auto_renew: automatically renew token before expiry (default true)
 * @lease_watch_interval_s: interval to check for expiring leases (default 60)
 *
 * Configuration for the HashiCorp Vault secret source and management handler module.
 */
typedef struct _PodVaultConfig {
	gboolean  enabled;
	gchar    *address;
	gchar    *token;
	gchar    *role_id;
	gchar    *secret_id;
	gchar    *auth_method;
	gchar    *namespace;
	gboolean  auto_renew;
	guint     lease_watch_interval_s;
} PodVaultConfig;

/**
 * PodShellConfig:
 * @enabled: whether shell interpolation is enabled (default TRUE)
 * @executable: shell executable path (default "/bin/bash")
 * @flag: flag to pass the command string (default "-c")
 * @timeout_ms: timeout in milliseconds before killing the process, 0 = no timeout (default 5000)
 * @on_error: what to do when shell command fails — "empty", "warn", or "fatal" (default "warn"); "fatal" fails strict interpolation and never ends the process
 *
 * Configuration for the $() shell substitution feature in string interpolation.
 */
typedef struct _PodShellConfig {
	gboolean  enabled;
	gchar    *executable;
	gchar    *flag;
	guint     timeout_ms;
	gchar    *on_error;
} PodShellConfig;

/**
 * PodBashConfig:
 * @enabled: whether the bash module is loaded
 *
 * Configuration for the bash scripting module.
 */
typedef struct _PodBashConfig {
	gboolean enabled;
} PodBashConfig;

/**
 * PodBaconConfig:
 * @enabled: whether the bacon module is loaded
 *
 * Configuration for the bacon scripting module.
 */
typedef struct _PodBaconConfig {
	gboolean enabled;
} PodBaconConfig;

/**
 * PodSystemdConfig:
 * @enabled: whether the systemd module is loaded
 * @use_sudo: when TRUE, control operations (start/stop/etc.) are dispatched
 *   via `sudo systemctl` rather than D-Bus.  Requires a NOPASSWD sudoers
 *   entry for systemctl.  Useful when podomation runs as a non-root user
 *   without polkit authorization for org.freedesktop.systemd1.
 *
 * Configuration for the systemd unit monitoring and control module.
 */
typedef struct _PodSystemdConfig {
	gboolean enabled;
	gboolean use_sudo;
} PodSystemdConfig;

/**
 * PodQbittorrentConfig:
 * @enabled: whether the qBittorrent module is active
 * @url: base URL of the qBittorrent Web UI (default: http://localhost:8080)
 * @username: Web UI login username (default: admin)
 * @password: Web UI login password (default: NULL)
 * @poll_interval_ms: delta-sync polling interval in milliseconds (default: 5000)
 * @stall_threshold_seconds: seconds in stalledDL/UP before firing on_torrent_stalled (default: 300)
 * @free_space_threshold_bytes: disk free space in bytes below which on_free_space_low fires (default: 5 GiB)
 */
typedef struct _PodQbittorrentConfig {
    gboolean  enabled;
    gchar    *url;
    gchar    *username;
    gchar    *password;
    guint     poll_interval_ms;
    guint     stall_threshold_seconds;
    guint     free_space_threshold_gb;   /* gigabytes; 0 = disabled */
} PodQbittorrentConfig;

/**
 * PodUdevConfig:
 * @enabled: whether the udev module is loaded
 * @subsystem_filter: default subsystem filter (e.g. "block", "net"; NULL = all)
 * @devtype_filter: default devtype filter (NULL = all)
 * @debounce_ms: coalesce rapid events within this window (default 0)
 *
 * Configuration for the udev device event source and query handler module.
 */
typedef struct _PodUdevConfig {
	gboolean  enabled;
	gchar    *subsystem_filter;
	gchar    *devtype_filter;
	guint     debounce_ms;
} PodUdevConfig;

/**
 * PodFsMountConfig:
 * @enabled: whether the fs_mount module is loaded
 * @watch_all: monitor all mount activity (default false)
 *
 * Configuration for the filesystem mount event source and management handler.
 */
typedef struct _PodFsMountConfig {
	gboolean  enabled;
	gboolean  watch_all;
} PodFsMountConfig;

/**
 * PodFsZfsConfig:
 * @enabled: whether the fs_zfs module is loaded
 * @poll_interval_seconds: dataset-level polling interval (default 60)
 * @capacity_threshold: emit on_capacity_threshold at this percentage (default 80)
 * @zpool_path: path to zpool binary (default "zpool")
 * @zfs_path: path to zfs binary (default "zfs")
 *
 * Configuration for the ZFS pool/dataset event source and management handler.
 */
typedef struct _PodFsZfsConfig {
	gboolean  enabled;
	guint     poll_interval_seconds;
	guint     capacity_threshold;
	gchar    *zpool_path;
	gchar    *zfs_path;
} PodFsZfsConfig;

/**
 * PodFsBtrfsConfig:
 * @enabled: whether the fs_btrfs module is loaded
 * @poll_interval_seconds: polling interval for status checks (default 60)
 * @capacity_threshold: emit on_capacity_threshold at this percentage (default 80)
 * @btrfs_path: path to btrfs binary (default "btrfs")
 *
 * Configuration for the Btrfs filesystem event source and management handler.
 */
typedef struct _PodFsBtrfsConfig {
	gboolean  enabled;
	guint     poll_interval_seconds;
	guint     capacity_threshold;
	gchar    *btrfs_path;
} PodFsBtrfsConfig;


/**
 * PodVmProxmoxConfig:
 * @enabled: whether the vm_proxmox module is loaded
 * @host: Proxmox VE API host URL (e.g. "https://pve.local:8006")
 * @token_id: API token ID (e.g. "user@pam!tokenname")
 * @token_secret: API token secret (UUID)
 * @verify_ssl: verify TLS certificates (default true)
 * @poll_interval_seconds: interval for state polling (default 30)
 * @resource_threshold_cpu: CPU usage % threshold for alerts (default 90)
 * @resource_threshold_memory: memory usage % threshold for alerts (default 90)
 *
 * Configuration for the Proxmox VE virtual machine management module.
 */
typedef struct _PodVmProxmoxConfig {
	gboolean  enabled;
	gchar    *host;
	gchar    *token_id;
	gchar    *token_secret;
	gboolean  verify_ssl;
	guint     poll_interval_seconds;
	guint     resource_threshold_cpu;
	guint     resource_threshold_memory;
} PodVmProxmoxConfig;

/**
 * PodVmVirtmanagerConfig:
 * @enabled: whether the vm_virtmanager module is loaded
 * @uri: libvirt connection URI (default "qemu:///system")
 * @auto_reconnect: reconnect on connection loss (default true)
 * @reconnect_interval_s: seconds between reconnect attempts (default 10)
 *
 * Configuration for the libvirt/virt-manager virtual machine management module.
 */
typedef struct _PodVmVirtmanagerConfig {
	gboolean  enabled;
	gchar    *uri;
	gboolean  auto_reconnect;
	guint     reconnect_interval_s;
} PodVmVirtmanagerConfig;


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
	PodMatrixConfig       matrix;
	PodMetricsConfig      metrics;
	PodHealthcheckConfig  healthcheck;
	PodSqliteConfig       db_sqlite;
	PodPostgresConfig     db_postgres;
	PodFifoConfig         mq_fifo;
	PodMqueueConfig       mq_mqueue;
	PodAiChatConfig       ai_chat;
	PodAiClaudeCodeConfig ai_claude_code;
	PodAiOpenCodeConfig   ai_opencode;
	PodAiGrokBuildConfig  ai_grok_build;
	PodDlqConfig          dlq;
	PodEventStoreConfig   event_store;
	PodHomeassistantConfig homeassistant;
	PodGotifyConfig       gotify;
	PodRegexConfig        regex;
	PodGitConfig          git;
	PodGithubConfig       github;
	PodGitlabConfig       gitlab;
	PodRssConfig          rss;
	PodNtfyConfig         ntfy;
	PodRedisConfig        redis;
	PodKubernetesConfig   kubernetes;
	PodGiteaConfig        gitea;
	PodForgejoConfig      forgejo;
	PodAlertmanagerConfig alertmanager;
	PodSlackConfig        slack;
	PodDiscordConfig      discord;
	PodSentryConfig       sentry;
	PodCaldavConfig       caldav;
	PodSerialConfig       serial;
	PodMastodonConfig     mastodon;
	PodAstronomicalConfig astronomical;
	PodVaultConfig        vault;
	PodSshConfig          ssh;
	PodShellConfig           shell;
	PodQbittorrentConfig     qbittorrent;
	PodUdevConfig            udev;
	PodFsMountConfig         fs_mount;
	PodFsZfsConfig           fs_zfs;
	PodFsBtrfsConfig         fs_btrfs;
	PodVmProxmoxConfig       vm_proxmox;
	PodVmVirtmanagerConfig   vm_virtmanager;
	PodForgejoPollConfig     forgejo_poll;
	PodBashConfig            bash;
	PodBaconConfig           bacon;
	PodSystemdConfig         systemd;
	PodAiCodexCliConfig ai_codex_cli;
	PodAiCursorConfig ai_cursor;
	PodAiAntigravityConfig ai_antigravity;
} PodModuleConfigs;

G_END_DECLS
