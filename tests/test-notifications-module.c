/*
 * test-notifications-module.c - Unit tests for PodNotificationsModule
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <podomation.h>
#include <string.h>

#include "../modules/notifications/pod-notifications-source.c"
#include "../modules/notifications/pod-notifications-module.c"

static guint strv_count(const gchar *const *a)
{ guint i = 0; if (!a) return 0; while (a[i]) i++; return i; }

typedef struct { GPtrArray *names; GPtrArray *apps; } EventLog;
static void on_event_log(PodEventSource *s, const gchar *name, GVariant *d, gpointer ud)
{
    EventLog *l = ud;
    const gchar *app = "";
    (void)s;
    if (d != NULL) g_variant_lookup(d, "app", "&s", &app);
    g_ptr_array_add(l->names, g_strdup(name));
    g_ptr_array_add(l->apps, g_strdup(app));
}

/* Build a synthetic Notify() argument tuple. */
static GVariant *
make_notify_body(const gchar *app, const gchar *summary, const gchar *body,
                 guint8 urgency)
{
    GVariantBuilder actions, hints;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(urgency));
    return g_variant_new("(susssasa{sv}i)", app, 7u, "icon",
                         summary, body, &actions, &hints, -1);
}

/* ----- introspection ----- */

static void test_notif_type(void)
{
    g_assert_cmpstr(g_type_name(pod_notifications_module_get_type()), ==,
                    "PodNotificationsModule");
    g_assert_true(pod_module_register() == POD_TYPE_NOTIFICATIONS_MODULE);
    g_assert_true(g_type_parent(POD_TYPE_NOTIFICATIONS_MODULE) == POD_TYPE_MODULE);
}

static void test_notif_interfaces(void)
{
    PodNotificationsModule *m = g_object_new(POD_TYPE_NOTIFICATIONS_MODULE, NULL);
    g_assert_true(POD_IS_EVENT_SOURCE(m));
    g_assert_false(POD_IS_EVENT_HANDLER(m));   /* source-only */
    g_assert_cmpstr(pod_module_get_name(POD_MODULE(m)), ==, "notifications");
    g_object_unref(m);
}

static void test_notif_events(void)
{
    PodNotificationsModule *m = g_object_new(POD_TYPE_NOTIFICATIONS_MODULE, NULL);
    const gchar *const *e = pod_event_source_get_supported_events(POD_EVENT_SOURCE(m));
    guint n = 0;
    g_assert_cmpuint(strv_count(e), ==, 1);
    g_assert_cmpstr(e[0], ==, "on_notification");
    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(m)), ==,
                    POD_EVENT_KIND_NOTIFICATION);
    g_assert_nonnull(pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(m),
                     "on_notification", &n));
    g_assert_cmpuint(n, ==, 5);
    g_object_unref(m);
}

static void test_notif_help(void)
{
    PodNotificationsModule *m = g_object_new(POD_TYPE_NOTIFICATIONS_MODULE, NULL);
    const gchar *h = pod_module_get_help(POD_MODULE(m));
    g_assert_true(strstr(h, "EVENTS") != NULL);
    g_assert_true(strstr(h, "on_notification") != NULL);
    g_assert_true(strstr(pod_module_get_config_example(POD_MODULE(m)),
                         "notifications:") != NULL);
    g_object_unref(m);
}

/* ----- parsing ----- */

static void test_notif_extract(void)
{
    GVariant *body = g_variant_ref_sink(
        make_notify_body("Slack", "New message", "hello world", 2));
    gchar *app = NULL, *sum = NULL, *txt = NULL;
    gint urg = -1;
    guint32 id = 0;

    g_assert_true(pod_notif_extract(body, &app, &sum, &txt, &urg, &id));
    g_assert_cmpstr(app, ==, "Slack");
    g_assert_cmpstr(sum, ==, "New message");
    g_assert_cmpstr(txt, ==, "hello world");
    g_assert_cmpint(urg, ==, 2);
    g_assert_cmpuint(id, ==, 7);

    g_free(app); g_free(sum); g_free(txt);
    g_variant_unref(body);
}

static void test_notif_extract_rejects_garbage(void)
{
    GVariant *bad = g_variant_ref_sink(g_variant_new("(si)", "x", 1));
    g_assert_false(pod_notif_extract(bad, NULL, NULL, NULL, NULL, NULL));
    g_variant_unref(bad);
}

static void test_notif_build_data_urgency(void)
{
    GVariant *d;
    const gchar *u = NULL;

    d = pod_notif_build_data("a", "s", "b", 0, 1);
    g_variant_lookup(d, "urgency", "&s", &u);
    g_assert_cmpstr(u, ==, "low");
    g_variant_unref(d);

    d = pod_notif_build_data("a", "s", "b", 1, 1);
    g_variant_lookup(d, "urgency", "&s", &u);
    g_assert_cmpstr(u, ==, "normal");
    g_variant_unref(d);

    d = pod_notif_build_data("a", "s", "b", 2, 1);
    g_variant_lookup(d, "urgency", "&s", &u);
    g_assert_cmpstr(u, ==, "critical");
    g_variant_unref(d);
}

/* ----- the actual filter, driven by a synthetic D-Bus message ----- */

static void test_notif_filter_emits(void)
{
    PodNotificationsModule *m = g_object_new(POD_TYPE_NOTIFICATIONS_MODULE, NULL);
    EventLog log;
    gulong id;
    GDBusMessage *msg;
    guint guard = 0;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.apps  = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);
    m->context = NULL;   /* marshal onto the default context */

    msg = g_dbus_message_new_method_call(NULL, "/org/freedesktop/Notifications",
                                         NOTIFY_IFACE, NOTIFY_MEMBER);
    g_dbus_message_set_body(msg, make_notify_body("Firefox", "Download", "done", 1));

    notif_filter(NULL, msg, TRUE, m);

    /* run the marshalled emission */
    while (g_main_context_iteration(NULL, FALSE) && guard++ < 50)
        ;

    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_notification");
    g_assert_cmpstr(g_ptr_array_index(log.apps, 0), ==, "Firefox");

    g_object_unref(msg);
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.apps);
    g_object_unref(m);
}

/* Non-Notify messages are ignored by the filter. */
static void test_notif_filter_ignores_others(void)
{
    PodNotificationsModule *m = g_object_new(POD_TYPE_NOTIFICATIONS_MODULE, NULL);
    EventLog log;
    gulong id;
    GDBusMessage *msg;
    guint guard = 0;

    log.names = g_ptr_array_new_with_free_func(g_free);
    log.apps  = g_ptr_array_new_with_free_func(g_free);
    id = g_signal_connect(m, "event-fired", G_CALLBACK(on_event_log), &log);
    m->context = NULL;

    msg = g_dbus_message_new_method_call(NULL, "/x", "org.example.Other", "Foo");
    notif_filter(NULL, msg, TRUE, m);
    while (g_main_context_iteration(NULL, FALSE) && guard++ < 50)
        ;
    g_assert_cmpuint(log.names->len, ==, 0);

    g_object_unref(msg);
    g_signal_handler_disconnect(m, id);
    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.apps);
    g_object_unref(m);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/notifications/type", test_notif_type);
    g_test_add_func("/notifications/interfaces", test_notif_interfaces);
    g_test_add_func("/notifications/events", test_notif_events);
    g_test_add_func("/notifications/help", test_notif_help);
    g_test_add_func("/notifications/extract", test_notif_extract);
    g_test_add_func("/notifications/extract-rejects", test_notif_extract_rejects_garbage);
    g_test_add_func("/notifications/build-data-urgency", test_notif_build_data_urgency);
    g_test_add_func("/notifications/filter-emits", test_notif_filter_emits);
    g_test_add_func("/notifications/filter-ignores", test_notif_filter_ignores_others);
    return g_test_run();
}
