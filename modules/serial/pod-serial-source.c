/*
 * pod-serial-source.c - Serial port event source using POSIX termios
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opens a serial port, configures it with termios, and reads from it in a
 * background thread. Events are dispatched to the main context via g_idle_add.
 * In line_mode, complete lines are buffered and emitted as on_line. Otherwise,
 * raw read() output is emitted as on_data.
 */

#include <podomation.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <poll.h>

#include "pod-serial-private.h"

/* --- Supported event names --- */

static const gchar *source_events[] = {
    "on_data",           /* raw data received */
    "on_line",           /* complete line received (line_mode) */
    "on_device_error",   /* read error or disconnect */
    "on_device_opened",  /* port opened successfully */
    "on_device_closed",  /* port closed */
    NULL
};

/* --- Event dispatch data (passed to g_idle_add) --- */

typedef struct
{
    PodSerialModule *self;
    gchar           *event_name;
    GVariant        *event_data;
} SerialEventDispatch;

static gboolean
dispatch_event_idle(gpointer user_data)
{
    SerialEventDispatch *d = (SerialEventDispatch *)user_data;

    g_signal_emit_by_name(d->self, "event-fired", d->event_name, d->event_data);

    g_variant_unref(d->event_data);
    g_free(d->event_name);
    g_object_unref(d->self);
    g_slice_free(SerialEventDispatch, d);

    return G_SOURCE_REMOVE;
}

static void
serial_emit_event(PodSerialModule *self,
                  const gchar     *event_name,
                  GVariant        *event_data)
{
    SerialEventDispatch *d;
    GSource             *idle;

    d = g_slice_new(SerialEventDispatch);
    d->self       = g_object_ref(self);
    d->event_name = g_strdup(event_name);
    d->event_data = g_variant_ref_sink(event_data);

    idle = g_idle_source_new();
    g_source_set_priority(idle, G_PRIORITY_DEFAULT);
    g_source_set_callback(idle, dispatch_event_idle, d, NULL);
    g_source_attach(idle, self->main_context);
    g_source_unref(idle);
}

/* --- Map baud_rate uint to speed_t constant --- */

static speed_t
baud_rate_to_speed(guint baud)
{
    switch (baud)
    {
    case 9600:   return B9600;
    case 19200:  return B19200;
    case 38400:  return B38400;
    case 57600:  return B57600;
    case 115200: return B115200;
    case 230400: return B230400;
    case 460800: return B460800;
    case 921600: return B921600;
    default:
        g_warning("serial: unknown baud rate %u, defaulting to 9600", baud);
        return B9600;
    }
}

/* --- Configure and open the serial port --- */

static gint
serial_open_device(PodSerialModule *self)
{
    gint        fd;
    struct termios tio;
    speed_t     speed;
    tcflag_t    cflag;

    fd = open(self->device, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0)
    {
        g_warning("serial: open(%s) failed: %s",
                  self->device, g_strerror(errno));
        return -1;
    }

    if (tcgetattr(fd, &tio) < 0)
    {
        g_warning("serial: tcgetattr failed: %s", g_strerror(errno));
        close(fd);
        return -1;
    }

    /* Set raw mode — clears all special character handling */
    cfmakeraw(&tio);

    /* Baud rate */
    speed = baud_rate_to_speed(self->baud_rate);
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);

    /* Data bits: clear CSIZE, then set */
    cflag = tio.c_cflag;
    cflag &= ~CSIZE;

    switch (self->data_bits)
    {
    case 5: cflag |= CS5; break;
    case 6: cflag |= CS6; break;
    case 7: cflag |= CS7; break;
    default:
    case 8: cflag |= CS8; break;
    }

    /* Stop bits */
    if (self->stop_bits == 2)
        cflag |= CSTOPB;
    else
        cflag &= ~CSTOPB;

    /* Parity */
    cflag &= ~(PARENB | PARODD);
    if (g_strcmp0(self->parity, "even") == 0)
        cflag |= PARENB;
    else if (g_strcmp0(self->parity, "odd") == 0)
        cflag |= PARENB | PARODD;

    /* No hardware flow control */
    cflag &= ~CRTSCTS;

    /* Enable receiver, ignore modem control lines */
    cflag |= CREAD | CLOCAL;

    tio.c_cflag = cflag;

    /* Apply immediately */
    if (tcsetattr(fd, TCSANOW, &tio) < 0)
    {
        g_warning("serial: tcsetattr failed: %s", g_strerror(errno));
        close(fd);
        return -1;
    }

    return fd;
}

/* --- Background read thread --- */

static gpointer
serial_read_thread(gpointer user_data)
{
    PodSerialModule *self = POD_SERIAL_MODULE(user_data);
    guchar           buf[4096];
    struct pollfd    pfd;
    gint             poll_timeout;

    poll_timeout = (gint)self->read_timeout_ms;

    while (self->running)
    {
        gint fd_local;

        g_mutex_lock(&self->fd_mutex);
        fd_local = self->fd;
        g_mutex_unlock(&self->fd_mutex);

        if (fd_local < 0)
            break;

        pfd.fd      = fd_local;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        {
            gint ret;

            ret = poll(&pfd, 1, poll_timeout);

            if (ret < 0)
            {
                /* Interrupted by signal — retry */
                if (errno == EINTR)
                    continue;

                {
                    GVariantBuilder builder;
                    GVariant        *event_data;

                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "error",
                                          pod_variant_new_string_lossy(g_strerror(errno)));
                    g_variant_builder_add(&builder, "{sv}", "device",
                                          pod_variant_new_string_lossy(
                                              self->device ? self->device : ""));
                    event_data = g_variant_builder_end(&builder);

                    serial_emit_event(self, "on_device_error", event_data);
                }
                break;
            }

            if (ret == 0)
            {
                /* Timeout — no data, loop */
                continue;
            }

            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
            {
                GVariantBuilder builder;
                GVariant        *event_data;

                g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&builder, "{sv}", "error",
                                      g_variant_new_string("device error or hangup"));
                g_variant_builder_add(&builder, "{sv}", "device",
                                      pod_variant_new_string_lossy(
                                          self->device ? self->device : ""));
                event_data = g_variant_builder_end(&builder);

                serial_emit_event(self, "on_device_error", event_data);
                break;
            }

            if (pfd.revents & POLLIN)
            {
                gssize n_read;

                n_read = read(fd_local, buf, sizeof(buf));

                if (n_read < 0)
                {
                    if (errno == EAGAIN || errno == EWOULDBLOCK)
                        continue;

                    {
                        GVariantBuilder builder;
                        GVariant        *event_data;

                        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                        g_variant_builder_add(&builder, "{sv}", "error",
                                              pod_variant_new_string_lossy(g_strerror(errno)));
                        g_variant_builder_add(&builder, "{sv}", "device",
                                              pod_variant_new_string_lossy(
                                                  self->device ? self->device : ""));
                        event_data = g_variant_builder_end(&builder);

                        serial_emit_event(self, "on_device_error", event_data);
                    }
                    break;
                }

                if (n_read == 0)
                {
                    /* EOF — device disconnected */
                    GVariantBuilder builder;
                    GVariant        *event_data;

                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "error",
                                          g_variant_new_string("EOF: device disconnected"));
                    g_variant_builder_add(&builder, "{sv}", "device",
                                          pod_variant_new_string_lossy(
                                              self->device ? self->device : ""));
                    event_data = g_variant_builder_end(&builder);

                    serial_emit_event(self, "on_device_error", event_data);
                    break;
                }

                if (self->line_mode)
                {
                    /* Accumulate into line_buffer, emit on_line per line */
                    gssize i;

                    if (self->line_buffer == NULL)
                        self->line_buffer = g_string_new(NULL);

                    for (i = 0; i < n_read; i++)
                    {
                        guchar c = buf[i];

                        if (c == '\n')
                        {
                            GVariantBuilder  builder;
                            GVariant        *event_data;
                            gsize            line_len;
                            gchar           *line_str;

                            /* Strip trailing \r if present */
                            line_len = self->line_buffer->len;
                            if (line_len > 0 &&
                                self->line_buffer->str[line_len - 1] == '\r')
                            {
                                g_string_truncate(self->line_buffer, line_len - 1);
                            }

                            line_str = self->line_buffer->str;

                            g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                            g_variant_builder_add(&builder, "{sv}", "line",
                                                  pod_variant_new_string_lossy(line_str));
                            g_variant_builder_add(&builder, "{sv}", "bytes",
                                                  g_variant_new_int64(
                                                      (gint64)self->line_buffer->len));
                            event_data = g_variant_builder_end(&builder);

                            serial_emit_event(self, "on_line", event_data);

                            g_string_truncate(self->line_buffer, 0);
                        }
                        else
                        {
                            g_string_append_c(self->line_buffer, (gchar)c);
                        }
                    }
                }
                else
                {
                    /* Raw mode — emit on_data immediately */
                    GVariantBuilder  builder;
                    GVariant        *event_data;
                    gchar           *data_str;

                    /* NUL-terminate for safe string conversion */
                    data_str = g_strndup((const gchar *)buf, (gsize)n_read);

                    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
                    g_variant_builder_add(&builder, "{sv}", "data",
                                          pod_variant_new_string_lossy(data_str));
                    g_variant_builder_add(&builder, "{sv}", "bytes",
                                          g_variant_new_int64((gint64)n_read));
                    event_data = g_variant_builder_end(&builder);

                    g_free(data_str);

                    serial_emit_event(self, "on_data", event_data);
                }
            }
        }
    }

    /* Thread exiting — close fd if still open */
    g_mutex_lock(&self->fd_mutex);
    if (self->fd >= 0)
    {
        gchar           *device_copy;
        GVariantBuilder  builder;
        GVariant        *event_data;

        device_copy = g_strdup(self->device ? self->device : "");
        close(self->fd);
        self->fd = -1;
        g_mutex_unlock(&self->fd_mutex);

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "device",
                              pod_variant_new_string_lossy(device_copy));
        event_data = g_variant_builder_end(&builder);

        serial_emit_event(self, "on_device_closed", event_data);
        g_free(device_copy);
    }
    else
    {
        g_mutex_unlock(&self->fd_mutex);
    }

    g_object_unref(self);
    return NULL;
}

/* --- PodEventSource interface --- */

static gboolean
pod_serial_module_start(PodEventSource  *source,
                         GMainContext    *context,
                         GError         **error)
{
    PodSerialModule *self = POD_SERIAL_MODULE(source);
    gint             fd;

    (void)error;

    if (self->running)
        return TRUE;

    if (self->device == NULL || self->device[0] == '\0')
    {
        g_warning("serial: no device configured");
        return TRUE;
    }

    self->main_context = context != NULL ? context : g_main_context_default();

    fd = serial_open_device(self);
    if (fd < 0)
    {
        g_warning("serial: failed to open device %s", self->device);
        return TRUE;
    }

    g_mutex_lock(&self->fd_mutex);
    self->fd = fd;
    g_mutex_unlock(&self->fd_mutex);

    /* Emit on_device_opened before starting the thread */
    {
        GVariantBuilder builder;
        GVariant        *event_data;

        g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&builder, "{sv}", "device",
                              pod_variant_new_string_lossy(self->device));
        g_variant_builder_add(&builder, "{sv}", "baud_rate",
                              g_variant_new_int64((gint64)self->baud_rate));
        event_data = g_variant_builder_end(&builder);

        serial_emit_event(self, "on_device_opened", event_data);
    }

    self->running = TRUE;

    /* Thread holds a ref so it can safely call serial_emit_event */
    self->read_thread = g_thread_new("serial-read",
                                     serial_read_thread,
                                     g_object_ref(self));

    g_message("serial: event source started on %s at %u baud",
              self->device, self->baud_rate);

    return TRUE;
}

static void
pod_serial_module_stop(PodEventSource *source)
{
    PodSerialModule *self = POD_SERIAL_MODULE(source);

    if (!self->running)
        return;

    self->running = FALSE;

    /* Close fd to unblock poll() in the thread */
    g_mutex_lock(&self->fd_mutex);
    if (self->fd >= 0)
    {
        close(self->fd);
        self->fd = -1;
    }
    g_mutex_unlock(&self->fd_mutex);

    if (self->read_thread != NULL)
    {
        g_thread_join(self->read_thread);
        self->read_thread = NULL;
    }

    g_message("serial: event source stopped");
}

static PodEventKind
pod_serial_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar * const *
pod_serial_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return (const gchar * const *)source_events;
}

/* --- Interface init --- */

void
pod_serial_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_serial_module_start;
    iface->stop                 = pod_serial_module_stop;
    iface->get_event_kind       = pod_serial_module_get_event_kind;
    iface->get_supported_events = pod_serial_module_get_supported_events;
}
