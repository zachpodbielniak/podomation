/*
 * pod-rss-module.c - RSS/Atom feed source and handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Polls one or more RSS 2.0 / Atom feed URLs at a configurable interval.
 * New items (identified by GUID / Atom id) are emitted via the
 * "event-fired" signal on the PodEventSource interface.  Feed management
 * (add_feed, remove_feed, clear_feeds, poll_now) is exposed through the
 * PodEventHandler interface so the DSL can wire feeds at start-up.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <libsoup/soup.h>
#include <string.h>
#include <stdio.h>

#include "pod-rss-module.h"

/* --- Instance struct --- */

struct _PodRssModule
{
    PodModule   parent_instance;

    guint        poll_interval_seconds;
    guint        max_items_per_feed;
    GList       *feed_urls;    /* list of gchar* */
    GHashTable  *seen_guids;   /* gchar* -> gpointer (used as a set) */
    GSource       *timer_source;
    SoupSession *session;
    gboolean     running;
};

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_POLL_INTERVAL,
    PROP_MAX_ITEMS,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- Supported event / handler names --- */

static const gchar *source_events[] = {
    "on_new_item",    /* new RSS/Atom item discovered */
    "on_feed_error",  /* failed to fetch or parse a feed */
    NULL
};

static const gchar *handler_events[] = {
    "add_feed",    /* params: url (string) */
    "remove_feed", /* params: url (string) */
    "clear_feeds", /* no params */
    "poll_now",    /* trigger an immediate poll */
    NULL
};

/* --- Forward declarations --- */

static void rss_poll_all(PodRssModule *self);

/* --- Minimal XML helper: extract text between first matching tags --- */

/*
 * xml_find_tag:
 * @haystack: NUL-terminated XML text to search
 * @tag:      element name (e.g. "title") without angle brackets
 * @out_start: set to the first character after '>'
 * @out_end:   set to the '<' starting the closing tag
 *
 * Returns TRUE if the tag pair was found.
 * Does NOT handle nested tags of the same name; good enough for flat feeds.
 */
static gboolean
xml_find_tag(const gchar  *haystack,
             const gchar  *tag,
             const gchar **out_start,
             const gchar **out_end)
{
    gchar        open_buf[128];
    gchar        close_buf[128];
    const gchar *p;
    const gchar *end_p;

    g_snprintf(open_buf,  sizeof(open_buf),  "<%s>",  tag);
    g_snprintf(close_buf, sizeof(close_buf), "</%s>", tag);

    p = strstr(haystack, open_buf);
    if (p == NULL)
    {
        /* Try with attributes: search for "<tag " or "<tag\t" or "<tag\n" */
        gchar open_attr[128];
        const gchar *attr_end;

        g_snprintf(open_attr, sizeof(open_attr), "<%s", tag);
        p = strstr(haystack, open_attr);
        while (p != NULL)
        {
            char c = p[strlen(open_attr)];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '>')
                break;
            p = strstr(p + 1, open_attr);
        }
        if (p == NULL)
            return FALSE;

        /* Find the closing '>' of the open tag */
        attr_end = strchr(p, '>');
        if (attr_end == NULL)
            return FALSE;
        p = attr_end; /* points at '>' */
    }
    else
    {
        p += strlen(open_buf) - 1; /* points at '>' of open tag */
    }

    /* p now points at '>' of the opening tag */
    *out_start = p + 1;

    end_p = strstr(*out_start, close_buf);
    if (end_p == NULL)
        return FALSE;

    *out_end = end_p;
    return TRUE;
}

/*
 * xml_extract_text:
 * Allocate and return the text content between the first matching tag pair.
 * Strips leading/trailing whitespace.  Caller must g_free().
 * Returns NULL if tag not found.
 */
static gchar *
xml_extract_text(const gchar *haystack, const gchar *tag)
{
    const gchar *start;
    const gchar *end;
    gchar       *raw;
    gchar       *stripped;

    if (!xml_find_tag(haystack, tag, &start, &end))
        return NULL;

    raw = g_strndup(start, (gsize)(end - start));

    /* Strip CDATA wrapper if present */
    if (g_str_has_prefix(raw, "<![CDATA[") && g_str_has_suffix(raw, "]]>"))
    {
        gchar *inner;
        gsize  inner_len;

        inner_len = strlen(raw) - 9 - 3; /* len - "<![CDATA[" - "]]>" */
        inner = g_strndup(raw + 9, inner_len);
        g_free(raw);
        raw = inner;
    }

    stripped = g_strstrip(raw);
    return stripped; /* same pointer, ownership transferred */
}

/* --- Parse a single RSS <item> or Atom <entry> block --- */

/*
 * parse_feed_item:
 * @item_text:  the raw text of one <item>...</item> or <entry>...</entry>
 * @feed_url:   the URL this item came from (for the event payload)
 * @is_atom:    TRUE = Atom <entry>, FALSE = RSS <item>
 * @out_guid:   set to a newly-allocated GUID string (caller must g_free)
 *
 * Returns a floating GVariant of type a{sv}, or NULL if the item has
 * no usable GUID/id.
 */
static GVariant *
parse_feed_item(const gchar  *item_text,
                const gchar  *feed_url,
                gboolean      is_atom,
                gchar       **out_guid)
{
    GVariantBuilder  builder;
    gchar           *title;
    gchar           *link;
    gchar           *description;
    gchar           *guid;
    gchar           *pub_date;
    gchar           *author;

    title       = xml_extract_text(item_text, "title");
    description = is_atom
                    ? xml_extract_text(item_text, "content")
                    : xml_extract_text(item_text, "description");
    guid        = is_atom
                    ? xml_extract_text(item_text, "id")
                    : xml_extract_text(item_text, "guid");
    pub_date    = is_atom
                    ? xml_extract_text(item_text, "updated")
                    : xml_extract_text(item_text, "pubDate");
    author      = is_atom
                    ? xml_extract_text(item_text, "name")   /* inside <author> */
                    : xml_extract_text(item_text, "author");

    /* For Atom, <link> is usually an empty element with href attribute */
    if (is_atom)
    {
        const gchar *lp;
        gchar        href_val[2048];

        link = NULL;
        lp   = strstr(item_text, "<link");
        while (lp != NULL)
        {
            const gchar *href;

            href = strstr(lp, "href=\"");
            if (href != NULL && href < strchr(lp, '>'))
            {
                const gchar *val_start;
                const gchar *val_end;

                val_start = href + 6;
                val_end   = strchr(val_start, '"');
                if (val_end != NULL)
                {
                    gsize len;

                    len = (gsize)(val_end - val_start);
                    if (len >= sizeof(href_val))
                        len = sizeof(href_val) - 1;
                    memcpy(href_val, val_start, len);
                    href_val[len] = '\0';
                    link = g_strdup(href_val);
                    break;
                }
            }
            lp = strstr(lp + 1, "<link");
        }
    }
    else
    {
        link = xml_extract_text(item_text, "link");
    }

    /* GUID is required — skip items without one */
    if (guid == NULL || guid[0] == '\0')
    {
        /* Fall back to link as GUID */
        if (link != NULL && link[0] != '\0')
            guid = g_strdup(link);
        else if (title != NULL && title[0] != '\0')
            guid = g_strdup(title);
        else
        {
            g_free(title);
            g_free(link);
            g_free(description);
            g_free(pub_date);
            g_free(author);
            return NULL;
        }
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    g_variant_builder_add(&builder, "{sv}", "url",
                          pod_variant_new_string_lossy(feed_url));
    g_variant_builder_add(&builder, "{sv}", "guid",
                          pod_variant_new_string_lossy(guid));
    g_variant_builder_add(&builder, "{sv}", "title",
                          pod_variant_new_string_lossy(title != NULL ? title : ""));
    g_variant_builder_add(&builder, "{sv}", "link",
                          pod_variant_new_string_lossy(link != NULL ? link : ""));
    g_variant_builder_add(&builder, "{sv}", "description",
                          pod_variant_new_string_lossy(description != NULL ? description : ""));
    g_variant_builder_add(&builder, "{sv}", "pub_date",
                          pod_variant_new_string_lossy(pub_date != NULL ? pub_date : ""));
    g_variant_builder_add(&builder, "{sv}", "author",
                          pod_variant_new_string_lossy(author != NULL ? author : ""));

    if (out_guid != NULL)
        *out_guid = guid;
    else
        g_free(guid);

    g_free(title);
    g_free(link);
    g_free(description);
    g_free(pub_date);
    g_free(author);

    return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* --- Parse a complete feed body and emit events for new items --- */

static void
process_feed_body(PodRssModule *self,
                  const gchar  *feed_url,
                  const gchar  *body)
{
    gboolean     is_atom;
    const gchar *item_open;
    const gchar *item_close;
    const gchar *search;
    guint        count;

    /* Determine feed format */
    is_atom    = (strstr(body, "<feed") != NULL || strstr(body, "<entry") != NULL);
    item_open  = is_atom ? "<entry" : "<item";
    item_close = is_atom ? "</entry>" : "</item>";

    search = body;
    count  = 0;

    while (count < self->max_items_per_feed)
    {
        const gchar *start;
        const gchar *tag_end;
        const gchar *end;
        gchar       *item_text;
        GVariant    *event_data;
        gchar       *guid;

        start = strstr(search, item_open);
        if (start == NULL)
            break;

        /* Find where the open tag itself ends (skip past '>') */
        tag_end = strchr(start, '>');
        if (tag_end == NULL)
            break;

        end = strstr(tag_end, item_close);
        if (end == NULL)
            break;

        end += strlen(item_close);

        item_text = g_strndup(start, (gsize)(end - start));
        guid      = NULL;
        event_data = parse_feed_item(item_text, feed_url, is_atom, &guid);
        g_free(item_text);

        if (event_data != NULL && guid != NULL)
        {
            if (!g_hash_table_contains(self->seen_guids, guid))
            {
                g_hash_table_add(self->seen_guids, g_strdup(guid));
                g_signal_emit_by_name(self, "event-fired",
                                      "on_new_item", event_data);
            }
            g_variant_unref(event_data);
        }

        g_free(guid);

        search = end;
        count++;
    }
}

/* --- Soup async callback for feed fetch --- */

typedef struct
{
    PodRssModule *module;
    gchar        *url;
} FetchData;

static void
on_feed_response(GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    FetchData       *fd = (FetchData *)user_data;
    PodRssModule    *self = fd->module;
    GBytes          *bytes;
    GError          *error = NULL;
    const gchar     *data;
    gsize            data_len;

    bytes = pod_http_send_and_read_finish(SOUP_SESSION(source),
                                              result, &error);

    if (bytes == NULL || error != NULL)
    {
        GVariantBuilder eb;

        g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&eb, "{sv}", "url",
                              pod_variant_new_string_lossy(fd->url));
        g_variant_builder_add(&eb, "{sv}", "error",
                              pod_variant_new_string_lossy(
                                  error != NULL ? error->message : "unknown"));

        {
            GVariant *ev;
            ev = g_variant_ref_sink(g_variant_builder_end(&eb));
            g_signal_emit_by_name(self, "event-fired", "on_feed_error", ev);
            g_variant_unref(ev);
        }

        if (error != NULL)
            g_error_free(error);
    }
    else
    {
        data = g_bytes_get_data(bytes, &data_len);

        if (data != NULL && data_len > 0)
        {
            gchar *body;

            body = g_strndup(data, data_len);
            process_feed_body(self, fd->url, body);
            g_free(body);
        }

        g_bytes_unref(bytes);
    }

    g_object_unref(self);
    g_free(fd->url);
    g_slice_free(FetchData, fd);
}

/* --- Poll all registered feeds --- */

static void
rss_poll_all(PodRssModule *self)
{
    GList *l;

    if (self->session == NULL)
        self->session = soup_session_new();

    for (l = self->feed_urls; l != NULL; l = l->next)
    {
        const gchar  *url = (const gchar *)l->data;
        SoupMessage  *msg;
        FetchData    *fd;

        msg = pod_http_message_new("GET", url, POD_HTTP_NO_CREDENTIALS);
        if (msg == NULL)
        {
            g_warning("rss: invalid URL '%s'", url);
            continue;
        }

        fd         = g_slice_new0(FetchData);
        fd->module = g_object_ref(self);
        fd->url    = g_strdup(url);

        soup_session_send_and_read_async(self->session, msg,
                                         G_PRIORITY_DEFAULT,
                                         NULL,
                                         on_feed_response,
                                         fd);
        g_object_unref(msg);
    }
}

static gboolean
rss_timer_cb(gpointer user_data)
{
    rss_poll_all(POD_RSS_MODULE(user_data));
    return G_SOURCE_CONTINUE;
}

/* --- GObject type definition (both interfaces) --- */

static void pod_rss_module_event_source_init  (PodEventSourceInterface  *iface);
static void pod_rss_module_event_handler_init (PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodRssModule, pod_rss_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_rss_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_rss_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_rss_module_get_name(PodModule *module)
{
    (void)module;
    return "rss";
}

static const gchar *
pod_rss_module_get_description(PodModule *module)
{
    (void)module;
    return "RSS 2.0 and Atom feed polling source with feed management handler";
}

static const gchar *
pod_rss_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  rss:\n"
        "    enabled: true\n"
        "    poll_interval_seconds: 300\n"
        "    max_items_per_feed: 50\n";
}

static const gchar *
pod_rss_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  rss:\n"
        "    enabled: true\n"
        "    poll_interval_seconds: 300  # How often to poll each feed (default 300)\n"
        "    max_items_per_feed: 50      # Max items processed per poll cycle (default 50)\n"
        "\n"
        "  DSL:\n"
        "    rss->config(poll_interval_seconds: 300, max_items_per_feed: 50);\n"
        "    rss->config_from_file(\"/etc/podomation/rss.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([url[, poll_interval_seconds]])\n"
        "    url (string, optional): feed THIS pod polls\n"
        "    poll_interval_seconds (integer, optional): poll cadence\n"
        "\n"
        "  One pod per feed -- each keeps its own feed list:\n"
        "    pod news = rss->new(\"https://example.com/news.rss\", 300);\n"
        "    pod blog = rss->new(\"https://example.com/blog.rss\");\n"
        "\n"
        "  Add more feeds to a pod at runtime with add_feed.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_new_item     New RSS/Atom item found (not seen before)\n"
        "    Data: url (string, feed URL), title (string), link (string),\n"
        "          description (string), guid (string), pub_date (string),\n"
        "          author (string)\n"
        "\n"
        "  on_feed_error   Failed to fetch or parse a feed\n"
        "    Data: url (string), error (string)\n"
        "\n"
        "HANDLERS\n"
        "  add_feed        Register a new feed URL to poll\n"
        "    Params: url (string, required)\n"
        "\n"
        "  remove_feed     Remove a previously registered feed URL\n"
        "    Params: url (string, required)\n"
        "\n"
        "  clear_feeds     Remove all registered feed URLs\n"
        "    Params: none\n"
        "\n"
        "  poll_now        Trigger an immediate poll of all feeds\n"
        "    Params: none\n"
        "\n"
        "EXAMPLES\n"
        "  pod feeds = rss->new();\n"
        "  feeds->add_feed(\"https://example.com/feed.xml\");\n"
        "  feeds->on_new_item => log->write_info(\"{event->title}: {event->link}\");\n"
        "\n"
        "NOTES\n"
        "  - Items are de-duplicated by GUID (or <id> for Atom). Once seen,\n"
        "    an item will not be emitted again for the lifetime of the process.\n"
        "  - Both RSS 2.0 (<item>) and Atom (<entry>) feeds are supported.\n";
}

static gboolean
pod_rss_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_rss_module_deactivate(PodModule *module)
{
    PodRssModule *self = POD_RSS_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_rss_module_configure_impl(PodModule *module,
                               gpointer   config)
{
    PodRssModule *self;
    PodConfig    *cfg;

    if (config == NULL)
        return;

    self = POD_RSS_MODULE(module);
    cfg  = POD_CONFIG(config);

    self->poll_interval_seconds = cfg->modules.rss.poll_interval_seconds;
    self->max_items_per_feed    = cfg->modules.rss.max_items_per_feed;
}

/* --- GObject lifecycle --- */

static void
pod_rss_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodRssModule *self = POD_RSS_MODULE(object);

    switch (prop_id)
    {
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval_seconds);
        break;
    case PROP_MAX_ITEMS:
        g_value_set_uint(value, self->max_items_per_feed);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_rss_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodRssModule *self = POD_RSS_MODULE(object);

    switch (prop_id)
    {
    case PROP_POLL_INTERVAL:
        self->poll_interval_seconds = g_value_get_uint(value);
        break;
    case PROP_MAX_ITEMS:
        self->max_items_per_feed = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_rss_module_dispose(GObject *object)
{
    PodRssModule *self = POD_RSS_MODULE(object);

    pod_source_clear(&self->timer_source);

    g_clear_object(&self->session);

    G_OBJECT_CLASS(pod_rss_module_parent_class)->dispose(object);
}

static void
pod_rss_module_finalize(GObject *object)
{
    PodRssModule *self = POD_RSS_MODULE(object);

    g_list_free_full(self->feed_urls, g_free);
    self->feed_urls = NULL;

    g_hash_table_destroy(self->seen_guids);
    self->seen_guids = NULL;

    G_OBJECT_CLASS(pod_rss_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

static const PodConstructorParamInfo rss_constructor_params[] = {
    {
        "url",
        "string",
        "Feed URL THIS pod polls. Each rss pod keeps its own feed list; "
        "add more at runtime with add_feed.",
        FALSE
    },
    {
        "poll_interval_seconds",
        "integer",
        "How often THIS pod polls, in seconds (default: module-level "
        "poll_interval_seconds).",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_rss_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(rss_constructor_params);
    return rss_constructor_params;
}

/*
 * Without this the base class default discarded both arguments, so the
 * documented rss->new(url, interval) form produced a pod with no feeds
 * and every rss pod shared the module-level configuration.
 */
static PodModule *
pod_rss_module_create_instance(PodModule   *self,
                               const gchar *constructor_name,
                               GPtrArray   *constructor_args)
{
    PodRssModule *instance;
    const gchar  *url = NULL;

    (void)constructor_name;

    instance = pod_rss_module_new();

    /* Inherit the module-level defaults, then apply constructor args. */
    {
        guint interval = 0;
        guint max_items = 0;

        g_object_get(self, "poll-interval-seconds", &interval,
                     "max-items-per-feed", &max_items, NULL);
        if (interval > 0)
            g_object_set(instance, "poll-interval-seconds", interval, NULL);
        if (max_items > 0)
            g_object_set(instance, "max-items-per-feed", max_items, NULL);
    }

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 0);

        if (arg != NULL && arg[0] != '\0')
            url = arg;
    }

    if (constructor_args != NULL && constructor_args->len > 1)
    {
        const gchar *arg = g_ptr_array_index(constructor_args, 1);

        if (arg != NULL && arg[0] != '\0')
        {
            guint64 parsed = g_ascii_strtoull(arg, NULL, 10);

            if (parsed > 0)
                g_object_set(instance, "poll-interval-seconds",
                             (guint)parsed, NULL);
        }
    }

    if (url != NULL)
        instance->feed_urls = g_list_append(instance->feed_urls,
                                            g_strdup(url));

    return POD_MODULE(instance);
}

static void
pod_rss_module_class_init(PodRssModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_rss_module_get_property;
    obj_class->set_property = pod_rss_module_set_property;
    obj_class->dispose      = pod_rss_module_dispose;
    obj_class->finalize     = pod_rss_module_finalize;

    mod_class->get_name           = pod_rss_module_get_name;
    mod_class->get_description    = pod_rss_module_get_description;
    mod_class->get_config_example = pod_rss_module_get_config_example;
    mod_class->get_help           = pod_rss_module_get_help;
    mod_class->activate           = pod_rss_module_activate;
    mod_class->deactivate         = pod_rss_module_deactivate;
    mod_class->configure          = pod_rss_module_configure_impl;
    mod_class->create_instance    = pod_rss_module_create_instance;
    mod_class->get_constructor_params =
        pod_rss_module_get_constructor_params;

    props[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval-seconds", "Poll Interval",
                          "How often to poll feeds, in seconds",
                          1, G_MAXUINT, 300,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_MAX_ITEMS] =
        g_param_spec_uint("max-items-per-feed", "Max Items Per Feed",
                          "Maximum items processed per feed per poll cycle",
                          1, G_MAXUINT, 50,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_rss_module_init(PodRssModule *self)
{
    self->poll_interval_seconds = 300;
    self->max_items_per_feed    = 50;
    self->feed_urls             = NULL;
    self->seen_guids            = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                         g_free, NULL);
    self->timer_source              = NULL;
    self->session               = NULL;
    self->running               = FALSE;
}

/* --- PodEventSource interface --- */

static gboolean
pod_rss_module_start(PodEventSource  *source,
                     GMainContext    *context,
                     GError         **error)
{
    PodRssModule *self = POD_RSS_MODULE(source);

    (void)error;

    if (self->running)
        return TRUE;

    self->running = TRUE;

    /* Initial poll */
    rss_poll_all(self);

    /* Schedule repeating poll */
    /*
     * The context this source was handed, and the GSource rather than
     * its id.
     *
     * g_timeout_add_seconds() attaches to the *global default* context
     * however the thread-default is set, so under an embedded engine --
     * where start() is given the context the application pushed -- this
     * timer was attached to a loop nobody runs and the poll never
     * happened at all -- and the start function said so itself, by
     * discarding the context it was handed. g_source_remove() searches
     * that same default context, so the stop path could not have
     * removed it either.
     */
    self->timer_source = pod_timeout_source_attach_seconds(
        context, self->poll_interval_seconds, rss_timer_cb, self);

    g_message("rss: event source started (interval=%us)", self->poll_interval_seconds);
    return TRUE;
}

static void
pod_rss_module_stop(PodEventSource *source)
{
    PodRssModule *self = POD_RSS_MODULE(source);

    self->running = FALSE;

    pod_source_clear(&self->timer_source);

    g_message("rss: event source stopped");
}

static PodEventKind
pod_rss_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_rss_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

static void
pod_rss_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_rss_module_start;
    iface->stop                 = pod_rss_module_stop;
    iface->get_event_kind       = pod_rss_module_get_event_kind;
    iface->get_supported_events = pod_rss_module_get_supported_events;
}

/* --- PodEventHandler interface --- */

static gboolean
handle_add_feed(PodRssModule *self,
                GVariant     *params,
                GVariant    **result)
{
    const gchar *url = NULL;
    GList       *l;
    gboolean     already;

    if (params != NULL)
        url = pod_params_get_string_or(params, "url", 0, url);

    if (url == NULL || url[0] == '\0')
    {
        g_warning("rss: add_feed requires 'url' param");
        return FALSE;
    }

    already = FALSE;
    for (l = self->feed_urls; l != NULL; l = l->next)
    {
        if (g_strcmp0((const gchar *)l->data, url) == 0)
        {
            already = TRUE;
            break;
        }
    }

    if (!already)
    {
        self->feed_urls = g_list_append(self->feed_urls, g_strdup(url));
        g_message("rss: added feed '%s'", url);
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "url",
                              pod_variant_new_string_lossy(url));
        g_variant_builder_add(&rb, "{sv}", "already_registered",
                              g_variant_new_boolean(already));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

static gboolean
handle_remove_feed(PodRssModule *self,
                   GVariant     *params,
                   GVariant    **result)
{
    const gchar *url = NULL;
    GList       *l;
    gboolean     found;

    if (params != NULL)
        url = pod_params_get_string_or(params, "url", 0, url);

    if (url == NULL || url[0] == '\0')
    {
        g_warning("rss: remove_feed requires 'url' param");
        return FALSE;
    }

    found = FALSE;
    for (l = self->feed_urls; l != NULL; l = l->next)
    {
        if (g_strcmp0((const gchar *)l->data, url) == 0)
        {
            g_free(l->data);
            self->feed_urls = g_list_delete_link(self->feed_urls, l);
            found = TRUE;
            g_message("rss: removed feed '%s'", url);
            break;
        }
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(found));
        g_variant_builder_add(&rb, "{sv}", "url",
                              pod_variant_new_string_lossy(url));
        *result = g_variant_builder_end(&rb);
    }

    return found;
}

static gboolean
handle_clear_feeds(PodRssModule *self,
                   GVariant    **result)
{
    g_list_free_full(self->feed_urls, g_free);
    self->feed_urls = NULL;

    g_message("rss: all feeds cleared");

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

static gboolean
handle_poll_now(PodRssModule *self,
                GVariant    **result)
{
    rss_poll_all(self);

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

static gboolean
pod_rss_module_handle_event(PodEventHandler *handler,
                             const gchar     *event_name,
                             GVariant        *event_data,
                             GVariant        *params,
                             GVariant       **result)
{
    PodRssModule *self = POD_RSS_MODULE(handler);

    (void)event_data;

    if (g_strcmp0(event_name, "add_feed") == 0)
        return handle_add_feed(self, params, result);

    if (g_strcmp0(event_name, "remove_feed") == 0)
        return handle_remove_feed(self, params, result);

    if (g_strcmp0(event_name, "clear_feeds") == 0)
        return handle_clear_feeds(self, result);

    if (g_strcmp0(event_name, "poll_now") == 0)
        return handle_poll_now(self, result);

    g_warning("rss: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_rss_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

static const PodHandlerParamInfo *
pod_rss_module_get_handler_params(PodEventHandler *self,
                                  const gchar     *handler_name,
                                  guint           *n_params)
{
	static const PodHandlerParamInfo add_feed_params[] = {
		{ "url", "string", "Feed URL to register for polling", TRUE }
	};
	static const PodHandlerParamInfo remove_feed_params[] = {
		{ "url", "string", "Feed URL to remove from polling", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "add_feed") == 0)
	{
		*n_params = G_N_ELEMENTS(add_feed_params);
		return add_feed_params;
	}
	else if (g_strcmp0(handler_name, "remove_feed") == 0)
	{
		*n_params = G_N_ELEMENTS(remove_feed_params);
		return remove_feed_params;
	}

	/* clear_feeds, poll_now: no params */
	*n_params = 0;
	return NULL;
}

static void
pod_rss_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_rss_module_handle_event;
    iface->get_supported_handlers = pod_rss_module_get_supported_handlers;
    iface->get_handler_params     = pod_rss_module_get_handler_params;
}

/* --- Public API --- */

PodRssModule *
pod_rss_module_new(void)
{
    return g_object_new(POD_TYPE_RSS_MODULE, NULL);
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_RSS_MODULE;
}
