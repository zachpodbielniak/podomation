/*
 * pod-test-variant.h - Hand a handler arguments the test still owns
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * pod_event_handler_handle_event() takes @params and @event_data
 * (transfer none): the caller owns them, and a handler that keeps one
 * takes its own reference. A test that builds them with g_variant_new()
 * and passes the floating result straight in owns a floating reference
 * nobody ever drops, and LeakSanitizer reports it: most of the
 * seventeen binaries failing under make DEBUG=1 ASAN=1 test did exactly
 * that (VENTURE #732).
 *
 * pod_test_variant_owned() sinks the variant and releases it when the
 * running test case ends, so a helper that builds arguments can keep
 * returning a bare GVariant * and every call site stays one line. Use it
 * only on a variant the test hands to something that takes it
 * (transfer none); never on a value passed (transfer full), which would
 * then be released twice.
 */

#pragma once

#include <glib.h>

/*
 * pod_test_variant_owned:
 * @value: (transfer floating): a new, usually floating, #GVariant
 *
 * Sinks @value and queues its release for the end of the running test
 * case (g_test_queue_destroy()).
 *
 * Returns: (transfer none): @value, valid until the test case ends
 */
G_GNUC_UNUSED static GVariant *
pod_test_variant_owned(GVariant *value)
{
    g_variant_ref_sink(value);
    g_test_queue_destroy((GDestroyNotify)g_variant_unref, value);
    return value;
}
