/*
 * pod-enums.h - Enumerations for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#if !defined(POD_INSIDE) && !defined(POD_COMPILATION)
#error "Only <podomation.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * PodEventKind:
 * @POD_EVENT_KIND_TIMER: periodic timer event
 * @POD_EVENT_KIND_CRON: cron-scheduled event
 * @POD_EVENT_KIND_HTTP_REQUEST: incoming HTTP request
 * @POD_EVENT_KIND_INOTIFY: filesystem change notification
 * @POD_EVENT_KIND_PROCESS_EXIT: child process exited
 * @POD_EVENT_KIND_PUBLIC_IP_CHANGE: external IP address changed
 * @POD_EVENT_KIND_MESSAGE: message queue message received
 * @POD_EVENT_KIND_GPIO: GPIO pin state change
 * @POD_EVENT_KIND_ENGINE_LIFECYCLE: engine lifecycle event (startup, shutdown, signals)
 * @POD_EVENT_KIND_DBUS: D-Bus signal/property change
 * @POD_EVENT_KIND_JOURNAL: systemd journal entry match
 * @POD_EVENT_KIND_STREAM: streaming process stdout line
 * @POD_EVENT_KIND_SOCKET: socket message received
 * @POD_EVENT_KIND_CERT_EXPIRY: TLS certificate expiry warning
 * @POD_EVENT_KIND_DNS_CHANGE: DNS record change detected
 * @POD_EVENT_KIND_CONTAINER: container lifecycle event
 * @POD_EVENT_KIND_CHAT: chat message received
 * @POD_EVENT_KIND_HEALTH_STATE: healthcheck state transition
 * @POD_EVENT_KIND_DATABASE: database change notification
 * @POD_EVENT_KIND_UDEV: udev device event (add, remove, change)
 * @POD_EVENT_KIND_MOUNT: filesystem mount/unmount event
 * @POD_EVENT_KIND_FILESYSTEM: filesystem-level event (ZFS, btrfs health/capacity)
 * @POD_EVENT_KIND_VM: virtual machine lifecycle/management event
 * @POD_EVENT_KIND_CUSTOM: user-defined custom event
 * @POD_EVENT_KIND_POWER: power state change (AC/battery/UPS, profile, thresholds)
 * @POD_EVENT_KIND_WIFI: WiFi state change (connection, scan, signal, connectivity)
 * @POD_EVENT_KIND_ETHERNET: wired network change (cable, connection, IP, connectivity)
 * @POD_EVENT_KIND_IDLE: session idle / lock / suspend change
 * @POD_EVENT_KIND_CMACS: cmacs editor D-Bus event (buffers, files, text, frames)
 * @POD_EVENT_KIND_RECEIPT: ESC/POS receipt printer status (reachability, paper)
 *
 * Enumeration of event kinds that can trigger pod bindings.
 */
typedef enum
{
    POD_EVENT_KIND_TIMER = 0,
    POD_EVENT_KIND_CRON,
    POD_EVENT_KIND_HTTP_REQUEST,
    POD_EVENT_KIND_INOTIFY,
    POD_EVENT_KIND_PROCESS_EXIT,
    POD_EVENT_KIND_PUBLIC_IP_CHANGE,
    POD_EVENT_KIND_MESSAGE,
    POD_EVENT_KIND_GPIO,
    POD_EVENT_KIND_ENGINE_LIFECYCLE,
    POD_EVENT_KIND_DBUS,
    POD_EVENT_KIND_JOURNAL,
    POD_EVENT_KIND_STREAM,
    POD_EVENT_KIND_SOCKET,
    POD_EVENT_KIND_CERT_EXPIRY,
    POD_EVENT_KIND_DNS_CHANGE,
    POD_EVENT_KIND_CONTAINER,
    POD_EVENT_KIND_CHAT,
    POD_EVENT_KIND_HEALTH_STATE,
    POD_EVENT_KIND_DATABASE,
    POD_EVENT_KIND_UDEV,
    POD_EVENT_KIND_MOUNT,
    POD_EVENT_KIND_FILESYSTEM,
    POD_EVENT_KIND_VM,
    POD_EVENT_KIND_CUSTOM,
    POD_EVENT_KIND_POWER,
    POD_EVENT_KIND_WIFI,
    POD_EVENT_KIND_ETHERNET,
    POD_EVENT_KIND_IDLE,
    POD_EVENT_KIND_BLUETOOTH,
    POD_EVENT_KIND_MPRIS,
    POD_EVENT_KIND_DISPLAY,
    POD_EVENT_KIND_NOTIFICATION,
    POD_EVENT_KIND_AUDIO,
    POD_EVENT_KIND_CLIPBOARD,
    POD_EVENT_KIND_CAMERA,
    POD_EVENT_KIND_GEO,
    POD_EVENT_KIND_WEATHER,
    POD_EVENT_KIND_MARKET,
    POD_EVENT_KIND_SYSTEMD,
    POD_EVENT_KIND_SYSMON,
    POD_EVENT_KIND_REGISTRY,
    POD_EVENT_KIND_DISK,
    POD_EVENT_KIND_AUTH,
    POD_EVENT_KIND_OCTOPRINT,
    POD_EVENT_KIND_TELEGRAM,
    POD_EVENT_KIND_CONTEXT,
    POD_EVENT_KIND_CMACS,
    POD_EVENT_KIND_RECEIPT
} PodEventKind;

GType pod_event_kind_get_type(void);
#define POD_TYPE_EVENT_KIND (pod_event_kind_get_type())

/**
 * PodModuleRole:
 * @POD_MODULE_ROLE_EVENT_SOURCE: module produces events
 * @POD_MODULE_ROLE_EVENT_HANDLER: module consumes events
 * @POD_MODULE_ROLE_DUAL: module both produces and consumes events
 *
 * Enumeration of roles a module can fulfil in the event pipeline.
 */
typedef enum
{
    POD_MODULE_ROLE_EVENT_SOURCE = 0,
    POD_MODULE_ROLE_EVENT_HANDLER,
    POD_MODULE_ROLE_DUAL
} PodModuleRole;

GType pod_module_role_get_type(void);
#define POD_TYPE_MODULE_ROLE (pod_module_role_get_type())

/**
 * PodEngineState:
 * @POD_ENGINE_STATE_IDLE: engine created but not started
 * @POD_ENGINE_STATE_RUNNING: engine is processing events
 * @POD_ENGINE_STATE_SHUTTING_DOWN: engine is draining and stopping
 * @POD_ENGINE_STATE_STOPPED: engine has fully stopped
 *
 * Enumeration of engine lifecycle states.
 */
typedef enum
{
    POD_ENGINE_STATE_IDLE = 0,
    POD_ENGINE_STATE_RUNNING,
    POD_ENGINE_STATE_SHUTTING_DOWN,
    POD_ENGINE_STATE_STOPPED
} PodEngineState;

GType pod_engine_state_get_type(void);
#define POD_TYPE_ENGINE_STATE (pod_engine_state_get_type())

/**
 * PodPodHealth:
 * @POD_POD_HEALTH_HEALTHY: pod is operating normally
 * @POD_POD_HEALTH_DEGRADED: pod has encountered failures but is still running
 * @POD_POD_HEALTH_FAILED: pod has exceeded failure threshold
 * @POD_POD_HEALTH_RECOVERING: pod is attempting recovery after failure
 *
 * Health state of a pod, used for error recovery tracking.
 */
typedef enum
{
    POD_POD_HEALTH_HEALTHY = 0,
    POD_POD_HEALTH_DEGRADED,
    POD_POD_HEALTH_FAILED,
    POD_POD_HEALTH_RECOVERING
} PodPodHealth;

GType pod_pod_health_get_type(void);
#define POD_TYPE_POD_HEALTH (pod_pod_health_get_type())

/**
 * PodFilterOutcome:
 * @POD_FILTER_RAN: every rule for the event ran to its end, or there was
 *   none
 * @POD_FILTER_FAILED: a rule failed and the program did not catch it, so
 *   the rules after it did not run; or something could not be decided on
 *   the text of the event (pod_dispatch_undecided()), whether or not the
 *   program caught that
 * @POD_FILTER_SKIPPED: no rule failed, but one was passed over: its pod is
 *   failed, its circuit breaker is open, or the event could not be
 *   dispatched at all
 * @POD_FILTER_ABORTED: the engine stopped or reloaded, or the filter was
 *   cancelled, before its rules had finished
 *
 * What became of an event given to pod_engine_dispatch_filter(). The worst
 * of what happened is reported: aborted, then failed, then skipped.
 *
 * Since: 1.8.0
 */
typedef enum
{
    POD_FILTER_RAN = 0,
    POD_FILTER_FAILED,
    POD_FILTER_SKIPPED,
    POD_FILTER_ABORTED
} PodFilterOutcome;

GType pod_filter_outcome_get_type(void);
#define POD_TYPE_FILTER_OUTCOME (pod_filter_outcome_get_type())

/**
 * PodLogLevel:
 * @POD_LOG_LEVEL_DEBUG: verbose debug output
 * @POD_LOG_LEVEL_INFO: informational messages
 * @POD_LOG_LEVEL_WARNING: non-fatal warning conditions
 * @POD_LOG_LEVEL_ERROR: fatal or critical errors
 *
 * Enumeration of log severity levels.
 */
typedef enum
{
    POD_LOG_LEVEL_DEBUG = 0,
    POD_LOG_LEVEL_INFO,
    POD_LOG_LEVEL_WARNING,
    POD_LOG_LEVEL_ERROR
} PodLogLevel;

GType pod_log_level_get_type(void);
#define POD_TYPE_LOG_LEVEL (pod_log_level_get_type())

G_END_DECLS
