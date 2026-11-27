# MeshVault

A native Omarchy desktop app for browsing, viewing, and sending your 3D print
files (STL, 3MF, OBJ). One binary, Qt 6 Quick + Quick 3D, installed as an
Arch package. No web server, no external accounts — everything stays local.

## What it does

MeshVault scans folders you configure, indexes every mesh file it finds, and
lets you browse, inspect, and send them to OrcaSlicer, FreeCAD, or Layerling
from a single dark-themed window that follows Omarchy's accent color and
rounding.

- **Library pane**: search, view selector (All / Favorites / Recent /
  Duplicates / Needs attention / categories), file list with thumbnails,
  dimensions, triangle count, and health warnings.
- **3D viewer**: orbit/pan/zoom, wireframe toggle, grid floor, axis gizmo,
  dimensions, volume, manifold check.
- **Info panel**: metadata, category, tags, send-to buttons, favorite.
- **Headless CLI**: `meshvault info/scan/list --json` for agents and scripts.

## Install

Build and install as an Arch package (places the binary, `.desktop`, and icon
so MeshVault appears in the Omarchy app launcher, `Super + Space`):

```
cd ~/Work/meshvault
./bin/install
```

Or just build and run without installing:

```
./bin/build
./build/meshvault
```

Pass a mesh file to open it directly:

```
./build/meshvault some-model.stl
```

## Shortcuts

| Key | Action |
|-----|--------|
| `?` | Show this help |
| `Q` / `Ctrl+Q` | Quit |
| `/` | Focus search |
| `Esc` | Clear search / deselect |
| `↑ ↓` / `J K` | Select previous / next |
| `Enter` / `Space` | Open selected in viewer |
| `Z` | Reset camera view |
| `W` | Toggle wireframe |
| `G` | Toggle grid |
| `I` | Toggle info panel |
| `F` | Toggle favorite |
| `R` | Rescan library |
| `O` | Send to OrcaSlicer |

Letter shortcuts are disabled while typing in the search field.

## CLI usage

Run without a display (`QT_QPA_PLATFORM=offscreen`) so agents and scripts can
drive it:

```
meshvault info some-model.stl [--json]
meshvault scan [dir...] [--json]
meshvault list [query] [--json]
meshvault skill install
```

- `info` prints mesh statistics (triangles, volume, manifold, dimensions).
- `scan` indexes configured directories (default: `~/Downloads`, `~/Documents`,
  `~/Projects`, `~/Work`).
- `list` prints the indexed library, optionally filtered by a query.
- `skill install` writes the bundled agent skill to
  `~/.claude/skills/meshvault/SKILL.md`.

## Screenshot

![MeshVault window](docs/screenshot.png) <!-- Claude will add a real screenshot -->
