/*
 * test-mq-mqueue-module.c - The mqueue broker's fd watch and its context
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * The mqueue broker had no test of its own. This one covers the thing
 * that was wrong with it: g_unix_fd_add() attaches its watch to the
 * *global default* main context however the thread-default is set, so
 * under an embedded engine -- which is how libreclaw and clawtilla use
 * podomation -- the queue was polled by a loop nobody runs and no
 * message ever arrived from a subscription that reported success.
 *
 * A POSIX message queue is a kernel object under /dev/mqueue, not
 * infrastructure to install or a service to reach, so this stays inside
 * `make test`. A kernel without CONFIG_POSIX_MQUEUE says so through
 * mq_open() and the test skips on that answer rather than on a probe.
 */

#include <podomation.h>
#include <string.h>
#include <unistd.h>

/*
 * Include the module sources directly so the test compiles as a single
 * translation unit without requiring a separate Makefile rule.
 */
#include "pod-test-context.h"

#include "../modules/mq/mqueue/pod-mqueue-broker.c"

/* ------------------------------------------------------------------ */
/* The subscription's fd watch reads the thread-default context        */
/*                                                                     */
/* A PodMessageBroker is handed no context -- the interface has no      */
/* place for one -- so the thread-default is as close as it can get,    */
/* and it has to ask for it by name: g_source_attach(src, NULL) is the  */
/* global default too, so NULL would be the same defect with a new      */
/* spelling. Hence the push, which is exactly what g_unix_fd_add()      */
/* ignored.                                                            */
/*                                                                     */
/* The removal half is asked of a reference taken beforehand, not of    */
/* the field: g_source_remove() searching a context the source is not   */
/* on drops the handle and destroys nothing, which leaves a live watch  */
/* and a struct that reads NULL.                                        */
/* ------------------------------------------------------------------ */

static void
test_mqueue_watch_reads_the_thread_default(void)
{
    PodMqueueBroker    *broker;
    GMainContext       *context;
    MqueueSubscription *sub;
    GSource            *held;
    gchar              *topic;
    gchar              *qname;
    GError             *error = NULL;

    broker  = g_object_new(POD_TYPE_MQUEUE_BROKER, NULL);
    context = g_main_context_new();

    /*
     * The uri is the queue-name prefix, and it has to start with '/':
     * queue_name_for_topic() builds "<prefix>_<topic>" and mq_open()
     * refuses any name that does not begin with a slash.
     */
    g_assert_true(pod_message_broker_connect(POD_MESSAGE_BROKER(broker),
                                             "/podtest", &error));
    g_assert_no_error(error);

    /* Unique per run, so two builds at once cannot share a queue. */
    topic = g_strdup_printf("ctx%d", (int)getpid());

    g_main_context_push_thread_default(context);
    if (!pod_message_broker_subscribe(POD_MESSAGE_BROKER(broker), topic,
                                      &error))
    {
        g_main_context_pop_thread_default(context);
        g_test_skip(error->message);
        g_clear_error(&error);
        g_free(topic);
        g_object_unref(broker);
        g_main_context_unref(context);
        return;
    }
    g_main_context_pop_thread_default(context);

    sub = g_hash_table_lookup(broker->subscriptions, topic);
    g_assert_nonnull(sub);
    pod_test_assert_source_on(sub->watch_source, context);

    held = g_source_ref(sub->watch_source);
    g_assert_true(pod_message_broker_unsubscribe(POD_MESSAGE_BROKER(broker),
                                                 topic, &error));
    g_assert_no_error(error);
    pod_test_assert_source_destroyed(held);
    g_source_unref(held);

    g_object_unref(broker);
    g_main_context_unref(context);

    /*
     * Unsubscribing closes the descriptor and leaves the queue in place,
     * which is right for a broker and wrong for a test: a queue under
     * /dev/mqueue outlives the process that made it, so a green run
     * would litter the kernel one node at a time.
     */
    qname = g_strdup_printf("/podtest_%s", topic);
    g_assert_cmpint(mq_unlink(qname), ==, 0);
    g_free(qname);

    g_free(topic);
}

int
main(int   argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/mq/mqueue/watch-reads-the-thread-default",
                    test_mqueue_watch_reads_the_thread_default);

    return g_test_run();
}
