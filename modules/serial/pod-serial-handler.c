/*
 * pod-serial-handler.c - Write handler for serial port
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Provides write, write_line, flush, and close handler actions for the
 * serial port. All write operations are protected by fd_mutex to allow
 * safe concurrent access from the handler and the read thread.
 */

#include <podomation.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <termios.h>

#include "pod-serial-private.h"

/* --- Supported handler event names --- */

static const gchar *handler_events[] = {
    "write",
    "write_line",
    "flush",
    "close",
    NULL
};

/* --- Internal write helper --- */

static gssize
serial_write_locked(PodSerialModule *self,
                    const gchar     *data,
                    gsize            len,
                    GError         **error)
{
    gssize total_written;
    gssize n;
    gint   fd;

    g_mutex_lock(&self->fd_mutex);
    fd = self->fd;
    g_mutex_unlock(&self->fd_mutex);

    if (fd < 0)
    {
        g_set_error_literal(error, POD_ERROR, POD_ERROR_NETWORK,
                            "serial port is not open");
        return -1;
    }

    total_written = 0;
    while ((gsize)total_written < len)
    {
        n = write(fd, data + total_written, len - (gsize)total_written);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;

            g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                        "serial write failed: %s", g_strerror(errno));
            return -1;
        }

        total_written += n;
    }

    return total_written;
}

/* --- Handler: write --- */

static gboolean
handle_write(PodSerialModule *self,
             GVariant        *event_data,
             GVariant        *params,
             GVariant       **result)
{
    const gchar     *data = NULL;
    GError          *error = NULL;
    gssize           written;
    GVariantBuilder  rb;

    (void)event_data;

    if (params != NULL)
        data = pod_params_get_string_or(params, "data", 0, data);

    if (data == NULL)
    {
        g_warning("serial: write requires 'data' param");
        return FALSE;
    }

    written = serial_write_locked(self, data, strlen(data), &error);

    if (written < 0)
    {
        g_warning("serial: write failed: %s", error->message);
        g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "bytes_written",
                              g_variant_new_int64((gint64)written));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: write_line --- */

static gboolean
handle_write_line(PodSerialModule *self,
                  GVariant        *event_data,
                  GVariant        *params,
                  GVariant       **result)
{
    const gchar     *data = NULL;
    gchar           *line_data;
    GError          *error = NULL;
    gssize           written;
    GVariantBuilder  rb;

    (void)event_data;

    if (params != NULL)
        data = pod_params_get_string_or(params, "data", 0, data);

    if (data == NULL)
    {
        g_warning("serial: write_line requires 'data' param");
        return FALSE;
    }

    line_data = g_strconcat(data, "\n", NULL);
    written = serial_write_locked(self, line_data, strlen(line_data), &error);
    g_free(line_data);

    if (written < 0)
    {
        g_warning("serial: write_line failed: %s", error->message);
        g_error_free(error);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "bytes_written",
                              g_variant_new_int64((gint64)written));
        *result = g_variant_builder_end(&rb);
    }

    return TRUE;
}

/* --- Handler: flush --- */

static gboolean
handle_flush(PodSerialModule *self,
             GVariant        *event_data,
             GVariant        *params,
             GVariant       **result)
{
    gint fd;

    (void)event_data;
    (void)params;

    g_mutex_lock(&self->fd_mutex);
    fd = self->fd;
    g_mutex_unlock(&self->fd_mutex);

    if (fd < 0)
    {
        g_warning("serial: flush: port not open");
        return FALSE;
    }

    if (tcdrain(fd) < 0)
    {
        g_warning("serial: tcdrain failed: %s", g_strerror(errno));
        return FALSE;
    }

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* --- Handler: close --- */

static gboolean
handle_close(PodSerialModule *self,
             GVariant        *event_data,
             GVariant        *params,
             GVariant       **result)
{
    gint fd;

    (void)event_data;
    (void)params;

    g_mutex_lock(&self->fd_mutex);
    fd = self->fd;
    self->fd = -1;
    g_mutex_unlock(&self->fd_mutex);

    if (fd < 0)
    {
        g_warning("serial: close: port not open");
        return FALSE;
    }

    /* Signal the read thread to stop */
    self->running = FALSE;
    close(fd);

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* --- Main handler dispatch --- */

static gboolean
pod_serial_module_handle_event(PodEventHandler *handler,
                                const gchar     *event_name,
                                GVariant        *event_data,
                                GVariant        *params,
                                GVariant       **result)
{
    PodSerialModule *self = POD_SERIAL_MODULE(handler);

    if (g_strcmp0(event_name, "write") == 0)
        return handle_write(self, event_data, params, result);

    if (g_strcmp0(event_name, "write_line") == 0)
        return handle_write_line(self, event_data, params, result);

    if (g_strcmp0(event_name, "flush") == 0)
        return handle_flush(self, event_data, params, result);

    if (g_strcmp0(event_name, "close") == 0)
        return handle_close(self, event_data, params, result);

    g_warning("serial: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_serial_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_serial_module_get_handler_params(PodEventHandler  *self,
                                      const gchar      *handler_name,
                                      guint            *n_params)
{
	static const PodHandlerParamInfo write_params[] = {
		{ "data", "string", "Data to write to the serial port", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "write") == 0 ||
	    g_strcmp0(handler_name, "write_line") == 0)
	{
		*n_params = G_N_ELEMENTS(write_params);
		return write_params;
	}
	else if (g_strcmp0(handler_name, "flush") == 0 ||
	         g_strcmp0(handler_name, "close") == 0)
	{
		*n_params = 0;
		return NULL;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_serial_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_serial_module_handle_event;
    iface->get_supported_handlers = pod_serial_module_get_supported_handlers;
    iface->get_handler_params     = pod_serial_module_get_handler_params;
}
