# git — Local Git Repository Monitor and Handler

**Role:** Combined (Source + Handler)
**DSL name:** `git`

Local git repository module. As a source, it watches the `.git/` directory
using GFileMonitor and fires semantic events for commits, branch switches, tag
creation, stash operations, rebases, merges, and index changes. As a handler,
it drives git operations (status, add, commit, push, pull, checkout, etc.)
from DSL automation rules.

---

## Declaration

```
pod repo = git->new("/path/to/repo");
```

The constructor argument is the path to the repository root. Multiple
instances can watch different repositories simultaneously.

---

## Events (Source)

### `on_commit`

Fires when a new commit is detected (HEAD moved to a new hash).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `hash` | `s` | Full commit hash |
| `short_hash` | `s` | Abbreviated hash |
| `message` | `s` | Commit subject line |
| `author` | `s` | Author name and email (`Name <email>`) |
| `branch` | `s` | Current branch name or `(detached)` |
| `parent_count` | `u` | Number of parent commits |
| `timestamp` | `s` | Author timestamp in ISO 8601 format |
| `repo_path` | `s` | Path to the repository root |

### `on_branch_change`

Fires when HEAD switches to a different branch.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `old_branch` | `s` | Previous branch name |
| `new_branch` | `s` | New branch name |
| `repo_path` | `s` | Path to the repository root |

### `on_tag`

Fires when a new tag is created under `refs/tags/`.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `tag_name` | `s` | Tag name |
| `hash` | `s` | Current HEAD hash at time of tag creation |
| `repo_path` | `s` | Path to the repository root |

### `on_ref_update`

Fires when any ref under `refs/` changes (debounced).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `repo_path` | `s` | Path to the repository root |

### `on_index_change`

Fires when the staging area (`.git/index`) is modified.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `repo_path` | `s` | Path to the repository root |

### `on_stash`

Fires when `refs/stash` changes.

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `action` | `s` | `"push"` or `"pop"` |
| `repo_path` | `s` | Path to the repository root |

### `on_merge`

Fires alongside `on_commit` when the new commit has more than one parent.

**Event data:** Same as `on_commit`.

### `on_rebase`

Fires when a rebase is detected (`.git/rebase-merge` or `.git/rebase-apply`
exists).

**Event data:** `a{sv}`

| Key | Type | Description |
|-----|------|-------------|
| `repo_path` | `s` | Path to the repository root |

---

## Handler Actions

All handlers accept an optional `repo_path` string parameter that overrides
the instance repo path for that call. All handlers return `success` (boolean)
and `output` (string).

### `status`

Run `git status --porcelain`.

**Parameters:** none required

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `repo_path` | `s` | no | Override instance repo path |

### `log`

Run `git log --oneline -n {count}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `count` | `i` | no | Number of commits (default 20) |
| `repo_path` | `s` | no | Override instance repo path |

### `diff`

Run `git diff` or `git diff --staged`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `staged` | `b` | no | Show staged diff |
| `repo_path` | `s` | no | Override instance repo path |

### `add`

Run `git add {paths}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `paths` | `s` | no | Paths to stage (default `.`) |
| `repo_path` | `s` | no | Override instance repo path |

### `commit`

Run `git commit -m "{message}"`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `message` | `s` | **yes** | Commit message |
| `allow_empty` | `b` | no | Allow empty commit |
| `repo_path` | `s` | no | Override instance repo path |

### `checkout`

Run `git checkout {branch}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `branch` | `s` | **yes** | Branch to check out |
| `repo_path` | `s` | no | Override instance repo path |

### `create_branch`

Run `git checkout -b {branch} [{from}]`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `branch` | `s` | **yes** | New branch name |
| `from` | `s` | no | Starting point (commit, branch, or tag) |
| `repo_path` | `s` | no | Override instance repo path |

### `delete_branch`

Run `git branch -d {branch}` (or `-D` with `force`).

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `branch` | `s` | **yes** | Branch to delete |
| `force` | `b` | no | Use `-D` (force delete) |
| `repo_path` | `s` | no | Override instance repo path |

### `tag`

Create a lightweight or annotated tag.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | `s` | **yes** | Tag name |
| `commit` | `s` | no | Commit to tag (default HEAD) |
| `message` | `s` | no | Annotated tag message (creates `-a` tag) |
| `repo_path` | `s` | no | Override instance repo path |

### `delete_tag`

Run `git tag -d {name}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `name` | `s` | **yes** | Tag name to delete |
| `repo_path` | `s` | no | Override instance repo path |

### `stash`

Run `git stash push [-m {message}]`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `message` | `s` | no | Stash description message |
| `repo_path` | `s` | no | Override instance repo path |

### `stash_pop`

Run `git stash pop`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `repo_path` | `s` | no | Override instance repo path |

### `pull`

Run `git pull [{remote} [{branch}]]`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `remote` | `s` | no | Remote name (e.g. `origin`) |
| `branch` | `s` | no | Branch name |
| `repo_path` | `s` | no | Override instance repo path |

### `push`

Run `git push [{remote} [{branch}]] [--force-with-lease]`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `remote` | `s` | no | Remote name |
| `branch` | `s` | no | Branch name |
| `force` | `b` | no | Add `--force-with-lease` |
| `repo_path` | `s` | no | Override instance repo path |

### `fetch`

Run `git fetch [{remote}]`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `remote` | `s` | no | Remote name (default: all remotes) |
| `repo_path` | `s` | no | Override instance repo path |

### `merge`

Run `git merge [{--no-ff}] {branch}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `branch` | `s` | **yes** | Branch to merge |
| `no_ff` | `b` | no | Disable fast-forward (`--no-ff`) |
| `repo_path` | `s` | no | Override instance repo path |

### `rebase`

Run `git rebase {onto}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `onto` | `s` | **yes** | Branch or commit to rebase onto |
| `repo_path` | `s` | no | Override instance repo path |

### `reset`

Run `git reset {mode} {ref}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `ref` | `s` | **yes** | Commit ref to reset to |
| `mode` | `s` | no | `--soft`, `--mixed` (default), or `--hard` |
| `repo_path` | `s` | no | Override instance repo path |

### `cherry_pick`

Run `git cherry-pick {hash}`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `hash` | `s` | **yes** | Commit hash to cherry-pick |
| `repo_path` | `s` | no | Override instance repo path |

### `revert`

Run `git revert {hash} --no-edit`.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `hash` | `s` | **yes** | Commit hash to revert |
| `repo_path` | `s` | no | Override instance repo path |

### `run`

Run an arbitrary `git {args}` command in the repo.

| Key | Type | Required | Description |
|-----|------|----------|-------------|
| `args` | `s` | **yes** | Git subcommand and arguments |
| `repo_path` | `s` | no | Override instance repo path |

---

## Configuration

```yaml
modules:
  git:
    enabled: true
    poll_interval: 2000    # Debounce interval in ms (default 2000)
```

---

## Examples

```
pod repo = git->new("/home/user/project");

# Log all commits
repo->on_commit => log->write_info("commit {event->short_hash}: {event->message}");

# Log branch switches
repo->on_branch_change => log->write_info("branch: {event->old_branch} -> {event->new_branch}");

# Filter by branch
repo->on_commit where event->branch == "main" => webhook->post("https://ci.example.com/trigger");

# Feature branch commits
repo->on_commit where event->branch =~ "^feature/" => log->write_info("feature: {event->message}");

# Tag notifications
repo->on_tag => log->write_info("new tag: {event->tag_name} at {event->hash}");

# Merge and rebase detection
repo->on_merge => log->write_info("merge commit: {event->short_hash}");
repo->on_rebase => log->write_info("rebase in progress");

# Drive git operations from automation
timer->on_tick => git->status(repo_path: "/home/user/project");
repo->on_index_change => git->add(paths: ".") | git->commit(message: "auto-commit");
repo->on_commit where event->branch == "main" => git->push(remote: "origin", branch: "main");

# Arbitrary git commands
timer->on_tick => git->run(args: "gc --prune=now");
```

---

## Notes

- Rapid consecutive filesystem changes are coalesced via a debounce timer
  (default 2000 ms, configurable via `poll_interval`).
- `on_merge` fires alongside `on_commit` when the new commit has more than
  one parent.
- `on_rebase` is detected by the presence of `.git/rebase-merge` or
  `.git/rebase-apply` directories.
- Detached HEAD is reported as `(detached)` for branch names.
- Requires `git` to be installed and available in PATH.
- Handler commands run synchronously via `g_spawn_command_line_sync`.
