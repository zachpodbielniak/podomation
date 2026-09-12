#!/usr/bin/env bash
#
# check-source-helpers.sh - No source may be attached to the default context
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This file is part of libpodomation.
#
# g_timeout_add(), g_idle_add(), g_io_add_watch(), g_unix_fd_add() and
# g_unix_signal_add() all attach to the *global default* main context,
# and so does g_source_attach(src, NULL).  A pushed thread-default does
# not change any of them -- it changes g_task_new() and the *_async()
# family and nothing else.
#
# Podomation is embedded: libreclaw and clawtilla drive their own loop,
# and pod_engine_get_main_context() hands a module the context the
# application pushed.  Under that arrangement every one of those calls
# lands on a loop nobody runs.  Nothing logs, nothing fails: the poll
# does not poll, the reconnect does not reconnect, libvirt's socket is
# never read, and the module reports itself as running throughout.
#
# g_source_remove() is the other half.  It searches the global default
# only, so an id from a private context either criticals or destroys an
# unrelated source that happens to hold the same small integer -- both
# contexts number from 1.
#
# No unit test can see a call site that drifted back, so the rule is
# checked instead of remembered.
#
# Usage: tools/check-source-helpers.sh

set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
bad=0

#
# Comments are stripped first.  A grep-based check that does not is a
# check that reports a violation for the paragraph explaining the rule --
# which is what most of the matches in this tree now are, including the
# header of this very script.  Only `/*  */`, because gnu89 is the
# standard here and that is the only comment form the codebase uses.
#
strip_comments () {
    awk '
    {
        line = $0
        out = ""

        while (length(line) > 0) {
            if (incomment) {
                p = index(line, "*/")
                if (p == 0) { line = "" }
                else { incomment = 0; line = substr(line, p + 2) }
            } else {
                p = index(line, "/*")
                if (p == 0) { out = out line; line = "" }
                else {
                    out = out substr(line, 1, p - 1)
                    incomment = 1
                    line = substr(line, p + 2)
                }
            }
        }

        print out
    }' "$@"
}

#
# The banned spellings.  Every one of them takes the global default and
# offers no way to say otherwise.
#
banned='\bg_(timeout_add(_seconds)?(_full)?|idle_add(_full|_once)?|source_remove|io_add_watch(_full)?|unix_fd_add(_full)?|unix_signal_add(_full)?)[[:space:]]*\('

#
# g_source_attach(source, NULL) is the same defect written out longhand:
# NULL is the global default, not the thread-default.  Checked against
# GLib 2.88.3 rather than assumed, because the opposite was asserted in
# two comments here before anybody ran it.
#
attach_null='\bg_source_attach[[:space:]]*\([^,]*,[[:space:]]*NULL[[:space:]]*\)'

while IFS= read -r file
do
    hits=$(strip_comments "${file}" \
        | grep -nE "${banned}|${attach_null}" \
        || true)

    if [ -n "${hits}" ]
    then
        printf 'source-helpers: %s\n' "${file#"${root}/"}" >&2
        printf '%s\n' "${hits}" | sed 's/^/source-helpers:   /' >&2
        bad=1
    fi
done < <(find "${root}/src" "${root}/modules" \
              \( -name '*.c' -o -name '*.h' \) | sort)

if [ "${bad}" -ne 0 ]
then
    cat >&2 <<'EOF'
source-helpers: FAILED
source-helpers: Use core/pod-source.h: pod_timeout_source_attach(),
source-helpers: _attach_seconds(), pod_idle_source_attach() to start a
source-helpers: source and pod_source_clear(&self->source) to stop one.
source-helpers: They take the context; hold the GSource, never the id.
source-helpers:
source-helpers: A source module is handed its context as start()'s
source-helpers: `context` argument; the engine's own is
source-helpers: pod_engine_get_main_context().  A handler, which is
source-helpers: given none, asks for g_main_context_get_thread_default()
source-helpers: by name -- passing NULL is the bug with a new spelling.
source-helpers:
source-helpers: Building a GSource by hand and attaching it with an
source-helpers: explicit context is fine; that is what the fd watches do.
EOF
    exit 1
fi

echo "source-helpers: OK (nothing attached to the global default by accident)"
