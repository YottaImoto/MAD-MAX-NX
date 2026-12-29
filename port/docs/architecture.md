# How the base works

The game's machine code is translated to C ahead of time, compiled for ARM and linked with a runtime that takes the place
of the PS4 system. Nothing is translated or compiled on the console.

```
eboot.bin ──► base/recomp ──► generated/*.c ─┐
                                             ├─► one program ──► NRO
base/runtime, base/gpu, base/platform ───────┤
games/<name>/natives ────────────────────────┘
archives of the game ───► tools/shaders/pack ─┬─► shaders.bin, inside the NRO
                                              └─► all.bin, beside the NRO as <APP>-shaders.bin
```

## Code

- `base/recomp` reads the executable, finds the functions by their unwind tables and writes one C function for each.
- The PS4 calling convention lies on ARM registers through `swiftcall`: six arguments, `rsp`, the thread context and eight
  vectors travel in registers, results too.
- A system function is ordinary C named `imp_<name>`, written with the `IMPORT` macro. Arguments past the sixth are read from
  the game's stack through `rsp`. A function nobody wrote returns 0 and says so once: `NOT WRITTEN`.
- An address of the game is an address of the machine. A pointer to a game function is a pointer to our function, so there is
  no lookup table.
- `Thread *` belongs to a fiber. A fiber switch changes `fs` inside it.
- The whole image is loaded, code included, because games keep constants between functions.
- clang needs `-Xclang -no-enable-noundef-analysis`: unused arguments are passed undefined, and without the flag it removes
  code that touches them.
- x86 keeps the order of memory writes between cores and ARM does not. Functions with interlocked instructions, and the ranges
  in `config/ordered.txt`, are translated with ordered loads and stores.

## Memory

One pool holds the direct and flexible memory of the PS4 and is mapped where the game expects it. On the Switch it is
committed on first touch, 2 MB at a time. The GPU sees the same memory without copies.
The program itself moves to pages of 2 MB when it starts on the Switch: the loader puts it where only pages
of 4 KB fit. The place it leaves goes to the game, so the process ends without a return to the loader, which would look for the
program there. After any refusal the program stays where it was, and a start that dies on the way leaves a file next to the
program, so the next one does not try. `large_pages = false` in `[system]` turns it off. See `code_switch.c`.

## Saves

A save is the folder `save/<NAME>` of the user's folder, its title and picture are in `sce_sys` inside it. The first write after
a mount copies the folder to `<NAME>.part`, and the game reads and writes there. Unmounting renames it to `<NAME>.ready`, which
means it is whole, and puts it in the place of the old one, which waits as `<NAME>.old`. The card cannot rename onto something
that exists, so there is a moment without `<NAME>`; the next start finishes the swap or goes back to the old save.

## GPU

- `base/gpu/pm4` decodes the PS4 command buffers. Labels, waits and writes of the command processor live here, and so does
  `hazards.h`: a call waits for earlier ones only if it reads or writes what they wrote. `late.h` keeps back the skinning of
  meshes nobody has read for four frames and runs it when somebody does, with the rest of the same body; without `LATE_SOONER`
  it waits sixty frames and runs one mesh at a time. Cloth whose joints nobody read for four frames
  moves in every fourth frame only, or right before somebody reads them.
- `base/gpu/dk` and `base/gpu/metal` have the same files with the same meaning:

| File | What it does |
| --- | --- |
| `draw` | one draw or dispatch from start to end |
| `bind` | buffers, constants and textures of a shader (inside `draw` in Metal) |
| `pass` | render targets, clears, when a pass goes on |
| `state` | viewport, blending, depth and stencil |
| `textures` | images over game memory, copies between them, samplers |
| `memory` | batches, uploads, game memory for the GPU |
| `shaders` | which variant of a shader fits this call |

- One piece of memory can be several images. The newest write wins, and data moves only when another image is read.
- A clear through CMASK or HTILE becomes a clear at the start of a pass.
- In deko3d one thread decides and another records, through the ring in `stream.h`.
- Only in deko3d: `calls` numbers everything the GPU is told to do and marks what it has finished, `sent` remembers every piece of
  commands on its way, `blocks` knows every block of memory the GPU was given, those deko3d made for itself too, `stopped` writes the batch the GPU stopped in to a file. See "When the GPU stops" in [debugging.md](debugging.md).
- Shaders are translated by `base/third_party/gcn-recompiler`. The Mac does it while the game runs. For the Switch
  `tools/shaders/pack.cpp` turns them into GLSL and compiles them with uam. Reads with a fixed index go to one uniform buffer
  that the processor fills for each call.
- Nothing checks a buffer's bounds on the Switch, and a stray write lands in the commands or data next to it. So every write a
  shader makes is compared with the size of its buffer, and a shader with a write that cannot be compared is not packed.
- `pack.cpp` compiles pixel and compute shaders a second time for speed; `fast_pixels` and `fast_compute` choose that code. What `gcn_profile.fast_code` changes in a translation goes only there, so these settings bring the plain code back. Fast compute code takes different buffers for different memory, so a dispatch whose written buffer overlaps another runs the plain code. In
  a pixel shader a discard comes first, and a small table read by a variable index moves into the uniform buffer too, when the
  index is provably small.
- `pm4/filled.h` remembers which CMASK and HTILE tables hold one value since their last fill. A fill or a copy that would write
  the same value again is left out.
- `pm4/far.h`: a game ends a shadow map with a quad of depth 1.0 and the test "less or equal", which unpacked the depth on the
  PS4. It cannot change anything and is left out.

## Settings

`base/platform/settings.h` is the only list: section, name, kind, usual value, meaning. A game gives its own values in
`games/<name>/natives/settings.c`.

The user has them in one file, `<app>.toml`, next to the NRO on the Switch and in the folder of saves on the Mac: sections, a
line of explanation, `name = value`, the name in small letters. The port makes the file when it is missing and adds settings it
does not find there; everything else in it stays as it is. An environment variable `NAME` wins over the file, for runs on the Mac.

A setting nobody changed stands there as a comment, `# frame_limit = 60`, so a new usual value of the port takes effect by itself
and the comment follows it. A line without the `#` counts. The menu takes the `#` away when it changes a setting and puts it back
with the usual value.

Several settings can stand behind one step of the menu. `setting_groups` of the game says which value every part takes at every
step. The parts are in `[debug]`, and a line for one of them in the file wins over the step. Choosing a step in the menu takes
such lines out; while the parts agree with no step the menu calls them its own.

The journal starts with everything that differs from the usual, and says whether it came from the file or the environment.

A risky change goes in with a line in this list as its switch. When it has proved itself the switch is deleted; when it has
lost, the code is.

## Menu

L + R + Minus opens the settings over the running game. The game sees a released pad until the menu is closed and every button
is up. `menu = false` in the file turns the menu off.

One entry is one record: page, setting, name and hint in two languages, choices, whether it waits for a restart, a function that
says when the entry has nothing to change, and one to call after a change when the code does not read the setting every time. Common entries are in `base/menu/items.c`, those of a
game in `games/<name>/natives/menu.c`:

```c
{PAGE_PICTURE, SET_NEW_THING, {"New thing", "Новое"}, {"What it does.", "Что оно делает."}, OFF_ON, false, NULL, NULL},
```

A choice goes to the file at once and changes one value there. Switches of risky changes are for the file only, not for the menu.

The menu and the progress of a measuring are drawn by the processor into panels (`base/menu/panel.h`), only when something changes. A
renderer copies the shown panels over the finished picture and knows nothing else about them.

## Border

`base` and `tools` never name a game, a function address or a shader hash of a game. `tools/check_base.py` looks for them
before every commit once the hook is installed:

```bash
git config core.hooksPath tools/hooks
```
