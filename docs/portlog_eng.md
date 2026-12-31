# Mad Max NX — Porting Journal (Mad Max PS4 → Nintendo Switch)

*[Русская версия (Russian)](portlog_rus.md)*

Base: PS4 x86-64 → AArch64 static recompiler + `deko3d` renderer from https://github.com/LoLrD/tlou-nx.
Additional borrowed ideas: `dksh_fix` and the Maxwell SASS rescheduler `maxwell_schedule` from https://github.com/DevCrashDay/orbis_nx_ultimate_base (ported to Rust in `tools-rs/src/dksh_fix.rs`).
Target game: *Mad Max* PS4 (`CUSA00054`, v1.04, PS4 SDK 2.50).
Test hardware: Mariko Nintendo Switch (`emuMMC`, `hoc.kip`).
Port author: `YottaImoto`.

---

## 1. Reconnaissance & Toolchain Setup (2026-12-27)

**Executable and asset analysis.**
- Avalanche Engine (PS4 SDK 2.50), `eboot.bin` + 5 game PRX modules (`eff`, `frag`, `guif`, `guix`, `io`).
- The static lifter generated 607 C translation units (`code_*.c`), section images (`image.bin` + 5 `*_image.bin`, ~22 MB total), and relocation/import tables.
- Wrote a native Rust CLI tool `mmnx-tool` (`tools-rs/src/main.rs`):
  - PS4 FPKG reading/decryption (XTS-AES + PFS/PFSC),
  - Avalanche `.tab`/`.arc` and `SARC` sub-archive parsing, `DDSX` texture header inspection,
  - streaming extraction of the minimal PlayGo set (`game0.arc`, `game1.arc`, `game2.arc` ≈ 5.1 GB, avoiding copying all 18 archives during bring-up) + generation of an empty valid `shaders.bin` (`PackHead`) for initial live shader capture.
- Configured `.nro` builds via WSL (`ninja` + Docker `devkitpro/devkita64`, script `port/tools/link_wsl.sh`) and a native WSL shader packer (`SPIRV-Cross` + `lz4` + `gcn_recompiler` + `uam` + `pack`, built with `clang++ 18.1.3`, script `port/tools/build_shader_pack_wsl.sh`).

---

## 2. Bring-up: From NRO Boot to Live 3D Gameplay (2026-12-28, Run 1 – Run 14)

The first 14 runs on real Switch hardware sequentially cleared loader, memory, threading, Bink2, XVM, and `deko3d` blockers:

| Run | Symptom / Result | Root Cause & Fix |
|---|---|---|
| **Run 1–3** | `STOP: no shaders at romfs:/shaders.bin` / `from another build` | Fixed RomFS staging path (`inside/shaders.bin`) and synced `maker` / `GCN_BUILD_ID` between `pack` and `.nro`. |
| **Run 4** | `STOP: cannot map 2097152 KB at 0x1540000000` | Switch address space / direct pool reservation limit — configured 39-bit memory window and mapping. |
| **Run 5–6** | `CRASH: signal 259/257` in `main` | Missing imports and early PRX / runtime initialization. |
| **Run 7** | `CRASH` in `BinkAsy0` / `BinkAsy1` (at `0x18` / `0x60002581bd`) | `_Thread_local u64 key_values[256]` does not work on Switch `libnx` (`tpidr_el0 == 0`). Moved `pthread_keys[256]` into `struct GuestThread` (`runtime.h`, `thread.c`) and added atomic serialization to the crash handler (`host_switch.c`). |
| **Run 8** | Reached `flips: 14`, but 0 exported shaders, 926 MB C-heap, then `STOP: guest longjmp(...)` | 1) Stub `sceLibcMspaceMalloc` returned C-heap outside the GPU-visible window → implemented a thread-safe 32-bin coalescing allocator with arbitrary `memalign` over `[ms->base, ms->base + ms->cap)` (`libc.c`).<br>2) Implemented native AArch64 `imp_setjmp` (`b setjmp`) + `imp_longjmp` with 8×256-byte `jmp_buf` slots per `GuestThread` — brought Avalanche's XVM UI engine to life. |
| **Run 9** | 980 flips, endless Bink2 spam about `SCE_KERNEL_WB_ONION`, `WatchDoge` crash at 77s | `sceKernelVirtualQuery` (`memory.c`) returned the wrong memory type. On Switch memory is unified and CPU-cached: returned `type = 0` (`WB_ONION`) and `flags = 2 \| 16`. |
| **Run 10** | 2932 flips, black screen despite 2.45M draw calls; `CRASH` in `CpuFragmentThread0` | Fixed simultaneous VS+PS export (`draw.cpp`), enabled non-pausing export (`export.cpp`), and added auto-incrementing `_000.rec` suffixes (`export.h`). |
| **Run 11–12** | **FIRST LIVE 3D PICTURE ON SWITCH!** Reached the main menu | Found the black-screen root cause: PS4 SDK 2.50 default scissor/target mask registers (`PA_SC_SCREEN_SCISSOR` `0x0C/0x0D`, `PA_SC_WINDOW_SCISSOR` `0x81/0x82`, `CB_TARGET_MASK` `0x8E`, `PA_SC_GENERIC_SCISSOR` `0x90/0x91` = `16383×16383` / `0xFFFFFFFF`) were missing in `base/gpu/pm4/commands.c` — previously `state.cpp` intersected them with zero and clipped every draw call to `1×1` pixel. |
| **Run 13–14** | Main menu, New Game, intro cutscene, and **first live 3D gameplay** | At `1920×1080` (`1785/614/1866 MHz`) the game ran at ~6 FPS (`145 ms` GPU busy), no audio, green artifacts in cutscene. Exported and compiled ~300 shaders. |

---

## 3. Resolution Scaling, FSR 1.0 & Audio (2026-12-28, Run 15 – Run 17)

### Run 15 — Dropping Render Resolution from 1080p to 960×540 + FSR 1.0 → 720p
- Patched all 7 `1920×1080` (`0x780`/`0x438`) init sites in `generated/code_151.c` to call `madmax_res_w()` / `madmax_res_h()` from `games/madmax/natives/madmax.c` (driven by `scene_height = 540` and `upscaler = 2` in `mad-max-nx.toml`).
- Fixed a black-screen regression in `image_screen()` (`base/gpu/dk/textures.cpp`): it required `surface.pitch == screen->pitch`, whereas PS4 `2D_THIN1` tiling rounds `pitch` for `960` up to `1024`. Added a `surface.pitch >= screen->pitch` fallback — picture returned immediately.

### Run 16 — First Live Audio & 11 FPS at 960×540
- Added `sound_lock` and diagnostics in `sound_switch.c` — audio came alive in both the Avalanche intro video and gameplay, though with heavy stuttering.
- **Run 16 telemetry** (`1785 / 614 / 1866 MHz`, `960×540 + FSR`):
  - `frame time = 92.5 ms` (~10.8 FPS), `GPU busy = 72.3 ms` (2× faster than 1080p), `between batches = 25.5 ms`.
  - **`data waits = 1.00/frame, 60.44 ms/frame`** — every frame 1 texture triggered a synchronous GPU wait in `load()`.
  - Fixed-resolution intermediate targets **`SSAOMain` / `lowresparticle` (`800×450`)** and **`fogvolume` (`600×340`)** did not scale with `960×540` and consumed **23.2 ms** of GPU time (~33% of the frame).
  - Compiled 13 new shaders (total **315 variants / 290 programs**, 0 missing).
  - Visual bug reported: **sunlight cut off ~10 meters around Max**.

### Run 17 — Multi-Port Stereo Mixer & SSAO / FogVolume Downscaling
- **Audio stutter root cause:** during video playback, `port 1` (FMOD, 256 samples) and `port 4` (Bink2, 768 samples) were both open (`type == 0`) and serialized into one `audout` queue; in gameplay, 6 × 256-sample buffers left only 32 ms of headroom.
- **Audio fix (`sound.c`, `sound_switch.c`):** dedicated high-priority `audout mixer` thread, independent `16384`-frame ring buffers per port, and `10 × 512` (~106 ms) hardware buffers. **Audio completely fixed** in both video and gameplay.
- **Downscaled fixed-res passes** (`code_153.c`, `code_158.c`, `code_15c.c`, `madmax.c`):
  - `SSAOMain` + `lowresparticle`: `800×450 → 480×270` (`9.60 → 4.40 ms`),
  - `fogvolume`: `600×340 → 320×180` (`9.66 → 2.80 ms`).
- Disabled `trace_files` and `journal_direct` in `mad-max-nx.toml`.
- **Run 17 telemetry:** `frame time = 76.5 ms` (13–14 FPS), `GPU busy = 57.9 ms` (**−14.4 ms**), `0 programs missing`, while `data waits = 46.85 ms` pinpointed `0x2ca598000` (`960×540 RGBA8`, 2.36 MB).

---

## 4. Maxwell SASS Scheduling, Eliminating the 47 ms Stall & Fixing 10 m Sunlight (2026-12-29, Run 18 – Run 21)

### Run 18 — Rust Port of `dksh_fix` + `maxwell_schedule` & Per-Slice `htiles[]`
- Ported `dksh_fix` + `maxwell_schedule` (including the independent equivalence & hazard verifier) from https://github.com/DevCrashDay/orbis_nx_ultimate_base to Rust in `tools-rs/src/dksh_fix.rs` (`mmnx-tool fix-dksh`).
  - Cross-checked against the reference `dksh_fix.py`: **60/60 byte-exact match**.
  - Rescheduled **411/610** cached `.dksh` files: **`563,831 → 482,243` modeled cycles (−14.5%)**.
- Added per-slice `htiles[16]` tracking in `dk.h` / `pass.cpp` / `layers.cpp` so `layers_settle()` preserves adjacent shadow cascades.
- Fixed `link_wsl.sh` to package the freshly built `shader-pack-out/shaders.bin` into RomFS.
- **Run 18 telemetry:** `GPU busy` dropped to **55.3 ms**, `frame time = 71.1 ms` (~14 FPS). `buf_write_big` caught the exact culprit behind the `45 ms` `load_wait` — compute shader **`00000000338a9e88`** (PS4 `Gnm::copyData`/`fillData`).

### Run 19 — Eliminating `data waits` (`46.85 → 0.00 ms`) & Fixing `e-45` Denormals
- **Removed the 45 ms CPU stall:** intercepted both copy (`images_copy` GPU→GPU) and fill (`images_fill` without `guest_wait`) modes of `00000000338a9e88` in `draw.cpp`.
  - **`data waits`: `46.85 ms → 0.00 ms`**
  - **`between batches`: `22.24 ms → 0.03 ms`**
  - **`frame time` matched `GPU busy`** (`57.4 ms == 57.4 ms` in heavy Wasteland scenes, `39.9–48.2 ms` in lighter views, up to 30 FPS looking at the sky) — port became **100% GPU-bound**.
- **Fixed Maxwell FTZ denormal bug in 7 shaders (`pack.cpp` `adapt()`):**
  - 6 sunlight shaders (including `743004ba`) emitted `floatBitsToUint(... ? 0.0 : (... ? 1.401298e-45 : 2.802596e-45))` for cascades 0/1/2, and `29138ed3` used `1.401298e-45` for edge masks. Maxwell FTZ flushed `e-45` to zero (`0u`). Rewrote all 7 to integer `0u / 1u / 2u` (`0` denormals remaining).

### Run 20 — Fixing HTILE Clears for Cascades 1 & 2 + First 921 MHz GPU Run
- `cs338_fill` logs in Run 19 revealed the **exact root cause** of the 10 m sunlight cutoff:
  - `cs338_fill` cleared 3 `0x40000` HTILE buffers (`val = 0xfffffff0`): `0x2cb8f0800`, `0x2cb9f1000`, `0x2cbaf1800`.
  - In `DB_HTILE_DATA_BASE`, the game passed `0x2cb8f0800` (`slice 0`), `0x2cb9b1000` (`slice 1`), `0x2cba71800` (`slice 2`) — pre-subtracting AMD GCN's hardware `slice * 0x40000` offset!
  - Consequently, `meta_clear` only matched Cascade 0, while **Cascades 1 & 2 were never cleared** and stayed at `0.0` (full shadow past 10 m).
- **Fix (`pass.cpp`, `draw.cpp`):** computed the effective shifted HTILE address (`ha + slice * tx * ty * 4`) for `slice > 0`, and registered/cleared `0xfffffff0` / `0xf0` HTILE fills via `meta_register` + `meta_clear`.
- **Run 20 telemetry** (Mariko `1785 / 921 / 1866 MHz`, 6-minute crash-free playthrough):
  - `shadow_clear`: **all 3 cascades (`slice 0, 1, 2`) received `clear=1 z=1.00`** — **confirmed on hardware: full-distance sun lighting across the entire Wasteland!**
  - `data waits = 0.00 ms`, `between batches = 0.02 ms`, **`1030 MB` RAM free**.
  - **921 MHz GPU FPS:** Wasteland `40–46 ms` (**22–25 FPS**), combat/cutscene `35–42 ms` (**23–28.5 FPS**), light scenes/map `33.3 ms` (**locked 30 FPS**, `GPU busy 14 ms`).
  - Collected 25 newly exported `.rec` shader variants (fixing Chumbucket's missing head in cutscene → **333 shaders / 307 programs**).

### Run 21 — `safe_log2` Guard, `1024×1024` Shadows & 7 Upstream `tlou-nx` PRs
- Cherry-picked 7 clean `base/` PRs from `LoLrD/tlou-nx` (`#57`, `#56`, `#30`, `#37`, `#39`, `#28`, `#29`) covering `pass.cpp`, `state.cpp`, `processor.c`, `queue.c`, `libc.c`, `files.c`, and `thread.c`.
- Reduced sun shadow maps `1600×1600 → 1024×1024` (`madmax.c`, `code_151.c:8981`, `code_15e.c:8154`); shifted HTILE lookup automatically scaled (`0x40000 → 0x10000` per slice).
- Added `safe_log2(x) = log2(max(x, 1.17549435e-38))` across all 55 shaders using `log2()`, recompiled 333/333 shaders and ran `mmnx-tool fix-dksh` (52 modified, `132,313 → 115,955` cycles, −12.4%).
- **Run 21 telemetry (921 MHz GPU):** Chumbucket's head renders cleanly at **25–27 FPS** in close-up cutscenes; heavy Wasteland frames sit at **41–46.5 ms** (`0.02 ms` between batches, 100% GPU-bound). Profiled the exact top GPU bottlenecks (`599685d6` SSAO `3.33 ms`, `63a53db7`+`70eb36ab` HQBlur `3.19 ms`, `743004ba`/`96aff57b` SunLight `3.1–3.8 ms`, `29138ed3` 32-step FXAA `2.03 ms`, `338a9e88` HTILE CS `1.07 ms`, FSR `1.73–1.85 ms`).

### Run 22–24 — Sharp 720p UI, Major GPU Optimization Pass & 30 FPS in Wasteland
- **GPU optimizations (`~8–10 ms` saved):**
  - Skipped redundant PS4 HTILE compute dispatches (`00000000338a9e88`, `0xfffffff0`/`0xf0`) in `base/gpu/dk/draw.cpp` (`1.07 ms → 0.46 ms`).
  - Hand-optimized 5-tap depth-aware bilateral blur overrides (`port/games/madmax/shaders/63a53db7.glsl`, `70eb36ab.glsl`), cutting `HQBlur compute` from **`3.19 ms → 1.45 ms`**.
  - Added general 8-tap → 4-tap hardware `sampler2DArrayShadow` PCF reducer in `pack.cpp` `adapt()` (`743004ba`, `96aff57b`, and future sun-light variants).
  - Capped FXAA edge search from 32 iterations to 6 (`port/games/madmax/shaders/29138ed3.glsl`), cutting FXAA from `2.03 ms` @ 540p down to `0.96–1.39 ms` @ 720p.
  - Downscaled `SSAOMain` (`480×270 → 384×216`, `3.33 → 1.81–2.24 ms`) and `fogvolume` (`320×180 → 240×134`, `1.34 → 0.72–0.95 ms`), and set `anisotropy = 4` in `mad-max-nx.toml`.
- **Native 720p UI over 540p 3D (`sharp_screen`):**
  - Tested Avalanche's built-in dynamic resolution split in Run 22 (misaligned 3D because sky/lighting remained at 1.0 scale), then implemented clean `deko3d` swapchain upscaling (`sharp_screen`) in `video.c`, `dk.h`, `textures.cpp`, `pass.cpp`, `state.cpp`, and `screen.cpp` in Run 23: all 3D passes stay aligned at `960×540`, while the 2 `sceVideoOut` swapchain buffers render at native `1280×720` for razor-sharp HUD, menus, and subtitles.
  - Fixed the minimap road-line circular mask offset in Run 24 (`port/games/madmax/shaders/41e0f7f6.glsl` + dynamic `push_data.xscale/yscale` in `bind.cpp`), added `post_diag` logging to pinpoint the residual top-left `48%×47%` semi-transparent post-process ghost rectangle, and compiled 2 newly exported cave shaders (`7d5b66e2_002`, `a7f4c013_000` → **335 shaders / 308 programs**).
- **Run 23 hardware results (Mariko `1785 / 921 / 1866 MHz`):**
  - **Locked 30.0 FPS** (`19–33.5 ms` GPU, 60–80% GPU load in many Wasteland views!), **27–30 FPS** typical Wasteland traversal, **23–27 FPS** heavy cave/close-up scenes, with razor-sharp 720p UI and `0.00 ms` `data waits`.

### Run 25–29 — Stability, Locked 30 FPS Pacing, Offline Trophies, 100% Shader Precompilation & Switch Icons/Joy-Con
- **Ghost-Max top-left `48%×47%` rectangle eliminated (Run 26):**
  - Root cause: hardcoded PS4 1080p `800×450` and `1/600, 1/340` float pairs in `.rodata` (`G_11+0x4681c`, `0x44674`, `0x3f9c0`). Dynamically patched in `game_patch()` (`port/games/madmax/natives/madmax.c`) to match active SSAO/fog resolution.
- **Out-of-band `SimpleMspace` allocator (Run 26):**
  - Rewrote `SimpleMspace` in `port/base/runtime/libc.c` to store `MNode` metadata in host RAM with O(1) hash lookup, 32 segregated free bins, O(1) coalescing, and safe bad/double-free guards — permanently fixing the menu→gameplay `imp_sceLibcMspaceFree` crash when GPU textures overwrote in-band headers.
- **720p HUD clip-masks & locked 30.0 FPS pacing (Runs 27–28):**
  - Fixed 5 Avalanche UI `gl_FragCoord` clip-mask shaders (`41e0f7f6`, `ac34470d`, `4f886628`, `4c6e63db`, `704bdd75`) and generalized `push.xscale/yscale` injection in `bind.cpp` (minimap road mask fixed; some in-game menu text screens still lose text and remain under investigation).
  - Tuned FXAA (3-step, `3.10 → 0.86 ms`), `SSAOMain` (20-tap Alchemy SAO without grass/pebble shimmer), `HQBlur` (5-tap bilateral), set `SET_SKIP_LEVEL_FROM = "0"` (fixes ground tile seams), and achieved locked `30.0 FPS` (`150/150` frames at `33.33 ms`).
  - Upgraded the in-game port menu (`L + R + Minus`) with wider layout, live accent color & background opacity controls, and PC-style graphics settings.
- **Phase 1 — Offline Trophy System (Run 29):**
  - Implemented `sceNpTrophyRegisterContext` / `sceNpTrophyUnlockTrophy` (`port/base/runtime/services.c`), persistent `user/trophies.dat`, auto-Platinum check, top-right 5-second toast popup (`PANEL_TROPHY`), all 50 `CUSA00054` / `NPWR07032_00` trophies in EN + RU (`madmax_trophies.h`), and a dedicated **Trophies** tab in the port menu.
- **Phase 2 — Full Offline Shader Precompilation (Run 29):**
  - Added Rust `mmnx-tool gen-shader-jobs` (`tools-rs/src/shaders.rs`) to parse all `1,363` `OrbShdr` PS4 GCN shaders (`1,048` unique hashes: `766 PS`, `259 VS`, `23 CS`) from `Shaders_F.shader_bundle`, learn Avalanche RenderBlock vertex layouts, synthesize `.rec` states via `foresee`, compile with `pack`, and reschedule with `mmnx-tool fix-dksh`.
  - Result: **`7,368 / 7,368` shaders compiled (`1,054` programs)**, `5,012` Maxwell SASS binaries rescheduled (`−14.0%` cycles), **`0 / 379` missed gameplay states** in `met`, packed into **`7.23 MB`** (`romfs:/shaders.bin`).
- **Phase 3 — Runtime Switch Button Icons & Original Joy-Con Diagram (Run 29):**
  - Extended `port/base/menu/icons.c` with `PAINT_BC3` and `PAINT_BC3_PACK` (detiled linear mip-0 FNV-1a hash matching, live-toggleable `Nintendo ↔ PS4` in port menu, zero proprietary assets redistributed).
  - Replaced all 22 PS4 button prompts in Mad Max's `1536×56` `DXT5` font strip with Switch Kenney glyphs, and built an original procedural Rust vector **Joy-Con Grip** `360×224` diagram (20 layers: silhouette, ink lines, glow, 17 amber highlights matching Switch `A/B/X/Y`, `L/R/ZL/ZR`, `−/+`, Capture/Home) + `68×68` Switch HUD D-Pad packed into `romfs:/joycon_pack.bin` (`33.4 KB`).

---

## 5. Performance Progression Summary (Mariko Switch)

| Run | Resolution / Key Changes | Clocks (CPU / GPU / RAM) | Frame Time | GPU Busy | Data Waits | Measured FPS |
|---|---|---|---:|---:|---:|---|
| **Run 14** | 1920×1080 baseline, no sound | `1785 / 614 / 1866 MHz` | ~165 ms | ~145 ms | — | ~6 FPS |
| **Run 16** | 960×540 + FSR 1.0, initial audio | `1785 / 614 / 1866 MHz` | 92.5 ms | 72.3 ms | 60.44 ms | ~10.8 FPS |
| **Run 17** | + stereo mixer, SSAO 480×270, Fog 320×180 | `1785 / 614 / 1866 MHz` | 76.5 ms | 57.9 ms | 46.85 ms | ~13–14 FPS |
| **Run 18** | + Rust `maxwell_schedule` (−14.5% cycles) | `1785 / 614 / 1866 MHz` | 71.1 ms | 55.3 ms | 44.91 ms | ~14 FPS |
| **Run 19** | + `00000000338a9e88` GPU copy/fill intercept, denormal fix | `1785 / 614 / 1866 MHz` | **40–57.4 ms** | **40–57.4 ms** | **0.00 ms** | **17.5–25 FPS** |
| **Run 20** | + shifted per-slice HTILE clear (3-cascade sun) | `1785 / 921 / 1866 MHz` | **33.3–46.8 ms** | **33.3–46.8 ms** | **0.00 ms** | **22–28.5 FPS** *(30 light/map)* |
| **Run 21** | + 7 `tlou-nx` PRs, `1024×1024` shadows, `safe_log2`, 333 shaders | `1785 / 921 / 1866 MHz` | **35.8–46.5 ms** | **35.8–46.5 ms** | **0.00 ms** | **22–27 FPS** *(30 light/map)* |
| **Run 23** | + 720p `sharp_screen` UI, 5-tap blur, 4-tap PCF, 6-step FXAA, HTILE skip, `aniso=4` | `1785 / 921 / 1866 MHz` | **33.3–37.8 ms** *(19–37 ms GPU)* | **19.2–37.7 ms** | **0.00 ms** | **27–30 FPS** *(locked 30 in open Wasteland; 23 heavy cave)* |
| **Run 27–29** | + OOB `SimpleMspace`, ghost-rect fix, 3-step FXAA, 20-tap SAO, Trophies, **7,368 shaders**, Switch icons & Joy-Con | `1785 / 921 / 1866 MHz` | **33.33 ms** *(150/150 locked)* | **~18–31 ms** | **0.00 ms** | **Locked 30.0 FPS** |

---

## 6. Roadmap

1. **Verify Run 29 & fix remaining missing menu text:**
   - Pull Run 29 Switch logs and fix remaining in-game menu screens where text is still missing under `sharp_screen` 720p HUD scaling.
   - Verify Switch button icons in main menu/HUD, Joy-Con Grip diagram in tutorials, Trophies tab + toast popup, and shader stutter elimination across new regions.
2. **Remaining polish & performance:**
   - Configure `gpu_memory_still()` (`madmax.c`) to reduce CPU cache writebacks; benchmark stock/handheld clocks (`1020/460`, `1581/768`, `1785/921`).
   - Check Settings → Controls streamed diagrams (`control_img_ps4_ogc/veh`) once full game archives (`game3..16.arc`) are unpacked.
3. **Full-game texture downscaler (`tools-rs` / `mmnx-tool`):**
   - Streaming repacker for all 18 `.tab`/`.arc` archives from legal user dumps for compact SD card installs.
