# DYMO Label Studio (macOS)

A lightweight, zero-bloat local web studio and native macOS `IOKit` USB driver for the **DYMO LabelWriter 550 / 550 Turbo / 5XL**.

Requires **zero** DYMO bloatware, **zero** CUPS drivers, and **zero** Homebrew/Node/pip installs — built exclusively on macOS built-in `IOKit`, `CoreFoundation`, `CoreGraphics`, `clang`, and `/usr/bin/python3`.

## Quick Start

### Option A — Always-On Background Service + Native Mac App (Recommended)
```bash
git clone https://github.com/trentster/dymo-label-studio.git
cd dymo-label-studio
./sync-service.sh      # Compiles native USB helper, stages ~/.dymo-studio/, installs LaunchAgent
./install-mac-app.sh   # Builds native Apple Silicon/Intel ~/Applications/DYMO Label Studio.app
```

- Runs automatically at login on `http://127.0.0.1:8750` (staged outside `~/Documents` in `~/.dymo-studio/` so macOS TCC never blocks `launchd`).
- Launch anytime from **Spotlight** or **Dock** via `~/Applications/DYMO Label Studio.app` (zero Rosetta required).
- Saved label sheets are persisted locally in `~/.dymo-studio/saved_labels.json`.

### Option B — Run Directly from Terminal
```bash
./dymo-studio          # Compiles USB driver if needed, starts server, opens browser
./dymo-studio status   # Print USB connection, RFID roll SKU & remaining label count
```

## Features
- **Direct Native `IOKit` USB Driver (`dymo_usb.c`)**: Talks directly to LabelWriter 5-series bulk endpoints (`VID 0x0922`, `PID 0x0028 / 0x0029 / 0x002A`) using the LW5 raster protocol (`ESC A`, `ESC V`, `ESC s`, `ESC n`, `ESC D`, `ESC G`, `ESC E`, `ESC Q`, `ESC @`).
- **Auto-Detects Loaded RFID Roll**: Reads exact roll SKU and remaining label count straight from the printer and automatically filters the media catalog to rolls physically compatible with your printer model.
- **Visual Label Stock Guide**: Browse 24+ compatible DYMO rolls with **to-scale SVG roll diagrams** (1-up, 2-up side-by-side peel stickers, continuous tape, durable poly, removable adhesive) plus a live mismatch reminder if your preview differs from the loaded roll.
- **100% Offline Studio UI (`index.html`)**:
  - **Parts Bin Cut-Out Grid & Multi-Label Queue**: Multi-up cut-out sheets (`3×4`, `4×3`, `4×4`, `3×3`, `2×4`, custom), automatic layout for `2-up` and single-bin rolls, unified **Cells** (grouped by label, cross-label drag-and-drop, icons) and **Plain Text** (`Tab` inserts ` | ` for Spec/Line 2, Excel/Numbers paste), **Roll Lineup** visual strip preview, Undo/Redo (`⌘Z` / `⇧⌘Z`), Saved Sheets (`⌘S`, rename, duplicate, search), and print-and-advance / `Print All`.
  - **Curated Offline Typography & Icons**: Bundled Google Fonts (`Montserrat`, `Plus Jakarta Sans`, `Inter`, `Space Grotesk`, `DM Sans`, `Barlow Condensed`, `JetBrains Mono`) and 200+ offline electronics schematic, workshop/Lucide, and hardware brand icons.
  - **Text / Address, QR Code, Code 128 Barcode & Image/Paste (`⌘V`)** modes with exact 300 DPI 1-bit thermal preview, density control, copies, feed, and recovery (`ESC Q` / `ESC @`).

## Open-Source Attributions
- Fonts: Google Fonts (`Montserrat`, `Plus Jakarta Sans`, `Inter`, `Space Grotesk`, `DM Sans`, `Barlow Condensed`, `JetBrains Mono`) under the SIL Open Font License 1.1.
- Icons: Custom electronics schematics + curated icons from [Lucide](https://lucide.dev) (ISC License) and [Simple Icons](https://simpleicons.org) (CC0 1.0).

## License
[MIT](LICENSE)
