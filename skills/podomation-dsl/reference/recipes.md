# Podomation DSL — verified recipes

Every snippet in this file passes `podomation validate`. Module names are real; handler
function names should still be confirmed with `podomation help-module <module>` for your
version, since the validator does not check them.

## Heartbeat

```pod
pod ticker = timer->new(10000);
ticker->on_tick => log->write_info("heartbeat");
```

## Run something at startup

```pod
pod boot = engine->new();
boot->on_startup => log->write_info("engine up");
```

## Health check with result capture and a guard

```pod
pod checker = timer->new(30000);
res health := checker->on_tick => network->http_get("https://example.com/health");

checker->on_tick where health->status_code == "200"
    => log->write_info("healthy");

checker->on_tick where health->status_code != "200"
    => log->write_error("unhealthy: {health->status_code}");
```

## Branch on a result

```pod
pod checker = timer->new(30000);
res r := checker->on_tick => network->http_get("https://example.com/health");

if r->status_code == "200" {
    checker->on_tick => log->write_info("ok");
} elif r->status_code == "503" {
    checker->on_tick => log->write_warning("degraded");
    wait "5s";
    checker->on_tick => log->write_info("rechecking");
} else {
    checker->on_tick => log->write_error("unexpected: {r->status_code}");
}
```

## Retry with backoff, circuit breaker, and a failure path

```pod
pod checker = timer->new(60000);

retry(3, backoff: "exponential", delay: 500) {
    res r := checker->on_tick
        => network->http_get("https://flaky.example.com/api")
           circuit_breaker(threshold: 5, reset: "1m");
} on_failure => log->write_error("all retries exhausted");
```

## Fan out in parallel, then act

```pod
pod agg = timer->new(60000);

agg->on_tick => parallel {
    res a := network->http_get("https://api1.example.com/data");
    res b := network->http_get("https://api2.example.com/data");
};

agg->on_tick => log->write_info("a={a->status_code} b={b->status_code}");
```

## Ordered multi-step workflow

A bare `{ }` block runs its statements in order, each completing before the next.

```pod
pod t = timer->new(30000);

{
    res auth := t->on_tick => network->http_post("https://api.example.com/login", "{}");
    t->on_tick => log->write_info("authenticated: {auth->status_code}");

    parallel {
        t->on_tick => network->http_get("https://api.example.com/users");
        t->on_tick => network->http_get("https://api.example.com/orders");
    };

    t->on_tick => log->write_info("all fetches done");
};
```

## Pipe chain

Each stage reads the previous stage's output through `pipe`.

```pod
pod t = timer->new(5000);

t->on_tick => network->http_get("https://example.com/")
            | log->write_info("status={pipe->status_code}");
```

## Talk to several remote hosts

One pod per host, then bind through the **pod** name. Binding through the module
name (`ssh->run_command(...)`) resolves to whichever ssh pod was declared first,
which is silently wrong once you have more than one.

```pod
pod pub    = ssh->new("pub-apps");
pod backup = ssh->new("nas-backup", "root");
pod hel    = ssh->new(host: "nas-helsinki", port: 2222);

pod nightly = cron->new("0 3 * * *");

nightly->on_schedule => pub->run_command("df -h /");
nightly->on_schedule => backup->run_command("zfs snapshot tank@nightly");
nightly->on_schedule => hel->run_command("zpool scrub tank");
```

Constructor args override the module-level `ssh:` config, so shared credentials
live in YAML once and each pod names only its host. Every ssh result carries
`host`, so one log line can report which machine answered:

```pod
pod backup  = ssh->new("nas-backup");
pod nightly = cron->new("0 3 * * *");

res snap := nightly->on_schedule => backup->run_command("zfs list");
nightly->on_schedule where snap->exit_code != "0"
    => log->write_error("{snap->host} failed: {snap->stderr}");
```

The same shape applies to any module whose constructor takes connection
details — check `podomation help-module <name>` for its CONSTRUCTOR section.

## Watch a directory and react

```pod
pod jobs = inotify->new("/var/spool/jobs");
res job := jobs->on_create => shell->exec("/usr/local/bin/process-job.sh");

if job->exit_code == "0" {
    jobs->on_create => log->write_info("job ok: {job->stdout}");
} else {
    jobs->on_create => log->write_error("job failed: {job->stderr}");
}
```

## Parse with a regex guard and use the captures

```pod
pod logs = journal->new();

logs->on_entry
    where logs->message =~ "(?P<action>Accepted|Failed) password for (?P<user>\\w+)"
    => log->write_warning("{rematch->action} login for {rematch->user}");
```

## Iterate a collection

```pod
pod t = timer->new(60000);
res api := t->on_tick => network->http_get("https://api.example.com/items");

foreach item in api->items {
    t->on_tick => log->write_info("item: {item}");
};
```

## Route on a value

```pod
pod t = timer->new(10000);
res r := t->on_tick => network->http_get("https://api.example.com/status");

switch r->state {
    case "green"  { t->on_tick => log->write_info("all good"); }
    case "yellow" { t->on_tick => log->write_warning("degraded"); }
    case "red"    { t->on_tick => log->write_error("outage"); }
    default       { t->on_tick => log->write_warning("unknown: {r->state}"); }
};
```

## Contain failures

```pod
pod t = timer->new(30000);

try {
    t->on_tick => network->http_get("https://flaky.example.com/");
} on_error {
    t->on_tick => log->write_error("call failed: {error}");
};
```

## Environment and shell values

```pod
var kernel = "$(uname -r)";
global var deploy_env = "${DEPLOY_ENV}";

pod t = timer->new(60000);
t->on_tick => log->write_info("env={deploy_env} kernel={kernel} host=$(hostname -s)");
```

## Persist a result across events

```pod
pod t = timer->new(1000);
res session := persist t->on_tick => network->http_post("https://api.example.com/session", "{}");

t->on_tick => log->write_info("session still: {session->status_code}");
```

## Carry a value between bindings on the same event

The chain store lives exactly as long as one event, so nothing leaks into the next one.

```pod
pod t = timer->new(1000);

res host := t->on_tick => shell->exec("hostname -s");
t->on_tick => self->set(key: "host", value: "{host->stdout}");

t->on_tick where self_chain->host != ""
    => log->write_info("[{self->event_trace_id}] host is {self->chain[host]}");
```

## Count events for the life of a pod

Each pod has its own pod store, so two pods running the same binding keep separate counters.

```pod
pod a = timer->new(1000);
pod b = timer->new(5000);

a->on_tick => self->incr(key: "runs", scope: "pod");
b->on_tick => self->incr(key: "runs", scope: "pod");

a->on_tick => log->write_info("a run #{self->pod[runs]}");
b->on_tick => log->write_info("b run #{self->pod[runs]}");
```

## Tag every line of one event chain with a trace id

```pod
pod t = timer->new(1000);

t->on_tick => log->write_info("[{self->event_trace_id}] start");
res page := t->on_tick => network->http_get("https://example.com/");
t->on_tick => log->write_info("[{self->event_trace_id}] status {self->last[status_code]} after {self->elapsed_ms}ms");
```

## Match events by pattern

```pod
pod t = timer->new(1000);

t->on_*          => log->write_debug("any timer event");
t->/on_(tick|x)/ => log->write_debug("tick or x");
```

Use this to reach event names that collide with reserved keywords:

```pod
pod chat = ai_chat->new();
chat->/on_error/ => log->write_error("ai call failed");
```

## Inline shell and C handlers

```pod
pod t = timer->new(2000);

t->on_tick => bash {
    echo "tick at $(date +%T)"
};

t->on_tick => crispy {
    printf("tick from C\n");
};
```

## Reusable function

```pod
pod t = timer->new(1000);

fn report(subject, detail) {
    t->on_tick => log->write_info("{subject}: {detail}");
}

report("deploy", "finished");
```

## Same DSL inside a YAML config

```yaml
engine:
  log_level: info

modules:
  network:
    enabled: true

pods: |
  pod checker = timer->new(30000);
  res health := checker->on_tick => network->http_get("https://example.com/health");
  checker->on_tick where health->status_code != "200"
      => log->write_error("unhealthy: {health->status_code}");
```

Validate the YAML the same way — the `pods:` block is parsed:

```bash
podomation validate config.yaml
```
