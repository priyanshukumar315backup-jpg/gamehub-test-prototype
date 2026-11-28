# GameHub Test — Minimal Safe Xbox 360 Prototype

A minimal, read-only Xbox 360 `.xex` homebrew test application built with the open-source [`xenosworks/xsdk`](https://github.com/xenosworks/xsdk) SDK.

> **Build Status:** Source files and build automation only. This prototype has **not** yet been compiled or tested on hardware. Run the GitHub Actions workflow (or `scripts/build_linux.sh` on Debian 13) to produce `gamehub_test.xex` and capture real build logs.

## What This Prototype Does

1. Initializes the Xbox 360 GPU, 720p display (`XSDK_DISPLAY_720P`), and `xsdk`'s built-in bitmap text renderer (`xsdk_text_*`).
2. Displays **"GameHub Test"**, the active log path, and an exit prompt on screen.
3. Writes **one** small log file (`game:\gamehub_test.log`) beside the `.xex` via `xsdk`'s automatic title logger.
4. Exits cleanly back to Aurora Dashboard when you press **BACK** on Controller 1 (or exit via Guide -> Xbox Home).

## Safety Guarantees

- **Read-only toward existing storage:** Never opens, reads, writes, renames, or deletes anything on `hdd:`, `mu:`, or `dvd:`.
- **No DashLaunch / plugin changes:** Standalone `.xex` launched manually from Aurora's File Manager; never modifies `launch.ini`.
- **No networking or background threads:** Does not link or call `xsdk/net.h` or spawn background services.
- **USB-only log isolation:** `xsdk` writes `<target>.log` to `game:\` (the folder the `.xex` was launched from). Keep `gamehub_test.xex` exclusively on your dedicated 64GB FAT32 USB drive (`Usb0:\GameHubTest\`).

## Project Structure

```text
gamehub-test-prototype/
├── CMakeLists.txt                  # xsdk CMake project (target: gamehub_test -> gamehub_test.xex)
├── src/
│   └── main.c                      # Minimal display + BACK-to-exit + automatic USB log
├── scripts/
│   └── build_linux.sh              # Reproducible Linux/Debian 13 build script
├── .github/
│   └── workflows/
│       └── build-xex.yml           # Cloud build on GitHub Actions (Debian 13 container)
├── .gitignore
└── README.md
```

## Dependencies

Per [`xsdk/docs/GETTING_STARTED.md`](https://github.com/xenosworks/xsdk/blob/main/docs/GETTING_STARTED.md):

- **OS:** Debian 13 (or compatible Linux with CMake >= 3.25 and Python >= 3.11)
- **Packages:** `build-essential`, `bison`, `flex`, `texinfo`, `libgmp-dev`, `libmpfr-dev`, `libmpc-dev`, `curl`, `xz-utils`, `patch`, `python3`, `cmake`, `ninja-build`, `git`
- **Disk space:** ~10 GB free during toolchain compilation (~1.5 GB installed)
- **Toolchain (built automatically by `build_linux.sh`):** `powerpc-xsdk-elf` (GCC 15.3, binutils 2.47, newlib 4.6) + `glslang-xenon`

> **Why cloud build?** Your Windows 7 64-bit / 3GB RAM laptop cannot run WSL 2 and lacks sufficient RAM/CPU to compile GCC 15.3 comfortably. Use Option A (GitHub Actions) so GitHub's cloud Linux runner compiles the `.xex` and your laptop only downloads the artifact.

## Build Instructions

### Option A: Cloud Build via GitHub Actions (Recommended)

1. Create a new GitHub repository (public or private) and upload/push all files in this folder.
2. Open the repository's **Actions** tab, select **Build GameHub Test (.xex)**, and click **Run workflow**.
   - First run compiles `powerpc-xsdk-elf` + `glslang-xenon` and caches `/root/xsdk-gcc` (typically ~15–25 minutes).
   - Subsequent runs reuse the cached toolchain and finish in ~1–2 minutes.
3. When the run succeeds, download the **`gamehub-test-xex`** artifact, which contains:
   - `gamehub_test.xex`
   - `build_output.log` (full reproducible build log)

### Option B: Manual Linux / Cloud VM Build (Debian 13)

```bash
sudo apt update
sudo apt install -y build-essential bison flex texinfo libgmp-dev libmpfr-dev \
    libmpc-dev curl xz-utils patch python3 cmake ninja-build git

chmod +x scripts/build_linux.sh
./scripts/build_linux.sh
```

To pin an exact `xsdk` commit for bit-reproducible source inputs:

```bash
XSDK_COMMIT=<commit-sha> ./scripts/build_linux.sh
```

Output: `build/gamehub_test.xex`

## Safe Deployment & Testing on Xbox 360 (Dedicated USB Only)

1. Confirm your dedicated 64GB USB drive is formatted **FAT32** (MBR, single primary partition) and contains no other games or Aurora data.
2. On your PC, create a single folder on the USB drive:
   `GameHubTest\`
3. Copy `build/gamehub_test.xex` into `GameHubTest\gamehub_test.xex`.
4. Plug the USB drive into the Xbox 360.
5. In **Aurora Dashboard**, open **File Manager**, browse to `Usb0:\GameHubTest\`, and launch `gamehub_test.xex`.
6. Verify **"GameHub Test"** appears on screen, then press **BACK** to return to Aurora.
7. Plug the USB drive back into your PC and inspect `GameHubTest\gamehub_test.log` to confirm clean startup, display resolution (`1280x720`), and `exit: status 0`.

## References

- [`xenosworks/xsdk`](https://github.com/xenosworks/xsdk) — Main repository
- [`xsdk/docs/GETTING_STARTED.md`](https://github.com/xenosworks/xsdk/blob/main/docs/GETTING_STARTED.md) — Toolchain & CMake build guide
- [`xsdk/docs/GUIDE.md`](https://github.com/xenosworks/xsdk/blob/main/docs/GUIDE.md) — API reference (text, logging, paths)
- [`xsdk/docs/PITFALLS.md`](https://github.com/xenosworks/xsdk/blob/main/docs/PITFALLS.md) — Hardware-specific pitfalls
