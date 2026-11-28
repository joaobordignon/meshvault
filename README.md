# MeshVault

![MeshVault showing a spur gear from the library](docs/screenshot.png)

A native Omarchy desktop app for browsing, viewing, organizing, and sending
your 3D print files (STL, 3MF, OBJ). One binary, Qt 6 Quick + Quick 3D,
installed as an Arch package. No web server and no account: your files and
index stay on your machine. The one exception is the optional AI tagging,
which sends thumbnails to NVIDIA only when you ask it to (see
[AI names and tags](#ai-names-and-tags)).

## What it does

MeshVault scans folders you configure, indexes every mesh file it finds, and
lets you browse, inspect, clean up, and send them to OrcaSlicer, Layerling,
Blender, FreeCAD, or any compatible 3D tool from a single dark-themed Explorer
window that follows Omarchy's accent color and rounding.

- **Search & Advanced filter**: structured query syntax (`#tag`, `ext:3mf`,
  `cat:mechanical`, `size<50`, `tri>100k`, `is:fav`, `is:dup`, `is:broken`,
  `is:ai`, `-is:ai`, `-word`) with an **Advanced ▾** popup that writes directly
  to the search bar.
- **Smart-view sidebar**: All, Favorites, Recent, Cleanup, AI tags, Trash,
  and top tags with count badges. Inbox and Online are placeholders for the
  next release (browsing MakerWorld, Printables and others in the app, and
  pulling new downloads in).
- **AI names & tags** (sidebar **AI tags**): sends a 512 px thumbnail and model
  metadata to NVIDIA's vision model (`nvidia/nemotron-3.5-super-vl-120b-a12b`)
  to suggest a clean name, category, project folder, and 3–8 tags. Review,
  edit, and accept suggestions row by row before applying them in a single
  undoable batch.
- **Thumbnail grid**: rendered CPU thumbnails, format badges, health dots,
  resizable split pane, right-click context actions, and adjustable card size
  (`Ctrl+=` / `Ctrl+-`).
- **3D viewer & toolbar**: orbit/pan/zoom, wireframe toggle, grid floor,
  pinned **Orca** and **Layerling** buttons, **Open with ▾** menu, **Share ▾**
  menu (Copy path, Copy for AI agent, Show in folder), and a collapsible
  details drawer.
- **Headless CLI**: every library, cleanup, trash and AI action has a command
  with `--json` output, for agents and scripts (see [CLI usage](#cli-usage)).
- **Follows Omarchy**: the theme accent and window rounding update live, and
  the interface follows Omarchy's language setting (English and Brazilian
  Portuguese so far).

## Cleaning up

![The Cleanup screen with a 3MF to convert, a duplicate download, plate copies and a loose file](docs/cleanup.png)

MeshVault manages your 3D library rooted at `~/Work/3d-prints` and pulls new
files from import folders (`~/Downloads`). Folders outside your managed library
(such as code repositories in `~/Projects`) are **index-only** and are never
moved, renamed, or trashed.

- **Cleanup review screen** (sidebar **Cleanup**): scans your library and
  builds an undoable batch plan grouped into:
  1. **Convert 3MF to STL** — exports each object in a 3MF to verified STL
     files and moves the source 3MF to MeshVault's trash.
  2. **Duplicates** — keeps the canonical copy inside your library root and
     moves redundant byte-identical copies to trash.
  3. **Plate copies** — detects identical parts exported at different positions
     or orientations from the same build plate (never mirrored), renames the
     kept part with a count suffix (e.g. `katana → katana x3.stl`), and moves
     the extra copies to trash. Starts unticked so you can compare the copy and
     the kept part side-by-side in the 3D preview before applying.
  4. **Broken downloads** — flags truncated or placeholder stubs for trash.
  5. **Move into library** — organizes loose files from `~/Downloads` into
     `~/Work/3d-prints/<Category>/<Project>/`.
  You can preview any row in 3D, untick individual rows or groups, and apply
  selected changes in one batch.
- **Trash & Undo**: trashed files go to MeshVault's private trash
  (`~/.local/share/meshvault/trash`) for 10 days before automatic purge. Press
  `Ctrl+Z` (or click **Undo** on the toast) to undo the last rename, trash,
  3MF export, or cleanup batch, or restore items at any time from the **Trash**
  view.

## AI names and tags

![AI suggestions for names, categories and tags, ready to review](docs/ai-tags.png)

AI tagging is optional and off until you add an NVIDIA API key (free at
[build.nvidia.com](https://build.nvidia.com)). Add it one of three ways:

- open **AI tags** in the sidebar and paste it into the setup card,
- run `meshvault ai key` and paste it on standard input, or
- set `NVIDIA_API_KEY` in the environment.

The key is saved to `~/.config/meshvault/nvidia-key`, readable only by you,
and is only ever sent to NVIDIA's API in the request header. For each file,
MeshVault sends a 512 px thumbnail, the file name, its folder and the names
of files beside it. Answers are cached in
`~/.local/share/meshvault/ai-cache.json`, so a file is only sent again after
it changes.

Click **Tag untagged** (or right-click a file → **Tag with AI**), review the
suggestions, edit or untick rows, then **Apply**. Applying renames files,
sets their tags and category, and moves files out of `Unsorted` into category
folders, all as one batch that `Ctrl+Z` undoes. Files outside the managed
library, and plate copies, get tags only and keep their names.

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

It needs Qt 6 (base, declarative, Quick 3D, Wayland) and
`xdg-desktop-portal`; `bin/install` pulls them in through the package.
Run the tests with `./bin/test`.

## Where things live

| Path | What |
|------|------|
| `~/Work/3d-prints` | Managed library: the only place cleanup moves, renames or trashes files |
| `~/Downloads` | Import folder: loose models here are moved into the library |
| `~/.local/share/meshvault/config.json` | Scanned folders, managed root, import folders, tags, favorites |
| `~/.local/share/meshvault/trash/` | MeshVault's own trash, purged after 10 days |
| `~/.local/share/meshvault/journal.json` | Undo history for file changes |
| `~/.cache/meshvault/thumbs/` | Thumbnail cache |
| `~/.config/meshvault/nvidia-key` | NVIDIA API key for AI tagging |

On first run MeshVault scans `~/Downloads`, `~/Documents`, `~/Projects` and
`~/Work` if they exist. Change the managed root and import folders with
`managedRoot` and `importDirs` in `config.json`.

## Shortcuts

| Key | Action |
|-----|--------|
| `?` | Show this help |
| `/` or `Ctrl+F` | Focus search |
| `Esc` | Clear search / close overlay |
| `← ↓ ↑ →` / `H J K` | Move in grid |
| `Enter` / `Space` | Open selected in viewer (or restore in Trash) |
| `F2` | Rename selected file |
| `Delete` | Move selected file to trash |
| `Ctrl+Z` | Undo last file action / batch |
| `Ctrl+A` | Select all items in Trash |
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

Letter shortcuts are disabled while typing in search, filter, or rename fields.

## CLI usage

Every command runs without a display, so agents and scripts can drive
MeshVault. Add `--json` for machine-readable output; commands exit 0 on
success and 1 on error, with the error on stderr.

```
meshvault [open] [file]                      Open the GUI
meshvault info <file>                        Mesh stats and health
meshvault scan [dir...]                      Scan folders and update the index
meshvault list [query]                       List indexed meshes matching a query
meshvault thumb <file> [-o out.png] [--size N]
meshvault thumb --all [--size N]             Cache thumbnails for the whole index
meshvault apps <file>                        Apps that can open the file
meshvault export <file.3mf> [-o dir] [--trash-source]
                                             Export verified STLs from a 3MF
meshvault trash <file>...                    Move files to MeshVault's trash
meshvault trash list                         List the trash
meshvault restore <id>...                    Restore trash items
meshvault purge [--days N] [--dry-run]       Purge expired trash
meshvault plan                               Preview the cleanup plan
meshvault undo                               Undo the last file change
meshvault ai key [--remove]                  Save the NVIDIA key from stdin, or remove it
meshvault ai status                          Key, model and untagged count
meshvault tag <file>...                      Preview AI suggestions
meshvault tag --untagged [--limit N] [--apply]
                                             Tag untagged library files
meshvault skill install                      Install the bundled agent skill
meshvault --version
```

`skill install` writes the bundled agent skill to
`~/.claude/skills/meshvault/SKILL.md`.

## License

MIT, see [LICENSE](LICENSE).
