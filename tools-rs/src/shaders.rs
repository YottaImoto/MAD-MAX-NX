use anyhow::Result;
use std::collections::{BTreeMap, HashMap};
use std::fs;
use std::path::Path;

fn r_u16(b: &[u8], o: usize) -> u16 {
    u16::from_le_bytes(b[o..o + 2].try_into().unwrap())
}
fn r_u32(b: &[u8], o: usize) -> u32 {
    u32::from_le_bytes(b[o..o + 4].try_into().unwrap())
}
fn r_u64(b: &[u8], o: usize) -> u64 {
    u64::from_le_bytes(b[o..o + 8].try_into().unwrap())
}

#[derive(Debug, Clone)]
pub struct BundleShader {
    pub shdr_off: usize,
    pub code_off: usize,
    pub code_size: usize,
    pub footer_off: usize,
    pub stage_raw: u32,
    pub hw_stage: u32,
    pub hash: u64,
    pub crc: u32,
    pub header_words: Vec<u32>,
    pub slots: Vec<(u8, u8, u8, u8)>, // way, number, register, flags
    pub trailing_end: usize,
}

/// Find all OrbShdr footers and their preceding Shdr headers in Shaders_F.shader_bundle.
pub fn parse_bundle(data: &[u8]) -> Vec<BundleShader> {
    let mut footers = Vec::new();
    for i in 0..data.len().saturating_sub(28) {
        if &data[i..i + 7] == b"OrbShdr" {
            footers.push(i);
        }
    }

    let mut out = Vec::with_capacity(footers.len());
    for (idx, &foff) in footers.iter().enumerate() {
        let ver = data[foff + 7];
        let info_word = r_u32(data, foff + 8);
        let stage_raw = (info_word >> 2) & 0xF;
        let code_size = (info_word >> 8) as usize;
        let count1 = data[foff + 12] as usize;
        let slot_count = data[foff + 13] as usize;
        let hash = r_u64(data, foff + 16);
        let crc = r_u32(data, foff + 24);

        let _ = ver;
        // Stage mapping in OrbShdr: 0=PS, 1=VS, 2=GS, 3=ES, 4=CS, 5=LS, 6=HS?
        let hw_stage = match stage_raw {
            0 => 0, // PS
            1 => 1, // VS
            2 => 2, // GS
            3 => 3, // ES
            4 => 6, // CS
            5 => 5, // LS
            6 => 4, // HS
            other => other,
        };

        // Code ends at foff - (count1 + slot_count)*4? Wait: OrbShdr says code_size is in bytes,
        // and code starts at `shdr_off + ...` OR right before slots/footer.
        // Let's find the nearest "Shdr" header before `foff`!
        let prev_limit = if idx > 0 { footers[idx - 1] + 28 } else { 0 };
        let mut shdr_off = None;
        let search_start = foff.saturating_sub(code_size + 4096).max(prev_limit);
        for p in (search_start..foff).rev() {
            if p + 8 <= data.len() && &data[p..p + 4] == b"Shdr" {
                // Check if Shdr header looks valid (next 4 bytes small size/version)
                shdr_off = Some(p);
                break;
            }
        }

        // Slots table right before OrbShdr:
        let slots_start = foff.saturating_sub((count1 + slot_count) * 4);
        let mut slots = Vec::with_capacity(slot_count);
        for k in 0..slot_count {
            let so = slots_start + k * 4;
            if so + 4 <= foff {
                slots.push((data[so], data[so + 1], data[so + 2], data[so + 3]));
            }
        }

        let (shdr_pos, code_off, header_words) = if let Some(sp) = shdr_off {
            // In Sony Shdr format (like service_files.py):
            // sp+0: "Shdr"
            // sp+4: u32 version/flags
            // sp+8: header words start (word 4 = header_size -> code starts at sp+8 + 8 + word[4]?)
            let hdr_base = sp + 8;
            let hdr_sz_field = if hdr_base + 20 <= data.len() {
                r_u32(data, hdr_base + 16) as usize
            } else {
                0
            };
            let c_off = hdr_base + 8 + hdr_sz_field;
            // Verify if c_off + code_size <= foff
            let actual_code_off = if c_off < foff && c_off + code_size <= foff + 16 {
                c_off
            } else {
                // Fallback: code ends near slots_start aligned down to 4
                slots_start.saturating_sub(code_size) & !3
            };
            let nw = actual_code_off.saturating_sub(hdr_base) / 4;
            let mut hw = Vec::with_capacity(nw);
            for w in 0..nw {
                hw.push(r_u32(data, hdr_base + w * 4));
            }
            (sp, actual_code_off, hw)
        } else {
            let c_off = foff.saturating_sub(code_size + (count1 + slot_count) * 4);
            (c_off, c_off, Vec::new())
        };

        let trailing_end = if idx + 1 < footers.len() {
            // Rough bound until next Shdr
            footers[idx + 1]
        } else {
            data.len()
        };

        out.push(BundleShader {
            shdr_off: shdr_pos,
            code_off,
            code_size,
            footer_off: foff,
            stage_raw,
            hw_stage,
            hash,
            crc,
            header_words,
            slots,
            trailing_end,
        });
    }
    out
}

#[derive(Debug)]
struct RecInfo {
    name: String,
    stage: u32,
    hash: u64,
    code_addr: u64,
    user: [u32; 16],
    runtime: Vec<u8>,
    code_bytes: Vec<u8>,
}

fn parse_rec(path: &Path) -> Result<RecInfo> {
    let data = fs::read(path)?;
    // RecordHead: u32 mark, u32 stage, u64 hash, u64 code, u32 user[16] (64B), gcn_runtime_info (456B) => total 544 bytes?
    // Wait: let's check actual sizeof(RecordHead) by checking where first RecordRead starts!
    let mark = r_u32(&data, 0);
    if mark != 0x31435254 {
        anyhow::bail!("bad rec mark {:x}", mark);
    }
    let stage = r_u32(&data, 4);
    let hash = r_u64(&data, 8);
    let code_addr = r_u64(&data, 16);
    let mut user = [0u32; 16];
    for i in 0..16 {
        user[i] = r_u32(&data, 24 + i * 4);
    }
    // Find code_addr inside data after offset 88 to determine exact sizeof(RecordHead)
    let mut head_size = 88 + 456;
    for off in (88..data.len().saturating_sub(16)).step_by(8) {
        if r_u64(&data, off) == code_addr {
            head_size = off;
            break;
        }
    }
    let runtime = data[88..head_size].to_vec();
    let mut code_bytes = Vec::new();
    let mut p = head_size;
    while p + 16 <= data.len() {
        let at = r_u64(&data, p);
        let sz = r_u64(&data, p + 8) as usize;
        p += 16;
        if p + sz > data.len() {
            break;
        }
        if at == code_addr {
            code_bytes = data[p..p + sz].to_vec();
        }
        p += sz;
    }
    Ok(RecInfo {
        name: path.file_name().unwrap().to_string_lossy().to_string(),
        stage,
        hash,
        code_addr,
        user,
        runtime,
        code_bytes,
    })
}

pub fn inspect_bundle(bundle_path: &Path, rec_dir: &Path) -> Result<()> {
    let data = fs::read(bundle_path)?;
    println!("Bundle: {} ({} bytes, magic={:?})", bundle_path.display(), data.len(), &data[0..4]);

    let shaders = parse_bundle(&data);
    println!("Found {} OrbShdr entries", shaders.len());

    let mut by_stage: BTreeMap<u32, usize> = BTreeMap::new();
    let mut by_hash: HashMap<u64, usize> = HashMap::new();
    let mut with_shdr = 0usize;
    let mut exact_code_fit = 0usize;
    let mut with_slots = 0usize;
    for (i, s) in shaders.iter().enumerate() {
        *by_stage.entry(s.stage_raw).or_default() += 1;
        by_hash.insert(s.hash, i);
        if &data[s.shdr_off..s.shdr_off + 4] == b"Shdr" {
            with_shdr += 1;
        }
        if s.code_off + s.code_size <= s.footer_off && s.footer_off - (s.code_off + s.code_size) <= 256 {
            exact_code_fit += 1;
        }
        if !s.slots.is_empty() {
            with_slots += 1;
        }
    }
    println!("By raw stage (0=PS,1=VS,2=GS,3=ES,4=CS,5=LS,6=HS): {:?}", by_stage);
    println!("Unique hashes: {}, with Shdr: {}, exact code fit: {}, with slots: {}", by_hash.len(), with_shdr, exact_code_fit, with_slots);

    // Check first 5 shaders detail
    for s in shaders.iter().take(5) {
        let gap = s.footer_off.saturating_sub(s.code_off + s.code_size);
        // Check for "Shdr" right before shdr_off (why were there 2726 Shdrs for 1363 OrbShdrs?)
        let prev_shdr = s.shdr_off.saturating_sub(64);
        let mut extra_shdr = None;
        for p in prev_shdr..s.shdr_off {
            if &data[p..p + 4] == b"Shdr" {
                extra_shdr = Some(s.shdr_off - p);
            }
        }
        println!(
            "  hash={:016x} st={} shdr=0x{:x} (prev_Shdr={:?}) code=0x{:x} sz={} foot=0x{:x} gap={} hdr_w={} slots={:?}",
            s.hash, s.stage_raw, s.shdr_off, extra_shdr, s.code_off, s.code_size, s.footer_off, gap, s.header_words.len(), &s.slots[..s.slots.len().min(6)]
        );
        if !s.header_words.is_empty() {
            println!("    hdr[0..16]: {:08x?}", &s.header_words[..s.header_words.len().min(16)]);
        }
        // Print 64 bytes after footer to check if reflection/description exists
        let after = &data[s.footer_off + 28..(s.footer_off + 28 + 64).min(data.len())];
        let ascii: String = after.iter().map(|&c| if c.is_ascii_graphic() { c as char } else { '.' }).collect();
        println!("    after footer: {}", ascii);
    }

    // Now scan all .rec files and cross-reference!
    let mut rec_total = 0usize;
    let mut rec_matched = 0usize;
    let mut rec_code_exact = 0usize;
    let mut rec_by_stage: BTreeMap<u32, usize> = BTreeMap::new();
    let mut rec_rt_len = 0usize;
    let mut unmatched_hashes = Vec::new();
    let mut sample_shown = 0usize;

    // Tally all slot ways across bundle
    let mut slot_ways: BTreeMap<(u32, u8, u8), usize> = BTreeMap::new();
    for s in &shaders {
        for &(way, _num, _reg, flg) in &s.slots {
            *slot_ways.entry((s.stage_raw, way, flg)).or_default() += 1;
        }
    }
    println!("\nSlot (stage, way, flags) counts:");
    for ((st, way, flg), cnt) in &slot_ways {
        println!("  st={} way={:2} flg={:2}: {}", st, way, flg, cnt);
    }

    // Check CS headers
    println!("\nSample CS shaders in bundle:");
    for s in shaders.iter().filter(|s| s.stage_raw == 4).take(5) {
        println!(
            "  CS hash={:016x} code=0x{:x} sz={} foot=0x{:x} hdr_len={} hdr={:08x?} slots={:?}",
            s.hash, s.code_off, s.code_size, s.footer_off, s.header_words.len(),
            &s.header_words[..s.header_words.len().min(18)], s.slots
        );
    }

    // Collect unique PS color_buffer combos from real .rec files
    let mut cb_combos: BTreeMap<Vec<(u8, u8, u8, [u8; 4])>, usize> = BTreeMap::new();
    let mut vs_fetch_shown = 0usize;
    let mut cs_rec_shown = 0usize;

    for ent in fs::read_dir(rec_dir)? {
        let p = ent?.path();
        if p.extension().and_then(|e| e.to_str()) != Some("rec") {
            continue;
        }
        rec_total += 1;
        let rec = parse_rec(&p)?;
        rec_rt_len = rec.runtime.len();
        *rec_by_stage.entry(rec.stage).or_default() += 1;
        if rec.stage == 0 {
            let mut combo = Vec::new();
            for cb in 0..8 {
                let o = 200 + 140 + cb * 9;
                let df = rec.runtime[o];
                let nf = rec.runtime[o + 1];
                let ef = rec.runtime[o + 3];
                let sw = [rec.runtime[o + 5], rec.runtime[o + 6], rec.runtime[o + 7], rec.runtime[o + 8]];
                if df != 0 || ef != 0 {
                    combo.push((df, nf, ef, sw));
                }
            }
            *cb_combos.entry(combo).or_default() += 1;
        }
        if let Some(&idx) = by_hash.get(&rec.hash) {
            rec_matched += 1;
            let s = &shaders[idx];
            // Check exact match at code_off vs code_off - 4 vs code_off - 8
            let b_code = &data[s.code_off..s.footer_off + 28];
            let same = rec.code_bytes.len() >= b_code.len() && &rec.code_bytes[..b_code.len()] == b_code;
            if same {
                rec_code_exact += 1;
            }
            if sample_shown < 2 {
                sample_shown += 1;
                println!("\nDIFF {} hash={:016x} b_len={} rec_len={}", rec.name, rec.hash, b_code.len(), rec.code_bytes.len());
                println!("  bundle[0..32]: {:02x?}", &b_code[..32.min(b_code.len())]);
                println!("  rec   [0..32]: {:02x?}", &rec.code_bytes[..32.min(rec.code_bytes.len())]);
                // Find where rec[0..16] appears near s.shdr_off..s.footer_off!
                if rec.code_bytes.len() >= 16 {
                    let needle = &rec.code_bytes[0..16];
                    let found = data[s.shdr_off..s.footer_off].windows(16).position(|w| w == needle);
                    println!("  rec[0..16] found relative to shdr_off: {:?} (code_off-shdr_off={})", found, s.code_off - s.shdr_off);
                }
            }
            if rec.stage == 1 && vs_fetch_shown < 3 {
                vs_fetch_shown += 1;
                println!("\nVS REC {} hash={:016x} slots={:?} hdr={:08x?}", rec.name, rec.hash, s.slots, s.header_words);
                println!("  user={:08x?}", rec.user);
            }
            if rec.stage == 6 && cs_rec_shown < 3 {
                cs_rec_shown += 1;
                println!("\nCS REC {} hash={:016x} slots={:?} hdr={:08x?}", rec.name, rec.hash, s.slots, s.header_words);
                let lds = r_u32(&rec.runtime, 432);
                let wx = r_u32(&rec.runtime, 436);
                let wy = r_u32(&rec.runtime, 440);
                let wz = r_u32(&rec.runtime, 444);
                println!("  CS rt: lds={} wg=({},{},{}) tgid=({},{},{})", lds, wx, wy, wz, rec.runtime[448], rec.runtime[449], rec.runtime[450]);
            }
        } else {
            unmatched_hashes.push((rec.stage, rec.hash, rec.name));
        }
    }
    println!("\nUnique PS color_buffer combos in recorded RECs ({}):", cb_combos.len());
    for (combo, cnt) in &cb_combos {
        println!("  {:3}x {:?}", cnt, combo);
    }
    println!(
        "\nREC summary: {}/{} matched in bundle ({} exact code+footer match), rt_len={}, by_stage={:?}",
        rec_matched, rec_total, rec_code_exact, rec_rt_len, rec_by_stage
    );
    if !unmatched_hashes.is_empty() {
        println!("Unmatched RECs ({}): {:?}", unmatched_hashes.len(), &unmatched_hashes[..unmatched_hashes.len().min(10)]);
    }

    // Also inspect 128 bytes around first Shdr to understand the ADF wrapper around shaders!
    if let Some(first) = shaders.first() {
        let start = first.shdr_off.saturating_sub(64);
        println!("\nBytes before first Shdr (0x{:x}..0x{:x}):", start, first.shdr_off + 32);
        for row in (start..first.shdr_off + 32).step_by(16) {
            let end = (row + 16).min(data.len());
            print!("  {:06x}: ", row);
            for b in &data[row..end] {
                print!("{:02x} ", b);
            }
            print!(" |");
            for &b in &data[row..end] {
                print!("{}", if b.is_ascii_graphic() { b as char } else { '.' });
            }
            println!("|");
        }
    }
    Ok(())
}

// ---------------------------------------------------------------------------
// Offline foresee jobs.bin generator for ALL 1,363 shaders in Shaders_F.shader_bundle
// ---------------------------------------------------------------------------

const RECORD_MARK: u32 = 0x31435254;
const CODE_AT: u64 = 0x70_0000_0000;
const RUNTIME_SIZE: usize = 456;
const CONSTANT_STRIDE: u32 = 16 << 16;
const CONSTANT_WORD: u32 = 0x20077FAC;
const SOME_PLACE: u32 = 0x0010_0000;
const SOME_RECORDS: u32 = 0x0001_0000;

fn place1(reg: u32) -> u32 {
    (1 << 28) | ((reg & 15) << 24)
}
fn place2(reg: u32, off: u32) -> u32 {
    (2 << 28) | ((reg & 15) << 24) | ((off & 0xFFF) << 12)
}

fn w_u32(buf: &mut [u8], off: usize, v: u32) {
    buf[off..off + 4].copy_from_slice(&v.to_le_bytes());
}

fn common_runtime(hdr: &[u32], hw_stage: u32, sw_stage: u32, in_vgprs: u32) -> [u8; RUNTIME_SIZE] {
    let mut rt = [0u8; RUNTIME_SIZE];
    let rsrc1 = *hdr.get(6).unwrap_or(&0);
    let rsrc2 = *hdr.get(7).unwrap_or(&0);
    let mode = rsrc1 >> 12;
    w_u32(&mut rt, 0, hw_stage);
    w_u32(&mut rt, 4, sw_stage);
    rt[8] = ((mode >> 4) & 3) as u8; // fp_denorm_mode32
    rt[9] = ((mode >> 6) & 3) as u8; // fp_denorm_mode16_64
    rt[10] = (mode & 3) as u8;       // fp_round_mode32
    rt[11] = ((mode >> 2) & 3) as u8; // fp_round_mode16_64
    w_u32(&mut rt, 12, (rsrc1 & 63) * 4 + 4);
    w_u32(&mut rt, 16, (rsrc2 >> 1) & 31);
    w_u32(&mut rt, 20, in_vgprs);
    rt[24] = ((rsrc1 >> 21) & 1) as u8; // dx10_clamp from RSRC1 bit 21
    rt
}

type ColorTarget = (u8, u8, [u8; 4]); // (data_fmt, num_fmt, swizzle)
const CT_NONE: ColorTarget = (0, 0, [0, 0, 0, 0]);
const CT_RGBA16F: ColorTarget = (12, 7, [4, 5, 6, 7]);
const CT_BGRA8_UNORM: ColorTarget = (10, 0, [6, 5, 4, 7]);
const CT_BGRA8_SRGB: ColorTarget = (10, 9, [6, 5, 4, 7]);
const CT_R32F: ColorTarget = (4, 7, [4, 0, 0, 0]);
const CT_R16F: ColorTarget = (2, 7, [4, 0, 0, 0]);
const CT_R8_UNORM: ColorTarget = (1, 0, [4, 0, 0, 0]);

fn ps_inputs_from_hdr(hdr: &[u32]) -> Vec<u8> {
    let count = (*hdr.get(16).unwrap_or(&0) & 0xFF) as usize;
    if count == 0 || count > 32 {
        return Vec::new();
    }
    let words_needed = (count + 1) / 2;
    if hdr.len() < words_needed {
        return (0..count as u8).collect();
    }
    let tail = &hdr[hdr.len() - words_needed..];
    let mut out = Vec::with_capacity(count);
    for k in 0..count {
        let w = (tail[k / 2] >> (16 * (k % 2))) & 0xFFFF;
        out.push((w.wrapping_sub(0x0F) & 31) as u8);
    }
    out
}

fn pixel_runtime(hdr: &[u32], targets: &[ColorTarget], early: bool) -> [u8; RUNTIME_SIZE] {
    let mut rt = common_runtime(hdr, 0, 0, 0);
    let depth_out = *hdr.get(8).unwrap_or(&0);
    let color_out = *hdr.get(9).unwrap_or(&0);
    let in_ena = *hdr.get(10).unwrap_or(&0);
    let in_addr = *hdr.get(11).unwrap_or(&0);
    let num_in = *hdr.get(12).unwrap_or(&0) & 63;
    let bary = *hdr.get(13).unwrap_or(&0);
    w_u32(&mut rt, 200, in_ena);
    w_u32(&mut rt, 204, in_addr);
    w_u32(&mut rt, 208, num_in);
    let labels = ps_inputs_from_hdr(hdr);
    for (k, &lbl) in labels.iter().take(32).enumerate() {
        rt[200 + 12 + 4 * k] = lbl;
    }
    for (k, &(df, nf, sw)) in targets.iter().take(8).enumerate() {
        if df == 0 {
            continue;
        }
        let ef = ((color_out >> (4 * k)) & 15) as u8;
        let o = 200 + 140 + 9 * k;
        rt[o] = df;
        rt[o + 1] = nf;
        rt[o + 2] = 0;
        rt[o + 3] = ef;
        rt[o + 4] = 0;
        rt[o + 5..o + 9].copy_from_slice(&sw);
    }
    w_u32(&mut rt, 200 + 212, depth_out);
    w_u32(&mut rt, 200 + 216, 1); // num_samples
    w_u32(&mut rt, 200 + 220, if depth_out != 0 { 1 } else { 0 }); // mrtz_mask
    rt[200 + 224] = if (bary & (1 << 24)) != 0 { 1 } else { 0 }; // front_face_all_bits
    rt[200 + 227] = if early { 1 } else { 0 };
    rt
}

fn vertex_runtime(hdr: &[u32], in_vgprs_override: Option<u32>, rect: bool, clip_disable: bool) -> [u8; RUNTIME_SIZE] {
    let rsrc1 = *hdr.get(6).unwrap_or(&0);
    let in_vgprs = in_vgprs_override.unwrap_or((rsrc1 >> 24) & 3);
    let mut rt = common_runtime(hdr, 1, 3, in_vgprs);
    w_u32(&mut rt, 40, 0);
    w_u32(&mut rt, 44, 0);
    rt[53] = if rect { 1 } else { 0 };
    rt[93] = if clip_disable { 1 } else { 0 };
    rt
}

fn compute_runtime(hdr: &[u32]) -> [u8; RUNTIME_SIZE] {
    let mut rt = common_runtime(hdr, 6, 5, 0);
    let rsrc2 = *hdr.get(7).unwrap_or(&0);
    let lds = ((rsrc2 >> 15) & 0x1FF) * 512;
    let wx = *hdr.get(8).unwrap_or(&1);
    let wy = *hdr.get(9).unwrap_or(&1);
    let wz = *hdr.get(10).unwrap_or(&1);
    w_u32(&mut rt, 432, lds);
    w_u32(&mut rt, 436, wx);
    w_u32(&mut rt, 440, wy);
    w_u32(&mut rt, 444, wz);
    rt[448] = ((rsrc2 >> 7) & 1) as u8;
    rt[449] = ((rsrc2 >> 8) & 1) as u8;
    rt[450] = ((rsrc2 >> 9) & 1) as u8;
    rt
}

/// Returns (attr_idx, vgpr, comps) for each VS input from Shdr header
fn vs_inputs_from_hdr(hdr: &[u32], slot_count: usize) -> Vec<(u8, u8, u8)> {
    let count = (*hdr.get(11).unwrap_or(&0) & 0xFF) as usize;
    let first = 12 + slot_count;
    let mut out = Vec::with_capacity(count);
    for k in 0..count {
        if let Some(&w) = hdr.get(first + k) {
            let attr_idx = (w & 0xFF) as u8;
            let vgpr = ((w >> 8) & 0xFF) as u8;
            let comps = ((w >> 16) & 0xFF).max(1).min(4) as u8;
            out.push((attr_idx, vgpr, comps));
        }
    }
    out
}

fn build_fetch_code(hdr: &[u32], inputs: &[(u8, u8, u8)], vbt_reg: u8, instanced_from: Option<usize>) -> Vec<u8> {
    let rsrc1 = *hdr.get(6).unwrap_or(&0);
    let rsrc2 = *hdr.get(7).unwrap_or(&0);
    let free = (((rsrc2 >> 1) & 31) + 3) & !3;
    let total_sgprs = (((rsrc1 >> 6) & 15) * 8 + 8).max(free + 4);
    let room = ((total_sgprs.saturating_sub(free)) / 4).max(1) as usize;
    let sbase = ((vbt_reg / 2) as u32) << 9;
    let load_table_base: u32 = 0xC080_0100 | sbase;
    let mut words: Vec<u32> = Vec::new();
    for (chunk_idx, chunk) in inputs.chunks(room).enumerate() {
        for (k, &(attr_idx, _, _)) in chunk.iter().enumerate() {
            let dst_s = free + 4 * (k as u32);
            let off_dw = 4 * (attr_idx as u32);
            words.push(load_table_base | (dst_s << 15) | off_dw);
        }
        words.push(0xBF8C_007F); // s_waitcnt lgkmcnt(0)
        for (k, &(_attr_idx, vgpr, comps)) in chunk.iter().enumerate() {
            let global_i = chunk_idx * room + k;
            let srsrc = (free / 4) + (k as u32);
            let c = (comps.saturating_sub(1) as u32) & 3;
            let idx_vgpr = if instanced_from.map_or(false, |f| global_i >= f) { 3u32 } else { 0u32 };
            words.push(0xE000_2000 | (c << 18)); // buffer_load_format_x..xyzw idxen
            words.push(0x8000_0000 | (srsrc << 16) | ((vgpr as u32) << 8) | idx_vgpr);
        }
    }
    words.push(0xBF8C_0000); // s_waitcnt 0
    words.push(0xBE80_2000); // s_setpc_b64 s[0:1]
    let mut bytes = Vec::with_capacity(words.len() * 4);
    for w in words {
        bytes.extend_from_slice(&w.to_le_bytes());
    }
    bytes
}

#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
struct VsAttrDesc {
    stride: u16,
    word3: u32,
}

/// Extract vertex buffer layouts from recorded VS .rec files, grouped by input count.
fn learn_vs_layouts(rec_dir: &Path) -> BTreeMap<usize, Vec<Vec<VsAttrDesc>>> {
    use std::collections::BTreeSet;
    let mut by_n: BTreeMap<usize, BTreeSet<Vec<VsAttrDesc>>> = BTreeMap::new();
    let Ok(entries) = fs::read_dir(rec_dir) else {
        return BTreeMap::new();
    };
    for ent in entries.flatten() {
        let p = ent.path();
        if p.extension().and_then(|s| s.to_str()) != Some("rec") {
            continue;
        }
        let Ok(data) = fs::read(&p) else { continue };
        if data.len() < 560 || r_u32(&data, 0) != RECORD_MARK || r_u32(&data, 4) != 1 {
            continue;
        }
        let u0 = r_u64(&data, 24);
        let u2 = r_u64(&data, 32);
        let mut off = 544usize;
        let mut attr_slots: Vec<usize> = Vec::new();
        let mut vbt_slice: Option<&[u8]> = None;
        while off + 16 <= data.len() {
            let at = r_u64(&data, off);
            let sz = r_u64(&data, off + 8) as usize;
            off += 16;
            if off + sz > data.len() {
                break;
            }
            if at == u0 {
                // Collect s_load_dwordx4 offsets from s[2:3] in fetch shader
                for k in (0..sz.min(192)).step_by(4) {
                    let w = r_u32(&data, off + k);
                    if (w >> 22) == (0xC080_0000u32 >> 22) && ((w >> 9) & 63) == 1 {
                        attr_slots.push(((w & 0xFF) / 4) as usize);
                    }
                    if w == 0xBE80_2000 {
                        break;
                    }
                }
            }
            if u2 >= at && u2 + 16 <= at + (sz as u64) {
                let rel = (u2 - at) as usize;
                vbt_slice = Some(&data[off + rel..off + sz]);
            }
            off += sz;
        }
        if let Some(vbt) = vbt_slice {
            if !attr_slots.is_empty() {
                let mut layout = Vec::with_capacity(attr_slots.len());
                let mut ok = true;
                for &slot in &attr_slots {
                    let vo = slot * 16;
                    if vo + 16 > vbt.len() {
                        ok = false;
                        break;
                    }
                    let w1 = r_u32(vbt, vo + 4);
                    let w3 = r_u32(vbt, vo + 12);
                    let stride = ((w1 >> 16) & 0x3FFF) as u16;
                    if stride == 0 {
                        ok = false;
                        break;
                    }
                    layout.push(VsAttrDesc { stride, word3: w3 });
                }
                if ok {
                    by_n.entry(layout.len()).or_default().insert(layout);
                }
            }
        }
    }
    by_n.into_iter().map(|(k, v)| (k, v.into_iter().collect())).collect()
}

fn build_vtable_from_layout(inputs: &[(u8, u8, u8)], layout: &[VsAttrDesc]) -> Vec<u8> {
    let max_slot = inputs.iter().map(|&(a, _, _)| a as usize).max().unwrap_or(0) + 1;
    let mut out = vec![0u8; max_slot * 16];
    for (k, &(attr_idx, _, _)) in inputs.iter().enumerate() {
        let desc = &layout[k.min(layout.len() - 1)];
        let o = (attr_idx as usize) * 16;
        out[o..o + 4].copy_from_slice(&SOME_PLACE.to_le_bytes());
        out[o + 4..o + 8].copy_from_slice(&((desc.stride as u32) << 16).to_le_bytes());
        out[o + 8..o + 12].copy_from_slice(&SOME_RECORDS.to_le_bytes());
        out[o + 12..o + 16].copy_from_slice(&desc.word3.to_le_bytes());
    }
    out
}

fn default_float_layout(inputs: &[(u8, u8, u8)]) -> Vec<VsAttrDesc> {
    const FLOAT_ELEMS: [(u16, u32); 4] = [
        (4, 0x20027204),
        (8, 0x2005F22C),
        (12, 0x2006F3AC),
        (16, 0x20077FAC),
    ];
    let stride: u16 = inputs
        .iter()
        .map(|&(_, _, c)| FLOAT_ELEMS[(c as usize).saturating_sub(1).min(3)].0)
        .sum::<u16>()
        .max(16);
    inputs
        .iter()
        .map(|&(_, _, c)| VsAttrDesc {
            stride,
            word3: FLOAT_ELEMS[(c as usize).saturating_sub(1).min(3)].1,
        })
        .collect()
}

/// Detect which vertex inputs (by VGPR) are used as integer (e.g. bone indices) in VS code?
/// For now, float covers almost all attributes; we also check if `v_lshlrev_b32` / `v_mad_u32` / `v_cvt_f32_u32`
/// reads any input VGPR, and if so we emit a uint variant too!
fn emit_job(
    out: &mut Vec<u8>,
    stage: u32,
    hash: u64,
    user: &[u32; 16],
    runtime: &[u8; RUNTIME_SIZE],
    number: u32,
    code_with_extra: &[u8],
    bare_size: u32,
    streams: &[(u32, u32, u32)],
) {
    out.extend_from_slice(&RECORD_MARK.to_le_bytes());
    out.extend_from_slice(&stage.to_le_bytes());
    out.extend_from_slice(&hash.to_le_bytes());
    out.extend_from_slice(&CODE_AT.to_le_bytes());
    for &u in user {
        out.extend_from_slice(&u.to_le_bytes());
    }
    out.extend_from_slice(runtime);
    out.extend_from_slice(&number.to_le_bytes());
    out.extend_from_slice(&(code_with_extra.len() as u32).to_le_bytes());
    out.extend_from_slice(&((streams.len() * 3) as u32).to_le_bytes());
    out.extend_from_slice(&bare_size.to_le_bytes());
    out.extend_from_slice(code_with_extra);
    for &(slot, stride, fmt) in streams {
        out.extend_from_slice(&slot.to_le_bytes());
        out.extend_from_slice(&stride.to_le_bytes());
        out.extend_from_slice(&fmt.to_le_bytes());
    }
}

pub fn gen_shader_jobs(
    bundle_path: &Path,
    out_jobs: &Path,
    out_levels: &Path,
    learn_rec: Option<&Path>,
    skip_dir: Option<&Path>,
) -> Result<()> {
    use std::collections::HashSet;
    let data = fs::read(bundle_path)?;
    let shaders = parse_bundle(&data);

    let vs_layouts = learn_rec
        .map(learn_vs_layouts)
        .unwrap_or_default();
    if !vs_layouts.is_empty() {
        let tot: usize = vs_layouts.values().map(|v| v.len()).sum();
        println!("Learned {} unique Avalanche VS vertex layouts across {} input-counts", tot, vs_layouts.len());
    }

    let mut skip_hashes: HashSet<u64> = HashSet::new();
    if let Some(sd) = skip_dir {
        if let Ok(ents) = fs::read_dir(sd) {
            for e in ents.flatten() {
                let p = e.path();
                if matches!(p.extension().and_then(|s| s.to_str()), Some("glsl") | Some("fast")) {
                    if let Some(stem) = p.file_stem().and_then(|s| s.to_str()) {
                        if let Ok(h) = u64::from_str_radix(stem, 16) {
                            skip_hashes.insert(h);
                        }
                    }
                }
            }
        }
        if !skip_hashes.is_empty() {
            println!("Skipping {} custom-overridden shaders (kept from recorded .rec)", skip_hashes.len());
        }
    }

    let mut seen: HashMap<(u32, u64), usize> = HashMap::new();
    let mut jobs_buf: Vec<u8> = Vec::with_capacity(32 * 1024 * 1024);
    let mut total_shaders = 0usize;
    let mut total_states = 0usize;
    let mut stage_counts = [0usize; 7];

    for (idx, s) in shaders.iter().enumerate() {
        if !matches!(s.hw_stage, 0 | 1 | 6) {
            continue;
        }
        if skip_hashes.contains(&s.hash) {
            continue;
        }
        if seen.contains_key(&(s.hw_stage, s.hash)) {
            continue;
        }
        seen.insert((s.hw_stage, s.hash), idx);
        total_shaders += 1;
        stage_counts[s.hw_stage as usize] += 1;

        let base_code = &data[s.code_off..s.footer_off + 28];
        let padded_tail = (base_code.len() + 3) & !3;
        let mut padded_code = base_code.to_vec();
        padded_code.resize(padded_tail, 0);

        let eud_reg = s
            .slots
            .iter()
            .find(|&&(w, _, _, _)| w == 27)
            .map(|&(_, _, r, _)| r as u32)
            .unwrap_or(2);

        let slot_place = |reg: u8| -> u32 {
            let r = reg as u32;
            if r < 16 {
                place1(r)
            } else {
                place2(eud_reg, r - 16)
            }
        };

        // Constant buffer streams (way == 2)
        let mut base_streams: Vec<(u32, u32, u32)> = Vec::new();
        for &(way, _num, reg, _flg) in &s.slots {
            if way == 2 {
                base_streams.push((slot_place(reg), CONSTANT_STRIDE, CONSTANT_WORD));
            }
        }

        let mut state_num = 0u32;

        match s.hw_stage {
            0 => {
                // Pixel shader
                let color_out = *s.header_words.get(9).unwrap_or(&0);
                let early = false;
                let mut rt_count = 0usize;
                for k in 0..8 {
                    if ((color_out >> (4 * k)) & 15) != 0 {
                        rt_count = k + 1;
                    }
                }
                let combos: Vec<Vec<ColorTarget>> = match rt_count {
                    0 => vec![vec![]],
                    1 => {
                        let ef0 = color_out & 15;
                        if ef0 == 3 {
                            vec![vec![CT_R32F], vec![CT_R16F], vec![]]
                        } else {
                            vec![
                                vec![CT_RGBA16F],
                                vec![CT_BGRA8_UNORM],
                                vec![CT_BGRA8_SRGB],
                                vec![CT_R8_UNORM],
                                vec![],
                            ]
                        }
                    }
                    2 => {
                        let ef1 = (color_out >> 4) & 15;
                        if ef1 == 3 {
                            vec![
                                vec![CT_RGBA16F, CT_R32F],
                                vec![CT_BGRA8_SRGB, CT_BGRA8_UNORM],
                                vec![CT_BGRA8_UNORM, CT_BGRA8_UNORM],
                                vec![CT_BGRA8_SRGB, CT_NONE],
                                vec![CT_NONE, CT_BGRA8_UNORM],
                            ]
                        } else {
                            vec![
                                vec![CT_BGRA8_SRGB, CT_BGRA8_UNORM],
                                vec![CT_BGRA8_UNORM, CT_BGRA8_UNORM],
                                vec![CT_RGBA16F, CT_RGBA16F],
                                vec![CT_BGRA8_SRGB, CT_NONE],
                                vec![CT_NONE, CT_BGRA8_UNORM],
                            ]
                        }
                    }
                    3 => vec![
                        vec![CT_BGRA8_SRGB, CT_BGRA8_UNORM, CT_BGRA8_UNORM],
                        vec![CT_BGRA8_SRGB, CT_BGRA8_UNORM, CT_NONE],
                        vec![CT_NONE, CT_BGRA8_UNORM, CT_BGRA8_UNORM],
                        vec![CT_BGRA8_SRGB, CT_NONE, CT_BGRA8_UNORM],
                        vec![CT_NONE, CT_BGRA8_UNORM, CT_NONE],
                        vec![CT_BGRA8_SRGB, CT_NONE, CT_NONE],
                        vec![CT_BGRA8_UNORM, CT_BGRA8_UNORM, CT_BGRA8_UNORM],
                    ],
                    n => vec![vec![CT_BGRA8_UNORM; n], vec![CT_RGBA16F; n]],
                };
                let user = [0u32; 16];
                for combo in &combos {
                    let rt = pixel_runtime(&s.header_words, combo, early);
                    emit_job(
                        &mut jobs_buf,
                        0,
                        s.hash,
                        &user,
                        &rt,
                        state_num,
                        &padded_code,
                        s.code_size as u32,
                        &base_streams,
                    );
                    state_num += 1;
                    total_states += 1;
                }
            }
            1 => {
                // Vertex shader
                let fetch_slot = s.slots.iter().find(|&&(w, _, _, _)| w == 18).copied();
                let vbt_slot = s.slots.iter().find(|&&(w, _, _, _)| w == 23).copied();
                let inputs = vs_inputs_from_hdr(&s.header_words, s.slots.len());

                if let (Some((_, _, f_reg, _)), Some((_, _, v_reg, _))) = (fetch_slot, vbt_slot) {
                    let mut layouts: Vec<Vec<VsAttrDesc>> = vs_layouts
                        .get(&inputs.len())
                        .cloned()
                        .unwrap_or_default();
                    let def = default_float_layout(&inputs);
                    if !layouts.contains(&def) {
                        layouts.push(def);
                    }

                    let extra_at = CODE_AT + (padded_tail as u64);
                    let fcode_plain = build_fetch_code(&s.header_words, &inputs, v_reg, None);
                    let mut full_code = padded_code.clone();
                    full_code.extend_from_slice(&fcode_plain);

                    // Pre-build instanced fetch variants if any layout has stride==52 trailing attrs
                    let mut inst_fcodes: HashMap<usize, u64> = HashMap::new();
                    for layout in &layouts {
                        if let Some(first_52) = layout.iter().position(|a| a.stride == 52) {
                            inst_fcodes.entry(first_52).or_insert_with(|| {
                                let at = CODE_AT + (full_code.len() as u64);
                                let fc = build_fetch_code(&s.header_words, &inputs, v_reg, Some(first_52));
                                full_code.extend_from_slice(&fc);
                                at
                            });
                        }
                    }

                    let mut vtab_addrs = Vec::with_capacity(layouts.len());
                    for layout in &layouts {
                        let vtab_at = CODE_AT + (full_code.len() as u64);
                        let vtab = build_vtable_from_layout(&inputs, layout);
                        full_code.extend_from_slice(&vtab);
                        vtab_addrs.push((vtab_at, layout));
                    }

                    let mut user = [0u32; 16];
                    let fr = f_reg as usize;
                    let vr = v_reg as usize;
                    for &(vt, layout) in &vtab_addrs {
                        if vr + 1 < 16 {
                            user[vr] = vt as u32;
                            user[vr + 1] = (vt >> 32) as u32;
                        }
                        let inst_pos = layout.iter().position(|a| a.stride == 52);
                        let fetch_at = inst_pos
                            .and_then(|p| inst_fcodes.get(&p).copied())
                            .unwrap_or(extra_at);
                        if fr + 1 < 16 {
                            user[fr] = fetch_at as u32;
                            user[fr + 1] = (fetch_at >> 32) as u32;
                        }
                        let iv: u32 = if inst_pos.is_some() { 3 } else { 0 };
                        let rects: &[bool] = if inputs.len() <= 2 { &[false, true] } else { &[false] };
                        for &rect in rects {
                            let rt = vertex_runtime(&s.header_words, Some(iv), rect, rect);
                            emit_job(
                                &mut jobs_buf,
                                1,
                                s.hash,
                                &user,
                                &rt,
                                state_num,
                                &full_code,
                                s.code_size as u32,
                                &base_streams,
                            );
                            state_num += 1;
                            total_states += 1;
                        }
                    }
                } else {
                    let user = [0u32; 16];
                    for &rect in &[false, true] {
                        let rt = vertex_runtime(&s.header_words, None, rect, rect);
                        emit_job(
                            &mut jobs_buf,
                            1,
                            s.hash,
                            &user,
                            &rt,
                            state_num,
                            &padded_code,
                            s.code_size as u32,
                            &base_streams,
                        );
                        state_num += 1;
                        total_states += 1;
                    }
                }
            }
            6 => {
                // Compute shader
                let mut uav_imgs = Vec::new();
                let mut extra_bufs = Vec::new();
                for &(way, _num, reg, flg) in &s.slots {
                    if (way == 0 || way == 4) && flg == 0 {
                        extra_bufs.push(slot_place(reg));
                    } else if way == 4 && flg == 3 {
                        uav_imgs.push(slot_place(reg));
                    }
                }
                let rt = compute_runtime(&s.header_words);
                let user = [0u32; 16];
                let img_fmts: &[(u32, u32)] = &[
                    (0x1C4 << 20, 0x9000_0204), // R32F 2D
                    (0x1CC << 20, 0x9000_0FAC), // RGBA16F 2D
                    (0x10C << 20, 0x9000_0FAC), // RGBA8 2D
                    (0x1C2 << 20, 0x9000_0204), // R16F 2D
                ];
                let fmts_to_try: &[(u32, u32)] = if uav_imgs.is_empty() {
                    &[(0, 0)]
                } else {
                    img_fmts
                };
                for &(w1, w3) in fmts_to_try {
                    let mut streams = base_streams.clone();
                    for &p in &extra_bufs {
                        streams.push((p, 0, 0x2000_C004));
                    }
                    for &p in &uav_imgs {
                        streams.push((p, w1, w3));
                    }
                    emit_job(
                        &mut jobs_buf,
                        6,
                        s.hash,
                        &user,
                        &rt,
                        state_num,
                        &padded_code,
                        s.code_size as u32,
                        &streams,
                    );
                    state_num += 1;
                    total_states += 1;
                }
            }
            _ => {}
        }
    }

    if let Some(p) = out_jobs.parent() {
        fs::create_dir_all(p)?;
    }
    if let Some(p) = out_levels.parent() {
        fs::create_dir_all(p)?;
    }
    fs::write(out_jobs, &jobs_buf)?;
    fs::write(out_levels, "\n")?;
    println!(
        "Generated {} states for {} unique shaders (PS={}, VS={}, CS={}) -> {} ({:.2} MB)",
        total_states,
        total_shaders,
        stage_counts[0],
        stage_counts[1],
        stage_counts[6],
        out_jobs.display(),
        jobs_buf.len() as f64 / 1e6
    );
    Ok(())
}
