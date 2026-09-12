#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Copyright (C) 2026 Zach Podbielniak
# Exercise the real Makefile runners with hostile inherited credentials.
set -euo pipefail

case "${1-}" in
    -h|--help)
        printf '%s\n' 'Usage: tools/check-test-environment.sh [--help|--license]' \
            'Check test builds and runners cannot inherit interactive SSH credentials.' \
            'Examples:' '  tools/check-test-environment.sh' '  make check-test-environment'
        exit 0 ;;
    --license)
        printf '%s\n' 'AGPL-3.0-or-later; https://www.gnu.org/licenses/agpl-3.0.html'
        exit 0 ;;
    '') ;;
    *) printf 'Unknown option: %s\n' "$1" >&2; exit 2 ;;
esac

repo_dir="$(CDPATH='' cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
probe_dir="$(mktemp -d)"
# Every file here was created by this check; never clean a shared directory.
trap 'rm -f "$probe_dir/askpass" "$probe_dir/probe" "$probe_dir/probe.mk" "$probe_dir/prompted" "$probe_dir/observed" "$probe_dir/output"; rmdir "$probe_dir"' EXIT

cat > "$probe_dir/askpass" <<'PROBE'
#!/usr/bin/env bash
printf 'prompted\n' >> "$PROBE_DIR/prompted"
exit 1
PROBE
cat > "$probe_dir/probe" <<'PROBE'
#!/usr/bin/env bash
set -euo pipefail
# Calling the selected helper must refuse without reaching the inherited UI.
"$SSH_ASKPASS" 'fixture password' >/dev/null 2>&1 || :
"$GIT_ASKPASS" 'fixture password' >/dev/null 2>&1 || :
if [[ -e "$PROBE_DIR/prompted" ]]
then
    printf 'FAIL: inherited askpass helper executed\n' >&2
    exit 1
fi
[[ "$SSH_ASKPASS_REQUIRE" == never ]]
[[ -z "${SSH_AUTH_SOCK-}" && -z "${SSH_AGENT_PID-}" ]]
[[ "$GIT_TERMINAL_PROMPT" == 0 ]]
[[ "$GIT_SSH_COMMAND" == 'ssh -o BatchMode=yes' ]]
if [[ "${1-}" != build ]]
then
    if [[ "$PROBE_TARGET" == test-integration ]]
    then
        [[ "${POD_TEST_INTEGRATION-}" == 1 ]]
    fi
    if [[ "$PROBE_TARGET" == test-verbose ]]
    then
        [[ "${G_TEST_VERBOSE-}" == 1 ]]
    fi
fi
printf '%s\n' "${1-run}" >> "$PROBE_DIR/observed"
PROBE
chmod +x "$probe_dir/askpass" "$probe_dir/probe"
cat > "$probe_dir/probe.mk" <<'PROBE'
.PHONY: credential-probe-build
test test-verbose test-integration: credential-probe-build
credential-probe-build:
	@"$(PROBE_DIR)/probe" build
PROBE

for target in test tests test-verbose test-integration
do
    : > "$probe_dir/observed"
    # Skip only the checks themselves, preventing recursive self-invocation.
    # Both the test executable and an actual build prerequisite inspect env.
    if ! env MAKEFLAGS= MFLAGS= MAKEOVERRIDES= \
        PROBE_DIR="$probe_dir" PROBE_TARGET="$target" \
        SSH_ASKPASS="$probe_dir/askpass" GIT_ASKPASS="$probe_dir/askpass" \
        SSH_ASKPASS_REQUIRE=force SSH_AUTH_SOCK="$probe_dir/agent" \
        SSH_AGENT_PID=123 GIT_TERMINAL_PROMPT=1 GIT_SSH_COMMAND='ssh -o BatchMode=no' \
        timeout 30s make -C "$repo_dir" --no-print-directory -s \
        -f Makefile -f "$probe_dir/probe.mk" \
        -o check-source-helpers -o check-test-environment \
        "$target" TEST_BINARIES="$probe_dir/probe" > "$probe_dir/output" 2>&1
    then
        cat "$probe_dir/output" >&2
        exit 1
    fi
    [[ "$(sort "$probe_dir/observed")" == $'build\nrun' ]]
    printf 'PASS: %s build and runner reject inherited credentials\n' "$target"
done
