# GameHub for Xbox 360 (RGH / Kernel 17559 / Aurora)

An open-source, safety-first Xbox 360 homebrew dashboard and library browser built on [`xenosworks/xsdk`](https://github.com/xenosworks/xsdk).

## What's New in v0.2.0 (UI, Branding & Overscan Safe-Area)

- **Original GH Logo:** Crisp pixel-inspired **GH monogram + gaming emblem** rendered natively via `xsdk`'s built-in Unicode block primitives (`U+2580`–`U+2590`) in dark navy, electric blue, cyan, and green accent — zero external images or third-party trademarks.
- **High-Contrast Readability:** Solid deep-blue selection bar (`0xFF0E3F8A`), bright cyan/green border caps, simulated bold bright-white selected text, higher contrast unselected text, and a clear framed bottom button bar.
- **Display Mode & Overscan Safe-Area Behavior (`XSDK_DISPLAY_720P`):**
  - **Progressive 720p & 1080p TVs:** `xsdk_present_open(XSDK_DISPLAY_720P, ...)` renders into a `1280x720` buffer, which the Xbox 360 display hardware scales to the TV's output (including 1080p TVs; `xsdk` does not provide a native 1080p display mode). UI applies **8% horizontal / 8% vertical** overscan safe-area margins (`~107x30` safe grid). *Note: 1080p TV hardware verification is still pending.*
  - **4:3 Progressive vs. 480i Interlaced Fallback:** On 4:3 progressive outputs (`480p`), `xsdk` uses the `1280x720` render buffer letterboxed inside `1280x960` with black bars (applying the `1280x720` 8% overscan safe-area). On `480i` interlaced outputs, `xsdk` skips hardware scaling and falls back to the kernel viewport (`640x480`).
  - **`640x480` Kernel Viewport Safe-Area:** Applied **only** when `xsdk_present_open` actually returns a `640x480` kernel viewport — uses **10% horizontal / 9% vertical** overscan safe-area margins (`~51x19` safe grid) so no edge text, menu row, status line, or bottom button bar clips on 4:3 SD TVs.
- **Zero Regression to v0.1 Functionality:** `src/main.c` (`gamehub_test.xex`), `library.c` (GTA IV & XEX launch, GOD/XBLA/XEX/Homebrew read-only scanning), `storage.c`, `input.c`, `catalog.c`, and `app.h` remain **100% untouched**.

## Safety Rules (Unchanged)

- Strictly read-only toward internal HDD (`hdd:`) and Aurora files; HDD Write Lock enabled.
- No DashLaunch `launch.ini` edits, no background plugin, no network/download sockets.
- Always launch `gamehub.xex` from your dedicated 64GB FAT32 USB (`Usb0:\GameHub\gamehub.xex`).

## Cloud Build (`gamehub-v0.2-ui` Branch)

Push the updated files to branch **`gamehub-v0.2-ui`** (keeping `main` untouched) and run **Actions → Build GameHub (.xex)** to produce both `gamehub_test.xex` and `gamehub.xex` plus `build_output.log`.
