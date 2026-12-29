# Debugging

## Where to look

| What | Where |
| --- | --- |
| Journal of a Mac run | `out/runs/<name>/stdout.txt` |
| Journal of the console | `/switch/<APP>/log.txt`, the one before it is `log-before.txt`. A journal that ends with `CRASH` or `STOP` is put aside at the next start as `crash-1.txt`, the three newest stay, and its profile beside it as `crash-1.bin`. When no picture comes for a while, and at a `STOP`, the journal says where every thread stands |
| Bring the journal, profile and crash report | `tools/switch/console.sh log` |

The game prints its own checks: look for `ASSERTION`. The base adds `STOP`, `CRASH` and `NOT WRITTEN`.

## What you see, what to run

| What you see | Run | Read |
| --- | --- | --- |
| Before any build goes on the console | `tools/stand/check.sh FOLDER` | the last line: YES or NO, the reasons are above it |
| The game closed, `CRASH` in the journal | `tools/switch/console.sh log`, then `crash.py` with the ELF of that build | the first functions with names |
| The game closed, `the GPU stopped` in the journal | `console.sh log`, then `stopped.py`, see [When the GPU stops](#when-the-gpu-stops) | lines with `WRONG`, calls with `>` |
| The game closed, `STOP` in the journal | nothing more | the text after `STOP`, it is the reason |
| `STOP: shader … is not readable` | `tools/stand/same_translator.py ELF shaders.bin all.bin` | which of the two is old and what to run |
| It froze, the journal goes on | `console.sh log` | threads at the end, `data waits`, jobs that do not move |
| It froze, the journal stopped too | start again with `gpu_steps = true` | the last call before the end |
| Rubbish or holes in the picture | on the Mac `WATCH_SCENE=1`; right there and wrong on the console: `tools/stand/check.sh`, then the switches in `[system]` one by one | who draws the object, which buffers and pictures it reads |
| Things are missing, blue silhouettes | `console.sh log` | `missing shader`, then `console.sh shaders` and `tools/shaders/pack.sh` |
| Things are missing, stripes instead of light | `console.sh log` | `BROKEN shader`: the pack has it, uam did not translate it, its reason is in the log of `pack.sh` |
| Jerks | `profile_seconds = 10`, `console.sh log`, `hot.py` | the thread that is busy, `data waits`, `frame time` against `GPU busy` |
| Slow everywhere | `gpu_watch = 240` | `GPU frame`, the shaders at the top |
| Out of memory | `console.sh log` | `memory:`, `pools:`, `GPU memory:` over time: what only grows |

## The stand

```bash
tools/stand/check.sh FOLDER
```

`FOLDER` holds what goes on the console: the NRO, the ELF, `shaders.bin`, `all.bin`, `commits.txt` and the texts of the shaders in
`glsl`. Without it the shaders of `out/shaders` are taken, before anything is linked. `pack.sh` does not clean `glsl`: delete it before
packing, the stand refuses texts of another pack.

The command first makes sure that the code here is the code of that build and that its translator is the one that made the shaders:
otherwise the port stops at the first shader. Then it builds this folder for the Mac with the renderer of the Switch and deko3d, and puts
a program in the place of the GPU. Folders are read as on the Switch, where files have no numbers, and movies go through the code of the
Switch with the video unit of the Mac behind it, when there is an ffmpeg. Twelve runs follow, their settings and buttons lie in
`games/<game>/scenarios`:

| Run | What it is for |
|---|---|
| `whole`, `small` | from the title screen to the first room, with the shaders of the whole game and with the small set of the program |
| `long` | from the road on, with only 300 shaders kept and only for 60 frames, so that they leave memory and come back |
| `plain` | to the first room with every switch of `switches.env` at its older way, for the day one of them has to be used |
| `movie` | a new game with an empty user folder and its first movie |
| `slow` | the same as `continue` on a slow GPU that stands still for four seconds in the first big batches |
| `town` | a crowded street on a slow GPU that stands still too |
| `turn` | a crowded street while the camera turns sharply to both sides, for what is left out beyond the edge of the picture |
| `boston` | the tunnel where an early build ran out of memory: large pictures come one after another |
| `stop` | the screen keeps its pictures on purpose: the journal has to say so and to show where every thread stands |
| `measure`, `scale` | the port measuring by itself the settings and every size of the scene |
| `city`, `ride` | the port turning its faster ways off and on, only after a change of the measuring |
| `flips` | eleven faster ways of the renderer going off and on every few frames, only after a change of `base/gpu/pm4/ways.h` |
| `sizes`, `own-sizes` | the size of the scene changed by the stand, all of them, straight back and then in a hurry: with the picture of the PS4 and SMAA, then with the light picture players start with |
| `continue` | a saved game: `CONTINUED` in `game.env` is its folder of saves under the data. To make one, start a place without the word that keeps the saves, start the game once more with the same user folder and copy `save` out of it |

The stand

- runs every command word, compares it with what it was when it was sent, and watches whether an old one could still be in the cache;
- checks that buffers, constants, pictures, targets, copies and indices lie in memory the GPU was given and end inside it, that wide
  reads are aligned and that the right program lies where the call points;
- follows the kind of memory every picture was written with and says when it is read as another one;
- really runs the compute shaders that write buffers, on the data of the game, and checks every address they touch. A shader whose fast
  code has a text of its own runs by the text of the code that is bound.

The last line is `YES` or `NO`. `NO` also comes when the game did not get to the room or the GPU worked in it for less than 30 seconds:
then nothing is known about it. It takes about twenty-five minutes. The runs go two at a time, `AT_ONCE=1` puts them one after another. The two
that measure take a second for every step: their numbers mean nothing, they show that every setting can change on the way. Every pair takes a place in the queue of its own, so the runs of others pass in between.
After the first six it says for the first time what it thinks: `needed` after the folder stops there, `rest` goes on from there, names of
runs play only these. `changed COMMIT` asks what the files changed since that commit can break and plays only those runs, no run is played every
time: the table is `CHANGED` in `verdict.py`, a file it does not know asks for `town`. The runs of `PAUSED` it never chooses, call them
and `whole`, `continue`, `slow` and `stay` by name. The stand is built again only when something in it changed.
`quick` is for the minutes before a build goes to the console: the marks of the build and its shaders, the first pictures, the menu and the first room.
`LASTS=300` lets every run go on for 300 seconds. A run stops by itself when it has seen enough: `run.sh NAME --mark "a line" --more 40` stops 40 seconds after the line comes.
The stand counts memory as the console does: everything the port, the game and deko3d ask the heap for, and every 2 MB of the game somebody
touched. Both live in 3093 MB, `STAND_MEMORY_MB` changes it, and the port stops with the line of the console when they meet.
`STAND_SPARE_MB=4000` tells the port that there is no room to spare, though there is: it then waits before every new block of pictures.
`STAND_PIECE_US` is the speed of the GPU, `STAND_QUEUE_MOST=2048` refuses a longer queue of commands. To see that it still notices: `STAND_BREAK_DRAW=3000` or `STAND_BREAK_JOB=6000` breaks one call
on purpose, `STAND_HANG_DRAW=3000` stops at it without a word, `STAND_HANG_FENCE=3000` after the last mark
of the batch, `STAND_HANG_MS=6000` lets it go on after so long, `STAND_KEEP_PICTURES=300` lets the screen keep its
pictures, `STAND_KEEP_MARKS=300` lets the GPU wait for the screen for ever,
`STAND_LOSE_EVENT=500` keeps from the game that the first frame with so many jobs is done,
`STAND_LOSE_WAKES=1000` loses every thousandth wake of a thread,
`STAND_LOSE_WAKE_OF="gpu finisher"` one wake of this thread after a submission of many jobs,
`STAND_STOP_RECORDER=500` and `STAND_HANG_JOBS=500` stop the thread that sends commands or the GPU so many jobs into a submission, the GPU three times when `STAND_HANG_MS` lets it go on,
`STAND_NO_WATCH=1` lets the port wait for the GPU without its watch, and `out/stand/gpu-stop.bin` is then a record for `stopped.py`. Memory gets the same GPU addresses as on the console. Shaders
that are missing in the pack are saved in `export` of the user folder, as on the console.

`YES` means that the port sends the GPU nothing impossible, not that the picture is right. The stand runs the texts of the shaders, not
the code uam made of them, and the code of the port built for the Mac, not the NRO. It does not draw. It does not see what pixel and
vertex shaders compute, pictures that compute shaders write, caches of the shader cores, missing waits and time.
It counts no pixels: asked how many passed the depth test, it answers with the number of draws so far and looks whether the game gets it.
The source of deko3d 0.5.0 with its generated headers belongs in `../ref/deko3d`, or `DEKO3D` names it.

## Crashes

On the Mac the call stack has names. For a console report, with the ELF that is on the console:

```bash
python3 tools/switch/crash.py out/console/<folder>/<report>.log out/console/<build>/<APP>.elf
```

A function name `f_0123456` is an address of the game. To read its x86 code:

```bash
../venv/bin/python tools/disasm.py 123456
```

To look inside, put the address in `config/replaced.txt` and write the function in `natives`; the original is still there as
`f_0123456_original`.

## When the GPU stops

The journal ends with `the GPU stopped: …`. The first words are the reason, from the number the system gives:

| Notice | Meaning | Look at |
| --- | --- | --- |
| 8 | it hung: a shader without an end, a wait nobody finishes | loops, `barrier()` where not every thread comes |
| 13 | error inside the graphics unit | group sizes, registers, program, a command with a wrong value |
| 31 | bad address | buffers and pictures of the call |
| 32 | broken command words | the command list itself, the lines `GPU lists`; the call named below it is only the place where the GPU was |

Below it are the calls around the place, the suspects marked with `>`: a draw or a pass is named alone, compute calls that ran side by
side are named together. Nothing has to be set: start the game again and go the same way. The port left `gpu-stop.txt` on the card,
takes it back and lets every call wait for the one before from the first use of a suspect on. The picture is slow. Then one of two
things comes:

- `GPU steps were on`: the one call in the list is the guilty one, or the commands that set it up.
- `call by call the game went … frames past`: alone the calls are harmless. A wait between them is missing, or the stop is rare.

After notice 32 the calls are not to blame, so the next run has no waits. It keeps a copy of every command it sends and compares it
with the memory after each batch and at a stop:

- `commands changed after they were sent`: somebody wrote over the list. The line has the address, the word that was sent and the word
  that is there now, which often tells who wrote it. Below it are the block the address belongs to, its neighbours for the GPU and
  for the processor, and what lay there before. A neighbour that ends right below wrote past its end, a former block was written
  after it was given back.
- `that word was sent so`: it was wrong before the GPU saw it.
- `the GPU did not see what was sent`: before each batch the GPU copies its commands into a buffer nobody caches, the same way it is
  about to read them. The copy differs, so the GPU has an old word in its cache or wrote there itself.
- `the commands are what was sent and every one reads` and `the GPU saw all … words as they were sent`: the list is not to blame, look
  at what the commands point to.

`stopped.py` says more about a place that was written over: how many words, with what step, whether they look like fractions, integers or
one value of a clear, and who writes nearest in this batch and the one before: render targets, depth, copies, images and buffers of
compute shaders, with addresses and sizes.

`gpu_steps = true` in the settings file turns on both the waits and the copies from the first call, `gpu_lists = true` only the copies.

`tools/switch/console.sh log` brings `gpu-stop.bin` too, the one before it is `gpu-stop-before.bin`. It holds the commands of the
batch, constants, picture descriptions and the start of every buffer the suspects could read:

```bash
python3 tools/switch/stopped.py out/console/<folder>
```

prints every unfinished call with its programs, buffers and pictures, and lines with `WRONG`: an address the GPU was never given, a
buffer longer than its memory, an address not aligned for wide reads, a program that is not where it should be, too many groups
or registers. It also reads all commands on their way to the GPU, those deko3d adds itself too, and shows the first word that is no
command. `--call 12` shows one call with every command word by name, `--all` the whole batch. The shaders have to be the ones
in the NRO: `--pack` names another file.

The record is made after the stop. What the GPU still held in its own cache is not in it, and the game may have written over a
buffer since.

## Starting somewhere else

`ARGUMENTS` is the command line the game gets. Games often keep the options of their developers: look for the function that compares
its arguments with a long list of words. One of them usually starts the game at a place given by name.

**Such a start writes over the automatic save within seconds.** Look for the word that turns saving off and always give it too. In The
Last of Us it is `nosave`:

```
ARGUMENTS="nosave task <name>"
```

A run on the Mac with it left every file in the folder of saves as it was. Without a word like that copy the folder first.

## Pictures

- `SHOT_EVERY=60` saves every 60th frame, `python tools/mac/sheet.py <run> [how many last]` puts them on one sheet.
- `WATCH_SECOND=40` or `WATCH_SCENE=1` saves every pass of one frame to `shots/frame` and describes each call in the journal:
  shader, buffers, images.
- `SKIP_SHADER=0x…` leaves one shader out. `TRACE_WRITE=0x…` prints who writes to an address on the GPU.

The Mac shares the command decoder, the hazards and the shader translator with the Switch. Shader compilation, constants,
image layout, waits and memory are different, so an error there shows only on the console.

## Time

- `frame time` and `GPU busy` in the console journal are the numbers to trust.
- `GPU frame` lists the time of one frame, once in `GPU_WATCH` frames, in two kinds by turns. A mark makes the GPU finish all
  compute before it, so there is one mark for a run of calls, not for a call. `every shader apart`: a run is neighbouring calls of
  one shader; two shaders that would run together are timed one after the other. `compute that ran together`: a run is every
  dispatch up to the next wait, listed under its first shader; this is what that work costs in an ordinary frame. The time the
  GPU stood between two batches is counted apart, not in the call after it. Lines with `stage 0` are the port's own: shader 1 is FSR, 2 its sharpening, 3 MAKO, 4, 5 and 6
  the edges, weights and blending of SMAA, 8 the signs over the made pictures, 9 the pictures the game copies whole. Shader 7 with `stage 6`
  makes the pictures between the frames.
- `PROFILE_SECONDS=10` writes a profile of functions, `python3 tools/switch/hot.py out/console/<folder>/profile.bin out/console/<build>/<APP>.elf` reads it.
- `measure = "room"` in `[debug]` lets the port find out by itself what every setting of the picture costs. It goes to the place, tries the
  steps one after another with the usual settings between them, writes a table to the journal and to `measure-room.txt` beside the settings
  file, and puts the settings of the player back. A corner of the screen counts the parts, `done` means it is over. The saves are not touched.
  The places and the steps are in `games/<game>/natives/measure.c`: `sizes-room` and `sizes-street` try only the sizes of the scene and the ways to stretch it.
  `measure_seconds = 1` makes the steps short, that only proves that measuring works.
  Judge a step by `GPU` and `all threads`: the frame does not get shorter
  while it stands at the limit of the screen, `at the limit` tells how many frames did. The step `EXTRA_WORK 3000` wastes 3 ms of the thread
  of the GPU commands on purpose: when `command thread` does not grow by 3, do not trust the table, and when the frame does not grow,
  this thread is not what holds it. `clocks CHANGED` means the console changed its speed in between.
- `measure = "city"` and `measure = "ride"` answer another question: is a faster way of the port worth keeping. Each goes to its place and needs no hands.
  Every switch, or a group of switches that belong together, is turned to its older way for two seconds between two parts with everything on, in
  several rounds and in another order every time. `city` does it twice: `measure-city.txt` with the game paused, for the drawing, then
  `measure-city-live.txt` with the game going on, for people, sounds and locks, which a pause stops. A row tells how much longer a frame takes
  without the faster way and how far the rounds were from each other: `HELPS` and `HARMS` are said only when the difference is larger than that,
  otherwise `not seen`. Two rows check the measuring itself: `nothing` must be `not seen`, `3 ms of extra work` must show about 3 for `command thread`.
  When one of them does not, do not trust the table. The picture is the player's own, only the street is full, whatever `crowd` says, and the table
  tells how many people were there, so that `usual` can be compared with the journal of an ordinary game.
  `measure_only = "sound, fast_pitch"` gives all the time to these groups or single switches, for those the first table left in doubt.
- `measure_code = "fast_sound"` beside `measure` compares a switch that is read only at the start. Start the game four times, the port
  turns the switch off and on by turns, keeps the starts in `measure-<place>-FAST_SOUND.txt` and writes the answer after the fourth.
  Delete this file to measure again.
- On the Mac: `tools/mac/profile.sh gpu_main 2 30` while the game runs.

## Runs on the Mac

`tools/mac/run.sh <name> [--seconds 90]` waits for its turn, watches memory and stops the game in time. Any setting of
`base/platform/settings.h` goes in front of it. After `--` you can give another program and image.

The usual picture is the one of the console, lighter than on the PS4. To compare with the PS4 or with numbers from before the steps
of the menu, ask for the full one: `SHADOWS=3 DENSITY=2 DETAILS=3 MOTION_BLUR=1 FRAME_LIMIT=60`.

## Queues

Everything heavy waits for its turn by itself: `tools/mac/queues.sh`. Runs have one queue, big builds, translation, shader
packing and linking for the Switch another, both shared through `LOCKS` with other projects. Builds of up to 40 steps have a
third, shared only by the copies of this repository, and never wait for the big ones. A run and
a big build go beside each other, and one after another while the file `one_at_a_time` lies in `LOCKS`.
A run with `SHORT=1` and `--seconds` up to 20 goes to the head of the queue of runs: it waits only for the run on the screen,
then lets one big run pass before the next short one. A longer run with `SHORT=1` waits like the others.

All of it has a low priority. When memory is short a script waits for it up to 20 minutes, without holding a place; a run wants
30 % of it free. `JOBS` in `local.env` is the number of threads of a big build. Give any other heavy command to
`tools/mac/build_lane.sh <label> <command>`. A script that already holds a queue does not wait for another. The place is freed
when the script ends or is killed.

`tools/mac/quiet.sh <command>` runs a long command beside the queues, on the efficiency cores: `quiet.sh tools/shaders/pack.sh`. It
stands still while less than 40 % of memory is free and while a run with `TIMED=1` is on, so give `TIMED=1` to every run whose times
matter. By hand: a file named after a living process in `../locks/still` holds it too.

## Scratch copy

```bash
tools/copy.sh <name>
```

makes a folder next to this one, on a branch of the same name, with its own saves and its own builds. Files are cloned, so it
takes little room and nothing is built again. The game's data is shared and must not be changed. Take fresh changes with
`git pull --rebase origin main`, give yours away with `git diff origin/main`.
