# Building The Last of Us for the Switch

You build the game yourself, from your own copy. One command does everything: it checks your files, builds the game and makes a
folder for the SD card.

> [!NOTE]
> **Not run from start to finish yet.** The steps inside are the ones we run ourselves on a Mac, but nobody has gone the whole way
> with this command, on Windows, Linux or macOS. The sizes below are estimates. If a step fails, please
> [open an issue](https://github.com/LoLrD/tlou-nx/issues/new) with the last lines on your screen and your system (Windows, Linux
> or macOS, Intel or ARM). Do not attach files of the game or anything the build made.

Everything made here holds the code and the data of the game. It is for you alone, see
[Keeping it clean](../README.md#keeping-it-clean).

## What you need

- Your own copy of The Last of Us Remastered for the PS4, `CUSA00557` with update **1.11**, see
  [Your game files](#your-game-files).
- A computer with Windows, Linux or macOS, **16 GB** of memory and about **46 GB** of free disk space besides the game itself.
- **Docker**, installed and running: [Docker Desktop](https://www.docker.com/products/docker-desktop/) on Windows and macOS,
  [Docker Engine](https://docs.docker.com/engine/install/) on Linux.
- A first generation Switch that can run homebrew, and about 29 GB free on its SD card.

## Your game files

One folder with the files of the game, decrypted and unpacked on your own console, about 50 GB:

```
any name/
  eboot.bin
  data.psarc
  patch.psarc
  build/ps4/main/     the levels, the sound and the movies
  sce_module/
  sce_sys/
```

- The game and its update must be **together**. If you have them in two folders, copy the files of the update over the files of
  the game and let them replace the old ones.
- Leave `eboot.bin` as the dump made it. The port knows the places of update **1.11** by heart, so another version will not do. It
  does not matter which program made the dump: the build looks at the code of the game inside the file. A copy with the known fan
  fix for the crash when a thrown thing hits somebody is fine too.

The command checks all of this before it starts, and never changes your files.

## Build

1. Get this repository: `git clone https://github.com/LoLrD/tlou-nx.git`, or Code > Download ZIP on its page and unpack it.
2. Open a terminal in its folder, the one with `build.sh` and `build.ps1` in it. On Windows: open the folder in File Explorer,
   click the address bar, type `powershell` and press Enter.
3. Run one command with the path to your game.

Windows (PowerShell):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 "D:\The Last of Us"
```

Linux and macOS:

```bash
./build.sh "/path/to/The Last of Us"
```

That is all. The command:

1. checks Docker, your files and the free space, and says in plain words what is wrong;
2. prepares the build tools, one time, this needs the internet;
3. translates the code of the game and compiles it;
4. packs the archives of the game so that the console reads them faster;
5. decodes the long sounds behind the crowded places, so that the console does not have to;
6. translates the shaders, the longest step;
7. puts the program together;
8. makes the movies smaller.

The first build takes hours. You can stop it with Ctrl+C or turn the computer off: the same command goes on from where it stopped.

When it says "Ready", the folder for the SD card is `out/sd/switch`. To put it on another disk, write a second folder after the
first one: `./build.sh "/path/to/The Last of Us" "/path/to/another disk"`.

## Install

1. Copy the folder `out/sd/switch` to the root of the SD card. It holds:

   ```
   switch/tlou-nx/tlou-nx.nro            the program
   switch/tlou-nx/tlou-nx-shaders.bin    its shaders
   switch/tlou-nx/game/                  your game, packed for the Switch
   ```

2. Start it from its own icon on the HOME menu, see below, or from the Homebrew Menu. Open the Homebrew Menu by holding R while you
   start a game, not from the album: the album gives a program far less memory.

Saves, `tlou-nx.toml` with the settings and `log.txt` appear in `/switch/tlou-nx` too.

## The icon on the HOME menu

Started from its own icon, the game gets all four cores of the processor. From the Homebrew Menu it gets three and is slower.

The icon is a small NSP made on your computer. It needs `prod.keys`, the keys of your own console. Only `header_key` and
`key_area_key_application_00` are read from the file, and nothing is stored. After the build:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Icon "D:\prod.keys"
```

```bash
./build.sh --icon "/path/to/prod.keys"
```

If you gave the build a second folder for the result, give it here too: `-Result "E:\folder"` on Windows, or a second path after
the keys on Linux and macOS.

Install `out/sd/The Last of Us Remastered.nsp` with an installer of your choice, the console needs signature patches for it. Do it
once: the icon starts the program from the card, so a new build only replaces the files there. Never share the NSP or the keys.

## After an update of the port

`git pull`, or download the ZIP again and unpack it over the old folder, then the same command. It does again only what changed.

Copy from `out/sd/switch/tlou-nx` to `/switch/tlou-nx` on the card:

- `tlou-nx.nro` and `tlou-nx-shaders.bin`, **always both**: a program and shaders from different builds do not fit together;
- if you come from 0.1.0, `game/ready-sounds.bin` too, about 0.8 GB, into the folder `game`. The game sounds the same without it,
  only runs slower.

Everything else in the folder `game`, saves and settings stay.

## Free the disk space again

What the build keeps for the next time, about 10 GB, is inside Docker. If you do not plan to build again:

```bash
docker volume rm tlou-nx-work
```

```bash
docker image rm tlou-nx-build
```

## Problems

The command names most problems itself. A few need more words:

- **"not enough memory for Docker"**: on Windows and macOS Docker gets only a part of the memory of the computer.
  - macOS: Docker Desktop > Settings > Resources, set at least 8 GB, 12 is better.
  - Windows: make a text file `.wslconfig` in your user folder (`C:\Users\you`) with the two lines below, run `wsl --shutdown` and
    start Docker Desktop again.

    ```
    [wsl2]
    memory=12GB
    ```
- **The computer slows to a crawl while building**: let the build do fewer things at once. Linux and macOS:
  `JOBS=2 ./build.sh "/path/to/The Last of Us"`. PowerShell: `$env:JOBS = 2`, then the usual command.
- **A step failed**: the end of its log is on the screen, the whole log is in `out/logs/`. Run the command again. If it fails at the
  same place, [open an issue](https://github.com/LoLrD/tlou-nx/issues/new) with the last lines of that log and your system.

# For developers: step by step on a Mac

This is how we build the port ourselves, on macOS with Apple silicon, without the one command. Nobody has walked this whole way on
a computer that had nothing yet either.

### 1. Folders

The port expects a few folders beside it, so give it a folder of its own:

```
tlou/
  tlou-nx/          this repository
  data/CUSA00557/   your copy of the game: eboot.bin, sce_sys, sce_module, build and the rest
  sysroot/          headers of the Switch, step 2
  venv/             Python, step 2
```

The game is disc `CUSA00557` with update 1.11, both in one folder, decrypted. `eboot.bin` stays in its SELF wrapper. After step 2,
check that it is the right one and that no file is missing:

```bash
../venv/bin/python tools/docker/game_folder.py files ../data/CUSA00557
```

It says `Your game files are complete.` or what is wrong with them.

Run every command below in the folder of the repository.

### 2. Tools, one time

You need the command line tools of Xcode, [Homebrew](https://brew.sh), [Docker](https://docs.docker.com/desktop/setup/install/mac-install/)
and the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac) in its usual folder, `~/VulkanSDK`. Then:

```bash
brew install ninja cmake ccache lz4 ffmpeg python
```

```bash
python3 -m venv ../venv && ../venv/bin/pip install iced-x86 numpy cryptography pillow
```

The headers of the Switch come out of the image of devkitPro:

```bash
mkdir -p ../sysroot/devkitA64 ../sysroot/libnx ../sysroot/portlibs/switch
```

```bash
docker run --rm -v "$PWD/../sysroot:/out" devkitpro/devkita64:20260219 bash -c 'cd /opt/devkitpro && cp -r devkitA64/aarch64-none-elf devkitA64/lib /out/devkitA64/ && cp -r libnx/include libnx/switch.specs /out/libnx/ && cp -r portlibs/switch/include /out/portlibs/switch/'
```

### 3. Pack the game

The archives are packed again so that the console reads them faster, and the movies become smaller. The long sounds
behind the crowded places are decoded beforehand, without any loss. The game goes from about 50 GB to 28.

```bash
tools/pack/pack_game.sh
```

```bash
tools/pack/ready_sounds.sh
```

```bash
tools/pack/movies.sh
```

All can be stopped and started again. The first and the last go on from where they were, the sounds take a minute and begin
anew.

### 4. Translate and compile

The code of the game becomes C in `generated`, then a program for the Switch, not linked yet:

```bash
GENERATE=1 tools/mac/build.sh switch
```

Large textures are read smaller, or the memory of the console is not enough. This makes the list of what to change:

```bash
../venv/bin/python games/tlou/scripts/smaller_textures.py
```

### 5. Shaders

The longest step. Every shader of the game is found in its files and compiled for the GPU of the Switch, about 145 thousand
variants. Making the set again took us about twenty minutes, the first time takes longer.

```bash
tools/shaders/pack.sh
```

`not checked against the states met in the game` at the end is not an error. It is about records from our own runs.

### 6. The program

```bash
tools/switch/link.sh
```

The result is `out/switch/tlou-nx.nro`.

### 7. The icon on the HOME menu

Started from its own icon, the game gets all four cores of the processor. From the homebrew menu it gets three and is slower.

The icon is a small NSP made on your computer. It needs `prod.keys`, the keys of your own console, in `~/.switch/prod.keys`. Only
`header_key` and `key_area_key_application_00` are read from the file, and nothing is stored.

```bash
tools/switch/forwarder.sh
```

### 8. The card

```bash
tools/switch/card.sh
```

It says when something is missing. Then:

1. copy the folder `out/card/switch/tlou-nx` to `/switch` on the card;
2. install `out/card/The Last of Us Remastered.nsp` with an installer of your choice, the console needs signature patches for it;
3. start the game from its icon.

Saves, `tlou-nx.toml` with the settings and `log.txt` are in `/switch/tlou-nx` too.

### 9. After an update of the port

```bash
GENERATE=1 tools/mac/build.sh switch && ../venv/bin/python games/tlou/scripts/smaller_textures.py && tools/shaders/pack.sh && tools/switch/link.sh
```

Copy two files to `/switch/tlou-nx`, always both: `out/switch/tlou-nx.nro`, and `out/shaders/all.bin` under the name
`tlou-nx-shaders.bin`. Saves and settings stay.

If you come from 0.1.0, run `tools/pack/ready_sounds.sh` once and copy `../data/packed/ready-sounds.bin`, about 0.8 GB, to
`/switch/tlou-nx/game`.
