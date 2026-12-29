# tlou-nx

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/lolrd)

An unofficial native port of **The Last of Us Remastered** (PS4) to the first Nintendo Switch.

It is not an emulator and not a video stream. The code of the game is turned into C on a computer once and compiled for the
Switch like any other program, so the console runs the game itself. The picture is drawn by the GPU of the Switch through deko3d.

> [!WARNING]
> **Work in progress.** Only the prologue and the beginning of Boston have been played on a real console. Expect crashes, wrong
> pictures and slow moments, and keep more than one save.

**There are no files of the game here, and there is no ready program to download.** You need your own copy of the game, and you
build the program from it yourself.

> [!WARNING]
> **Forking, mirroring or sharing builds?** Read [Keeping it clean](#keeping-it-clean) first. The translated code of the game, its
> shaders and anything else made from your copy are the **copyrighted work of Sony and Naughty Dog** and must never be in a
> repository, release, NRO, NSP, mirror or download link.

## How it runs

20 to 30 frames a second in handheld mode at stock clocks, with drops to about 17 in the heaviest places. It is playable, not smooth:
expect it to slow down in crowds.

The clocks are 1020 MHz for the processor, 460.8 MHz for the graphics and 1600 MHz for the memory.

The scene is drawn a little smaller than the screen and sharpened to 720p. Text, signs and menus are always sharp.

## What works

- The prologue and the beginning of Boston, played through on a real console.
- Saves, movies, sound.
- The buttons of the Switch in the hints of the game, vibration, aiming by turning the console.
- A settings menu of its own over the game.

## What is not there yet

- **The rest of the story.** Nobody has played it through on the console yet.
- **TV mode.** Everything was tried and measured in handheld mode only.
- Factions, the online part of the game, and the store. They are not planned, and the port takes them out of the menu of the game.

It is an early version. There can be mistakes in the picture, errors in the game and crashes, more of them in the places nobody has
played on the console yet.

## What you need

- **Your own copy of The Last of Us Remastered for the PS4,** disc `CUSA00557` with update **1.11**, decrypted on your own
  console. The port knows the places of this exact version by heart, another one will not do.
- **A first generation Nintendo Switch that can run homebrew,** with about 29 GB free on the card.
- **A computer with Windows, Linux or macOS,** 16 GB of memory and [Docker](https://docs.docker.com/get-started/get-docker/). The
  files of the game take about 50 GB, the build needs about 46 GB more.

## Build and install

One command checks your files, builds everything and makes a folder for the card. Windows:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 "D:\The Last of Us"
```

Linux and macOS:

```bash
./build.sh "/path/to/The Last of Us"
```

It takes hours the first time, and goes on from where it was if you stop it. Then copy `out/sd/switch` to the card.

This command is new and **not run from start to finish yet**. If it stops on your computer, please open an issue with its last lines
and your system. All of it, the icon for the HOME menu and the steps for developers: **[docs/building.md](docs/building.md)**.

## Settings

Press **L + R + Minus** in the game. The game goes on behind the menu, so open it in a quiet place or on pause. The choice is kept.
Resolution, shadows, motion blur and frame generation change after the next start of the game, everything else at once.

| Page | What is there |
| --- | --- |
| Picture | resolution, upscaling, anti-aliasing, shadows, density of the world, detail, motion blur, limit of frames, [frame generation](docs/frame-generation.md) (off, needs files of yours) |
| Controls | vibration, aiming by turning the console and its speed, layout and signs of the buttons |

**Slow?** Lower the resolution. **Blurry?** Raise it. Shadows, density and detail already start at their lightest.

The same settings are in `tlou-nx.toml` beside the program on the card.

## Something broke

Open an issue and add `log.txt` from the folder `/switch/tlou-nx` on the card, the place in the game and what you did just before.
Never attach files of the game.

## How it works

| Part | Where | What it does |
| --- | --- | --- |
| Translator | `base/recomp` | turns the x86-64 code of the game into C |
| Runtime | `base/runtime`, `base/platform` | does what the system of the PS4 did: memory, threads, files, sound, controller |
| Picture | `base/gpu` | reads the drawing commands of the game and gives them to deko3d, or to Metal on the Mac |
| Shader translator | `base/third_party/gcn-recompiler`, `base/third_party/uam` | turns the shaders of the game into shaders of the Switch, on your computer, before the game starts |
| This game | `games/tlou` | everything that belongs to this game alone |
| Tools | `tools` | builds, packing, checks |

`base` and `tools` know nothing about this game, so other PS4 games can be ported with them. More:
[how it works inside](docs/architecture.md), [porting another game](docs/porting.md), [looking for errors](docs/debugging.md),
[frame generation](docs/frame-generation.md).

## Keeping it clean

This project only works because it **never gives away the work of Sony and Naughty Dog**. Every player builds their own copy from
their own game. If you fork this repository, mirror it or share builds with friends, the same rules apply to you.

Never give away any of these:

| What | Why it is not ours |
| --- | --- |
| Files of the disc, packed or not: `eboot.bin`, `.psarc`, movies, pictures, sound, text | the game itself |
| **Everything in `generated`** | the code of the game in another form |
| **The NRO or an NSP,** or any other program with the game inside | the same code, compiled |
| **Sets of shaders,** `shaders.bin`, `all.bin`, `tlou-nx-shaders.bin`, and the folder `out/shaders` | the shaders of the game in another form |
| The folder of the game on the card, saves, memory dumps and recorded shaders | data of the game |

- **Do not commit anything made from the game, even for a moment.** A deleted file stays in old commits.
- **The GPL does not help here.** It covers the code of the port. It gives no rights to the game, because nobody here owns it.
- Addresses, sizes and names of functions are our own work on our own copy and are fine. Code copied from the game is not.

If you find something of the game in this repository or in a fork, please open an issue, without attaching it.

## Thanks

This port stands on the work of other people:

- [shadPS4](https://github.com/shadps4-emu/shadPS4) and PS4Recomp: how the graphics of the PS4 work, and the translator of its
  shaders;
- [tlou-remastered-pc](https://github.com/ravencaio/tlou-remastered-pc) by ravencaio and
  [TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac) by Liawyer: the ways this very game was started elsewhere;
- [TLOUDecomp](https://github.com/cualquiercosa327/TLOUDecomp): none of its code is here, but it helped to understand how the game
  is built;
- [devkitPro](https://devkitpro.org), [switchbrew](https://github.com/switchbrew/libnx) and fincs: everything that makes programs
  for the Switch possible, [deko3d](https://github.com/devkitPro/deko3d) and [uam](https://github.com/devkitPro/uam);
- [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx) by ChanseyIsTheBest and
  [SwitchWakerHD](https://github.com/centollOS/SwitchWakerHD): the way to a fast port on this console;
- [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9) by Alex Barney and
  [OlympusPort](https://github.com/KaueSantosOFC/OlympusPort): the sound;
- [MAKO](https://github.com/eugeniosegala/MAKO) by Eugenio Segala, AMD FSR and SMAA: a sharp picture from a smaller one;
- LZ4, minimp3, stb, Kenney and Roboto: small things nothing works without.

Who made what and under which license: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

And Naughty Dog, for the game.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). Parts of other projects keep their own licenses.

The port is not connected with Sony, Naughty Dog or Nintendo. All names belong to their owners. Buy the game.
