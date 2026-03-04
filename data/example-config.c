/*
 * example-config.c - Example C configuration for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Place at: ~/.config/podomation/config.c
 *
 * This file is compiled on-the-fly by podomation's config compiler
 * (powered by crispy).  It lets you override settings programmatically
 * after the YAML config has been loaded.
 *
 * The entry point must be:
 *   G_MODULE_EXPORT gboolean pod_config_init(void);
 *
 * Return TRUE on success, FALSE to abort startup.
 */

#include <podomation.h>

G_MODULE_EXPORT gboolean
pod_config_init(void)
{
	PodConfig *config = pod_config_get_default();

	/* Override engine settings */
	pod_config_set_log_level(config, "debug");
	pod_config_set_graceful_shutdown_timeout(config, 10);

	/* Direct struct access for module configs */
	config->modules.http.default_port = 9090;
	POD_CONFIG_SET_STRING(config->modules.http.bind_address, "127.0.0.1");

	config->modules.email.smtp_port = 465;
	POD_CONFIG_SET_STRING(config->modules.email.smtp_server, "smtp.gmail.com");
	POD_CONFIG_SET_STRING(config->modules.email.smtp_protocol, "ssl");

	config->modules.mq_mqtt.enabled = TRUE;
	POD_CONFIG_SET_STRING(config->modules.mq_mqtt.broker_uri,
	                      "mqtt://192.168.1.100:1883");

	/* Append additional DSL programmatically */
	pod_config_append_pods_dsl(config,
		"pod healthcheck = timer_event->new(30000);\n"
		"healthcheck->on_tick => network->http_get(\"http://localhost/health\");\n");

	return TRUE;
}
