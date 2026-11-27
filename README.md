# MeshVault

![MeshVault showing a gear from the library](docs/screenshot.png)

A native Omarchy desktop app for browsing, viewing, and sending your 3D print
files (STL, 3MF, OBJ). One binary, Qt 6 Quick + Quick 3D, installed as an
Arch package. No web server, no external accounts — everything stays local.

## What it does

MeshVault scans folders you configure, indexes every mesh file it finds, and
lets you browse, inspect, and send them to OrcaSlicer, Layerling, Blender,
FreeCAD, or any compatible 3D tool from a single dark-themed Explorer window
that follows Omarchy's accent color and rounding.

- **Search & Advanced filter**: structured query syntax (`#tag`, `ext:3mf`,
  `cat:mechanical`, `size<50`, `tri>100k`, `is:fav`, `is:dup`, `is:broken`,
  `-word`) with an **Advanced ▾** popup that writes directly to the search bar.
- **Smart-view sidebar**: Inbox, All, Favorites, Recent, Cleanup, Trash,
  Online, and top tags with count badges.
- **Thumbnail grid**: rendered CPU thumbnails, format badges, health dots,
  resizable split pane, and adjustable card size (`Ctrl+=` / `Ctrl+-`).
- **3D viewer & toolbar**: orbit/pan/zoom, wireframe toggle, grid floor,
  pinned **Orca** and **Layerling** buttons, **Open with ▾** menu, **Share ▾**
  menu (Copy path, Copy for AI agent, Show in folder), and a collapsible
  details drawer.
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
| `/` or `Ctrl+F` | Focus search |
| `Esc` | Clear search / close overlay |
| `← ↓ ↑ →` / `H J K` | Move in grid |
| `Enter` / `Space` | Open selected in viewer |
| `O` | Send to OrcaSlicer |
| `L` | Send to Layerling |
| `Shift+O` | Open with menu |
| `Ctrl+C` | Copy path (when search not focused) |
| `Ctrl+Shift+C` | Copy summary for AI agent |
| `Z` | Reset camera view |
| `W` | Toggle wireframe |
| `G` | Toggle grid |
| `I` | Toggle details drawer |
| `F` | Toggle favorite |
| `R` | Rescan library |
| `Ctrl+=` / `Ctrl+-` | Adjust thumbnail card size |
| `Q` / `Ctrl+Q` | Quit |

Letter shortcuts are disabled while typing in search or filter fields.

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
