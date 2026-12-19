/*
 * test-receipt-module.c - unit tests for the receipt printer module
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * The module sources are included directly so that the static text-pipeline
 * helpers can be exercised as a single translation unit, matching the pattern
 * used by the gpio and power module tests.
 *
 * The transport tests stand up a real TCP listener on 127.0.0.1 acting as a
 * fake printer. It runs its own GMainContext on its own thread: the client
 * side of a status query blocks waiting for a reply, so a listener sharing
 * the test's main context would deadlock.
 */

#include <podomation.h>

#include <string.h>

#include "../modules/receipt/pod-receipt-escpos.c"
#include "../modules/receipt/pod-receipt-handler.c"
#include "../modules/receipt/pod-receipt-module.c"
#include "../modules/receipt/pod-receipt-source.c"

/* --- fake printer --- */

typedef struct
{
    GMainContext   *ctx;
    GMainLoop      *loop;
    GThread        *thread;
    GSocketService *service;
    guint16         port;

    GMutex          lock;
    GByteArray     *received;

    gboolean        reply;     /* answer DLE EOT queries at all */
    guint8          status1;   /* reply to DLE EOT 1 */
    guint8          status4;   /* reply to DLE EOT 4 */
} FakePrinter;

static gboolean
fake_printer_incoming(GSocketService    *service,
                      GSocketConnection *connection,
                      GObject           *source_object,
                      gpointer           user_data)
{
    FakePrinter  *printer = user_data;
    GInputStream *istream;
    GOutputStream *ostream;
    guint8        buf[1024];
    gssize        got;

    (void)service;
    (void)source_object;

    istream = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    ostream = g_io_stream_get_output_stream(G_IO_STREAM(connection));

    while ((got = g_input_stream_read(istream, buf, sizeof(buf), NULL, NULL)) > 0)
    {
        gssize i;

        g_mutex_lock(&printer->lock);
        g_byte_array_append(printer->received, buf, (guint)got);
        g_mutex_unlock(&printer->lock);

        if (!printer->reply)
            continue;

        /* Answer each DLE EOT n real-time query with its single status byte. */
        for (i = 0; i + 2 < got; i++)
        {
            if (buf[i] == 0x10 && buf[i + 1] == 0x04)
            {
                guint8 answer;

                if (buf[i + 2] == 1)
                    answer = printer->status1;
                else if (buf[i + 2] == 4)
                    answer = printer->status4;
                else
                    continue;

                g_output_stream_write_all(ostream, &answer, 1, NULL, NULL, NULL);
                g_output_stream_flush(ostream, NULL, NULL);
            }
        }
    }

    return TRUE;
}

static gpointer
fake_printer_thread(gpointer data)
{
    FakePrinter *printer = data;

    g_main_context_push_thread_default(printer->ctx);
    g_main_loop_run(printer->loop);
    g_main_context_pop_thread_default(printer->ctx);

    return NULL;
}

static FakePrinter *
fake_printer_new(gboolean reply, guint8 status1, guint8 status4)
{
    FakePrinter *printer;
    GError      *error = NULL;

    printer = g_new0(FakePrinter, 1);
    printer->ctx      = g_main_context_new();
    printer->loop     = g_main_loop_new(printer->ctx, FALSE);
    printer->received = g_byte_array_new();
    printer->reply    = reply;
    printer->status1  = status1;
    printer->status4  = status4;
    g_mutex_init(&printer->lock);

    g_main_context_push_thread_default(printer->ctx);
    printer->service = g_socket_service_new();
    printer->port    = g_socket_listener_add_any_inet_port(
                           G_SOCKET_LISTENER(printer->service), NULL, &error);
    g_main_context_pop_thread_default(printer->ctx);

    g_assert_no_error(error);
    g_assert_cmpuint(printer->port, >, 0);

    g_signal_connect(printer->service, "incoming",
                     G_CALLBACK(fake_printer_incoming), printer);
    g_socket_service_start(printer->service);

    printer->thread = g_thread_new("fake-printer", fake_printer_thread, printer);

    return printer;
}

static void
fake_printer_free(FakePrinter *printer)
{
    g_socket_service_stop(printer->service);
    g_main_loop_quit(printer->loop);
    g_thread_join(printer->thread);

    /*
     * Drain the printer's context before dropping it. Stopping the
     * service completes its pending accept, and GTask delivers that from
     * an idle on this context -- which the loop, already told to quit,
     * never dispatched. Context, idle source and task then held each
     * other and LeakSanitizer reported the whole socket stack under
     * make DEBUG=1 ASAN=1 test (VENTURE #732). Pushed, so anything the
     * completion attaches lands here too and is drained with it.
     */
    g_main_context_push_thread_default(printer->ctx);
    while (g_main_context_iteration(printer->ctx, FALSE))
        ;
    g_main_context_pop_thread_default(printer->ctx);

    g_object_unref(printer->service);
    g_main_loop_unref(printer->loop);
    g_main_context_unref(printer->ctx);
    g_byte_array_unref(printer->received);
    g_mutex_clear(&printer->lock);
    g_free(printer);
}

static gsize
fake_printer_len(FakePrinter *printer)
{
    gsize len;

    g_mutex_lock(&printer->lock);
    len = printer->received->len;
    g_mutex_unlock(&printer->lock);

    return len;
}

/* Copy what the printer has seen so far, NUL-terminated for easy searching. */
static GByteArray *
fake_printer_take(FakePrinter *printer)
{
    GByteArray *copy;

    g_mutex_lock(&printer->lock);
    copy = g_byte_array_new();
    g_byte_array_append(copy, printer->received->data, printer->received->len);
    g_mutex_unlock(&printer->lock);

    return copy;
}

/* Spin until the fake printer has received something, or we give up. */
static void
wait_for_bytes(FakePrinter *printer)
{
    gint64 deadline = g_get_monotonic_time() + 3 * G_USEC_PER_SEC;

    while (fake_printer_len(printer) == 0 && g_get_monotonic_time() < deadline)
        g_usleep(2000);
}

/* --- helpers --- */

static PodReceiptModule *
make_pod(const gchar *host, guint16 port)
{
    PodReceiptModule *template_module;
    PodModule        *instance;
    GPtrArray        *args;
    gchar            *port_text;

    template_module = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);

    args      = g_ptr_array_new_with_free_func(g_free);
    port_text = g_strdup_printf("%u", port);
    g_ptr_array_add(args, g_strdup(host));
    g_ptr_array_add(args, port_text);

    instance = pod_module_create_instance(POD_MODULE(template_module), "new", args);

    g_ptr_array_unref(args);
    g_object_unref(template_module);

    return POD_RECEIPT_MODULE(instance);
}

static gboolean
bytes_contain(GByteArray *haystack, const guint8 *needle, gsize needle_len)
{
    gsize i;

    if (haystack->len < needle_len)
        return FALSE;

    for (i = 0; i + needle_len <= haystack->len; i++)
    {
        if (memcmp(haystack->data + i, needle, needle_len) == 0)
            return TRUE;
    }

    return FALSE;
}

/* --- registration and introspection --- */

static void
test_register(void)
{
    GType type = pod_module_register();

    g_assert_cmpuint(type, ==, POD_TYPE_RECEIPT_MODULE);
    g_assert_true(g_type_is_a(type, POD_TYPE_MODULE));
}

static void
test_module_basics(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);

    g_assert_cmpstr(pod_module_get_name(POD_MODULE(self)), ==, "receipt");
    g_assert_nonnull(pod_module_get_description(POD_MODULE(self)));
    g_assert_true(POD_IS_EVENT_SOURCE(self));
    g_assert_true(POD_IS_EVENT_HANDLER(self));

    g_object_unref(self);
}

static void
test_supported_events(void)
{
    PodReceiptModule   *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const gchar *const *events;
    guint               n = 0;

    events = pod_event_source_get_supported_events(POD_EVENT_SOURCE(self));
    g_assert_nonnull(events);

    while (events[n] != NULL)
        n++;

    g_assert_cmpuint(n, ==, 7);
    g_assert_cmpstr(events[0], ==, "on_reachable");
    g_assert_cmpstr(events[6], ==, "on_paper_out");

    g_assert_cmpint(pod_event_source_get_event_kind(POD_EVENT_SOURCE(self)),
                    ==, POD_EVENT_KIND_RECEIPT);

    g_object_unref(self);
}

static void
test_event_data_fields(void)
{
    PodReceiptModule            *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const PodEventDataFieldInfo *fields;
    guint                        n = 0;

    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(self),
                                                    "on_paper_out", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 6);
    g_assert_cmpstr(fields[0].name, ==, "host");
    g_assert_cmpstr(fields[5].name, ==, "initial");

    /* An event this source does not emit has no field metadata. */
    n = 0;
    fields = pod_event_source_get_event_data_fields(POD_EVENT_SOURCE(self),
                                                    "on_nonsense", &n);
    g_assert_null(fields);

    g_object_unref(self);
}

static void
test_supported_handlers(void)
{
    PodReceiptModule   *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const gchar *const *handlers;
    guint               n = 0;

    handlers = pod_event_handler_get_supported_handlers(POD_EVENT_HANDLER(self));
    g_assert_nonnull(handlers);

    while (handlers[n] != NULL)
        n++;

    g_assert_cmpuint(n, ==, 6);
    g_assert_cmpstr(handlers[0], ==, "print_text");
    g_assert_cmpstr(handlers[5], ==, "get_status");

    g_object_unref(self);
}

/*
 * The declared parameter order is what pod_params_get_*() indexes into, so a
 * mismatch here means every keyword argument silently reads the wrong slot.
 */
static void
test_handler_params(void)
{
    PodReceiptModule          *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const PodHandlerParamInfo *params;
    guint                      n = 0;

    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(self),
                                                  "print_text", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 16);
    g_assert_cmpstr(params[0].name,  ==, "text");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name,  ==, "title");
    g_assert_cmpstr(params[9].name,  ==, "cut");
    g_assert_cmpstr(params[15].name, ==, "barcode");

    n = 0;
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(self),
                                                  "print_qr", &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 3);
    g_assert_cmpstr(params[0].name, ==, "data");

    /* get_status takes nothing. */
    n = 0;
    params = pod_event_handler_get_handler_params(POD_EVENT_HANDLER(self),
                                                  "get_status", &n);
    g_assert_null(params);

    g_object_unref(self);
}

static void
test_handler_return_fields(void)
{
    PodReceiptModule           *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const PodHandlerReturnInfo *fields;
    guint                       n = 0;

    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(self),
                                                         "print_text", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 4);
    g_assert_cmpstr(fields[0].name, ==, "sent");

    n = 0;
    fields = pod_event_handler_get_handler_return_fields(POD_EVENT_HANDLER(self),
                                                         "get_status", &n);
    g_assert_nonnull(fields);
    g_assert_cmpuint(n, ==, 6);
    g_assert_cmpstr(fields[3].name, ==, "paper");

    g_object_unref(self);
}

static void
test_help_sections(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const gchar      *help;

    help = pod_module_get_help(POD_MODULE(self));
    g_assert_nonnull(help);

    g_assert_nonnull(strstr(help, "CONFIG"));
    g_assert_nonnull(strstr(help, "CONSTRUCTOR"));
    g_assert_nonnull(strstr(help, "EVENTS (source)"));
    g_assert_nonnull(strstr(help, "HANDLERS"));
    g_assert_nonnull(strstr(help, "EXAMPLES"));
    g_assert_nonnull(strstr(help, "NOTES"));

    g_assert_nonnull(pod_module_get_config_example(POD_MODULE(self)));

    g_object_unref(self);
}

/* --- constructor and per-pod isolation --- */

static void
test_constructor_params(void)
{
    PodReceiptModule              *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    const PodConstructorParamInfo *params;
    guint                          n = 0;

    params = pod_module_get_constructor_params(POD_MODULE(self), &n);
    g_assert_nonnull(params);
    g_assert_cmpuint(n, ==, 8);
    g_assert_cmpstr(params[0].name, ==, "host");
    g_assert_true(params[0].required);
    g_assert_cmpstr(params[1].name, ==, "port");
    g_assert_cmpstr(params[7].name, ==, "poll_interval");

    g_object_unref(self);
}

static void
test_create_instance_defaults(void)
{
    PodReceiptModule *template_module = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodModule        *instance;
    PodReceiptModule *pod;

    instance = pod_module_create_instance(POD_MODULE(template_module), "new", NULL);
    g_assert_nonnull(instance);

    pod = POD_RECEIPT_MODULE(instance);
    g_assert_cmpuint(pod->port, ==, 9100);
    g_assert_cmpstr(pod->font, ==, "b");
    g_assert_cmpstr(pod->codepage, ==, "cp1252");
    g_assert_true(pod->cut);

    g_object_unref(instance);
    g_object_unref(template_module);
}

/*
 * The whole point of the module: two pods must address two printers. This is
 * the failure mode that made the ssh, inotify and http modules unusable, so
 * it is asserted directly rather than inferred.
 */
static void
test_per_pod_isolation(void)
{
    PodReceiptModule *a;
    PodReceiptModule *b;

    a = make_pod("printer-a.example.com", 9100);
    b = make_pod("printer-b.example.com", 9101);

    g_assert_cmpstr(a->host, ==, "printer-a.example.com");
    g_assert_cmpuint(a->port, ==, 9100);

    g_assert_cmpstr(b->host, ==, "printer-b.example.com");
    g_assert_cmpuint(b->port, ==, 9101);

    /* Changing one must not disturb the other. */
    g_object_set(a, "host", "changed.example.com", NULL);
    g_assert_cmpstr(b->host, ==, "printer-b.example.com");

    g_object_unref(a);
    g_object_unref(b);
}

static void
test_create_instance_rejects_bad_args(void)
{
    PodReceiptModule *template_module = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodModule        *instance;
    PodReceiptModule *pod;
    GPtrArray        *args;

    args = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(args, g_strdup("printer.example.com"));
    g_ptr_array_add(args, g_strdup("999999"));   /* out of range */
    g_ptr_array_add(args, g_strdup("z"));        /* not a font */
    g_ptr_array_add(args, g_strdup("cp9999"));   /* not a code page */

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*port*");
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*font*");
    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*code page*");

    instance = pod_module_create_instance(POD_MODULE(template_module), "new", args);
    pod      = POD_RECEIPT_MODULE(instance);

    g_test_assert_expected_messages();

    /* Bad values are ignored; the defaults survive. */
    g_assert_cmpuint(pod->port, ==, 9100);
    g_assert_cmpstr(pod->font, ==, "b");
    g_assert_cmpstr(pod->codepage, ==, "cp1252");
    /* The good value still applied. */
    g_assert_cmpstr(pod->host, ==, "printer.example.com");

    g_ptr_array_unref(args);
    g_object_unref(instance);
    g_object_unref(template_module);
}

/* --- text pipeline --- */

static void
test_strip_ansi(void)
{
    gchar *out;

    out = pod_receipt_strip_ansi("\033[31mred\033[0m plain");
    g_assert_cmpstr(out, ==, "red plain");
    g_free(out);

    /* OSC hyperlink, terminated by BEL. */
    out = pod_receipt_strip_ansi("\033]8;;http://x\007link");
    g_assert_cmpstr(out, ==, "link");
    g_free(out);

    out = pod_receipt_strip_ansi("no escapes here");
    g_assert_cmpstr(out, ==, "no escapes here");
    g_free(out);
}

static void
test_sanitize_controls(void)
{
    gchar *out;

    /* NUL cannot survive a C string, so use other C0 bytes. */
    out = pod_receipt_sanitize_controls("a\001b\002c\nd\177e");
    g_assert_cmpstr(out, ==, "abc\nde");
    g_free(out);
}

static void
test_expand_tabs(void)
{
    gchar *out;

    out = pod_receipt_expand_tabs("a\tb", 4);
    g_assert_cmpstr(out, ==, "a   b");
    g_free(out);

    /* Column resets on newline. */
    out = pod_receipt_expand_tabs("ab\n\tx", 4);
    g_assert_cmpstr(out, ==, "ab\n    x");
    g_free(out);

    /* CR is dropped so CRLF input does not print a stray byte. */
    out = pod_receipt_expand_tabs("a\r\nb", 4);
    g_assert_cmpstr(out, ==, "a\nb");
    g_free(out);
}

static void
test_codepage_lookup(void)
{
    const gchar *charset = NULL;
    guint        id      = 99;

    g_assert_true(pod_receipt_codepage_id("cp1252", &id, &charset));
    g_assert_cmpuint(id, ==, 16);
    g_assert_cmpstr(charset, ==, "CP1252");

    g_assert_true(pod_receipt_codepage_id("cp437", &id, &charset));
    g_assert_cmpuint(id, ==, 0);

    g_assert_false(pod_receipt_codepage_id("utf8", &id, &charset));
    g_assert_false(pod_receipt_codepage_id(NULL, &id, &charset));
}

static void
test_to_codepage_never_fails(void)
{
    gchar *out;

    out = pod_receipt_to_codepage("plain ascii", "CP1252");
    g_assert_cmpstr(out, ==, "plain ascii");
    g_free(out);

    /* Invalid UTF-8 must fall all the way through to the ASCII tier. */
    out = pod_receipt_to_codepage("bad\xff\xfe bytes", "CP1252");
    g_assert_nonnull(out);
    g_assert_null(strchr(out, '\xff'));
    g_free(out);
}

static void
test_looks_like_code(void)
{
    /* Braces and semicolons at end of line: code. */
    g_assert_true(pod_receipt_looks_like_code(
        "int main(void)\n{\n    return 0;\n}\n"));

    /* Ordinary prose: not code. */
    g_assert_false(pod_receipt_looks_like_code(
        "Combine the butter and the beef\n"
        "in a pan over medium heat\n"
        "and cook until browned\n"));

    /* Too short to judge. */
    g_assert_false(pod_receipt_looks_like_code("a;\n"));
}

static void
test_longest_line(void)
{
    g_assert_cmpuint(pod_receipt_longest_line("ab\nabcd\nabc"), ==, 4);
    g_assert_cmpuint(pod_receipt_longest_line(""), ==, 0);
}

static void
test_format_no_reflow_wraps_only(void)
{
    gchar *out;

    /* Each source line stays its own line; only over-long ones are split. */
    out = pod_receipt_format_text("short\nalso short\n", 20, FALSE);
    g_assert_cmpstr(out, ==, "short\nalso short\n");
    g_free(out);

    out = pod_receipt_format_text("aaaa bbbb cccc dddd eeee\n", 10, FALSE);
    g_assert_nonnull(strstr(out, "aaaa bbbb"));
    g_assert_null(strstr(out, "aaaa bbbb cccc"));
    g_free(out);
}

/*
 * Reflow's reason for existing: text the source hard-wrapped at a narrow
 * width must be rejoined and then wrapped once to the printer's width, not
 * re-broken at the source's arbitrary points.
 */
static void
test_format_reflow_rejoins_paragraph(void)
{
    const gchar *input =
        "Combine hot sauce, butter, vinegar, Worcestershire sauce, cayenne,\n"
        "garlic powder, and salt in a pot over medium heat.\n";
    gchar **lines;
    gchar  *out;

    out = pod_receipt_format_text(input, 64, TRUE);

    /* The source break after "cayenne," must be gone. */
    g_assert_nonnull(strstr(out, "cayenne, garlic powder"));

    lines = g_strsplit(out, "\n", -1);
    g_assert_cmpuint(strlen(lines[0]), <=, 64);
    g_strfreev(lines);

    g_free(out);
}

static void
test_format_reflow_keeps_short_lines_apart(void)
{
    gchar *out;

    /*
     * A shopping list of naturally short lines must not be run together --
     * that is what the fill_min floor protects.
     */
    out = pod_receipt_format_text("milk\neggs\nbutter\n", 64, TRUE);
    g_assert_cmpstr(out, ==, "milk\neggs\nbutter\n");
    g_free(out);
}

static void
test_format_reflow_hanging_indent(void)
{
    const gchar *input =
        "1. Combine hot sauce, butter, vinegar, Worcestershire sauce and salt\n"
        "   in a pot over medium heat until fully melted together.\n";
    gchar **lines;
    gchar  *out;

    out   = pod_receipt_format_text(input, 40, TRUE);
    lines = g_strsplit(out, "\n", -1);

    /* First line carries the marker, continuations hang under the text. */
    g_assert_true(g_str_has_prefix(lines[0], "1. "));
    g_assert_nonnull(lines[1]);
    g_assert_true(g_str_has_prefix(lines[1], "   "));
    g_assert_false(g_str_has_prefix(lines[1], "    1."));

    g_strfreev(lines);
    g_free(out);
}

static void
test_format_preserves_fences_and_tables(void)
{
    const gchar *input =
        "```\n"
        "code line that is quite long and should not be joined\n"
        "another code line\n"
        "```\n"
        "| a | b |\n";
    gchar *out;

    out = pod_receipt_format_text(input, 80, TRUE);

    /* Fence contents stay on their own lines. */
    g_assert_nonnull(strstr(out, "another code line\n"));
    g_assert_null(strstr(out, "joined another"));
    g_assert_nonnull(strstr(out, "| a | b |"));

    g_free(out);
}

static void
test_format_org_heading_not_a_bullet(void)
{
    gchar *out;

    /* "* Heading" at column 0 is an org heading, not a list item. */
    out = pod_receipt_format_text("* Heading\nbody text here\n", 40, TRUE);
    g_assert_true(g_str_has_prefix(out, "* Heading\n"));
    g_free(out);
}

static void
test_format_splits_oversized_token(void)
{
    gchar **lines;
    gchar  *out;
    guint   i;

    out   = pod_receipt_format_text("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n", 10, TRUE);
    lines = g_strsplit(out, "\n", -1);

    for (i = 0; lines[i] != NULL; i++)
        g_assert_cmpuint(strlen(lines[i]), <=, 10);

    g_strfreev(lines);
    g_free(out);
}

/* --- ESC/POS assembly --- */

static void
test_build_job_framing(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodReceiptLayout  layout;
    GBytes           *job;
    const guint8     *data;
    gsize             size = 0;
    GError           *error = NULL;

    pod_receipt_layout_defaults(self, &layout);
    job = pod_receipt_build_job("hello", &layout, &error);

    g_assert_no_error(error);
    g_assert_nonnull(job);

    data = g_bytes_get_data(job, &size);
    g_assert_cmpuint(size, >, 0);

    /* Initialise, then select the cp1252 code page. */
    g_assert_cmpuint(data[0], ==, 0x1b);
    g_assert_cmpuint(data[1], ==, '@');
    g_assert_cmpuint(data[2], ==, 0x1b);
    g_assert_cmpuint(data[3], ==, 't');
    g_assert_cmpuint(data[4], ==, 16);

    /* Ends with the cut, since cut defaults to on. */
    g_assert_cmpuint(data[size - 4], ==, 0x1d);
    g_assert_cmpuint(data[size - 3], ==, 'V');
    g_assert_cmpuint(data[size - 2], ==, 'B');
    g_assert_cmpuint(data[size - 1], ==, 0);

    g_bytes_unref(job);
    g_object_unref(self);
}

static void
test_build_job_no_cut(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodReceiptLayout  layout;
    GBytes           *job;
    const guint8     *data;
    gsize             size = 0;

    pod_receipt_layout_defaults(self, &layout);
    layout.cut = FALSE;

    job  = pod_receipt_build_job("hello", &layout, NULL);
    data = g_bytes_get_data(job, &size);

    /* Last instruction is the feed, not a cut. */
    g_assert_cmpuint(data[size - 3], ==, 0x1b);
    g_assert_cmpuint(data[size - 2], ==, 'd');

    g_bytes_unref(job);
    g_object_unref(self);
}

static void
test_build_job_rejects_bad_codepage(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodReceiptLayout  layout;
    GBytes           *job;
    GError           *error = NULL;

    pod_receipt_layout_defaults(self, &layout);
    layout.codepage = "utf8";

    job = pod_receipt_build_job("hello", &layout, &error);

    g_assert_null(job);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_clear_error(&error);

    g_object_unref(self);
}

static void
test_build_job_rejects_bad_barcode(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodReceiptLayout  layout;
    GBytes           *job;
    GError           *error = NULL;

    pod_receipt_layout_defaults(self, &layout);
    layout.barcode      = "ABC";
    layout.barcode_type = "nonsense";

    job = pod_receipt_build_job(NULL, &layout, &error);

    g_assert_null(job);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_clear_error(&error);

    g_object_unref(self);
}

static void
test_build_job_qr(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodReceiptLayout  layout;
    GBytes           *job;
    GByteArray       *bytes;
    const guint8     *data;
    gsize             size = 0;
    /* GS ( k 3 0 49 81 48 -- the "print the stored QR symbol" command. */
    static const guint8 print_symbol[] = { 0x1d, '(', 'k', 3, 0, 49, 81, 48 };

    pod_receipt_layout_defaults(self, &layout);
    layout.qr = "https://example.com";

    job  = pod_receipt_build_job(NULL, &layout, NULL);
    g_assert_nonnull(job);

    data  = g_bytes_get_data(job, &size);
    bytes = g_byte_array_new();
    g_byte_array_append(bytes, data, (guint)size);

    g_assert_true(bytes_contain(bytes, print_symbol, sizeof(print_symbol)));
    g_assert_true(bytes_contain(bytes, (const guint8 *)"https://example.com", 19));

    g_byte_array_unref(bytes);
    g_bytes_unref(job);
    g_object_unref(self);
}

static void
test_build_job_title(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    PodReceiptLayout  layout;
    GBytes           *job;
    GByteArray       *bytes;
    const guint8     *data;
    gsize             size = 0;

    pod_receipt_layout_defaults(self, &layout);
    layout.title = "Recent commits";
    layout.width = 20;

    job   = pod_receipt_build_job("body", &layout, NULL);
    data  = g_bytes_get_data(job, &size);
    bytes = g_byte_array_new();
    g_byte_array_append(bytes, data, (guint)size);

    g_assert_true(bytes_contain(bytes, (const guint8 *)"Recent commits", 14));
    /* The rule under the title is exactly the column width. */
    g_assert_true(bytes_contain(bytes, (const guint8 *)"--------------------", 20));

    g_byte_array_unref(bytes);
    g_bytes_unref(job);
    g_object_unref(self);
}

static void
test_build_cut_only(void)
{
    GBytes       *job  = pod_receipt_build_cut(4);
    const guint8 *data;
    gsize         size = 0;

    data = g_bytes_get_data(job, &size);

    /* ESC @ (2) + ESC d n (3) + GS V B 0 (4). */
    g_assert_cmpuint(size, ==, 9);
    g_assert_cmpuint(data[size - 4], ==, 0x1d);
    g_assert_cmpuint(data[size - 3], ==, 'V');
    g_assert_cmpuint(data[size - 2], ==, 'B');
    g_assert_cmpuint(data[size - 1], ==, 0);

    g_bytes_unref(job);
}

static void
test_font_width(void)
{
    g_assert_cmpuint(pod_receipt_font_width("a"), ==, 48);
    g_assert_cmpuint(pod_receipt_font_width("b"), ==, 64);
}

/* --- dispatch --- */

static void
test_unknown_action_warns(void)
{
    PodReceiptModule *self   = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    GVariant         *result = NULL;
    gboolean          ok;

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*unknown handler action*");

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(self),
                                        "no_such_action", NULL, NULL, &result);

    g_test_assert_expected_messages();
    g_assert_false(ok);
    g_assert_null(result);

    g_object_unref(self);
}

/*
 * A pod with no host must fail cleanly rather than printing somewhere
 * unexpected or crashing.
 */
static void
test_print_without_host_is_reported(void)
{
    PodReceiptModule *self   = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    GVariant         *result = NULL;
    GVariant         *params;
    const gchar      *sent   = NULL;
    gboolean          ok;

    params = g_variant_ref_sink(g_variant_new("(s)", "hello"));

    g_test_expect_message("Podomation", G_LOG_LEVEL_WARNING, "*failed*");

    ok = pod_event_handler_handle_event(POD_EVENT_HANDLER(self),
                                        "print_text", NULL, params, &result);

    g_test_assert_expected_messages();

    g_assert_true(ok);
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "sent", "&s", &sent));
    g_assert_cmpstr(sent, ==, "false");

    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(self);
}

/* --- transport against a fake printer --- */

static void
test_send_reaches_the_printer(void)
{
    FakePrinter      *printer = fake_printer_new(FALSE, 0, 0);
    PodReceiptModule *pod     = make_pod("127.0.0.1", printer->port);
    GVariant         *params;
    GVariant         *result  = NULL;
    GByteArray       *seen;
    const gchar      *sent    = NULL;

    params = g_variant_ref_sink(g_variant_new("(s)", "hello printer"));

    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(pod),
                                                 "print_text", NULL, params,
                                                 &result));

    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "sent", "&s", &sent));
    g_assert_cmpstr(sent, ==, "true");

    wait_for_bytes(printer);
    seen = fake_printer_take(printer);

    g_assert_true(bytes_contain(seen, (const guint8 *)"hello printer", 13));
    /* Framing made it across too. */
    g_assert_cmpuint(seen->data[0], ==, 0x1b);
    g_assert_cmpuint(seen->data[1], ==, '@');

    g_byte_array_unref(seen);
    g_variant_unref(result);
    g_variant_unref(params);
    g_object_unref(pod);
    fake_printer_free(printer);
}

/*
 * Two pods, two printers, one engine. Printing on one must not touch the
 * other -- the requirement the whole module exists to satisfy.
 */
static void
test_two_pods_two_printers(void)
{
    FakePrinter      *pa = fake_printer_new(FALSE, 0, 0);
    FakePrinter      *pb = fake_printer_new(FALSE, 0, 0);
    PodReceiptModule *a  = make_pod("127.0.0.1", pa->port);
    PodReceiptModule *b  = make_pod("127.0.0.1", pb->port);
    GVariant         *params_a;
    GVariant         *params_b;
    GByteArray       *seen_a;
    GByteArray       *seen_b;

    g_assert_cmpuint(pa->port, !=, pb->port);

    params_a = g_variant_ref_sink(g_variant_new("(s)", "for printer A"));
    params_b = g_variant_ref_sink(g_variant_new("(s)", "for printer B"));

    pod_event_handler_handle_event(POD_EVENT_HANDLER(a), "print_text",
                                   NULL, params_a, NULL);
    wait_for_bytes(pa);

    pod_event_handler_handle_event(POD_EVENT_HANDLER(b), "print_text",
                                   NULL, params_b, NULL);
    wait_for_bytes(pb);

    seen_a = fake_printer_take(pa);
    seen_b = fake_printer_take(pb);

    g_assert_true(bytes_contain(seen_a, (const guint8 *)"for printer A", 13));
    g_assert_false(bytes_contain(seen_a, (const guint8 *)"for printer B", 13));

    g_assert_true(bytes_contain(seen_b, (const guint8 *)"for printer B", 13));
    g_assert_false(bytes_contain(seen_b, (const guint8 *)"for printer A", 13));

    g_byte_array_unref(seen_a);
    g_byte_array_unref(seen_b);
    g_variant_unref(params_a);
    g_variant_unref(params_b);
    g_object_unref(a);
    g_object_unref(b);
    fake_printer_free(pa);
    fake_printer_free(pb);
}

static void
test_status_decodes_paper_out(void)
{
    /* status1 = 0 (online); status4 with bits 5+6 set = paper out. */
    FakePrinter      *printer = fake_printer_new(TRUE, 0x00, 0x60);
    PodReceiptModule *pod     = make_pod("127.0.0.1", printer->port);
    GVariant         *result  = NULL;
    const gchar      *paper   = NULL;
    const gchar      *online  = NULL;

    g_assert_true(pod_event_handler_handle_event(POD_EVENT_HANDLER(pod),
                                                 "get_status", NULL, NULL,
                                                 &result));
    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "paper", "&s", &paper));
    g_assert_true(g_variant_lookup(result, "online", "&s", &online));

    g_assert_cmpstr(paper, ==, "out");
    g_assert_cmpstr(online, ==, "true");

    g_variant_unref(result);
    g_object_unref(pod);
    fake_printer_free(printer);
}

static void
test_status_decodes_offline_and_near_end(void)
{
    /* status1 bit 3 set = offline; status4 bits 2+3 set = near end. */
    FakePrinter      *printer = fake_printer_new(TRUE, 0x08, 0x0c);
    PodReceiptModule *pod     = make_pod("127.0.0.1", printer->port);
    GVariant         *result  = NULL;
    const gchar      *paper   = NULL;
    const gchar      *online  = NULL;

    pod_event_handler_handle_event(POD_EVENT_HANDLER(pod), "get_status",
                                   NULL, NULL, &result);

    g_assert_nonnull(result);
    g_variant_lookup(result, "paper", "&s", &paper);
    g_variant_lookup(result, "online", "&s", &online);

    g_assert_cmpstr(online, ==, "false");
    g_assert_cmpstr(paper, ==, "near_end");

    g_variant_unref(result);
    g_object_unref(pod);
    fake_printer_free(printer);
}

static void
test_status_unreachable(void)
{
    /* Port 1 on loopback: nothing listens, so the connection is refused. */
    PodReceiptModule *pod    = make_pod("127.0.0.1", 1);
    GVariant         *result = NULL;
    const gchar      *reachable = NULL;

    pod_event_handler_handle_event(POD_EVENT_HANDLER(pod), "get_status",
                                   NULL, NULL, &result);

    g_assert_nonnull(result);
    g_assert_true(g_variant_lookup(result, "reachable", "&s", &reachable));
    g_assert_cmpstr(reachable, ==, "false");

    g_variant_unref(result);
    g_object_unref(pod);
}

static void
test_print_raw_is_verbatim(void)
{
    FakePrinter      *printer = fake_printer_new(FALSE, 0, 0);
    PodReceiptModule *pod     = make_pod("127.0.0.1", printer->port);
    GVariant         *params;
    GByteArray       *seen;

    params = g_variant_ref_sink(g_variant_new("(s)", "RAWBYTES"));

    pod_event_handler_handle_event(POD_EVENT_HANDLER(pod), "print_raw",
                                   NULL, params, NULL);
    wait_for_bytes(printer);

    seen = fake_printer_take(printer);

    /* Exactly what was asked for -- no init, no cut, no framing. */
    g_assert_cmpuint(seen->len, ==, 8);
    g_assert_cmpint(memcmp(seen->data, "RAWBYTES", 8), ==, 0);

    g_byte_array_unref(seen);
    g_variant_unref(params);
    g_object_unref(pod);
    fake_printer_free(printer);
}

/*
 * A DSL argument list is either all positional or all keyword, so any call
 * that sets an option arrives as an a{sv} rather than a tuple. That is the
 * primary path for print_text, so it is exercised end to end rather than
 * assumed to work.
 */
static void
test_print_text_kwargs(void)
{
    FakePrinter      *printer = fake_printer_new(FALSE, 0, 0);
    PodReceiptModule *pod     = make_pod("127.0.0.1", printer->port);
    GVariantBuilder   builder;
    GVariant         *params;
    GByteArray       *seen;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "text",
                          g_variant_new_string("body goes here"));
    g_variant_builder_add(&builder, "{sv}", "title",
                          g_variant_new_string("KWARG TITLE"));
    g_variant_builder_add(&builder, "{sv}", "width", g_variant_new_int64(20));
    g_variant_builder_add(&builder, "{sv}", "cut", g_variant_new_string("false"));
    params = g_variant_ref_sink(g_variant_builder_end(&builder));

    pod_event_handler_handle_event(POD_EVENT_HANDLER(pod), "print_text",
                                   NULL, params, NULL);
    wait_for_bytes(printer);

    seen = fake_printer_take(printer);

    g_assert_true(bytes_contain(seen, (const guint8 *)"body goes here", 14));
    g_assert_true(bytes_contain(seen, (const guint8 *)"KWARG TITLE", 11));
    /* width: 20 must drive the rule under the title. */
    g_assert_true(bytes_contain(seen, (const guint8 *)"--------------------", 20));
    /* cut: false must suppress the trailing GS V B. */
    g_assert_cmpuint(seen->data[seen->len - 3], ==, 0x1b);
    g_assert_cmpuint(seen->data[seen->len - 2], ==, 'd');

    g_byte_array_unref(seen);
    g_variant_unref(params);
    g_object_unref(pod);
    fake_printer_free(printer);
}

/* --- source lifecycle --- */

static void
test_source_start_without_host_is_quiet(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    GError           *error = NULL;

    /* No host: starting must succeed but not begin polling. */
    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(self), NULL, &error));
    g_assert_no_error(error);
    g_assert_false(self->monitoring);

    pod_event_source_stop(POD_EVENT_SOURCE(self));
    g_object_unref(self);
}

static void
test_source_poll_disabled(void)
{
    PodReceiptModule *pod = make_pod("127.0.0.1", 9100);

    g_object_set(pod, "poll-interval-ms", 0, NULL);

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(pod), NULL, NULL));
    g_assert_false(pod->monitoring);

    pod_event_source_stop(POD_EVENT_SOURCE(pod));
    g_object_unref(pod);
}

static void
test_source_start_stop(void)
{
    PodReceiptModule *pod = make_pod("127.0.0.1", 9100);

    g_assert_true(pod_event_source_start(POD_EVENT_SOURCE(pod), NULL, NULL));
    g_assert_true(pod->monitoring);
    g_assert_nonnull(pod->poll_source);

    pod_event_source_stop(POD_EVENT_SOURCE(pod));
    g_assert_false(pod->monitoring);
    g_assert_null(pod->poll_source);
    g_assert_null(pod->initial_source);

    /* Stopping twice must be harmless. */
    pod_event_source_stop(POD_EVENT_SOURCE(pod));

    g_object_unref(pod);
}

/* --- edge-triggered emission --- */

typedef struct
{
    GPtrArray *names;
    GPtrArray *initial;
} EventLog;

static void
on_event_fired(gpointer  source,
               gchar    *event_name,
               GVariant *data,
               gpointer  user_data)
{
    EventLog    *log = user_data;
    const gchar *initial = "";

    (void)source;

    if (data != NULL)
        g_variant_lookup(data, "initial", "&s", &initial);

    g_ptr_array_add(log->names, g_strdup(event_name));
    g_ptr_array_add(log->initial, g_strdup(initial));
}

static gboolean
log_contains(EventLog *log, const gchar *name)
{
    guint i;

    for (i = 0; i < log->names->len; i++)
    {
        if (g_strcmp0(g_ptr_array_index(log->names, i), name) == 0)
            return TRUE;
    }

    return FALSE;
}

/*
 * The startup pass must report the current state for every dimension, marked
 * initial="true", so a config needs no priming logic. Later passes must stay
 * quiet unless something actually moved.
 */
static void
test_startup_emit_then_edge_triggered(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    EventLog          log;

    log.names   = g_ptr_array_new_with_free_func(g_free);
    log.initial = g_ptr_array_new_with_free_func(g_free);

    g_signal_connect(self, "event-fired", G_CALLBACK(on_event_fired), &log);

    self->monitoring = TRUE;

    /* Startup: reachable, online, paper ok. */
    receipt_apply_status(self, TRUE, TRUE, POD_RECEIPT_PAPER_OK, TRUE);

    g_assert_cmpuint(log.names->len, ==, 3);
    g_assert_true(log_contains(&log, "on_reachable"));
    g_assert_true(log_contains(&log, "on_online"));
    g_assert_true(log_contains(&log, "on_paper_ok"));
    g_assert_cmpstr(g_ptr_array_index(log.initial, 0), ==, "true");

    /* Nothing changed: no further events. */
    g_ptr_array_set_size(log.names, 0);
    g_ptr_array_set_size(log.initial, 0);
    receipt_apply_status(self, TRUE, TRUE, POD_RECEIPT_PAPER_OK, FALSE);
    g_assert_cmpuint(log.names->len, ==, 0);

    /* Paper runs out: exactly one event, marked as a transition. */
    receipt_apply_status(self, TRUE, TRUE, POD_RECEIPT_PAPER_OUT, FALSE);
    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_paper_out");
    g_assert_cmpstr(g_ptr_array_index(log.initial, 0), ==, "false");

    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.initial);
    g_object_unref(self);
}

/*
 * While the printer is unreachable its online and paper state are unknown, so
 * emitting them would be a lie.
 */
static void
test_unreachable_suppresses_substate(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    EventLog          log;

    log.names   = g_ptr_array_new_with_free_func(g_free);
    log.initial = g_ptr_array_new_with_free_func(g_free);

    g_signal_connect(self, "event-fired", G_CALLBACK(on_event_fired), &log);
    self->monitoring = TRUE;

    receipt_apply_status(self, FALSE, FALSE, POD_RECEIPT_PAPER_UNKNOWN, TRUE);

    g_assert_cmpuint(log.names->len, ==, 1);
    g_assert_cmpstr(g_ptr_array_index(log.names, 0), ==, "on_unreachable");

    /* Coming back reports the full picture again. */
    g_ptr_array_set_size(log.names, 0);
    g_ptr_array_set_size(log.initial, 0);
    receipt_apply_status(self, TRUE, TRUE, POD_RECEIPT_PAPER_OK, FALSE);

    g_assert_true(log_contains(&log, "on_reachable"));
    g_assert_true(log_contains(&log, "on_online"));
    g_assert_true(log_contains(&log, "on_paper_ok"));

    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.initial);
    g_object_unref(self);
}

/* An unknown paper reading must not invent a paper event. */
static void
test_unknown_paper_emits_nothing(void)
{
    PodReceiptModule *self = g_object_new(POD_TYPE_RECEIPT_MODULE, NULL);
    EventLog          log;

    log.names   = g_ptr_array_new_with_free_func(g_free);
    log.initial = g_ptr_array_new_with_free_func(g_free);

    g_signal_connect(self, "event-fired", G_CALLBACK(on_event_fired), &log);
    self->monitoring = TRUE;

    receipt_apply_status(self, TRUE, TRUE, POD_RECEIPT_PAPER_UNKNOWN, TRUE);

    g_assert_cmpuint(log.names->len, ==, 2);
    g_assert_false(log_contains(&log, "on_paper_ok"));
    g_assert_false(log_contains(&log, "on_paper_out"));

    g_ptr_array_unref(log.names);
    g_ptr_array_unref(log.initial);
    g_object_unref(self);
}

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    g_test_add_func("/receipt/register", test_register);
    g_test_add_func("/receipt/module-basics", test_module_basics);
    g_test_add_func("/receipt/supported-events", test_supported_events);
    g_test_add_func("/receipt/event-data-fields", test_event_data_fields);
    g_test_add_func("/receipt/supported-handlers", test_supported_handlers);
    g_test_add_func("/receipt/handler-params", test_handler_params);
    g_test_add_func("/receipt/handler-return-fields", test_handler_return_fields);
    g_test_add_func("/receipt/help-sections", test_help_sections);

    g_test_add_func("/receipt/constructor-params", test_constructor_params);
    g_test_add_func("/receipt/create-instance-defaults", test_create_instance_defaults);
    g_test_add_func("/receipt/per-pod-isolation", test_per_pod_isolation);
    g_test_add_func("/receipt/create-instance-bad-args", test_create_instance_rejects_bad_args);

    g_test_add_func("/receipt/text/strip-ansi", test_strip_ansi);
    g_test_add_func("/receipt/text/sanitize-controls", test_sanitize_controls);
    g_test_add_func("/receipt/text/expand-tabs", test_expand_tabs);
    g_test_add_func("/receipt/text/codepage-lookup", test_codepage_lookup);
    g_test_add_func("/receipt/text/to-codepage-never-fails", test_to_codepage_never_fails);
    g_test_add_func("/receipt/text/looks-like-code", test_looks_like_code);
    g_test_add_func("/receipt/text/longest-line", test_longest_line);
    g_test_add_func("/receipt/text/no-reflow-wraps-only", test_format_no_reflow_wraps_only);
    g_test_add_func("/receipt/text/reflow-rejoins", test_format_reflow_rejoins_paragraph);
    g_test_add_func("/receipt/text/reflow-keeps-short-lines",
                    test_format_reflow_keeps_short_lines_apart);
    g_test_add_func("/receipt/text/reflow-hanging-indent", test_format_reflow_hanging_indent);
    g_test_add_func("/receipt/text/preserves-fences", test_format_preserves_fences_and_tables);
    g_test_add_func("/receipt/text/org-heading", test_format_org_heading_not_a_bullet);
    g_test_add_func("/receipt/text/oversized-token", test_format_splits_oversized_token);

    g_test_add_func("/receipt/escpos/framing", test_build_job_framing);
    g_test_add_func("/receipt/escpos/no-cut", test_build_job_no_cut);
    g_test_add_func("/receipt/escpos/bad-codepage", test_build_job_rejects_bad_codepage);
    g_test_add_func("/receipt/escpos/bad-barcode", test_build_job_rejects_bad_barcode);
    g_test_add_func("/receipt/escpos/qr", test_build_job_qr);
    g_test_add_func("/receipt/escpos/title", test_build_job_title);
    g_test_add_func("/receipt/escpos/cut-only", test_build_cut_only);
    g_test_add_func("/receipt/escpos/font-width", test_font_width);

    g_test_add_func("/receipt/dispatch/unknown-action", test_unknown_action_warns);
    g_test_add_func("/receipt/dispatch/no-host", test_print_without_host_is_reported);

    g_test_add_func("/receipt/net/send", test_send_reaches_the_printer);
    g_test_add_func("/receipt/net/two-pods-two-printers", test_two_pods_two_printers);
    g_test_add_func("/receipt/net/status-paper-out", test_status_decodes_paper_out);
    g_test_add_func("/receipt/net/status-offline-near-end",
                    test_status_decodes_offline_and_near_end);
    g_test_add_func("/receipt/net/status-unreachable", test_status_unreachable);
    g_test_add_func("/receipt/net/print-raw-verbatim", test_print_raw_is_verbatim);
    g_test_add_func("/receipt/net/print-text-kwargs", test_print_text_kwargs);

    g_test_add_func("/receipt/source/start-without-host", test_source_start_without_host_is_quiet);
    g_test_add_func("/receipt/source/poll-disabled", test_source_poll_disabled);
    g_test_add_func("/receipt/source/start-stop", test_source_start_stop);

    g_test_add_func("/receipt/emit/startup-then-edges", test_startup_emit_then_edge_triggered);
    g_test_add_func("/receipt/emit/unreachable-suppresses", test_unreachable_suppresses_substate);
    g_test_add_func("/receipt/emit/unknown-paper", test_unknown_paper_emits_nothing);

    return g_test_run();
}
