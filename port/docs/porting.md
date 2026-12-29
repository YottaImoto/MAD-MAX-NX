# Porting a game

A new game is a new folder in `games`. If it needs an edit in `base` or `tools` to be named or found, the border is broken.

One checkout builds one game at a time: `generated` and `out` belong to it. `GAME=<name>` picks the game,
`games/default.txt` names the usual one.

## Tools

A Mac with Apple silicon, clang, ninja, cmake, ccache, Docker, the Vulkan SDK in `~/VulkanSDK`, and two folders next to the
repository: `venv`, Python with `iced-x86` and `numpy`, and `sysroot`, the headers of devkitA64, libnx and the Switch
portlibs. Linking for the Switch runs in the `devkitpro/devkita64` image. Rosetta is needed only for the x86 tests.

What differs from one computer to another lives in `local.env` next to the repository, never in git. It is a shell file and
every line of it is optional:

| Line | Meaning |
| --- | --- |
| `LOCKS` | folder of the queues for heavy work, `locks` next to the repository when absent |
| `JOBS` | threads of a big build, 5 when absent |
| `NEIGHBOURS` | names of other heavy programs, a pattern; memory numbers beside them are marked as rough |
| `CONSOLE_ENV` | shell file with `SWITCH_IP` and, if needed, `FTP_PORT`, `FTP_USER`, `FTP_PASS` |
| `FORWARDER_PYTHON` | Python that can run `tools/switch/build_forwarder.py` |

## 1. Files

Put your own dump next to the repository, in the folder `DATA` names: `../<DATA>/<DISC>/eboot.bin` and the rest of the disc
beside it. The executable is the one of a decrypted dump, still in its SELF wrapper. Nothing from the dump goes into git.

`games/<name>/game.env` holds every fact the tools need. All of these lines must be there:

| Line | Meaning |
| --- | --- |
| `TITLE`, `RUSSIAN_TITLE`, `ICON`, `RUSSIAN_ICON` | names and pictures of the program on the HOME menu, pictures from `sce_sys` |
| `AUTHOR`, `VERSION` | shown for the NRO |
| `DISC`, `DATA` | folder of the disc and the folder it lies in |
| `UPDATE`, `EXECUTABLE_SUMS` | version of the update and the sums of the programs that fit, `build.sh` checks the dump of the player with them. A sum is of the segments of `eboot.bin`, not of the file, `program_sum` in `tools/docker/game_folder.py` counts it: dumps in different wrappers have the same one |
| `APP` | name of the NRO and of its folder in `/switch` on the card |
| `PROGRAM` | program ID of the forwarder, `01…000`, not used by anything else |
| `WORDS` | more names that must not get into the base |
| `MOVIES`, `MOVIE_FILES` | folder and pattern of the movies |

`games/<name>/files.txt` lists the files of the dump the build needs, one line for each: its size and its path in the dump.

`games/<name>/config` steers the translation:

| File | One line |
| --- | --- |
| `replaced.txt` | address of a function you write yourself |
| `patches.txt` | address, old bytes, new bytes; a line whose new bytes are there already is passed over |
| `ordered.txt` | start and end of code that needs the memory order of the PS4 |
| `plain.txt` | address of a function whose lock guards nothing the game itself reads: its loads are translated without the order, its stores keep it |
| `marks.txt` | offset of a flag that only says an object was touched. A function with no other reason for the order than the fences around this flag loads without it. Empty when the game has no such flag |
| `joined.txt` | start and end of code whose multiplications and additions may be joined into one instruction: its last bits differ from the PS4, so only what nothing depends on, such as the mixing of sound |
| `order.txt` | names of the functions to put side by side at the start of the Switch program, the busiest first. `tools/switch/order.py` makes it from a profile of the console |
| `idle.txt` | address of a `pause` in a loop that waits for work; `natives` calls `guest_work` when work comes |

`games/<name>/natives` is C linked into the program. It must define all of these; empty bodies and lists are fine to begin with:

| Name | What it is |
| --- | --- |
| `game_patch`, `game_report` | changes to the loaded image; what to print when the port stops |
| `game_memory_print` | how full the game's own memory pools are, printed after the `memory:` line |
| `game_layers` | how many layers the array of depth at this address has, 1 when it is not an array: the port makes all of them at once |
| `game_settings`, `setting_groups`, `game_items` | usual values of settings for this game; settings gathered into steps; its own entries in the menu |
| `game_icons`, `game_icon_count` | the pictures where the game keeps the signs of the buttons: a print of the first level, cells, kind |
| `shader_edits` | single words of the game's shaders to change by hash, for the Mac and for `tools/shaders/pack.sh` |
| `gpu_shader_copies`, `gpu_shader_fills` | shaders that only copy a buffer or fill it with one value |
| `gpu_shader_skin` | shaders that bend meshes, which can wait until somebody draws the mesh (`LATE_SKINNING`) |
| `gpu_memory_still` | the memory where the level lies: the game fills it once and only reads it while a frame is drawn (`CLEAN_ONCE`) |
| `gpu_shader_cloth` | shaders that move cloth: the buffer the skinning reads and one that stays with the cloth, so that cloth nobody sees can wait (`LATE_CLOTH`) |
| `gpu_shader_lone` | shaders with barriers that were checked for one group at a time; the journal says when the game asks for more |
| `gpu_shader_far` | shaders of depth quads that may turn out to change nothing (`SKIP_FAR`) |
| `gpu_effect_step`, `gpu_effect_empty` | the shaders of an effect, and whether its constants say it changes nothing (`SKIP_EMPTY_EFFECTS`) |

A replaced function is `GUEST Ret f_<7 digits>(…)`.

## 2. Code

```bash
GENERATE=1 tools/mac/build.sh mac
```

The last ten translations are kept in `../translations`, beside the copies of the port. `GENERATE=1` takes one from there when the program, the lists, the names,
the translator and the functions the natives name are all the same, and translates only when there is none. `GENERATE=fresh` translates in any case.

The translator prints instructions it does not know. Add them in `base/recomp/emit.py` and check against a real x86:

```bash
../venv/bin/python tools/test_translator.py
```

```bash
../venv/bin/python tools/test_functions.py
```

## 3. First start on the Mac

```bash
RENDER=0 tools/mac/run.sh first --seconds 20
```

Read `out/runs/first/stdout.txt`. `NOT WRITTEN` names the next system function to write in `base/runtime`, `STOP` and `CRASH`
come with a call stack. Go on until the game asks for frames.

## 4. First frame

```bash
SHOT_EVERY=60 tools/mac/run.sh first --seconds 60
```

Pictures are in `out/runs/first/shots`. `INPUT` presses buttons by a script; keep good ones in `games/<name>/scenarios`.

## 5. Switch

```bash
EXPORT_SHADERS=1 tools/mac/run.sh shaders --seconds 90
```

```bash
tools/shaders/pack.sh
```

```bash
tools/mac/build.sh switch && tools/switch/link.sh
```

`generated/edits.bin` is optional. It lists words to replace while the packed archives are read, so a game can load less, or do
without a level of a picture that looks wrong from afar, without packing it again; `base/platform/packed.h` has its layout. A script in `games/<name>/scripts` makes it from the packed data, once
and before `link.sh`, for example `../venv/bin/python games/tlou/scripts/smaller_textures.py`. Without the file `link.sh` says so
and the journal shows `edits: off`.

Pack the data once with `tools/pack/pack_game.sh` and `tools/pack/movies.sh`. After that the runs on the Mac take the packed
data too, and of the disc only `eboot.bin`, `sce_sys` and the other small files are needed. Then make the forwarder with
`tools/switch/forwarder.sh` and gather the card with `tools/switch/card.sh`. After that only the NRO changes.

Shaders the Mac never met are written by the console itself to `user/export`; `tools/switch/console.sh shaders` brings them.

A shader can be packed before anybody meets it. `games/<name>/scripts/every_shader.py <packed data> <list>` is optional: it lists
every shader of the game, and for each the place of the code in the archives, the words the game changes in it, the levels that draw
it and the states it is drawn with, but no code. `tools/shaders/states.py` has the layout of the list. When the script exists,
`pack.sh` makes the list from the files of the game alone and does not look at recorded runs: from the list it makes the records a run
would write (`tools/shaders/foresee.py`, then `foresee.cpp`, which rebuilds the memory the translator reads). Without the script the
recorded runs are packed.

A state is bare: registers only, with what the shader's inputs are bound to where that is known. `foresee.cpp` makes up tables,
images, samplers and buffers that fit what the code does with them. The kind of an image, the stride of a buffer and the order of the
channels of a written image matter to the translator; sizes and addresses do not. A shader no level draws is marked rare: its programs
stay on the card until somebody draws them.

Keep every record a run wrote, on the Mac or on the console, in `../shader-records/<name>` beside the port, or in the folder `MET`
names. After packing, `pack.sh` looks for each of them in the set the way the console does and says no when one is not there, with the
reason: either the list of states misses something or the set is of another translator.

For The Last of Us the list comes from:

- `effects.py` and `pak.py`, the packages of the levels: the techniques of every effect with their code;
- `vertex_formats.py`, the vertex streams of the meshes each technique draws;
- `pixel_states.py`, the targets of the pass a technique belongs to, the numbers of its inputs and the kinds of its images;
- `shader_levels.py`, the levels that draw a shader;
- `service_files.py`, the shaders of the engine: each has a file of its own that names every input, its register and its stride. The
  formats of the targets are not there, so the common ones are all made;
- `shader_files.py`, the words the game changes at loading, by fixed rules.

A shader can hold the size of the scene in its code. `scene_numbers` in `natives/shaders.c` tells the numbers, `scene_sizes` the sizes
the scene can have. The game must leave the numbers alone; the packer compiles such a shader once for every size, and
`gpu_submit_scene` tells the renderer the size in use. The first size is packed whole, the others against it, so a copy takes about a
twenty-fifth of its place.

The translation of a shader can be too big for the compiler of the console: a shader that keeps an array in registers and indexes it
turns into thousands of comparisons. The log of `pack.sh` then says `scratch: … bytes`, and the console journal `has no code`. Such a
shader can be written by hand: `games/<name>/shaders/<hash>.glsl` is compiled instead of the translation, with the same bindings,
which `pack.sh` checks. Compare it with the original on made-up inputs before trusting it.

`<hash>.fast` in the same folder replaces only the fast code of a shader, and `fast_compute` off brings the translation back. It is
worth writing for a shader that emulates a group of 64 lanes with barriers inside its loops. The text writes red, green, blue and
alpha as they are: for a picture that keeps them in another order the packer takes the translation.

One run writes two files. `all.bin` has everything and lies on the card beside the NRO as `<APP>-shaders.bin`; `shaders.bin` goes
into the NRO and has the recorded shaders and the levels `SHADER_LEVELS` in `game.env` names, by the names of their archives. The
console takes the file on the card if the same translator and packer made it, else the one in the NRO, and says which in the journal.
After a change in the translator or the packer one command makes both again, and the file on the card has to follow the NRO:

```bash
tools/shaders/pack.sh && tools/switch/console.sh library
```

The console keeps in memory the list of programs and, for good, the programs no level names or at least half of the levels share. The
other programs of a level, 2 to 8 MB, are read in the background as soon as the game reads past the first megabyte of the archive of
that level; a program is unpacked when it is drawn first. The journal counts what had to be read from the card inside a frame, which
should stay near zero.

## 6. Speed

Measure on the console, not on the Mac. Start with `GPU frame` in the journal and the function profile, both described in
`debugging.md`.
