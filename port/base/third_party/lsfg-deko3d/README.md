# lsfg-deko3d

By PalindromicBreadLoaf, GPL-3.0-or-later. Taken from NaGaa95's Cemu-nx 1.3.3 by way of [gtav-nx](https://github.com/LoLrD/gtav-nx).

Only what runs on the console: the prepared set of shaders is read and checked, and its order of work is laid out. Left out are the parts that make the set on a computer: the reading of the DLL, of SPIR-V and the choice of shaders. `src/chain.cpp` is the table of `src/shader_set.cpp` alone, the other files are unchanged.

The shaders of Lossless Scaling are not here and never belong here. The player prepares them from their own copy.
