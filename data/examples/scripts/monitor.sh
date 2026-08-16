#!/usr/bin/env bash
#
# monitor.sh - Example bash event source for podomation
#
# Loaded with:  bash source "scripts/monitor.sh" as name;
#
# A source script runs continuously and emits one event per line on
# stdout. The line format is:
#
#     EVENT <event_name> <key>=<value> [<key>=<value> ...]
#
# SPDX-License-Identifier: AGPL-3.0-or-later

set -o errexit
set -o nounset
set -o pipefail

INTERVAL="${POD_INTERVAL:-10}"

while true
do
    load="$(cut -d ' ' -f1 /proc/loadavg)"
    printf 'EVENT on_sample load=%s host=%s\n' "$load" "$(hostname -s)"

    sleep "$INTERVAL"
done
