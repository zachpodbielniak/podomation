# cron_event — Cron Scheduler

**Role:** Event Source
**DSL name:** `cron_event`

Fires `on_schedule` at times defined by a standard cron expression.

---

## Declaration

```
scheduler = cron_event->new("*/5 * * * *");
```

The constructor takes a single argument: the cron expression string.

**Cron expression format:** `minute hour day_of_month month day_of_week`

```
# Every 5 minutes
*/5 * * * *

# Every day at midnight
0 0 * * *

# Weekdays at 9 AM
0 9 * * 1-5
```

---

## Events

### `on_schedule`

Fires each time the cron expression matches the current time.

**Event data:** `a{sv}` (empty — no payload)

```
scheduler->on_schedule => print->string_line("tick");
```

---

## Configuration

No global config fields. The schedule is set entirely via the constructor argument.

---

## Example

```
# Run a health check every minute
checker = cron_event->new("* * * * *");
checker->on_schedule => network->http_get("http://localhost:8080/health");
```
