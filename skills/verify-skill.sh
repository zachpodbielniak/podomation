#!/usr/bin/env bash
#
# verify-skill.sh - Validate every DSL snippet embedded in the podomation-dsl skill
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This file is part of podomation.
#
# Markdown fenced blocks are checked by their info string:
#
#   ```pod        the snippet MUST pass `podomation validate`
#   ```pod-bad    the snippet MUST fail `podomation validate`
#
# Any other fence (bash, yaml, text, bare) is ignored. This keeps the skill's
# documentation honest: a snippet that stops parsing breaks the build.

set -o errexit
set -o nounset
set -o pipefail

SKILL_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/podomation-dsl"
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

TOTAL=0
FAILED=0

usage () {
    cat <<'EOF'
Usage: verify-skill.sh [-h|--help] [--license]

Validate every ```pod / ```pod-bad snippet in the podomation-dsl skill against
the real podomation parser.

Uses ./build/release/podomation when present, otherwise the podomation on PATH.

Examples:
  ./skills/verify-skill.sh          # check all snippets
  make verify-skill                 # same, via the build system
EOF
}

show_license () {
    cat <<'EOF'
podomation - event-driven automation engine
Copyright (C) 2026

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU Affero General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option) any
later version. See <https://www.gnu.org/licenses/>.
EOF
}

# Resolve the podomation binary and any module-path argument it needs.
# Prefers the build tree so the skill is checked against the working copy.
resolve_binary () {
    if [[ -x "${REPO_DIR}/build/release/podomation" ]]
    then
        POD_BIN="${REPO_DIR}/build/release/podomation"
        POD_ARGS=(-M "${REPO_DIR}/build/release/modules")
    elif [[ -x "${REPO_DIR}/build/debug/podomation" ]]
    then
        POD_BIN="${REPO_DIR}/build/debug/podomation"
        POD_ARGS=(-M "${REPO_DIR}/build/debug/modules")
    elif command -v podomation >/dev/null 2>&1
    then
        POD_BIN="$(command -v podomation)"
        POD_ARGS=()
    else
        echo "verify-skill: no podomation binary found (build it, or install it)" >&2
        exit 1
    fi
}

# Walk one markdown file, collecting `pod` / `pod-bad` fenced blocks and
# handing each to check_block(). Kept in bash so snippet bodies survive
# verbatim — no encoding round-trip.
scan_file () {
    local file="$1"
    local -a lines=()
    local line
    local lineno=0
    local in_block=0
    local kind=""
    local start=0
    local body=""
    local tag

    # Slurp first: check_block() writes temp files, and keeping the loop off
    # a live redirect keeps the read and write paths independent.
    mapfile -t lines < "$file"

    for line in "${lines[@]}"
    do
        lineno=$((lineno + 1))

        if [[ "$line" == '```'* ]]
        then
            if [[ $in_block -eq 1 ]]
            then
                check_block "$file" "$start" "$kind" "$body"
                in_block=0
                body=""
                continue
            fi

            tag="${line#'```'}"
            tag="${tag%"${tag##*[![:space:]]}"}"

            if [[ "$tag" == "pod" || "$tag" == "pod-bad" ]]
            then
                in_block=1
                kind="$tag"
                start=$lineno
                body=""
            fi
            continue
        fi

        if [[ $in_block -eq 1 ]]
        then
            body+="${line}"$'\n'
        fi
    done
}

# Validate one snippet; report pass/fail against its expected outcome.
check_block () {
    local file="$1"
    local line="$2"
    local kind="$3"
    local body="$4"
    local tmp
    local out
    local rc

    tmp="$(mktemp --suffix=.pod)"
    printf '%s' "$body" > "$tmp"

    set +o errexit
    out="$("$POD_BIN" validate "$tmp" "${POD_ARGS[@]}" 2>&1)"
    rc=$?
    set -o errexit

    rm -f "$tmp"

    TOTAL=$((TOTAL + 1))

    if [[ "$kind" == "pod" ]]
    then
        if [[ $rc -eq 0 ]]
        then
            return 0
        fi
        FAILED=$((FAILED + 1))
        printf '  FAIL %s:%s — expected valid, got:\n' \
            "${file#"${REPO_DIR}"/}" "$line"
        printf '       %s\n' "$(grep -iE '^Error' <<<"$out" | head -1)"
        return 0
    fi

    # kind == pod-bad
    if [[ $rc -ne 0 ]]
    then
        if [[ $rc -ge 128 ]]
        then
            printf '  WARN %s:%s — expected a clean error, got signal %d\n' \
                "${file#"${REPO_DIR}"/}" "$line" "$((rc - 128))"
        fi
        return 0
    fi

    FAILED=$((FAILED + 1))
    printf '  FAIL %s:%s — expected invalid, but it validated\n' \
        "${file#"${REPO_DIR}"/}" "$line"
}

# Walk every markdown file in the skill and check its snippets.
verify_all () {
    local file

    while IFS= read -r file
    do
        scan_file "$file"
    done < <(find "$SKILL_DIR" -type f -name '*.md' | sort)
}

main () {
    if [[ $# -gt 0 ]]
    then
        case "$1" in
            -h|--help) usage; exit 0 ;;
            --license) show_license; exit 0 ;;
            *) echo "verify-skill: unknown option '$1'" >&2; usage >&2; exit 1 ;;
        esac
    fi

    resolve_binary

    echo "Verifying skill DSL snippets with ${POD_BIN}"
    verify_all

    echo ""
    if [[ $FAILED -eq 0 ]]
    then
        echo "All ${TOTAL} snippet(s) behaved as documented."
        exit 0
    fi

    echo "${FAILED} of ${TOTAL} snippet(s) did not behave as documented."
    exit 1
}

main "$@"
