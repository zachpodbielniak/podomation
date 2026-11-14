#!/usr/bin/env bash
#
# check-http-redirects.sh - Every outbound request says whether it
#                           carries a credential
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This file is part of libpodomation.
#
# libsoup follows a 3xx by default and copies the request headers onto
# the redirected message, so a module's PRIVATE-TOKEN, X-Vault-Token or
# X-Gotify-Key went wherever a Location header pointed.  The fix is
# core/pod-http.h: pod_http_message_new() takes a PodHttpCredentials and
# sets SOUP_MESSAGE_NO_REDIRECT before a header can be added.
#
# That only holds while nobody builds a message any other way, and no
# unit test can see a call site that drifted back to soup_message_new().
# So the rule is checked instead of remembered.
#
# Allowed: src/core/pod-http.c, which is the wrapper, and the registry
# client, which marks every message NO_REDIRECT in registry_send() and
# follows same-origin hops itself (modules/registry/pod-registry-client.c,
# registry_fetch()).
#
# Usage: tools/check-http-redirects.sh

set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
bad=0

#
# Comments are stripped first, for the reason check-source-helpers.sh
# gives: otherwise the paragraph explaining the rule is a violation.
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
# Every libsoup constructor that makes a client request.
#
banned='\bsoup_message_new(_from_uri|_from_multipart|_from_encoded_form|_options_ping)?[[:space:]]*\('

allowed=(
    "src/core/pod-http.c"
    "modules/registry/pod-registry-client.c"
)

is_allowed () {
    local rel="${1}"
    local entry

    for entry in "${allowed[@]}"
    do
        if [[ "${rel}" == "${entry}" ]]
        then
            return 0
        fi
    done

    return 1
}

while IFS= read -r file
do
    rel="${file#"${root}/"}"

    if is_allowed "${rel}"
    then
        continue
    fi

    hits=$(strip_comments "${file}" \
        | grep -nE "${banned}" \
        || true)

    if [[ -n "${hits}" ]]
    then
        printf 'http-redirects: %s\n' "${rel}" >&2
        printf '%s\n' "${hits}" | sed 's/^/http-redirects:   /' >&2
        bad=1
    fi
done < <(find "${root}/src" "${root}/modules" \
              \( -name '*.c' -o -name '*.h' \) | sort)

if [[ "${bad}" -ne 0 ]]
then
    cat >&2 <<'EOF'
http-redirects: FAILED
http-redirects: Build requests with core/pod-http.h:
http-redirects:   pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS)
http-redirects: (or POD_HTTP_NO_CREDENTIALS when nothing in the request --
http-redirects: header, body or URL -- is secret), and read the answer
http-redirects: with pod_http_send_and_read() / _finish(), or call
http-redirects: pod_http_check_redirect() after a streaming send or a
http-redirects: WebSocket handshake.  A credentialed request then never
http-redirects: follows a redirect, and a refused one is an error.
EOF
    exit 1
fi

echo "http-redirects: OK (every request declares whether it carries a credential)"
