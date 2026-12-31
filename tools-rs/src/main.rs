mod dksh_fix;
mod joycon_art;
mod shaders;
mod ui_scan;

use aes::cipher::{generic_array::GenericArray, BlockDecrypt, BlockEncrypt, KeyInit};
use aes::Aes128;
use anyhow::{bail, Context, Result};
use clap::{Parser, Subcommand};
use flate2::read::{DeflateDecoder, ZlibDecoder};
use hmac::{Hmac, Mac};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, HashMap};
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

type HmacSha256 = Hmac<Sha256>;

#[derive(Parser)]
#[command(name = "mmnx-tool", about = "Fast Rust tool for Mad Max PS4 FPKG, Avalanche .tab/.arc, and shader bundle")]
struct Cli {
    #[command(subcommand)]
    cmd: Cmd,
}

#[derive(Subcommand)]
enum Cmd {
    /// Extract non-arc game files (eboot, PRXs, shader bundle, tabs, sce_sys) from FPKG
    ExtractMeta {
        pkg: PathBuf,
        out_dir: PathBuf,
    },
    /// Analyze all .tab/.arc archives directly inside FPKG (textures, audio, video, compression, mip savings)
    AnalyzeAssets {
        pkg: PathBuf,
    },
    /// Inspect SARC sub-archives and DDSX texture headers inside FPKG
    InspectDdsx {
        pkg: PathBuf,
    },
    /// Stream-extract game files from FPKG to SD staging dir (PlayGo minimum or all)
    ExtractGame {
        pkg: PathBuf,
        out_dir: PathBuf,
        #[arg(long)]
        all: bool,
    },
    /// Write an empty valid PackHead shaders.bin so the first Switch NRO can link and record live shaders
    MakeEmptyShaders {
        out_bin: PathBuf,
        #[arg(default_value = "madmax-nx-0000000000000000000001-f1")]
        maker: String,
    },
    /// Post-process all .dksh files in a cache directory (Maxwell uam hazard fixes, dFdy, FMZ, SASS rescheduler)
    FixDksh {
        dir: PathBuf,
    },
    /// Inspect Shaders_F.shader_bundle and cross-reference against recorded .rec files
    InspectShaders {
        bundle: PathBuf,
        rec_dir: PathBuf,
    },
    /// Generate foresee jobs.bin + levels.txt for ALL shaders in Shaders_F.shader_bundle
    GenShaderJobs {
        bundle: PathBuf,
        out_jobs: PathBuf,
        out_levels: PathBuf,
        #[arg(long)]
        learn_rec: Option<PathBuf>,
        #[arg(long)]
        skip_dir: Option<PathBuf>,
    },
    /// Scan game .tab/.arc SARCs for PS4 UI button icon atlases and DualShock controller diagram
    ScanUi {
        game_dir: PathBuf,
        #[arg(long)]
        dump_dir: Option<PathBuf>,
    },
    /// Dump and decode target PS4 controller/button/font UI textures to PNG
    DumpUi {
        game_dir: PathBuf,
        out_dir: PathBuf,
    },
    /// Lookup exact controller diagrams & icon font by JOAAT hash and dump details
    FindCtrl {
        game_dir: PathBuf,
        out_dir: PathBuf,
    },
    /// Generate original Nintendo Switch Joy-Con Grip diagram & D-Pad BC3/LZ4 asset pack
    MakeJoyconPack {
        dump_dir: PathBuf,
        out_pack: PathBuf,
        preview_dir: PathBuf,
    },
}

fn read_u16_le(b: &[u8], off: usize) -> u16 {
    u16::from_le_bytes(b[off..off + 2].try_into().unwrap())
}
fn read_u32_le(b: &[u8], off: usize) -> u32 {
    u32::from_le_bytes(b[off..off + 4].try_into().unwrap())
}
fn read_u64_le(b: &[u8], off: usize) -> u64 {
    u64::from_le_bytes(b[off..off + 8].try_into().unwrap())
}
fn read_u32_be(b: &[u8], off: usize) -> u32 {
    u32::from_be_bytes(b[off..off + 4].try_into().unwrap())
}
fn read_u64_be(b: &[u8], off: usize) -> u64 {
    u64::from_be_bytes(b[off..off + 8].try_into().unwrap())
}

fn compute_ekpfs(content_id: &str) -> [u8; 32] {
    let h_idx = Sha256::digest(1u32.to_be_bytes());
    let mut cid_pad = [0u8; 48];
    let cb = content_id.as_bytes();
    cid_pad[..cb.len().min(48)].copy_from_slice(&cb[..cb.len().min(48)]);
    let h_cid = Sha256::digest(cid_pad);
    let mut data = [0u8; 96];
    data[0..32].copy_from_slice(&h_idx);
    data[32..64].copy_from_slice(&h_cid);
    data[64..96].copy_from_slice(b"00000000000000000000000000000000");
    Sha256::digest(data).into()
}

fn pfs_gen_enc_key(ekpfs: &[u8; 32], seed: &[u8; 16]) -> ([u8; 16], [u8; 16]) {
    let mut d = [0u8; 20];
    d[0..4].copy_from_slice(&1u32.to_le_bytes());
    d[4..20].copy_from_slice(seed);
    let mut mac = <HmacSha256 as Mac>::new_from_slice(ekpfs).unwrap();
    mac.update(&d);
    let out = mac.finalize().into_bytes();
    let mut tweak = [0u8; 16];
    let mut data = [0u8; 16];
    tweak.copy_from_slice(&out[0..16]);
    data.copy_from_slice(&out[16..32]);
    (tweak, data)
}

fn xts_decrypt_sector(data_aes: &Aes128, tweak_aes: &Aes128, sector_idx: u64, buf: &mut [u8; 4096]) {
    let mut tweak_bytes = [0u8; 16];
    tweak_bytes[0..8].copy_from_slice(&sector_idx.to_le_bytes());
    let mut tweak = GenericArray::from(tweak_bytes);
    tweak_aes.encrypt_block(&mut tweak);

    for chunk in buf.chunks_exact_mut(16) {
        let mut blk = GenericArray::clone_from_slice(chunk);
        for i in 0..16 {
            blk[i] ^= tweak[i];
        }
        data_aes.decrypt_block(&mut blk);
        for i in 0..16 {
            chunk[i] = blk[i] ^ tweak[i];
        }
        let mut carry = 0u8;
        for i in 0..16 {
            let b = tweak[i];
            tweak[i] = (b << 1) | carry;
            carry = b >> 7;
        }
        if carry != 0 {
            tweak[0] ^= 0x87;
        }
    }
}

struct OuterPfs {
    file: File,
    pfs_offset: u64,
    block_sz: u64,
    signed: bool,
    encrypted: bool,
    tweak_aes: Aes128,
    data_aes: Aes128,
    cache: HashMap<u64, [u8; 4096]>,
}

impl OuterPfs {
    fn open(path: &Path) -> Result<(Self, Vec<u8>)> {
        let mut file = File::open(path).with_context(|| format!("open {}", path.display()))?;
        let mut hdr = vec![0u8; 0x1000];
        file.read_exact(&mut hdr)?;
        if &hdr[0..4] != b"\x7fCNT" {
            bail!("not a PS4 PKG");
        }
        let cid_raw = &hdr[0x40..0x64];
        let cid_end = cid_raw.iter().position(|&b| b == 0).unwrap_or(cid_raw.len());
        let content_id = std::str::from_utf8(&cid_raw[..cid_end])?;
        let pfs_offset = read_u64_be(&hdr, 0x410);
        let ekpfs = compute_ekpfs(content_id);

        file.seek(SeekFrom::Start(pfs_offset))?;
        let mut phdr = [0u8; 0x400];
        file.read_exact(&mut phdr)?;
        let mode = read_u16_le(&phdr, 28);
        let block_sz = read_u32_le(&phdr, 32) as u64;
        let mut seed = [0u8; 16];
        seed.copy_from_slice(&phdr[0x370..0x380]);
        let (tweak_key, data_key) = pfs_gen_enc_key(&ekpfs, &seed);
        let tweak_aes = Aes128::new(GenericArray::from_slice(&tweak_key));
        let data_aes = Aes128::new(GenericArray::from_slice(&data_key));

        Ok((
            Self {
                file,
                pfs_offset,
                block_sz,
                signed: (mode & 1) != 0,
                encrypted: (mode & 4) != 0,
                tweak_aes,
                data_aes,
                cache: HashMap::new(),
            },
            hdr,
        ))
    }

    fn read_sector(&mut self, sec: u64) -> Result<[u8; 4096]> {
        if let Some(b) = self.cache.get(&sec) {
            return Ok(*b);
        }
        self.file.seek(SeekFrom::Start(self.pfs_offset + sec * 4096))?;
        let mut buf = [0u8; 4096];
        self.file.read_exact(&mut buf)?;
        if self.encrypted && sec >= 16 {
            xts_decrypt_sector(&self.data_aes, &self.tweak_aes, sec, &mut buf);
        }
        if self.cache.len() > 2048 {
            self.cache.clear();
        }
        self.cache.insert(sec, buf);
        Ok(buf)
    }

    fn read_at(&mut self, offset: u64, size: usize) -> Result<Vec<u8>> {
        let mut out = vec![0u8; size];
        let mut pos = offset;
        let mut dst = 0usize;
        while dst < size {
            let sec = pos / 4096;
            let in_sec = (pos % 4096) as usize;
            let take = (size - dst).min(4096 - in_sec);
            let sbuf = self.read_sector(sec)?;
            out[dst..dst + take].copy_from_slice(&sbuf[in_sec..in_sec + take]);
            pos += take as u64;
            dst += take;
        }
        Ok(out)
    }

    fn get_outer_ino_start_blk(&mut self, idx: u64) -> Result<u64> {
        let ino_sz: u64 = if self.signed { 0x2C8 } else { 0xA8 };
        let per_blk = self.block_sz / ino_sz;
        let blk = 1 + idx / per_blk;
        let off = (idx % per_blk) * ino_sz;
        let buf = self.read_at(blk * self.block_sz + off, ino_sz as usize)?;
        let db0 = if self.signed {
            read_u32_le(&buf, 0x64 + 32)
        } else {
            read_u32_le(&buf, 0x64)
        };
        Ok(db0 as u64)
    }
}

struct Pfsc {
    outer: OuterPfs,
    base_off: u64,
    blk_sz: u64,
    tbl_off: u64,
    blk_cache: HashMap<u64, Vec<u8>>,
}

impl Pfsc {
    fn open(mut outer: OuterPfs) -> Result<Self> {
        let start_blk = outer.get_outer_ino_start_blk(3)?;
        let base_off = start_blk * outer.block_sz;
        let hdr = outer.read_at(base_off, 0x40)?;
        if &hdr[0..4] != b"PFSC" {
            bail!("expected PFSC");
        }
        let blk_sz = read_u32_le(&hdr, 12) as u64;
        let tbl_off = read_u64_le(&hdr, 24);
        Ok(Self {
            outer,
            base_off,
            blk_sz,
            tbl_off,
            blk_cache: HashMap::new(),
        })
    }

    fn get_block(&mut self, idx: u64) -> Result<Vec<u8>> {
        if let Some(b) = self.blk_cache.get(&idx) {
            return Ok(b.clone());
        }
        let pair = self.outer.read_at(self.base_off + self.tbl_off + idx * 8, 16)?;
        let off0 = read_u64_le(&pair, 0);
        let off1 = read_u64_le(&pair, 8);
        let raw_sz = (off1 - off0) as usize;
        let raw = self.outer.read_at(self.base_off + off0, raw_sz)?;
        let data = if (raw_sz as u64) < self.blk_sz {
            let mut dec = ZlibDecoder::new(&raw[..]);
            let mut out = Vec::with_capacity(self.blk_sz as usize);
            dec.read_to_end(&mut out)?;
            out
        } else {
            raw
        };
        if self.blk_cache.len() > 256 {
            self.blk_cache.clear();
        }
        self.blk_cache.insert(idx, data.clone());
        Ok(data)
    }

    fn read_at(&mut self, offset: u64, size: usize) -> Result<Vec<u8>> {
        let mut out = Vec::with_capacity(size);
        let mut pos = offset;
        let mut rem = size;
        while rem > 0 {
            let idx = pos / self.blk_sz;
            let in_blk = (pos % self.blk_sz) as usize;
            let blk = self.get_block(idx)?;
            let take = rem.min(blk.len() - in_blk);
            out.extend_from_slice(&blk[in_blk..in_blk + take]);
            pos += take as u64;
            rem -= take;
        }
        Ok(out)
    }
}

#[derive(Clone)]
struct InnerIno {
    size: u64,
    db: [u32; 12],
    ib: [u32; 5],
}

struct InnerPfs {
    pfsc: Pfsc,
    blk_sz: u64,
    signed: bool,
    superroot: u64,
}

impl InnerPfs {
    fn open(mut pfsc: Pfsc) -> Result<Self> {
        let hdr = pfsc.read_at(0, 0x400)?;
        let mode = read_u16_le(&hdr, 28);
        let blk_sz = read_u32_le(&hdr, 32) as u64;
        let superroot = read_u64_le(&hdr, 72);
        Ok(Self {
            pfsc,
            blk_sz,
            signed: (mode & 1) != 0,
            superroot,
        })
    }

    fn get_ino(&mut self, idx: u64) -> Result<InnerIno> {
        let ino_sz: u64 = if self.signed { 0x2C8 } else { 0xA8 };
        let per_blk = self.blk_sz / ino_sz;
        let blk = 1 + idx / per_blk;
        let off = (idx % per_blk) * ino_sz;
        let buf = self.pfsc.read_at(blk * self.blk_sz + off, ino_sz as usize)?;
        let size = read_u64_le(&buf, 8);
        let mut db = [0u32; 12];
        let mut ib = [0u32; 5];
        if self.signed {
            for i in 0..12 {
                db[i] = read_u32_le(&buf, 0x64 + i * 36 + 32);
            }
            for i in 0..5 {
                ib[i] = read_u32_le(&buf, 0x64 + 12 * 36 + i * 36 + 32);
            }
        } else {
            for i in 0..12 {
                db[i] = read_u32_le(&buf, 0x64 + i * 4);
            }
            for i in 0..5 {
                ib[i] = read_u32_le(&buf, 0x94 + i * 4);
            }
        }
        Ok(InnerIno { size, db, ib })
    }

    fn read_file_range(&mut self, ino: &InnerIno, offset: u64, len: usize) -> Result<Vec<u8>> {
        if len == 0 || offset >= ino.size {
            return Ok(Vec::new());
        }
        let want = len.min((ino.size - offset) as usize);
        if ino.db[1] == 0xFFFFFFFF {
            return self.pfsc.read_at((ino.db[0] as u64) * self.blk_sz + offset, want);
        }
        // Build block list up to needed block
        let start_blk = (offset / self.blk_sz) as usize;
        let end_blk = ((offset + want as u64 - 1) / self.blk_sz) as usize;
        let ptrs_per_blk = (self.blk_sz / 4) as usize;

        let mut out = Vec::with_capacity(want);
        let mut cur_off = offset;
        let mut rem = want;
        for b_idx in start_blk..=end_blk {
            let phys_blk: u32 = if b_idx < 12 {
                ino.db[b_idx]
            } else if b_idx < 12 + ptrs_per_blk {
                let ib0 = self.pfsc.read_at((ino.ib[0] as u64) * self.blk_sz, self.blk_sz as usize)?;
                read_u32_le(&ib0, (b_idx - 12) * 4)
            } else {
                let rem_i = b_idx - 12 - ptrs_per_blk;
                let l1_i = rem_i / ptrs_per_blk;
                let l2_i = rem_i % ptrs_per_blk;
                let l1 = self.pfsc.read_at((ino.ib[1] as u64) * self.blk_sz, self.blk_sz as usize)?;
                let b1 = read_u32_le(&l1, l1_i * 4);
                let l2 = self.pfsc.read_at((b1 as u64) * self.blk_sz, self.blk_sz as usize)?;
                read_u32_le(&l2, l2_i * 4)
            };
            let in_blk = (cur_off % self.blk_sz) as usize;
            let take = rem.min((self.blk_sz as usize) - in_blk);
            let chunk = self.pfsc.read_at((phys_blk as u64) * self.blk_sz + in_blk as u64, take)?;
            out.extend_from_slice(&chunk);
            cur_off += take as u64;
            rem -= take;
        }
        Ok(out)
    }

    fn walk(&mut self) -> Result<Vec<(String, InnerIno)>> {
        let mut out = Vec::new();
        self.walk_dir(self.superroot, String::new(), &mut out)?;
        Ok(out)
    }

    fn walk_dir(&mut self, ino_idx: u64, prefix: String, out: &mut Vec<(String, InnerIno)>) -> Result<()> {
        let ino = self.get_ino(ino_idx)?;
        let data = self.read_file_range(&ino, 0, ino.size as usize)?;
        let bsz = self.blk_sz as usize;
        for boff in (0..data.len()).step_by(bsz) {
            let mut pos = boff;
            let end = (boff + bsz).min(data.len());
            while pos + 16 <= end {
                let c_ino = read_u32_le(&data, pos) as u64;
                let c_typ = read_u32_le(&data, pos + 4);
                let c_nlen = read_u32_le(&data, pos + 8) as usize;
                let c_esz = read_u32_le(&data, pos + 12) as usize;
                if c_esz == 0 || c_ino == 0 {
                    break;
                }
                let cname = String::from_utf8_lossy(&data[pos + 16..pos + 16 + c_nlen]).to_string();
                pos += c_esz;
                if cname == "." || cname == ".." {
                    continue;
                }
                let full = if prefix.is_empty() { cname } else { format!("{prefix}/{cname}") };
                if c_typ == 3 {
                    self.walk_dir(c_ino, full, out)?;
                } else if c_typ == 2 {
                    let cino = self.get_ino(c_ino)?;
                    out.push((full, cino));
                }
            }
        }
        Ok(())
    }
}

fn classify_magic(head: &[u8]) -> &'static str {
    if head.len() < 4 {
        return "tiny";
    }
    let m4 = &head[0..4];
    if m4 == b"AVTX" {
        return "AVTX (texture)";
    }
    if m4 == b"DDS " {
        return "DDS (texture)";
    }
    if m4 == b"SARC" {
        return "SARC (sub-archive)";
    }
    if m4 == b"RBMDL" || m4 == b"RBM\x00" || &head[0..3] == b"RBM" {
        return "RBM (mesh)";
    }
    if m4 == b" FDA" || m4 == b"ADF " {
        return "ADF (data)";
    }
    if m4 == b"FSB5" || m4 == b"FSB4" || m4 == b"RIFF" || m4 == b"BANK" {
        return "Audio (FSB/FMOD)";
    }
    if m4 == b"KB2i" || m4 == b"KB2j" || m4 == b"BIKi" || &head[0..3] == b"KB2" {
        return "Video (Bink2)";
    }
    if m4 == b"RTPC" {
        return "RTPC (props)";
    }
    if m4 == b"TAG0" || (head.len() >= 8 && &head[4..8] == b"TAG0") {
        return "Havok (TAG0)";
    }
    if head[0] == 0x78 && matches!(head[1], 0x01 | 0x5E | 0x9C | 0xDA) {
        return "zlib-compressed";
    }
    if head.len() >= 8 && &head[4..8] == b"SARC" {
        return "SARC+len";
    }
    if m4 == b"\x04\x00\x00\x00" && head.len() >= 8 && &head[4..8] == b"SARC" {
        return "SARC (aligned)";
    }
    if m4 == b"AWT\x00" || m4 == b"BXML" || m4 == b"GFX\x0c" || m4 == b"CFX\x0c" {
        return "UI/Scaleform";
    }
    "other"
}

fn main() -> Result<()> {
    let cli = Cli::parse();
    match cli.cmd {
        Cmd::ExtractMeta { pkg, out_dir } => {
            let (mut outer, pkg_hdr) = OuterPfs::open(&pkg)?;
            // Also extract param.sfo & icon0.png from PKG entries!
            let entry_count = read_u32_be(&pkg_hdr, 0x10) as usize;
            let table_off = read_u32_be(&pkg_hdr, 0x18) as u64;
            outer.file.seek(SeekFrom::Start(table_off))?;
            let mut tbl = vec![0u8; entry_count * 32];
            outer.file.read_exact(&mut tbl)?;
            fs::create_dir_all(out_dir.join("sce_sys"))?;
            for i in 0..entry_count {
                let eid = read_u32_be(&tbl, i * 32);
                let doff = read_u32_be(&tbl, i * 32 + 16) as u64;
                let dsz = read_u32_be(&tbl, i * 32 + 20) as usize;
                let name = match eid {
                    0x1000 => Some("sce_sys/param.sfo"),
                    0x1200 => Some("sce_sys/icon0.png"),
                    0x1220 => Some("sce_sys/pic1.png"),
                    _ => None,
                };
                if let Some(rel) = name {
                    let mut buf = vec![0u8; dsz];
                    outer.file.seek(SeekFrom::Start(doff))?;
                    outer.file.read_exact(&mut buf)?;
                    fs::write(out_dir.join(rel), &buf)?;
                    println!("PKG entry {eid:#x} -> {rel} ({dsz} bytes)");
                }
            }

            let pfsc = Pfsc::open(outer)?;
            let mut inner = InnerPfs::open(pfsc)?;
            let files = inner.walk()?;
            for (path, ino) in &files {
                if path.ends_with(".arc") {
                    continue;
                }
                let rel = path.strip_prefix("uroot/").unwrap_or(path);
                let dest = out_dir.join(rel);
                if let Some(p) = dest.parent() {
                    fs::create_dir_all(p)?;
                }
                let data = inner.read_file_range(ino, 0, ino.size as usize)?;
                fs::write(&dest, &data)?;
                println!("Extracted {:10} bytes -> {}", data.len(), rel);
            }
            println!("Done extracting metadata & executables to {}", out_dir.display());
        }

        Cmd::AnalyzeAssets { pkg } => {
            let (outer, _) = OuterPfs::open(&pkg)?;
            let pfsc = Pfsc::open(outer)?;
            let mut inner = InnerPfs::open(pfsc)?;
            let files = inner.walk()?;
            let file_map: HashMap<String, InnerIno> = files.into_iter().collect();

            let mut tabs: Vec<String> = file_map
                .keys()
                .filter(|k| k.ends_with(".tab"))
                .cloned()
                .collect();
            tabs.sort();

            let mut total_entries = 0usize;
            let mut total_comp_bytes = 0u64;
            let mut total_uncomp_bytes = 0u64;
            let mut total_raw_entries = 0usize;
            let mut total_raw_bytes = 0u64;
            let mut total_zlib_entries = 0usize;
            let mut total_zlib_comp_bytes = 0u64;
            let mut total_zlib_uncomp_bytes = 0u64;
            let mut by_type: BTreeMap<&'static str, (usize, u64, u64)> = BTreeMap::new();
            let mut other_magics: HashMap<[u8; 4], (usize, u64)> = HashMap::new();

            // Texture stats (AVTX header analysis)
            let mut avtx_count = 0usize;
            let mut avtx_comp_bytes = 0u64;
            let mut avtx_uncomp_bytes = 0u64;
            let mut avtx_topmip_512_savings = 0u64;
            let mut avtx_topmip_1024_savings = 0u64;
            let mut avtx_dims: BTreeMap<(u16, u16), usize> = BTreeMap::new();

            // Compression sample: test LZ4 ratio on uncompressed entries (which can be packed with .lz4b!)
            let mut raw_sample_in = 0u64;
            let mut raw_sample_lz4 = 0u64;

            for tab_path in &tabs {
                let arc_path = tab_path.replace(".tab", ".arc");
                let tab_ino = &file_map[tab_path];
                let arc_ino = match file_map.get(&arc_path) {
                    Some(x) => x.clone(),
                    None => continue,
                };
                let tab_data = inner.read_file_range(tab_ino, 0, tab_ino.size as usize)?;
                if tab_data.len() < 8 {
                    continue;
                }
                let align = read_u32_le(&tab_data, 0);
                let num_seek = read_u32_le(&tab_data, 4) as usize;
                let mut pos = 8usize;
                for _ in 0..num_seek {
                    if pos + 8 > tab_data.len() {
                        break;
                    }
                    let _hash = read_u32_le(&tab_data, pos);
                    let nblk = read_u32_le(&tab_data, pos + 4) as usize;
                    pos += 8 + nblk * 8;
                }
                let body = &tab_data[pos..];
                let count = body.len() / 16;
                let mut arc_raw = 0u64;
                let mut arc_zlib = 0u64;
                for i in 0..count {
                    let csz = read_u32_le(body, i * 16 + 8) as u64;
                    let usz = read_u32_le(body, i * 16 + 12) as u64;
                    if csz == usz {
                        arc_raw += csz;
                    } else {
                        arc_zlib += csz;
                    }
                }
                println!(
                    "TAB {:34} align={:#x} seek={:2} entries={:5} arc={:7.1} MB (raw={:6.1} MB, zlib={:6.1} MB)",
                    tab_path,
                    align,
                    num_seek,
                    count,
                    arc_ino.size as f64 / 1e6,
                    arc_raw as f64 / 1e6,
                    arc_zlib as f64 / 1e6
                );

                // Inspect entries (sample if > 400 in one archive to keep fast)
                let step = if count > 400 { (count / 250).max(1) } else { 1 };
                for idx in (0..count).step_by(step) {
                    let eoff = idx * 16;
                    let offset = read_u32_le(body, eoff + 4) as u64;
                    let csz = read_u32_le(body, eoff + 8) as u64;
                    let usz = read_u32_le(body, eoff + 12) as u64;
                    if offset + csz > arc_ino.size || csz == 0 {
                        continue;
                    }
                    let w = step as u64;
                    total_entries += step;
                    total_comp_bytes += csz * w;
                    total_uncomp_bytes += usz * w;
                    let is_zlib = csz < usz;
                    if is_zlib {
                        total_zlib_entries += step;
                        total_zlib_comp_bytes += csz * w;
                        total_zlib_uncomp_bytes += usz * w;
                    } else {
                        total_raw_entries += step;
                        total_raw_bytes += csz * w;
                    }

                    // Read first 512 bytes (and raw-deflate inflate 256 bytes if compressed)
                    let raw_head = inner.read_file_range(&arc_ino, offset, 512.min(csz as usize))?;
                    let head = if is_zlib {
                        let mut dec = DeflateDecoder::new(&raw_head[..]);
                        let mut h = vec![0u8; 256];
                        let n = dec.read(&mut h).unwrap_or(0);
                        h.truncate(n);
                        if h.len() >= 4 { h } else { raw_head }
                    } else {
                        raw_head
                    };

                    let kind = classify_magic(&head);
                    let e = by_type.entry(kind).or_insert((0, 0, 0));
                    e.0 += step;
                    e.1 += csz * w;
                    e.2 += usz * w;

                    if kind == "other" && head.len() >= 4 {
                        let m: [u8; 4] = head[0..4].try_into().unwrap();
                        let om = other_magics.entry(m).or_insert((0, 0));
                        om.0 += step;
                        om.1 += csz * w;
                    }

                    if kind == "AVTX (texture)" && head.len() >= 24 {
                        if avtx_count < 3 {
                            println!("    sample AVTX (csz={}, usz={}): {:02x?}", csz, usz, &head[..32.min(head.len())]);
                        }
                        let tw = read_u16_le(&head, 10);
                        let th = read_u16_le(&head, 12);
                        avtx_count += step;
                        avtx_comp_bytes += csz * w;
                        avtx_uncomp_bytes += usz * w;
                        if tw.is_power_of_two() && th.is_power_of_two() && tw >= 16 && tw <= 8192 && th >= 16 && th <= 8192 {
                            *avtx_dims.entry((tw, th)).or_insert(0) += step;
                            if tw >= 512 || th >= 512 {
                                avtx_topmip_512_savings += (usz * 3 / 4) * w;
                            }
                            if tw >= 1024 || th >= 1024 {
                                avtx_topmip_1024_savings += (usz * 3 / 4) * w;
                            }
                        }
                    }

                    // Test LZ4 compressibility on uncompressed entries
                    if !is_zlib && idx % (step * 15).max(1) == 0 && csz >= 8192 {
                        let ssz = (csz as usize).min(256 * 1024);
                        let chunk = inner.read_file_range(&arc_ino, offset, ssz)?;
                        let comp = lz4_flex::block::compress(&chunk);
                        raw_sample_in += chunk.len() as u64;
                        raw_sample_lz4 += comp.len() as u64;
                    }
                }
            }

            println!("\n=== STORAGE SUMMARY (exact/sampled across ~{} entries) ===", total_entries);
            println!("  On-disk in .arc:  {:.2} GB  (uncompressed raw: {:.2} GB [{} files], zlib-compressed: {:.2} GB -> {:.2} GB inflated [{} files])",
                total_comp_bytes as f64 / 1e9,
                total_raw_bytes as f64 / 1e9, total_raw_entries,
                total_zlib_comp_bytes as f64 / 1e9, total_zlib_uncomp_bytes as f64 / 1e9, total_zlib_entries);
            println!("  Total inflated:   {:.2} GB", total_uncomp_bytes as f64 / 1e9);

            println!("\n=== ASSET BREAKDOWN BY TYPE (sorted by on-disk size) ===");
            let mut rows: Vec<_> = by_type.into_iter().collect();
            rows.sort_by(|a, b| b.1 .1.cmp(&a.1 .1));
            for (k, (cnt, csz, usz)) in rows {
                println!("  {:22} count~{:6}  disk~{:6.2} GB ({:5.1}%)  inflated~{:6.2} GB",
                    k, cnt, csz as f64 / 1e9, 100.0 * csz as f64 / (total_comp_bytes as f64).max(1.0), usz as f64 / 1e9);
            }

            println!("\n=== TOP 'other' 4-BYTE MAGICS ===");
            let mut om: Vec<_> = other_magics.into_iter().collect();
            om.sort_by(|a, b| b.1 .1.cmp(&a.1 .1));
            for (m, (cnt, sz)) in om.into_iter().take(12) {
                let ascii: String = m.iter().map(|&b| if (32..127).contains(&b) { b as char } else { '.' }).collect();
                println!("  {:02x?} ('{}')  count~{:6}  disk~{:6.2} GB", m, ascii, cnt, sz as f64 / 1e9);
            }

            println!("\n=== LZ4 COMPRESSIBILITY ON UNCOMPRESSED (.arc raw) ENTRIES ===");
            println!(
                "  Sampled {:.1} MB raw -> {:.1} MB LZ4 ({:.1}% of raw)",
                raw_sample_in as f64 / 1e6,
                raw_sample_lz4 as f64 / 1e6,
                100.0 * raw_sample_lz4 as f64 / (raw_sample_in as f64).max(1.0)
            );
            println!("\n=== AVTX TEXTURES (standalone entries) ===");
            println!(
                "  Count~{}, disk~{:.2} GB, inflated~{:.2} GB | drop top mip >=512 saves ~{:.2} GB RAM | >=1024 saves ~{:.2} GB RAM",
                avtx_count,
                avtx_comp_bytes as f64 / 1e9,
                avtx_uncomp_bytes as f64 / 1e9,
                avtx_topmip_512_savings as f64 / 1e9,
                avtx_topmip_1024_savings as f64 / 1e9
            );
            let mut dims: Vec<_> = avtx_dims.into_iter().collect();
            dims.sort_by(|a, b| b.1.cmp(&a.1));
            println!("  Top dims: {:?}", &dims[..dims.len().min(10)]);
        }

        Cmd::InspectDdsx { pkg } => {
            let (outer, _) = OuterPfs::open(&pkg)?;
            let pfsc = Pfsc::open(outer)?;
            let mut inner = InnerPfs::open(pfsc)?;
            let files = inner.walk()?;
            let file_map: HashMap<String, InnerIno> = files.into_iter().collect();
            let mut ddsx_shown = 0usize;
            let mut sarc_shown = 0usize;
            for tab_name in ["uroot/archives_orbis/game0.tab", "uroot/archives_orbis/game3.tab", "uroot/archives_orbis/game4.tab"] {
                let Some(tab_ino) = file_map.get(tab_name) else { continue };
                let arc_ino = file_map[&tab_name.replace(".tab", ".arc")].clone();
                let tab_data = inner.read_file_range(tab_ino, 0, tab_ino.size as usize)?;
                let num_seek = read_u32_le(&tab_data, 4) as usize;
                let mut pos = 8usize;
                for _ in 0..num_seek {
                    let nblk = read_u32_le(&tab_data, pos + 4) as usize;
                    pos += 8 + nblk * 8;
                }
                let body = &tab_data[pos..];
                let count = body.len() / 16;
                for idx in 0..count {
                    if ddsx_shown >= 5 && sarc_shown >= 3 {
                        break;
                    }
                    let offset = read_u32_le(body, idx * 16 + 4) as u64;
                    let csz = read_u32_le(body, idx * 16 + 8) as u64;
                    let usz = read_u32_le(body, idx * 16 + 12) as u64;
                    if csz == 0 || csz >= usz || usz > 16 * 1024 * 1024 {
                        continue;
                    }
                    let raw_head = inner.read_file_range(&arc_ino, offset, 512.min(csz as usize))?;
                    let mut dec = DeflateDecoder::new(&raw_head[..]);
                    let mut h = vec![0u8; 256];
                    let n = dec.read(&mut h).unwrap_or(0);
                    h.truncate(n);
                    if h.len() >= 64 && &h[0..4] == b"DDSX" && ddsx_shown < 5 {
                        ddsx_shown += 1;
                        println!("DDSX #{ddsx_shown} (csz={csz}, usz={usz}): {:02x?}", &h[..64]);
                    } else if h.len() >= 64 && &h[4..8] == b"SARC" && sarc_shown < 3 && usz < 4 * 1024 * 1024 {
                        sarc_shown += 1;
                        let comp = inner.read_file_range(&arc_ino, offset, csz as usize)?;
                        let mut dec_all = DeflateDecoder::new(&comp[..]);
                        let mut full = Vec::with_capacity(usz as usize);
                        let _ = dec_all.read_to_end(&mut full);
                        // SARC header: [u32 hdr_len=4] "SARC" u32 ver u32 toc_size
                        let toc_sz = if full.len() >= 16 { read_u32_le(&full, 12) as usize } else { 0 };
                        println!("SARC #{sarc_shown} (csz={csz}, usz={usz}, toc_sz={toc_sz}):");
                        let mut p = 16usize;
                        let mut sub_shown = 0;
                        while p + 12 < full.len().min(16 + toc_sz) && sub_shown < 12 {
                            let nlen = read_u32_le(&full, p) as usize;
                            if nlen == 0 || p + 4 + nlen + 8 > full.len() { break; }
                            let name = String::from_utf8_lossy(&full[p + 4..p + 4 + nlen]);
                            let sub_off = read_u32_le(&full, p + 4 + nlen);
                            let sub_sz = read_u32_le(&full, p + 4 + nlen + 4);
                            println!("    {:8} bytes @ {:#08x}  {}", sub_sz, sub_off, name.trim_end_matches('\0'));
                            p += 4 + nlen + 8;
                            sub_shown += 1;
                        }
                    }
                }
            }
        }

        Cmd::ExtractGame { pkg, out_dir, all } => {
            use std::io::Write;
            let (mut outer, pkg_hdr) = OuterPfs::open(&pkg)?;
            // Extract param.sfo, icon0.png
            let entry_count = read_u32_be(&pkg_hdr, 0x10) as usize;
            let table_off = read_u32_be(&pkg_hdr, 0x18) as u64;
            outer.file.seek(SeekFrom::Start(table_off))?;
            let mut tbl = vec![0u8; entry_count * 32];
            outer.file.read_exact(&mut tbl)?;
            fs::create_dir_all(out_dir.join("sce_sys"))?;
            for i in 0..entry_count {
                let eid = read_u32_be(&tbl, i * 32);
                let doff = read_u32_be(&tbl, i * 32 + 16) as u64;
                let dsz = read_u32_be(&tbl, i * 32 + 20) as usize;
                let name = match eid {
                    0x1000 => Some("sce_sys/param.sfo"),
                    0x1200 => Some("sce_sys/icon0.png"),
                    _ => None,
                };
                if let Some(rel) = name {
                    let mut buf = vec![0u8; dsz];
                    outer.file.seek(SeekFrom::Start(doff))?;
                    outer.file.read_exact(&mut buf)?;
                    fs::write(out_dir.join(rel), &buf)?;
                }
            }

            let pfsc = Pfsc::open(outer)?;
            let mut inner = InnerPfs::open(pfsc)?;
            let files = inner.walk()?;
            for (path, ino) in &files {
                let rel = path.strip_prefix("uroot/").unwrap_or(path);
                if rel == "flat_path_table" || rel == "eboot.bin" || rel.ends_with(".prx") || rel.ends_with(".sprx") {
                    continue;
                }
                if !all && rel.starts_with("archives_orbis/game") && rel.ends_with(".arc") {
                    // PlayGo install set = game0, game1, game2
                    if !matches!(rel, "archives_orbis/game0.arc" | "archives_orbis/game1.arc" | "archives_orbis/game2.arc") {
                        continue;
                    }
                }
                let dest = out_dir.join(rel);
                if dest.exists() && dest.metadata().map(|m| m.len()).unwrap_or(0) == ino.size {
                    println!("Skip existing {} ({:.1} MB)", rel, ino.size as f64 / 1e6);
                    continue;
                }
                if let Some(p) = dest.parent() {
                    fs::create_dir_all(p)?;
                }
                println!("Extracting {} ({:.1} MB)...", rel, ino.size as f64 / 1e6);
                let mut out_f = File::create(&dest)?;
                let mut off = 0u64;
                let chunk_sz = 4 * 1024 * 1024usize;
                while off < ino.size {
                    let take = chunk_sz.min((ino.size - off) as usize);
                    let buf = inner.read_file_range(ino, off, take)?;
                    out_f.write_all(&buf)?;
                    off += take as u64;
                }
            }
            println!("Done extracting game assets to {}", out_dir.display());
        }

        Cmd::MakeEmptyShaders { out_bin, maker } => {
            if let Some(p) = out_bin.parent() {
                fs::create_dir_all(p)?;
            }
            // PackHead layout (base/gpu/shader/pack.h):
            // u32 mark (0x34415053), entry_size (456), programs (0), dictionary (0)
            // u64 variants (0), bytes (0)
            // char maker[64], char levels[31][32]
            // u32 scene (0), zero (0)
            let mut buf = vec![0u8; 16 + 16 + 64 + 31 * 32 + 8];
            let total_bytes = buf.len() as u64;
            buf[0..4].copy_from_slice(&0x34415053u32.to_le_bytes());
            buf[4..8].copy_from_slice(&456u32.to_le_bytes());
            buf[24..32].copy_from_slice(&total_bytes.to_le_bytes());
            let mb = maker.as_bytes();
            let n = mb.len().min(63);
            buf[32..32 + n].copy_from_slice(&mb[..n]);
            fs::write(&out_bin, &buf)?;
            println!("Wrote empty PackHead ({} bytes, maker={}) -> {}", buf.len(), maker, out_bin.display());
        }

        Cmd::FixDksh { dir } => {
            dksh_fix::fix_dksh_dir(&dir)?;
        }
        Cmd::InspectShaders { bundle, rec_dir } => {
            shaders::inspect_bundle(&bundle, &rec_dir)?;
        }
        Cmd::GenShaderJobs { bundle, out_jobs, out_levels, learn_rec, skip_dir } => {
            shaders::gen_shader_jobs(&bundle, &out_jobs, &out_levels, learn_rec.as_deref(), skip_dir.as_deref())?;
        }
        Cmd::ScanUi { game_dir, dump_dir } => {
            ui_scan::scan_game_ui(&game_dir, dump_dir.as_deref())?;
        }
        Cmd::DumpUi { game_dir, out_dir } => {
            ui_scan::dump_ui_targets(&game_dir, &out_dir)?;
        }
        Cmd::FindCtrl { game_dir, out_dir } => {
            ui_scan::find_ctrl_and_icons(&game_dir, &out_dir)?;
        }
        Cmd::MakeJoyconPack { dump_dir, out_pack, preview_dir } => {
            joycon_art::build_joycon_pack(&dump_dir, &out_pack, &preview_dir)?;
        }
    }
    Ok(())
}
