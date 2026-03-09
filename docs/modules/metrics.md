# metrics — StatsD/Prometheus Metrics Emission

**Role:** Event Handler
**DSL name:** `metrics`

Accumulates counter, gauge, and histogram metrics in memory and flushes them to a StatsD (UDP) or Prometheus (HTTP POST) endpoint.

---

## Handler Actions

### `counter`
Increment a counter metric.

**Parameters:** `(metric_name)` or `(metric_name, increment)`

| Arg | Type | Default | Description |
|-----|------|---------|-------------|
| `metric_name` | string | required | Name of the counter metric |
| `increment` | double | `1.0` | Value to add to the counter |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `metric` | string | Metric name |
| `type` | string | `"counter"` |
| `value` | double | Current accumulated value |

### `gauge`
Set a gauge metric to an absolute value.

**Parameters:** `(metric_name, value)`

| Arg | Type | Description |
|-----|------|-------------|
| `metric_name` | string | Name of the gauge metric |
| `value` | double | Absolute value to set |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `metric` | string | Metric name |
| `type` | string | `"gauge"` |
| `value` | double | Current value |

### `histogram`
Record a histogram observation.

**Parameters:** `(metric_name, value)`

| Arg | Type | Description |
|-----|------|-------------|
| `metric_name` | string | Name of the histogram metric |
| `value` | double | Observed value |

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `metric` | string | Metric name |
| `type` | string | `"histogram"` |
| `value` | double | Last recorded value |

### `push`
Flush all accumulated metrics to the configured endpoint. Uses UDP for StatsD or HTTP POST for Prometheus pushgateway.

**Parameters:** none

**Result:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `pushed` | boolean | Whether the push succeeded |
| `metric_count` | uint32 | Number of metrics sent |

---

## Configuration

```yaml
modules:
  metrics:
    endpoint: "127.0.0.1:8125"
    protocol: "statsd"
    flush_interval_seconds: 60
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `endpoint` | string | `null` | StatsD `host:port` or Prometheus pushgateway URL |
| `protocol` | string | `"statsd"` | `"statsd"` (UDP) or `"prometheus"` (HTTP POST) |
| `flush_interval_seconds` | uint | `60` | Auto-flush interval (metrics also flush on deactivate) |

---

## Example

```
http_event->on_get => metrics->counter("http_requests_total");
healthcheck->on_healthy => metrics->gauge("health_status", 1.0);
healthcheck->on_unhealthy => metrics->gauge("health_status", 0.0);
cron_event->on_schedule => metrics->push();
```
