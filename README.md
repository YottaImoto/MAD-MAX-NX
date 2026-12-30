<div align="center">

# MAD-MAX-NX

### PS4 static recompilation of Mad Max for Nintendo Switch

The PlayStation 4 release of **Mad Max** (`CUSA00054`, v1.04), statically lifted from x86-64 to C and compiled natively for AArch64 on Nintendo Switch, rendered directly on the Switch Maxwell GPU via **deko3d**.

![Switch](https://img.shields.io/badge/Nintendo%20Switch-homebrew-E60012?logo=nintendoswitch&logoColor=white)
![PS4](https://img.shields.io/badge/PS4-recompiled-003791?logo=playstation&logoColor=white)
![deko3d](https://img.shields.io/badge/GPU-deko3d-5C2D91)
![Rust](https://img.shields.io/badge/tooling-Rust-DEA584?logo=rust&logoColor=black)
![Status](https://img.shields.io/badge/status-WIP%20playable-yellow)

[Features](#-features) · [Status](#-status) · [Performance](#-performance) · [Your copy of the game](#-your-copy-of-the-game) · [Repository layout](#-repository-layout) · [Building](#%EF%B8%8F-building) · [Configuration](#-configuration) · [Credits](#-credits) · [Legal](#%EF%B8%8F-legal)

</div>

---

> [!IMPORTANT]
> **No game data, lifted code, compiled NRO/NSP, or shader packs are included.** You must supply your own legally obtained PS4 copy of *Mad Max* (`CUSA00054`, v1.04) and build everything from it yourself.

> [!WARNING]
> **Work in progress.** The opening sequence, cutscenes, and early Wasteland gameplay run on real Switch hardware with full-distance sun lighting and clean audio, but shaders are still being collected across later areas and some visual glitches and debug logs remain. See [`docs/portlog_eng.md`](docs/portlog_eng.md) ([Russian](docs/portlog_rus.md)) for the full run-by-run engineering journal.

## ✨ Features

- **Native PS4 → AArch64 recompilation**: `eboot.bin` and all 5 Avalanche Engine PRX modules (`eff`, `frag`, `guif`, `guix`, `io`) statically translated to C and compiled natively with `devkitA64` / `libnx` on top of the [tlou-nx](https://github.com/LoLrD/tlou-nx) runtime.
- **Direct `deko3d` Maxwell renderer**:
  - PS4 SDK 2.50 default scissor/target mask initialization (`base/gpu/pm4/commands.c`).
  - GPU→GPU interception of PS4 `Gnm::copyData` / `fillData` compute shader (`00000000338a9e88`), eliminating synchronous CPU `load_wait` stalls (**`46.85 ms → 0.00 ms`** `data waits`).
  - Full 3-cascade sun shadow support (`1024×1024`, per-slice `htiles[16]` + shifted AMD GCN `DB_HTILE_DATA_BASE` clearing) and FTZ-safe integer cascade indices (`pack.cpp` `adapt()`).
  - `960×540` internal 3D resolution with **native `1280×720` HUD/UI** (`sharp_screen` swapchain upscaling in `deko3d`), downscaled `SSAOMain` (`384×216`) and `fogvolume` (`240×134`), 5-tap bilateral `HQBlur`, 4-tap hardware PCF sun shadows, and 6-step FXAA.
  - `safe_log2` guard across translated fragment shaders to prevent `NaN` blooms.
- **Multi-port stereo audio mixer (`sound.c`, `sound_switch.c`)**: dedicated `audout mixer` thread with per-port 16,384-frame ring buffers and `10 × 512` hardware buffers — clean, stutter-free FMOD gameplay audio and Bink2 video audio.
- **Native Rust tooling (`tools-rs` / `mmnx-tool`)**:
  - Direct PS4 FPKG reading/decryption (XTS-AES + PFS/PFSC), Avalanche `.tab`/`.arc` + `SARC` + `DDSX` inspection, and PlayGo streaming extraction.
  - Full Rust port of `dksh_fix` and the Maxwell SASS instruction rescheduler (`maxwell_schedule`) + independent equivalence/hazard verifier from [orbis_nx_ultimate_base](https://github.com/DevCrashDay/orbis_nx_ultimate_base) (`mmnx-tool fix-dksh`), reducing modeled shader cycles by **~14.5%** (`60/60` byte-exact match against the reference implementation).

## 📊 Status

| Area | State |
| --- | --- |
| Boot, Avalanche intro video & menus | ✅ Works on real Switch hardware |
| Cutscenes & Wasteland gameplay | 🟡 Playable in tested early areas (~1 GB RAM free); later areas still need shader collection |
| 3D rendering & sun shadows | 🟡 Correct 3D picture (`960×540 + FSR 1.0`), full-distance 3-cascade sun lighting (`1024×1024`); minor specular spots on close-up skin still under investigation |
| Audio (FMOD + Bink2) | ✅ Clean stereo playback via dedicated multi-port mixer thread |
| Performance (Mariko) | 🟡 **17.5–25 fps** @ 614 MHz GPU; **27–30 fps** (locked 30 in open Wasteland, 23–27 in heavy caves) @ 921 MHz GPU (`0.00 ms` `data waits`, 100% GPU-bound) |
| Full-game asset downscaling | 🚧 Planned (`mmnx-tool` streaming `DDSX` mip-dropper for all 18 `.arc` archives) |

## 🚀 Performance

Measured on real Nintendo Switch hardware (Mariko, `emuMMC`, `hoc.kip`), `960×540 + FSR 1.0 → 720p`:

| Run | Changes | Clocks (CPU / GPU / RAM) | Frame Time | GPU Busy | Data Waits | Measured FPS |
| --- | --- | --- | ---: | ---: | ---: | --- |
| **Run 14** | Baseline 1080p, no sound | `1785 / 614 / 1866 MHz` | ~165 ms | ~145 ms | — | ~6 fps |
| **Run 16** | `960×540 + FSR 1.0`, initial audio | `1785 / 614 / 1866 MHz` | 92.5 ms | 72.3 ms | 60.44 ms | ~10.8 fps |
| **Run 17** | + stereo mixer, SSAO `480×270`, Fog `320×180` | `1785 / 614 / 1866 MHz` | 76.5 ms | 57.9 ms | 46.85 ms | ~13–14 fps |
| **Run 18** | + Rust `maxwell_schedule` (−14.5% cycles) | `1785 / 614 / 1866 MHz` | 71.1 ms | 55.3 ms | 44.91 ms | ~14 fps |
| **Run 19** | + `00000000338a9e88` GPU copy/fill intercept, denormal fix | `1785 / 614 / 1866 MHz` | **40–57.4 ms** | **40–57.4 ms** | **0.00 ms** | **17.5–25 fps** |
| **Run 20** | + shifted per-slice HTILE cascade clear (3-cascade sun) | `1785 / 921 / 1866 MHz` | **33.3–46.8 ms** | **33.3–46.8 ms** | **0.00 ms** | **22–28.5 fps** *(30 fps light/map)* |
| **Run 21** | + 7 `tlou-nx` PRs, `1024×1024` shadows, `safe_log2`, 333 shaders | `1785 / 921 / 1866 MHz` | 35.8–46.5 ms | 35.8–46.5 ms | **0.00 ms** | **22–27 fps** *(close-up cutscenes)* |
| **Run 23** | + 720p `sharp_screen` UI, 5-tap blur, 4-tap PCF, 6-step FXAA, HTILE skip, `aniso=4` | `1785 / 921 / 1866 MHz` | **33.3–37.8 ms** | **19.2–37.7 ms** | **0.00 ms** | **27–30 fps** *(locked 30 open Wasteland; 23 heavy cave)* |

## 💿 Your copy of the game

| Field | Required Target |
| --- | --- |
| **Game** | *Mad Max* (PS4, Avalanche Studios / Warner Bros.) |
| **Title ID** | `CUSA00054` |
| **Update** | `v1.04` (PS4 SDK `2.50`) |
| **Executables** | `eboot.bin` + 5 PRX modules (`eff`, `frag`, `guif`, `guix`, `io`) |

## 📂 Repository layout

| Path | Description |
| --- | --- |
| [`port/base/`](port/base/) | PS4 x86-64 static recompiler, Orbis runtime, multi-port Switch audio mixer, and `deko3d` GPU backend (derived from `tlou-nx`) |
| [`port/games/madmax/`](port/games/madmax/) | Mad Max game module (`game.env`, `mad-max-nx.toml`, `natives/madmax.c`, `prx_registry.c`, `shaders.c`) |
| [`port/tools/`](port/tools/) | WSL/Docker Switch build scripts (`build_wsl.sh`, `link_wsl.sh`, `build_shader_pack_wsl.sh`), shader packer (`tools/shaders/pack.cpp`), and forwarder helpers |
| [`tools-rs/`](tools-rs/) | Native Rust CLI (`mmnx-tool`): FPKG extractor, `.tab`/`.arc`/`SARC`/`DDSX` inspector, PlayGo packager, empty shader pack generator, and `fix-dksh` Maxwell SASS rescheduler |
| [`docs/portlog_eng.md`](docs/portlog_eng.md) | Detailed run-by-run porting journal (English, main; [Russian version](docs/portlog_rus.md)) |

## 🛠️ Building

### Prerequisites
- Windows + WSL2 (Ubuntu) or Linux host with `clang++ 18`, `cmake`, `ninja`, `python3`, `docker` (`devkitpro/devkita64:latest`), and Rust (`cargo`).
- Your own decrypted PS4 dump or FPKG of `Mad Max` (`CUSA00054`, v1.04).

### 1. Build `mmnx-tool` (Rust)
```powershell
cd tools-rs
cargo build --release
```

Available subcommands (`mmnx-tool --help`):
- `extract-meta` — extract `eboot.bin`, PRXs, shader bundle, `.tab` files, and `sce_sys` from FPKG.
- `analyze-assets` / `inspect-ddsx` — inspect `.tab`/`.arc`, `SARC`, and `DDSX` headers inside FPKG.
- `extract-game` — stream-extract minimal PlayGo archives (`game0`–`game2`) or all archives to an SD staging folder.
- `make-empty-shaders` — generate a valid empty `shaders.bin` (`PackHead`) for initial live shader capture on Switch.
- `fix-dksh <cache_dir>` — run Maxwell `uam` hazard fixes, FMZ/dFdy cleanup, and SASS rescheduler + verifier over all `.dksh` files.

### 2. Lift game executables & apply resolution/shadow hooks
1. Run the static recompiler (`port/base/recomp`) against your `eboot.bin` and 5 PRX modules into your working `generated/` directory (symlinked or mounted at `port/generated`).
2. Wire the dynamic resolution and shadow hooks declared in [`port/games/madmax/natives/madmax.c`](port/games/madmax/natives/madmax.c) in the generated C files:
   - `code_151.c`: replace the 7× `1920`/`1080` render init constants with `madmax_res_w()` / `madmax_res_h()`, and the sun shadow size `0x640u` with `madmax_shadow_res()`.
   - `code_153.c` & `code_15c.c`: replace `0x320u` / `0x1c2u` (`800×450` SSAO / low-res particles) with `madmax_ssao_w()` / `madmax_ssao_h()`.
   - `code_158.c`: replace `0x258u` / `0x154u` (`600×340` fog volume) with `madmax_fog_w()` / `madmax_fog_h()`.
   - `code_15e.c`: replace `0x640u` (`1600` sun shadow map) with `madmax_shadow_res()`.

### 3. Build shader packer, compile shaders & link Switch `.nro` (WSL)
```bash
export WORK=/path/to/mad-max-nx-work
export DUMP_DIR=/path/to/dump

# Build host libgcn_recompiler + tools/shaders/pack
./port/tools/build_shader_pack_wsl.sh

# Compile Switch object files with ninja
./port/tools/build_wsl.sh

# After compiling recorded .rec shaders into $WORK/shader-cache, optimize .dksh SASS:
mmnx-tool fix-dksh "$WORK/shader-cache"

# Pack shaders.bin and link mad-max-nx.nro
./port/tools/link_wsl.sh
```

## ⚙️ Configuration

Place [`mad-max-nx.toml`](port/games/madmax/mad-max-nx.toml) next to `mad-max-nx.nro` in `/switch/mad-max-nx/` on your SD card:

```toml
[game]
buttons = "nintendo"

[picture]
frame_limit = 30
scene_height = 540
upscaler = 3

[debug]
anisotropy = 4
journal_direct = false
trace_files = false
heartbeat_seconds = 3
```

- `buttons = "nintendo"` — Nintendo Switch button layout (`A`/`B`/`X`/`Y`).
- `scene_height` — internal render height (`432`, `504`, `540`, `576`, `648`, `720`, or `1080`). `540` renders at `960×540` with `480×270` SSAO, `320×180` fog volume, and `1024×1024` sun shadows.
- `upscaler = 2` — AMD FidelityFX Super Resolution 1.0 (EASU + RCAS) to 720p.
- In-game settings overlay: **L + R + Minus**.

## 🙏 Credits

- **Avalanche Studios and Warner Bros. Interactive Entertainment** — creators of *Mad Max* (2015). This is an unofficial fan project with no affiliation.
- **YottaImoto** — MAD-MAX-NX port.
- **[LoLrD](https://github.com/LoLrD/tlou-nx)** — `tlou-nx`, the PS4 static recompiler, Orbis runtime, and `deko3d` backend this port is built on.
- **[DevCrashDay](https://github.com/DevCrashDay/orbis_nx_ultimate_base)** — `orbis_nx_ultimate_base` (`dksh_fix` and `maxwell_schedule` Maxwell SASS rescheduler, ported to Rust in `tools-rs/src/dksh_fix.rs`).
- **[shadPS4](https://github.com/shadps4-emu/shadPS4)** and **[TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac)** — GCN shader recompiler and PM4/Orbis research.
- **[devkitPro](https://devkitpro.org)**, **[switchbrew](https://github.com/switchbrew/libnx)**, and **[fincs](https://github.com/fincs)** — `devkitA64`, `libnx`, `deko3d`, and `uam`.

## ⚖️ Legal

Unofficial fan project with no affiliation to Avalanche Studios, Warner Bros., Sony Interactive Entertainment, or Nintendo. *Mad Max* is a trademark of its respective owners. You must provide your own legally obtained copy of the game; this repository contains no game files, no lifted game code, and no game shaders.

Licensed under the **GNU General Public License v3.0** (`LICENSE`). See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) and [`port/THIRD_PARTY_NOTICES.md`](port/THIRD_PARTY_NOTICES.md) for third-party component licenses.
