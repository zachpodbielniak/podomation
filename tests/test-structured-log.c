/*
 * test-structured-log.c - Unit tests for structured logging
 *
 * Tests pod_structured_log_init and pod_structured_log_writer.
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <podomation.h>

static void
test_structured_log_init_disabled(void)
{
    g_autoptr(PodConfig) config = pod_config_new();

    /* Logging is disabled by default; init should not crash */
    pod_config_set_structured_logging_enabled(config, FALSE);
    pod_structured_log_init(config);
}

static void
test_structured_log_writer_info(void)
{
    GLogField fields[] = {
        { "MESSAGE", "test info message", -1 },
        { "GLIB_DOMAIN", "podomation-test", -1 },
    };
    GLogWriterOutput result;

    result = pod_structured_log_writer(G_LOG_LEVEL_INFO,
                                       fields,
                                       G_N_ELEMENTS(fields),
                                       NULL);
    g_assert_cmpint(result, ==, G_LOG_WRITER_HANDLED);
}

static void
test_structured_log_writer_error(void)
{
    GLogField fields[] = {
        { "MESSAGE", "test error message", -1 },
        { "GLIB_DOMAIN", "podomation-test", -1 },
    };
    GLogWriterOutput result;

    result = pod_structured_log_writer(G_LOG_LEVEL_CRITICAL,
                                       fields,
                                       G_N_ELEMENTS(fields),
                                       NULL);
    g_assert_cmpint(result, ==, G_LOG_WRITER_HANDLED);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/structured-log/init-disabled",
                    test_structured_log_init_disabled);
    g_test_add_func("/structured-log/writer-info",
                    test_structured_log_writer_info);
    g_test_add_func("/structured-log/writer-error",
                    test_structured_log_writer_error);

    return g_test_run();
}
