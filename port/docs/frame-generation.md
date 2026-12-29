# Frame generation

Off by default. On, the port puts a made picture between every two pictures of the game, so 25 a second look like 50. The motion is
smoother, the buttons answer half a picture later. `performance` takes about 9 ms of the GPU a picture and 26 MB of memory, `quality` is
twice as heavy or more and takes 32 MB. Off, it takes nothing.

## Files

The pictures are made by the shaders of Lossless Scaling, a program for the PC. No part of it is here: the player makes the files from
their own copy, the same way as for other ports for the Switch. They go on the card here:

```
sdmc:/config/lsfg/Cache/Deko3D/Performance/manifest.bin, 00.dksh, 01.dksh and so on
sdmc:/config/lsfg/Cache/Deko3D/Quality/manifest.bin, 00.dksh, 01.dksh and so on
```

A card where another port already makes frames has them. Without them the row of the menu is grey and the game goes on as usual.
The files are read once, when the game starts.

## When it rests

There is no made picture in movies and loading screens, for three pictures after the camera jumps to another place, after a picture
twice as long as usual, and while the game is slower than 15 pictures a second. With the scene in 720 lines antialiasing has to
be on: nothing is stretched there, and the port takes the scene from the pass that smooths it, before the signs are drawn over it.

## In the journal

| Line | What it says |
| --- | --- |
| `frames between: ready from …` | the files are read, how much memory the shaders took for themselves |
| `frames between: off, …` | why it does not work |
| `frames between: 300 of the game and 280 of its own in 12.0 s, signs cover 4% of them` | how many pictures the screen got, and how much of a made one is taken from the picture of the game because of its signs; near 100% the made ones are lost and nothing gets smoother |
| `GPU frame`, shader `0000000000000007` | what the making costs; `0000000000000008` are the signs over it |

## The code

`base/gpu/dk/generator.cpp` reads the shaders and lays out their work, `waves.h` puts the calls that do not need each other side by side,
`between.cpp` keeps the two last pictures and shows both from a thread and a GPU queue of its own. The reading and the planning come from
`base/third_party/lsfg-deko3d`.
