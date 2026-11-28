# MeshVault v2 — spec

MeshVault becomes the one place John manages 3D files: a layer over the file
system that finds, previews, tags, cleans and hands files to other tools. The
user never needs to think about where a file lives on disk.

## Decisions (agreed with John, 2026-11-27)
- **Layout**: no folder tree. Top: search bar + "Advanced" filter dropdown.
  Left: smart-view sidebar (Inbox, All, Favorites, Recent, Cleanup, Trash,
  Online, then top tags). Middle: narrow thumbnail strip/grid. Right (most of
  the window): 3D viewport (keep the current one, it's liked) with a toolbar:
  [Orca] [Layerling] [Open with ▾] [Share ▾], and an info line below
  (dims · triangles · #tags), Rename / Favorite / Trash actions.
- **Open with**: every installed app whose .desktop entry handles STL/3MF/OBJ
  mime types, plus known ones (Blender, Layerling, FreeCAD, OrcaSlicer,
  PrusaSlicer, Cura, f3d). Orca and Layerling are pinned buttons.
- **Share**: Copy path · Copy for AI agent (path + dims + triangles + tags +
  source, as a short markdown block) · Show in file manager.
- **Storage: fully managed library** rooted at ~/Work/3d-prints. Cleanup moves
  files into `<root>/<Category>/<Project>/` with a reviewable plan and undo.
  Folders outside the root (e.g. ~/Projects, code repos) are index-only and
  never moved, renamed or deleted.
- **3MF → STL**: export every 3MF to STL, one STL per object (plate
  orientation applied), into the project folder. After the STLs are re-read
  and verified (triangle count + volume match), the 3MF goes to trash — also
  3MFs with print data (John's explicit choice; the 10-day trash is the
  safety net).
- **Trash**: MeshVault's own trash (~/.local/share/meshvault/trash, with an
  index of original paths), restorable from the Trash view, purged after 10
  days. Never the shared system trash. Never hard-delete outside purge.
- **Safety rules**: never trash the last copy of a model; with duplicates keep
  the copy inside the managed root; every batch (cleanup, import, convert) is
  journaled and undoable; moves are rename() within a filesystem, copy+verify
  +remove across filesystems.
- **AI tags**: NVIDIA nemotron-VL using John's existing NVIDIA key. Input:
  thumbnail render + filename + path + 3MF metadata. Output: tags, category,
  suggested clean name. Shown for review before applying.
- **Online tab**: embedded WebEngine tabs (MakerWorld, Creality Cloud,
  Thingiverse, Cults3D) with persistent login (WebEngineProfile storageName
  "meshvault", Chrome UA). Printables blocks embedded browsers: use its public
  GraphQL search in a native grid; login/downloads open the system browser.
  Downloads from embedded tabs record source URL/author/license.
- **Retrieve downloads** button (Inbox): pull new STL/3MF/OBJ/ZIP from
  ~/Downloads (unzip archives), thumbnail + AI-tag them, propose placement.

## Phases
1. **Explorer UI** — layout above, thumbnails, query search + advanced
   filter, toolbar with Orca/Layerling/Open with/Share. (no file changes)
2. **File work** — rename, move, trash + 10-day purge, journal/undo,
   3MF→STL export + verify, duplicate cleanup plan, managed-library plan.
3. **AI tagging** — nemotron-VL client, batch tagging, review screen.
4. **Online** — embedded tabs, Printables API grid, Retrieve downloads,
   provenance capture.

## Search query syntax (phase 1)
Free words match name/tags/category/path. Plus:
`#tag` · `ext:3mf` · `cat:mechanical` · `size<50` / `size>200` (largest bbox
dimension, mm) · `tri>100k` / `tri<5000` (k/m suffixes) · `is:fav`
`is:dup` `is:broken` (has health flags) · `-word` excludes.
Terms AND together, case-insensitive.

## Team
Claude orchestrates/QA. Codex: C++ (core, file ops, export, thumbnails, AI
client). Antigravity: QML UI and the online tab. Hermes is not on this one.

## Phase 2 details (contracts: src/vault.h, trash.h, journal.h, exporter.h, fileops.h)
- **Modifiable** = inside the managed root (~/Work/3d-prints) or an import
  dir (~/Downloads). Everything else (~/Projects, ~/Work/<other repos>,
  ~/Documents) is index-only: Rename/Trash/Export disabled with a tooltip.
- **Cleanup plan** (Cleanup view), one undoable batch, rows can be unticked:
  1. *export* — every modifiable 3MF → STLs beside it (in the root) or in
     its target project dir (import dirs); 3MF trashed after verify.
  2. *duplicate* — byte-identical copies: keep the one inside the root
     (else the oldest path), trash the rest.
  3. *placeholder* — MakerWorld "MW 1.0" stubs / unreadable files < 16 KB.
  4. *move* — import-dir files → <root>/<Category>/<Project>/.
  Existing folders inside the root are NOT reshuffled in phase 2 (AI clean
  names/categories come in phase 3).
- Trash view lists trashed items with days left, Restore, and "Empty items
  older than 10 days" (= purge). Purge also runs at startup.
- Ctrl+Z undoes the last batch (rename, trash, export, cleanup), with a
  toast "… · Undo".

## Phase 3 details (contract: src/aitagger.h, `tagger` in QML)
- Model: nvidia/nemotron-3.5-super-vl-120b-a12b on integrate.api.nvidia.com
  (configurable). Key from $NVIDIA_API_KEY or ~/.config/meshvault/nvidia-key
  (0600, set from the UI or `meshvault ai key` reading stdin).
- Input per file: 512 px thumbnail + name, relative path, sibling names,
  dims, triangles, 3MF metadata. Output: clean name, category, project,
  3–8 tags, confidence. Cached by path+size+mtime+model.
- Review screen ("AI names & tags"): current → suggested, editable, accept
  per row. Apply = tags/category (metadata) + one undoable Vault batch for
  renames (modifiable files) and moves out of <root>/Unsorted.
- Plate-copy " xN" suffixes and extensions are preserved on rename.
