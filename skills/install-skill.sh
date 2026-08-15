#!/usr/bin/env bash
#
# install-skill.sh - Install the podomation-dsl agent skill for detected AI coding tools
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This file is part of podomation.
#
# Installs at the USER level only — never into a project. Each target is a
# symlink to the skill directory in this repository, so `git pull` updates
# every harness at once.
#
# Detected harnesses and their user-level skill directories:
#
#   Claude Code / Claude Desktop  ${CLAUDE_CONFIG_DIR:-~/.claude}/skills/
#   OpenCode                      ${XDG_CONFIG_HOME:-~/.config}/opencode/skills/
#   Generic agents (AGENTS.md)    ~/.agents/skills/
#
# A harness counts as present when its config directory exists or its binary
# is on PATH. Nothing is created for a harness you do not use.

set -o errexit
set -o nounset
set -o pipefail

SKILL_NAME="podomation-dsl"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SKILL_SRC="${SCRIPT_DIR}/${SKILL_NAME}"

XDG_CONFIG="${XDG_CONFIG_HOME:-${HOME}/.config}"
CLAUDE_DIR="${CLAUDE_CONFIG_DIR:-${HOME}/.claude}"

MODE="install"
DRY_RUN=0
FORCE=0

usage () {
    cat <<EOF
Usage: install-skill.sh [OPTIONS]

Install the ${SKILL_NAME} agent skill for every AI coding tool detected on this
machine. Installs at the user level as symlinks into this repository.

Options:
  -n, --dry-run     Show what would happen, change nothing
  -l, --list        List detected harnesses and current install status
  -u, --uninstall   Remove the skill from every detected harness
  -f, --force       Replace an existing non-symlink target
  -h, --help        Show this help
      --license     Show license (AGPLv3)

Examples:
  ./skills/install-skill.sh              # install everywhere it is wanted
  ./skills/install-skill.sh --dry-run    # preview first
  ./skills/install-skill.sh --list       # what is detected, what is installed
  ./skills/install-skill.sh --uninstall  # remove it again
  make install-skill                     # same as the plain install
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

# Harness table: "id|label|detect|skills_dir"
#
# detect is either a directory that must exist or a `cmd:NAME` probe against
# PATH. Claude Code and Claude Desktop share one directory, so they share one
# row rather than installing the same skill twice.
harness_table () {
    cat <<EOF
claude|Claude Code / Claude Desktop|${CLAUDE_DIR}|${CLAUDE_DIR}/skills
opencode|OpenCode|${XDG_CONFIG}/opencode|${XDG_CONFIG}/opencode/skills
opencode-bin|OpenCode (PATH)|cmd:opencode|${XDG_CONFIG}/opencode/skills
agents|Generic agent skills|${HOME}/.agents|${HOME}/.agents/skills
EOF
}

# True when the harness's marker directory exists or its binary is on PATH.
harness_present () {
    local detect="$1"

    if [[ "$detect" == cmd:* ]]
    then
        command -v "${detect#cmd:}" >/dev/null 2>&1
        return $?
    fi

    [[ -d "$detect" ]]
}

# Emit "label|skills_dir" for each detected harness, de-duplicated by
# skills_dir so a tool found twice is only installed once.
detected_harnesses () {
    local id
    local label
    local detect
    local dir
    local -A seen=()

    while IFS='|' read -r id label detect dir
    do
        [[ -n "$id" ]] || continue
        harness_present "$detect" || continue
        [[ -n "${seen[$dir]:-}" ]] && continue
        seen["$dir"]=1
        printf '%s|%s\n' "$label" "$dir"
    done < <(harness_table)
}

# Report the current state of one target: missing, ours, foreign symlink,
# or a real directory in the way.
target_state () {
    local dst="$1"

    if [[ -L "$dst" ]]
    then
        if [[ "$(readlink -f "$dst")" == "$(readlink -f "$SKILL_SRC")" ]]
        then
            echo "linked"
        else
            echo "other-link"
        fi
        return
    fi

    if [[ -e "$dst" ]]
    then
        echo "occupied"
        return
    fi

    echo "absent"
}

do_install () {
    local label="$1"
    local dir="$2"
    local dst="${dir}/${SKILL_NAME}"
    local state

    state="$(target_state "$dst")"

    if [[ "$state" == "linked" ]]
    then
        printf '  %-30s already installed\n' "$label"
        return 0
    fi

    if [[ "$state" == "occupied" && $FORCE -eq 0 ]]
    then
        printf '  %-30s SKIPPED — %s exists and is not a symlink (use --force)\n' \
            "$label" "$dst"
        return 0
    fi

    if [[ $DRY_RUN -eq 1 ]]
    then
        printf '  %-30s would link %s -> %s\n' "$label" "$dst" "$SKILL_SRC"
        return 0
    fi

    mkdir -p "$dir"
    rm -rf "$dst"
    ln -s "$SKILL_SRC" "$dst"
    printf '  %-30s installed  %s\n' "$label" "$dst"
}

do_uninstall () {
    local label="$1"
    local dir="$2"
    local dst="${dir}/${SKILL_NAME}"
    local state

    state="$(target_state "$dst")"

    case "$state" in
        absent)
            printf '  %-30s not installed\n' "$label"
            ;;
        linked)
            if [[ $DRY_RUN -eq 1 ]]
            then
                printf '  %-30s would remove %s\n' "$label" "$dst"
            else
                rm -f "$dst"
                printf '  %-30s removed    %s\n' "$label" "$dst"
            fi
            ;;
        other-link)
            printf '  %-30s SKIPPED — %s points elsewhere\n' "$label" "$dst"
            ;;
        occupied)
            printf '  %-30s SKIPPED — %s is a real directory\n' "$label" "$dst"
            ;;
    esac
}

do_list () {
    local label
    local dir
    local state
    local found=0

    printf 'Skill source: %s\n\n' "$SKILL_SRC"
    printf '%-30s %-12s %s\n' "HARNESS" "STATUS" "PATH"
    printf '%-30s %-12s %s\n' "-------" "------" "----"

    while IFS='|' read -r label dir
    do
        [[ -n "$label" ]] || continue
        found=1
        state="$(target_state "${dir}/${SKILL_NAME}")"
        printf '%-30s %-12s %s\n' "$label" "$state" "${dir}/${SKILL_NAME}"
    done < <(detected_harnesses)

    if [[ $found -eq 0 ]]
    then
        echo "(no supported agent harness detected)"
    fi
}

main () {
    while [[ $# -gt 0 ]]
    do
        case "$1" in
            -n|--dry-run)   DRY_RUN=1 ;;
            -f|--force)     FORCE=1 ;;
            -l|--list)      MODE="list" ;;
            -u|--uninstall) MODE="uninstall" ;;
            -h|--help)      usage; exit 0 ;;
            --license)      show_license; exit 0 ;;
            *)
                echo "install-skill: unknown option '$1'" >&2
                usage >&2
                exit 1
                ;;
        esac
        shift
    done

    if [[ ! -f "${SKILL_SRC}/SKILL.md" ]]
    then
        echo "install-skill: no SKILL.md at ${SKILL_SRC}" >&2
        exit 1
    fi

    if [[ "$MODE" == "list" ]]
    then
        do_list
        exit 0
    fi

    local label
    local dir
    local count=0
    local action="Installing"

    [[ "$MODE" == "uninstall" ]] && action="Removing"
    [[ $DRY_RUN -eq 1 ]] && action="${action} (dry run)"

    printf '%s %s from %s\n\n' "$action" "$SKILL_NAME" "$SKILL_SRC"

    while IFS='|' read -r label dir
    do
        [[ -n "$label" ]] || continue
        count=$((count + 1))
        if [[ "$MODE" == "uninstall" ]]
        then
            do_uninstall "$label" "$dir"
        else
            do_install "$label" "$dir"
        fi
    done < <(detected_harnesses)

    echo ""

    if [[ $count -eq 0 ]]
    then
        cat <<EOF
No supported agent harness detected.

Looked for:
  ${CLAUDE_DIR}                  (Claude Code / Claude Desktop)
  ${XDG_CONFIG}/opencode         (OpenCode)
  ${HOME}/.agents                (generic agent skills)

Create the directory for the tool you use, then re-run. To place it somewhere
else by hand:

  ln -s ${SKILL_SRC} /path/to/skills/${SKILL_NAME}
EOF
        exit 0
    fi

    if [[ "$MODE" == "install" && $DRY_RUN -eq 0 ]]
    then
        cat <<EOF
Done. Start a new agent session and the skill will be picked up.
In Claude Code and OpenCode you can also invoke it directly: /${SKILL_NAME}
EOF
    fi
}

main "$@"
