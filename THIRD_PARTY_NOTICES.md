# Third-party notices

This repository builds on [tlou-nx](https://github.com/LoLrD/tlou-nx) (GPL-3.0) for the PS4 static recompiler, Orbis runtime, and `deko3d` renderer under `port/`. See [`port/THIRD_PARTY_NOTICES.md`](port/THIRD_PARTY_NOTICES.md) for the complete table of third-party components bundled inside `port/`.

Additional third-party work used in **MAD-MAX-NX**:

| Part | Source | License |
| --- | --- | --- |
| `port/` (`base/`, `tools/`) | [tlou-nx](https://github.com/LoLrD/tlou-nx) by LoLrD and contributors | GPL-3.0 (see `port/THIRD_PARTY_NOTICES.md` for subcomponents) |
| `tools-rs/src/dksh_fix.rs` | Rust port of `dksh_fix` and the Maxwell SASS instruction rescheduler (`maxwell_schedule`) + equivalence/hazard verifier from [orbis_nx_ultimate_base](https://github.com/DevCrashDay/orbis_nx_ultimate_base) by DevCrashDay | GPL-3.0 |
| `tools-rs/` crate dependencies | `aes`, `sha2`, `hmac`, `flate2`, `lz4_flex`, `rayon`, `clap`, `anyhow` (fetched via Cargo from crates.io) | MIT / Apache-2.0 |

## Not in this repository

No files of *Mad Max*, no PS4 PKG/disc data, no lifted game C files, no compiled `.nro`/`.elf`/`.nsp` binaries, and no compiled or recorded game shaders are included in this repository.
