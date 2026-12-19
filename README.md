# Scan and Pack

Current version: **12.19.14**.

[简体中文](README.zh-CN.md)

Scan and Pack is a Windows desktop application for warehouse packing operations. It receives 10-character Amazon FNSKU values from a barcode scanner, assigns scanned units to box numbers, compares packed quantities against an imported packing plan, and exports packing records to Excel.

The interface uses a light industrial dashboard design so operators can quickly see the current box, latest scan, packed quantities, and plan differences in a warehouse or workshop environment.

## Features

- Receives 10-character FNSKU scans and clears the input automatically.
- Seals loose-packing boxes after entering a positive weight in kg (three decimals) and selecting 40x40x60 or 30x40x60 cm dimensions. Empty boxes cannot be sealed.
- Automatically creates the next unused box ID, preserving trailing zero padding; IDs without a numeric suffix continue with `-1`.
- Disables deletion and further scanning for sealed boxes. Weight, dimensions, seal time and locks survive autosave/restore and Excel export/import; older packing lists remain compatible.
- In loose-packing mode, click “Reopen for adjustment” next to a sealed box ID in the packing history to select and reopen that box. The previous weight and dimensions are filled in for review. Resealing keeps the original box ID.
- Rolls back sealing and next-box creation if the atomic session save fails.
- Requires a box number before accepting a scan.
- Provides loose-packing mode and a parallel five-box warehouse mode.
- The five-box mode has no reference box: create one complete group of five box IDs first (sequential defaults, editable individually or by bulk paste), then each FNSKU is routed to the box position with the lowest real count (normally 1→2→3→4→5).
- Shows the destination position and box ID prominently after each scan, and validates that all five boxes contain identical SKU quantities before opening the five-box sealing dialog.
- Collects a positive weight in kg (three decimals) and either 40x40x60 or 30x40x60 cm dimensions for each of the five boxes. The first box automatically fills the remaining boxes' weight and dimension fields until those fields are individually adjusted. An “Apply first box to the other four” action replaces all four boxes' values and resumes automatic filling.
- Completes and locks a new warehouse group only after all five boxes' sealing details are saved together. Cancelling the dialog or a failed atomic save leaves the new group unfinished, with its scan records preserved.
- Keeps older completed warehouse groups locked and provides a “Fill in five-box weight and dimensions” action on their history cards. All completed groups need these details before an Excel packing list can be exported; saved details survive restart and Excel export/import.
- In warehouse mode, reopen a completed group from its history card, then validate all five boxes and reseal them after editing. Use “Continue packing” on another unfinished group to switch to it. Autosave preserves reopened boxes and their previous measurements.
- Provides a confirmed “Clear current packing data” action that resets scans, box IDs, and warehouse groups while preserving the packing plan and product index.
- Provides a separate “Clear packing plan” action under packing files that retains scans, boxes, and sealing information.
- Displays warehouse history as five-box groups, including empty boxes, per-box counts, group totals and collapsible item details. Completed groups collapse and lock; loose mode retains box/FNSKU history.
- Creates groups atomically after validating all five IDs, blocks a new group until the active group is completed, and preserves slot mappings when completing partial groups from older sessions.
- Shows large, high-contrast quantities and supports removing one scanned unit.
- Imports an Excel packing plan containing `SKU` and `Quantity`.
- Resolves both SKU and MSKU aliases to the same FNSKU. This handles names that differ only because one system replaces spaces with underscores.
- Displays plan quantity, packed quantity, and a signed difference:
  - over-packed: `+N`
  - under-packed: `-N`
  - complete: `0`
- Imports and exports `.xlsx` packing lists, including Excel shared-string files.
- Saves box numbers and timestamps in exported packing lists.
- Updates the FNSKU/SKU index from Lingxing ERP with automatic pagination.
- Stores the Lingxing token and generated index outside the installation directory.
- Plays an offline Chinese “packed” announcement after a successful scan.
- Defaults file import and export dialogs to the Windows desktop.

## Data location

Runtime data is stored in the current user's temporary directory:

```text
%TEMP%\扫码入库\
├── token.txt
├── fnsku_sku_index.xlsx
└── packing_autosave.json
```

Both files are created automatically when missing. Paste only the Lingxing ERP `auth-token` value into `token.txt`. Never commit tokens or private index data to Git.

## Requirements

- Windows 10 or Windows 11
- Qt 6.11.1 or a compatible Qt 6 installation
- MinGW 13.1 64-bit
- Qt modules: Widgets, Network, OpenGL Widgets, and Core private headers
- NSIS, only when building the Windows installer

## Build with Qt Creator

1. Open `untitled.pro` in Qt Creator.
2. Select a Qt 6 MinGW 64-bit kit.
3. Configure either Debug or Release.
4. Build and run the project.
5. Copy `assets/packed.wav` next to the executable when running outside the packaged application.

## Command-line build

Run the following commands from a separate build directory with Qt and MinGW available in `PATH`:

```powershell
qmake ..\..\untitled.pro -spec win32-g++ "CONFIG+=release"
mingw32-make -j1 release
```

The project links against the Windows multimedia library for offline audio playback.

## Packaging

The NSIS source is located at `package/installer.nsi`. Before building the installer:

1. Build the Release executable.
2. Copy it to `package/app/扫码入库.exe`.
3. Copy `assets/packed.wav` to `package/app/packed.wav`.
4. Deploy the required Qt runtime libraries with `windeployqt`.
5. Compile the installer script using UTF-8 input:

```powershell
makensis /INPUTCHARSET UTF8 package\installer.nsi
```

Compiled applications, Qt runtime files, build directories, and installer executables are intentionally excluded from Git.

## Project structure

```text
Scan_and_pack/
├── assets/                Offline audio resources
├── package/installer.nsi  NSIS installer definition
├── tests/                 Five-box routing smoke test
├── main.cpp               Application entry point
├── mainwindow.cpp         Business logic and UI behavior
├── mainwindow.h           Main window declarations
├── mainwindow.ui          Qt Designer interface
├── untitled.pro           qmake project configuration
└── untitled_zh_CN.ts      Qt translation source
```

## Security notes

- Do not commit `token.txt`, cookies, authentication headers, or generated seller index files.
- Treat exported packing lists as operational business data.
- If the Lingxing token expires, update the local `token.txt` through the application.


## Sealing workflow test

Build `tests/loose_sealing_smoke.pro` and set `SCAN_PACK_TEST_RUNTIME` to a fresh, existing absolute directory before running it. This isolates all test data from production sessions. Optional `SEAL_TEST_WIDTH` and `SEAL_TEST_HEIGHT` select the window size. The test covers validation, sequential IDs, logical locks, restart, Excel roundtrip, save-failure rollback and legacy data.
