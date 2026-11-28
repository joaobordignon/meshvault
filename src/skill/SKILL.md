---
name: meshvault
description: >
  Inspect, scan, search, and open local 3D mesh files (STL, 3MF, OBJ) using the
  meshvault CLI and desktop app. Use when asked to inspect mesh dimensions,
  triangle count, volume, manifold status, health warnings, or search the user's
  local 3D print library.
---

# MeshVault CLI Skill

`meshvault` indexes and inspects 3D print files (`stl`, `3mf`, `obj`) locally.
All headless commands run without a display and support `--json` for structured
output.

## Commands

### Inspect a single mesh file
```sh
meshvault info <file> [--json]
```
Returns bounding box dimensions (mm), triangle count, volume ($\text{mm}^3$),
manifold check, inferred category/tags, and health flags (`empty or unreadable`,
`high triangle count`, `tiny volume`, `non-manifold edges`, `maybe inches`,
`maybe metres`, `too large to inspect`).

### Scan directories and update the library index
```sh
meshvault scan [dir...] [--json]
```
Scans configured directories (plus any directories passed on the command line),
persists the updated index to `~/.local/share/meshvault/library.json`, and
prints the indexed entries.

### Search or list the indexed library
```sh
meshvault list [query] [--json]
```
- Pass free-text terms (e.g. `meshvault list bracket gear --json`) to match
  against filename, category, tags, and path.
- Pass a smart view name (`:favorites`, `:recent`, `:duplicates`, `:unhealthy`)
  to filter by smart view.

### Open in the desktop 3D viewer
```sh
meshvault open [file]
```
Launches the native MeshVault window (optionally focused on `file`).

### Plan and perform file operations

```sh
meshvault plan [--json]
meshvault export <file.3mf> [-o dir] [--trash-source] [--json]
meshvault trash <file>... [--json]
meshvault trash list [--json]
meshvault restore <id>... [--json]
meshvault purge [--days N] [--dry-run] [--json]
meshvault undo [--json]
```

`plan` previews cleanup from the current index. Use the desktop Cleanup view
to approve and apply selected changes. Export writes one verified binary STL
per 3MF build item, preserving plate orientation. `--trash-source` moves the
source to MeshVault's trash after verification. The managed root and configured
import directories define where file operations are permitted.

Use `trash list --json` to obtain the IDs for `restore`. Trash stays in
MeshVault's own store. `purge --dry-run` lists the items eligible for permanent
removal. The default retention is 10 days. `undo` reverses the last recorded
file-operation batch.

### Review AI names, tags and categories

```sh
meshvault ai status --json
meshvault ai key
meshvault ai key --remove
meshvault tag <file>... --json
meshvault tag --untagged --limit 10 --json
meshvault tag --untagged --limit 10 --apply --json
```

`ai key` reads the key from standard input without terminal echo. Use a
trusted prompt or secure input stream and keep the key out of command arguments.
Status reports only whether a key is available. By default, tagging previews
suggestions and sends a thumbnail and descriptive file context to NVIDIA.
`--apply` stores accepted tags and categories and creates one undo batch for
renames and moves. Index-only files can receive metadata. Use the desktop
review screen when you need to edit or accept individual suggestions.
