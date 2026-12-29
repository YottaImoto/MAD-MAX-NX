# Third-party notices

| Part | Source | License |
| --- | --- | --- |
| `base/third_party/atrac9` | [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9), Alex Barney, made faster on ARM by [OlympusPort](https://github.com/KaueSantosOFC/OlympusPort), KaueSantosOFC, who gives the folder as MIT too | MIT |
| `base/third_party/atrac9_fast` | the same [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9), Alex Barney, with the changes of OlympusPort; the transform, the reading of codes, the scaling and the output are rewritten here with vector instructions | MIT |
| `base/third_party/minimp3` | [minimp3](https://github.com/lieff/minimp3) | CC0-1.0 |
| `base/third_party/uam` | [uam](https://github.com/devkitPro/uam) by fincs with [Mesa](https://www.mesa3d.org) inside, a tool on the Mac only; patches of [SwitchWakerHD](https://github.com/centollOS/SwitchWakerHD), of the ports made from [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx) by ChanseyIsTheBest and of this port, each named in its `PATCHES.md` | zlib (uam), MIT (Mesa), `LICENSE`; MPL-2.0 (SwitchWakerHD), `LICENSE-MPL-2.0`; GPL-3.0 (the other patches) |
| `base/gpu/stretch/easu.frag`, `rcas.frag` | [AMD FidelityFX Super Resolution 1.0](https://github.com/GPUOpen-Effects/FidelityFX-FSR), Advanced Micro Devices, rewritten for the GPU of the Switch after [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx); `LICENSE-FSR` | MIT |
| `base/gpu/stretch/mako.frag` | [MAKO Scaler](https://github.com/eugeniosegala/MAKO), Eugenio Segala and contributors, `spatial_scaling.comp`, rewritten for the GPU of the Switch after [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx) | GPL-3.0-or-later |
| `base/third_party/lsfg-deko3d` | lsfg-deko3d by PalindromicBreadLoaf, only the part that runs on the console, from NaGaa95's Cemu-nx 1.3.3; no shader of Lossless Scaling is inside | GPL-3.0-or-later |
| `base/gpu/dk/waves.h`, `base/gpu/dk/between.cpp` | the thread of the screen after [blacklight_reswitch](https://github.com/lemasterxar5/blacklight_reswitch) and [celosia-nx](https://github.com/lemasterxar5/colosia-nx) by lemasterxar5, the order of the work in waves after [gtav-nx](https://github.com/LoLrD/gtav-nx) | GPL-3.0-or-later |
| `base/platform/switch/video_switch.c`, `base/platform/switch/movie_unit_switch.c` | pictures copied by the video unit and its driver kept open, after `tools/switch/nxvideo` of [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx) by ChanseyIsTheBest and the ports made from it, culdcept-nx and pgr3-nx | GPL-3.0 |
| `base/third_party/smaa`, `base/gpu/smooth` | [SMAA](https://github.com/iryoku/smaa), Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez; the edges with three samples and the mask after [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx) | MIT |
| `base/gpu/pm4` | after the command processor of [shadPS4](https://github.com/shadps4-emu/shadPS4) | GPL-2.0-or-later |
| `base/runtime/decoder.c`, `base/runtime/saves.c` | after the runtime of [tlou-remastered-pc](https://github.com/ravencaio/tlou-remastered-pc) and shadPS4 | GPL-2.0-or-later |
| three small programs in `base/gpu/pm4/commands.c` (`clear_pixel`, `dummy_pixel`, `screen_vertex`) | built into the graphics library of the PS4, as they stand in `gnmdriver.cpp` of [shadPS4](https://github.com/shadps4-emu/shadPS4) | GPL-2.0-or-later (shadPS4) |
| `base/runtime/names.txt` | names of the system functions of the PS4 this game calls, as they stand in `scripts/ps4_names.txt` of [shadPS4](https://github.com/shadps4-emu/shadPS4) | GPL-2.0-or-later |
| `base/third_party/gcn-recompiler` | shader translator of shadPS4 packed as a library by [TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac), with boost, fmt, magic_enum, sirit and SPIRV-Headers inside | GPL-2.0-or-later; BSL-1.0, MIT, BSD-3-Clause |
| `tools/switch/maxwell.txt` | names of GPU registers from [deko3d](https://github.com/devkitPro/deko3d) 0.5.0 by fincs | zlib |
| `base/third_party/lz4` | [LZ4](https://github.com/lz4/lz4), files of `lib`, Yann Collet | BSD-2-Clause |
| `base/third_party/stb_truetype` | [stb_truetype](https://github.com/nothings/stb) 1.26 by Sean Barrett, with the compiler warning fixes of [Dear ImGui](https://github.com/ocornut/imgui); its notice is at the end of the file | MIT or public domain |
| `base/third_party/kenney` | the Nintendo Switch font of [Input Prompts](https://kenney.nl/assets/input-prompts) 1.5A by [Kenney](https://www.kenney.nl), the buttons in the hints of the game | CC0-1.0 |
| `base/third_party/roboto` | [Roboto](https://github.com/googlefonts/roboto) Medium, Google, the font of the settings menu | Apache-2.0 |
| `tools/switch/build_forwarder.py`, `tools/switch/forwarder.sh` | from the tools of [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx) by ChanseyIsTheBest and the ports made from it; the loader is [nx-hbloader](https://github.com/switchbrew/nx-hbloader), taken from its own repository and built here | GPL-3.0; ISC |

## Not in this repository

The program for the Switch is linked with [libnx](https://github.com/switchbrew/libnx) (ISC), [deko3d](https://github.com/devkitPro/deko3d)
(zlib) and the libraries of devkitA64 from the `devkitpro/devkita64` image. The tools and the program for the Mac are linked with
[SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) (Apache-2.0) from the Vulkan SDK, or from its own repository in the build
with Docker. That build also takes LLVM, FFmpeg and the other tools named in `tools/docker/Dockerfile` from where they are published.

No file of the game, no key and no picture or sound of it are here.
