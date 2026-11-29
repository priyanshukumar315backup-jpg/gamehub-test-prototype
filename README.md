# GameHub for Xbox 360 (RGH / Kernel 17559 / Aurora)

An open-source, safety-first Xbox 360 homebrew dashboard and library browser built on [`xenosworks/xsdk`](https://github.com/xenosworks/xsdk).

## Verified Hardware Baseline (Preserved)

- **Target Console:** Xbox 360 Fat, RGH, Kernel 17559, Aurora Dashboard (tested at `640x480`).
- **Preserved Baseline:** `src/main.c` (`gamehub_test.xex`) is kept **completely untouched** and continues to build alongside `gamehub.xex`.

## Phase 1 Implementation Status (`gamehub.xex` v0.1.0)

| Section | Status | Details |
| :--- | :--- | :--- |
| 1. Home Dashboard | **Implemented** | Live library counts, resolution readout (`640x480` & `1280x720` adaptive), section launcher, `Y` to rescan |
| 2. My Games Library | **Implemented (Read-Only)** | Scans `hdd:` and `usb0:`–`usb2:` for GOD (`00007000`), XBLA (`000D0000`), Extracted XEX (`default.xex`), and Homebrew (`.xex`); parses STFS headers (`LIVE`/`PIRS`/`CON `) & verifies `XEX2` magic; launches `.xex` titles via `xsdk_launch()` after confirmation |
| 3. Game Search | **Implemented** | Live case-insensitive substring search across discovered library with controller character picker |
| 4. Game Covers | **Planned (Phase 2)** | Honest status view; PNG/DDS cover decoding and USB cover cache (`usb0:/GameHub/covers/`) scheduled for Phase 2 |
| 5. Game Categories | **Implemented** | Live counts (`All`, `GOD`, `XBLA`, `Extracted XEX`, `Homebrew`) with direct jump into filtered Library |
| 6. Game Catalog | **Modular Offline Registry** | Authorized-only sources (Homebrew, Public Domain, User-Authorized Backups); network intentionally disabled in Phase 1 |
| 7. Downloads | **Planned (Phase 2)** | Network and USB staging writes intentionally disabled in Phase 1 |
| 8. Download Queue | **Planned (Phase 2)** | Documents planned retry backoff (`10s, 20s, 40s, 80s, max 5m`), Range-verified resume, and USB checkpoints |
| 9. Storage Information | **Implemented (Read-Only)** | Live `statvfs()` readout for `hdd:`, `usb0:`, `usb1:`, `usb2:`, `game:` + FAT32 `<4 GiB` note |
| 10. Settings | **Implemented (Read-Only)** | Displays active safety locks and scan roots; never writes to HDD or `launch.ini` |
| 11. Notifications | **Implemented** | Non-spammy event/warning log (startup, scan counts, launch errors) |
| 12. Safety Center | **Implemented** | Live safety guardrail checklist including USB launch-path check |
| 13. About GameHub | **Implemented** | Version, SDK info, active display resolution, and log path |

## Safety Rules Enforced in Phase 1

- **Strictly Read-Only toward HDD & Aurora:** Zero write, rename, delete, or overwrite calls on `hdd:`, `mu:`, or `dvd:`.
- **No DashLaunch / Plugin Edits:** Standalone `.xex`; never touches `launch.ini`.
- **No Network Sockets:** `xsdk/net.h` is not linked in Phase 1.
- **USB-Only Logging:** Place `gamehub.xex` exclusively in `Usb0:\GameHub\gamehub.xex` so `game:\gamehub.log` is written only to your dedicated 64GB FAT32 USB.
- **Safe Exit:** Exits only when **BACK** is pressed (or via Guide -> Xbox Home).

## Project Structure

```text
gamehub-test-prototype/
├── .github/workflows/build-xex.yml   # Free GitHub Actions cloud build (Debian 13)
├── .gitignore
├── CMakeLists.txt                    # Builds BOTH gamehub_test.xex & gamehub.xex
├── README.md
├── scripts/build_linux.sh            # Reproducible Linux build script
└── src/
    ├── main.c                        # PRESERVED original verified hardware test
    └── gamehub/
        ├── app.h                     # Shared state & 13-section architecture
        ├── input.h / input.c         # XamInputGetState polling + stick/D-pad repeat
        ├── storage.h / storage.c     # Read-only statvfs() storage inspector
        ├── library.h / library.c     # Read-only GOD/XBLA/XEX/Homebrew discovery + xsdk_launch
        ├── catalog.h / catalog.c     # Modular authorized-only catalog registry
        ├── ui.h / ui.c               # 640x480 & 1280x720 adaptive dashboard UI
        └── main_gamehub.c            # GameHub v0.1 entry point
```

## Cloud Build (GitHub Actions)

1. Push all files (including `.github/workflows/build-xex.yml` and `.gitignore`) to your GitHub repository's `main` branch.
2. Open **Actions → Build GameHub (.xex) → Run workflow**.
3. Download **`gamehub-xex-artifacts`**, which contains:
   - `gamehub.xex`
   - `gamehub_test.xex` (preserved baseline)
   - `build_output.log`

## Safe Xbox 360 Testing (Dedicated 64GB FAT32 USB Only)

1. Transfer `gamehub.xex` via Aurora FTP to `Usb0:\GameHub\gamehub.xex` (keep `Usb0:\GameHubTest\gamehub_test.xex` untouched).
2. In Aurora File Manager, launch `Usb0:\GameHub\gamehub.xex`.
3. Use **LB/RB** to browse all 13 sections, **D-Pad / Left Stick** to scroll, **A** to select, **X** to filter categories, **Y** to rescan read-only, and **BACK** to return to Aurora.
4. Inspect `Usb0:\GameHub\gamehub.log` to verify clean startup, scan counts, and `exit: status 0`.
