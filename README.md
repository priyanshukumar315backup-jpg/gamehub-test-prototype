# GameHub for Xbox 360 (RGH / Kernel 17559 / Aurora)

An open-source, safety-first Xbox 360 homebrew dashboard and library browser built on [`xenosworks/xsdk`](https://github.com/xenosworks/xsdk).

## Current Status: v0.3.0-dev (Stage A + Stage B Integrated)

Built directly on the hardware-verified **v0.2.0** baseline (`gamehub_test.xex` and v0.2 UI/GTA IV launch preserved).

### Stage A (Metadata, GPU Covers & Log Viewer)
- **Read-Only XEX2 Parser (`xex_meta.c`):** Parses XEX2 Optional Header `0x00040006` (Execution Info) to extract real Title ID and Version from Extracted XEX and Homebrew titles; displays `Unknown` (never `00000000`) when absent.
- **Local USB Cover Loader & GPU Renderer (`covers.c`, `shaders/cover.vert`, `shaders/cover.frag`):** Decodes local BMP/TGA covers (`usb0:/GameHub/covers/<TID>.bmp`, `game:/covers/`, or `<game_dir>/cover.bmp`), manages a strict **10-slot GPU LRU texture cache** (`xsdk_texture_*` + `xsdk_add_shaders`), and displays a clean placeholder when covers are missing.
- **In-App Live Log Viewer (`log_view.c`):** Press **X** in Notifications or Safety Center to read the last 64 lines of `game:\gamehub.log` read-only.

### Stage B (HTTPS Authorized Catalog via `curl-xenon` + `mbedtls-xenon`)
- **Reproducible Cross-Build:** `CMakeLists.txt` and `scripts/build_linux.sh` integrate `xenosworks/mbedtls-xenon` (`xenon` branch) and `xenosworks/curl-xenon` (`xenon` branch).
- **Non-Blocking Background Worker (`net_catalog.c`):** Uses `xsdk_net_link()`, `xsdk_net_address()`, and a background `pthread` with `CURLOPT_CAINFO` (`game:\cacert.pem` / `usb0:\GameHub\cacert.pem`), strict TLS peer/host verification, timeouts, and an HTTPS-only authorized Homebrew/Public-Domain JSON catalog parser. UI never freezes; offline mode works seamlessly.

### Pending in v0.3 (Not Yet Implemented)
- **Stage C:** USB-only download staging (`usb0:/GameHub/staging/`), persistent queue/checkpoints, pause/resume (`Accept-Ranges`), `10/20/40/80s -> 5m` retry, SHA-256 verification, FAT32 `4,294,967,295` byte guard.
- **Stage D:** User-approved, space-checked, non-overwrite installer (`.part` handle close before rename) + library rescan.
- **Hardware Verification:** Stage A + Stage B are host unit-tested; Xbox 360 hardware testing and GitHub Actions XSDK build on `gamehub-v0.3-dev` are pending.

## Display Mode & Safety Rules (Preserved from v0.2.0)

- `xsdk_present_open(XSDK_DISPLAY_720P, ...)` renders a `1280x720` buffer hardware-scaled by Xbox 360 to 720p/1080p TVs (no native 1080p mode in `xsdk`; `480i` interlaced falls back to `640x480` kernel viewport with 4:3 safe-area).
- Strictly read-only toward internal HDD (`hdd:`) and Aurora files; no DashLaunch `launch.ini` edits; no unauthorized commercial downloads.

## Cloud Build (`gamehub-v0.3-dev` Branch)

Push this complete repository to branch **`gamehub-v0.3-dev`** (leaving `main`, `gamehub-v0.1-review`, and `gamehub-v0.2-ui` untouched) and run **Actions → Build GameHub (.xex)**.
