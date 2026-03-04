/*
 * test-config-validation.c - Unit tests for PodConfig validation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

/* ------------------------------------------------------------------ */
/* Test: default config passes validation                              */
/* ------------------------------------------------------------------ */

static void
test_validate_defaults_pass(void)
{
	PodConfig *cfg;
	GError    *error = NULL;
	gboolean   ok;

	cfg = pod_config_new();
	g_assert_nonnull(cfg);

	ok = pod_config_validate(cfg, &error);
	g_assert_no_error(error);
	g_assert_true(ok);

	g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: email enabled with NULL smtp_server fails                     */
/* ------------------------------------------------------------------ */

static void
test_validate_email_null_smtp(void)
{
	PodConfig *cfg;
	GError    *error = NULL;
	gboolean   ok;

	cfg = pod_config_new();

	/* Force smtp_server to NULL */
	g_free(cfg->modules.email.smtp_server);
	cfg->modules.email.smtp_server = NULL;
	cfg->modules.email.enabled = TRUE;

	ok = pod_config_validate(cfg, &error);
	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_CONFIG_INVALID);
	g_assert_nonnull(g_strstr_len(error->message, -1, "smtp_server"));
	g_error_free(error);

	g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: HTTP enabled with port 0 fails                                */
/* ------------------------------------------------------------------ */

static void
test_validate_http_port_zero(void)
{
	PodConfig *cfg;
	GError    *error = NULL;
	gboolean   ok;

	cfg = pod_config_new();

	cfg->modules.http.enabled = TRUE;
	cfg->modules.http.default_port = 0;

	ok = pod_config_validate(cfg, &error);
	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_CONFIG_INVALID);
	g_assert_nonnull(g_strstr_len(error->message, -1, "default_port"));
	g_error_free(error);

	g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: MQTT enabled with NULL broker_uri fails                       */
/* ------------------------------------------------------------------ */

static void
test_validate_mqtt_null_broker(void)
{
	PodConfig *cfg;
	GError    *error = NULL;
	gboolean   ok;

	cfg = pod_config_new();

	cfg->modules.mq_mqtt.enabled = TRUE;
	g_free(cfg->modules.mq_mqtt.broker_uri);
	cfg->modules.mq_mqtt.broker_uri = NULL;

	ok = pod_config_validate(cfg, &error);
	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_CONFIG_INVALID);
	g_assert_nonnull(g_strstr_len(error->message, -1, "broker_uri"));
	g_error_free(error);

	g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: GPIO enabled with NULL chip_path fails                        */
/* ------------------------------------------------------------------ */

static void
test_validate_gpio_null_chip(void)
{
	PodConfig *cfg;
	GError    *error = NULL;
	gboolean   ok;

	cfg = pod_config_new();

	cfg->modules.gpio.enabled = TRUE;
	g_free(cfg->modules.gpio.chip_path);
	cfg->modules.gpio.chip_path = NULL;

	ok = pod_config_validate(cfg, &error);
	g_assert_false(ok);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, POD_ERROR_CONFIG_INVALID);
	g_assert_nonnull(g_strstr_len(error->message, -1, "chip_path"));
	g_error_free(error);

	g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* Test: all modules disabled passes even with NULL fields              */
/* ------------------------------------------------------------------ */

static void
test_validate_all_disabled_pass(void)
{
	PodConfig *cfg;
	GError    *error = NULL;
	gboolean   ok;

	cfg = pod_config_new();

	/* Disable all modules and NULL out their fields */
	cfg->modules.email.enabled = FALSE;
	g_free(cfg->modules.email.smtp_server);
	cfg->modules.email.smtp_server = NULL;

	cfg->modules.http.enabled = FALSE;
	cfg->modules.http.default_port = 0;

	cfg->modules.mq_mqtt.enabled = FALSE;
	g_free(cfg->modules.mq_mqtt.broker_uri);
	cfg->modules.mq_mqtt.broker_uri = NULL;

	cfg->modules.gpio.enabled = FALSE;
	g_free(cfg->modules.gpio.chip_path);
	cfg->modules.gpio.chip_path = NULL;

	ok = pod_config_validate(cfg, &error);
	g_assert_no_error(error);
	g_assert_true(ok);

	g_object_unref(cfg);
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int   argc,
     char *argv[])
{
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/config/validate-defaults-pass",
	                test_validate_defaults_pass);
	g_test_add_func("/config/validate-email-null-smtp",
	                test_validate_email_null_smtp);
	g_test_add_func("/config/validate-http-port-zero",
	                test_validate_http_port_zero);
	g_test_add_func("/config/validate-mqtt-null-broker",
	                test_validate_mqtt_null_broker);
	g_test_add_func("/config/validate-gpio-null-chip",
	                test_validate_gpio_null_chip);
	g_test_add_func("/config/validate-all-disabled-pass",
	                test_validate_all_disabled_pass);

	return g_test_run();
}
