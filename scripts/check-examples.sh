#!/usr/bin/env bash
#
# check-examples.sh - validate every shipped example against the real parser.
#
# SPDX-License-Identifier: AGPL-3.0-or-later
# Copyright (C) 2026 Zach Podbielniak
#
# The examples are the first thing anyone copies from, so a broken one is a
# bug. This runs `podomation validate` over every .pod and .yaml under
# data/examples/ and fails if any of them do not parse.
#
# Note that `validate` checks syntax, module existence and ->config() property
# names. It does NOT check handler function names, event names or argument
# counts -- those only fail at runtime. Passing here means the syntax is sound,
# not that the example does what its comments claim.
#
# Examples are validated with data/examples/ as the working directory so that
# relative include paths inside them (crispy include "crispy-handler.c", etc.)
# resolve the way the file header tells the reader to run it.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EXAMPLES_DIR="${REPO_ROOT}/data/examples"

usage () {
    cat <<'EOF'
Usage: check-examples.sh [OPTIONS]

Validate every example under data/examples/ against the podomation parser.

Options:
  -b, --binary PATH    podomation binary to use
                       (default: build/release, falling back to build/debug)
  -m, --modules PATH   module directory to load
                       (default: alongside the chosen binary)
  -v, --verbose        print a line per file, not just failures
  -h, --help           show this help
      --license        show license information

Examples:
  check-examples.sh
  check-examples.sh --verbose
  check-examples.sh -b ./build/debug/podomation -m ./build/debug/modules
EOF
}

show_license () {
    cat <<'EOF'
check-examples.sh -- part of podomation
Copyright (C) 2026 Zach Podbielniak

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU Affero General Public License as published by the Free
Software Foundation, either version 3 of the License, or (at your option) any
later version. See <https://www.gnu.org/licenses/> for details.
EOF
}

main () {
    local binary=""
    local modules=""
    local verbose=0

    # Parse arguments.
    while [[ $# -gt 0 ]]
    do
        case "${1}" in
            -b|--binary)  binary="${2:?--binary requires a path}"; shift 2 ;;
            -m|--modules) modules="${2:?--modules requires a path}"; shift 2 ;;
            -v|--verbose) verbose=1; shift ;;
            -h|--help)    usage; exit 0 ;;
            --license)    show_license; exit 0 ;;
            *)            echo "unknown option: ${1}" >&2; usage >&2; exit 1 ;;
        esac
    done

    # Locate the binary: an explicit one wins, then release, then debug.
    if [[ -z "${binary}" ]]
    then
        if [[ -x "${REPO_ROOT}/build/release/podomation" ]]
        then
            binary="${REPO_ROOT}/build/release/podomation"
        elif [[ -x "${REPO_ROOT}/build/debug/podomation" ]]
        then
            binary="${REPO_ROOT}/build/debug/podomation"
        else
            echo "error: no podomation binary found; run 'make' first" >&2
            exit 1
        fi
    fi

    if [[ ! -x "${binary}" ]]
    then
        echo "error: not executable: ${binary}" >&2
        exit 1
    fi

    binary="$(cd "$(dirname "${binary}")" && pwd)/$(basename "${binary}")"

    # Modules live next to the binary unless told otherwise.
    if [[ -z "${modules}" ]]
    then
        modules="$(dirname "${binary}")/modules"
    fi
    modules="$(cd "${modules}" && pwd)"

    if [[ ! -d "${EXAMPLES_DIR}" ]]
    then
        echo "error: missing examples directory: ${EXAMPLES_DIR}" >&2
        exit 1
    fi

    # Validate from inside data/examples so relative includes resolve.
    cd "${EXAMPLES_DIR}"

    local -a files=()
    mapfile -t files < <(find . -type f \( -name '*.pod' -o -name '*.yaml' \) | sort)

    if [[ ${#files[@]} -eq 0 ]]
    then
        echo "error: no examples found under ${EXAMPLES_DIR}" >&2
        exit 1
    fi

    local passed=0
    local -a failed=()
    local file output

    for file in "${files[@]}"
    do
        if output="$("${binary}" validate "${file}" -M "${modules}" 2>&1)"
        then
            passed=$((passed + 1))
            [[ ${verbose} -eq 1 ]] && printf 'ok   %s\n' "${file#./}"
        else
            failed+=("${file#./}")
            printf 'FAIL %s\n' "${file#./}" >&2
            # Surface just the parser's complaint, not the whole banner.
            printf '     %s\n' "$(grep -iE '^(Error|error:)' <<<"${output}" | head -1)" >&2
        fi
    done

    if [[ ${#failed[@]} -gt 0 ]]
    then
        printf '\n%d/%d examples validate, %d failed\n' \
            "${passed}" "${#files[@]}" "${#failed[@]}" >&2
        exit 1
    fi

    printf '%d/%d examples validate\n' "${passed}" "${#files[@]}"
}

main "$@"
