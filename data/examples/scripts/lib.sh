#!/usr/bin/env bash
#
# lib.sh - Example bash handler library for podomation
#
# Loaded with:  bash include "scripts/lib.sh";
#
# Every function defined here becomes callable from the DSL as
# bash->run_fn(function: "<name>"). Event data is exported into the
# environment as POD_<FIELD>, uppercased.
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Log a line with a timestamp, so handler output interleaves readably
# with the engine's own logging.
pod_log () {
    printf '[%s] %s\n' "$(date -Is)" "$*"
}

# Report basic host facts. Useful as a heartbeat handler.
report_host () {
    pod_log "host=$(hostname -s) kernel=$(uname -r) uptime=$(uptime -p)"
}

# Report the root filesystem's usage percentage.
report_disk () {
    local pct
    pct="$(df -P / | awk 'NR == 2 { gsub(/%/, "", $5); print $5 }')"
    pod_log "root filesystem at ${pct}%"
}
