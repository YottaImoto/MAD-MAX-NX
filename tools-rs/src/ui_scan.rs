use anyhow::Result;
use flate2::read::{DeflateDecoder, ZlibDecoder};
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::Path;

fn r_u16(b: &[u8], o: usize) -> u16 {
    u16::from_le_bytes(b[o..o + 2].try_into().unwrap())
}
fn r_u32(b: &[u8], o: usize) -> u32 {
    u32::from_le_bytes(b[o..o + 4].try_into().unwrap())
}

fn inflate_entry(raw: &[u8], usz: usize) -> Vec<u8> {
    if raw.len() == usz {
        return raw.to_vec();
    }
    // Try raw deflate first (Avalanche .arc uses raw deflate), fallback to zlib
    let mut out = Vec::with_capacity(usz);
    let mut dec = DeflateDecoder::new(raw);
    if dec.read_to_end(&mut out).is_ok() && !out.is_empty() {
        return out;
    }
    out.clear();
    let mut zdec = ZlibDecoder::new(raw);
    let _ = zdec.read_to_end(&mut out);
    out
}

fn is_interesting_name(name: &str) -> bool {
    let low = name.to_ascii_lowercase();
    if low.ends_with(".font") || low.contains("font") {
        return true;
    }
    if low.ends_with(".ddsc") || low.ends_with(".dds") || low.ends_with(".avtx") {
        let kws = [
            "button", "btn", "ctrl", "control", "pad", "dualshock", "ds4", "ps4", "ps3",
            "sony", "orbis", "xbone", "xone", "x360", "xbox", "gamepad", "joypad", "input",
            "prompt", "keymap", "keyboard", "mouse", "glyph", "symbol", "cross", "circle",
            "square", "triangle", "dpad", "stick", "trigger", "shoulder", "touchpad",
            "option", "share", "icon",
        ];
        return kws.iter().any(|k| low.contains(k));
    }
    false
}

fn scan_sarc(arc_label: &str, entry_idx: usize, entry_hash: u32, full: &[u8], out_dir: Option<&Path>) -> usize {
    if full.len() < 16 || &full[4..8] != b"SARC" {
        return 0;
    }
    let toc_sz = r_u32(full, 12) as usize;
    let toc_end = (16 + toc_sz).min(full.len());
    let mut p = 16usize;
    let mut hits = 0usize;

    while p + 4 <= toc_end {
        let nlen = r_u32(full, p) as usize;
        p += 4;
        if nlen == 0 || p + nlen + 8 > toc_end {
            break;
        }
        let name_bytes = &full[p..p + nlen];
        let name = String::from_utf8_lossy(name_bytes)
            .trim_end_matches('\0')
            .to_string();
        p += nlen;
        let sub_off = r_u32(full, p) as usize;
        let sub_sz = r_u32(full, p + 4) as usize;
        p += 8;

        if is_interesting_name(&name) {
            hits += 1;
            let magic = if sub_off + 4 <= full.len() && sub_sz >= 4 {
                let m = &full[sub_off..sub_off + 4];
                let s: String = m.iter().map(|&c| if c.is_ascii_graphic() { c as char } else { '.' }).collect();
                format!("'{}' ({:02x?})", s, m)
            } else {
                "empty".to_string()
            };
            let mut extra = String::new();
            if sub_off + 32 <= full.len() && sub_sz >= 32 {
                let sb = &full[sub_off..sub_off + sub_sz.min(full.len() - sub_off)];
                if &sb[0..4] == b"AVTX" {
                    let w = r_u16(sb, 10);
                    let h = r_u16(sb, 12);
                    let fmt = r_u32(sb, 16);
                    extra = format!(" AVTX {}x{} fmt={:#x}", w, h, fmt);
                } else if &sb[0..4] == b"DDS " && sb.len() >= 128 {
                    let h = r_u32(sb, 12);
                    let w = r_u32(sb, 16);
                    let fourcc = &sb[84..88];
                    let fcc: String = fourcc.iter().map(|&c| if c.is_ascii_graphic() { c as char } else { '.' }).collect();
                    extra = format!(" DDS {}x{} fourcc='{}' pf_flags={:#x} bpp={}", w, h, fcc, r_u32(sb, 80), r_u32(sb, 88));
                } else if &sb[0..4] == b"DDSX" {
                    extra = format!(" DDSX hdr={:02x?}", &sb[..24]);
                }
            }
            println!(
                "  [{} #{:04} {:08x}] {:70} sz={:8} {}{}",
                arc_label, entry_idx, entry_hash, name, sub_sz, magic, extra
            );
            if let Some(dir) = out_dir {
                let low = name.to_ascii_lowercase();
                let want_dump = low.ends_with(".dds")
                    || low.ends_with(".ddsx")
                    || low.ends_with(".avtx")
                    || low.ends_with(".png")
                    || low.contains("controller")
                    || low.contains("dualshock")
                    || low.contains("button")
                    || low.contains("icon")
                    || low.contains("pad")
                    || low.contains("ps4")
                    || low.contains("orbis");
                if want_dump && sub_off + sub_sz <= full.len() && sub_sz > 0 {
                    let safe = name.replace(['/', '\\', ':', '*', '?', '"', '<', '>', '|'], "__");
                    let out_p = dir.join(format!("{}_{:04}_{}", arc_label.replace('/', "_"), entry_idx, safe));
                    let _ = fs::write(out_p, &full[sub_off..sub_off + sub_sz]);
                }
            }
        }
    }
    hits
}

pub fn scan_game_ui(game_dir: &Path, dump_dir: Option<&Path>) -> Result<()> {
    if let Some(d) = dump_dir {
        fs::create_dir_all(d)?;
    }
    let dirs = ["archives_orbis", "patch_orbis"];
    let mut total_sarcs = 0usize;
    let mut total_hits = 0usize;

    for sub in dirs {
        let dir = game_dir.join(sub);
        if !dir.exists() {
            continue;
        }
        let mut tabs: Vec<_> = fs::read_dir(&dir)?
            .filter_map(|e| e.ok())
            .map(|e| e.path())
            .filter(|p| p.extension().and_then(|s| s.to_str()) == Some("tab"))
            .collect();
        tabs.sort();

        for tab_path in tabs {
            let arc_path = tab_path.with_extension("arc");
            if !arc_path.exists() {
                continue;
            }
            let label = format!("{}/{}", sub, tab_path.file_stem().unwrap().to_string_lossy());
            let tab_data = fs::read(&tab_path)?;
            if tab_data.len() < 8 {
                continue;
            }
            let num_seek = r_u32(&tab_data, 4) as usize;
            let mut pos = 8usize;
            for _ in 0..num_seek {
                if pos + 8 > tab_data.len() {
                    break;
                }
                let nblk = r_u32(&tab_data, pos + 4) as usize;
                pos += 8 + nblk * 8;
            }
            let body = &tab_data[pos..];
            let count = body.len() / 16;
            let mut arc_f = File::open(&arc_path)?;
            let arc_len = arc_f.metadata()?.len();

            println!("Scanning {} ({} entries)...", label, count);
            for idx in 0..count {
                let eoff = idx * 16;
                let ehash = r_u32(body, eoff);
                let offset = r_u32(body, eoff + 4) as u64;
                let csz = r_u32(body, eoff + 8) as u64;
                let usz = r_u32(body, eoff + 12) as u64;
                if csz == 0 || offset + csz > arc_len || usz > 64 * 1024 * 1024 {
                    continue;
                }
                // Quick peek first 64 bytes to check if SARC
                let peek_len = (csz as usize).min(256);
                let mut peek_raw = vec![0u8; peek_len];
                arc_f.seek(SeekFrom::Start(offset))?;
                arc_f.read_exact(&mut peek_raw)?;
                let is_sarc = if csz == usz {
                    peek_raw.len() >= 8 && &peek_raw[4..8] == b"SARC"
                } else {
                    let mut dec = DeflateDecoder::new(&peek_raw[..]);
                    let mut h = [0u8; 16];
                    let n = dec.read(&mut h).unwrap_or(0);
                    n >= 8 && &h[4..8] == b"SARC"
                };
                if !is_sarc {
                    continue;
                }
                total_sarcs += 1;
                let mut raw = vec![0u8; csz as usize];
                arc_f.seek(SeekFrom::Start(offset))?;
                arc_f.read_exact(&mut raw)?;
                let full = inflate_entry(&raw, usz as usize);
                total_hits += scan_sarc(&label, idx, ehash, &full, dump_dir);
            }
        }
    }
    println!("\nDone: scanned {} SARCs, found {} interesting UI/controller entries", total_sarcs, total_hits);
    Ok(())
}

// ---------------------------------------------------------------------------
// DDSX decoder (BC1 / BC3 / RGBA8 / PS4 micro-tiling) + minimal PNG writer
// ---------------------------------------------------------------------------

fn crc32(data: &[u8]) -> u32 {
    let mut c = 0xFFFF_FFFFu32;
    for &b in data {
        c ^= b as u32;
        for _ in 0..8 {
            c = if (c & 1) != 0 { (c >> 1) ^ 0xEDB8_8320 } else { c >> 1 };
        }
    }
    !c
}

fn write_png(path: &Path, w: u32, h: u32, rgba: &[u8]) -> Result<()> {
    use flate2::write::ZlibEncoder;
    use flate2::Compression;
    use std::io::Write;
    let mut out = Vec::new();
    out.extend_from_slice(&[137, 80, 78, 71, 13, 10, 26, 10]);
    let mut chunk = |tag: &[u8; 4], payload: &[u8]| {
        out.extend_from_slice(&(payload.len() as u32).to_be_bytes());
        let start = out.len();
        out.extend_from_slice(tag);
        out.extend_from_slice(payload);
        let c = crc32(&out[start..]);
        out.extend_from_slice(&c.to_be_bytes());
    };
    let mut ihdr = Vec::with_capacity(13);
    ihdr.extend_from_slice(&w.to_be_bytes());
    ihdr.extend_from_slice(&h.to_be_bytes());
    ihdr.extend_from_slice(&[8, 6, 0, 0, 0]); // 8-bit RGBA
    chunk(b"IHDR", &ihdr);
    let mut raw = Vec::with_capacity((w as usize * 4 + 1) * h as usize);
    for y in 0..h as usize {
        raw.push(0);
        raw.extend_from_slice(&rgba[y * w as usize * 4..(y + 1) * w as usize * 4]);
    }
    let mut enc = ZlibEncoder::new(Vec::new(), Compression::fast());
    enc.write_all(&raw)?;
    let idat = enc.finish()?;
    chunk(b"IDAT", &idat);
    chunk(b"IEND", &[]);
    fs::write(path, out)?;
    Ok(())
}

fn rgb565_to_rgb(c: u16) -> [u8; 3] {
    let r = (((c >> 11) & 31) * 255 / 31) as u8;
    let g = (((c >> 5) & 63) * 255 / 63) as u8;
    let b = ((c & 31) * 255 / 31) as u8;
    [r, g, b]
}

fn decode_bc1_block(blk: &[u8], out: &mut [[u8; 4]; 16], has_alpha: bool) {
    let c0 = r_u16(blk, 0);
    let c1 = r_u16(blk, 2);
    let p0 = rgb565_to_rgb(c0);
    let p1 = rgb565_to_rgb(c1);
    let mut pal = [[0u8; 4]; 4];
    pal[0] = [p0[0], p0[1], p0[2], 255];
    pal[1] = [p1[0], p1[1], p1[2], 255];
    if c0 > c1 || !has_alpha {
        pal[2] = [
            ((2 * p0[0] as u16 + p1[0] as u16) / 3) as u8,
            ((2 * p0[1] as u16 + p1[1] as u16) / 3) as u8,
            ((2 * p0[2] as u16 + p1[2] as u16) / 3) as u8,
            255,
        ];
        pal[3] = [
            ((p0[0] as u16 + 2 * p1[0] as u16) / 3) as u8,
            ((p0[1] as u16 + 2 * p1[1] as u16) / 3) as u8,
            ((p0[2] as u16 + 2 * p1[2] as u16) / 3) as u8,
            255,
        ];
    } else {
        pal[2] = [
            ((p0[0] as u16 + p1[0] as u16) / 2) as u8,
            ((p0[1] as u16 + p1[1] as u16) / 2) as u8,
            ((p0[2] as u16 + p1[2] as u16) / 2) as u8,
            255,
        ];
        pal[3] = [0, 0, 0, 0];
    }
    let bits = r_u32(blk, 4);
    for i in 0..16 {
        out[i] = pal[((bits >> (2 * i)) & 3) as usize];
    }
}

fn decode_bc3_block(blk: &[u8], out: &mut [[u8; 4]; 16]) {
    decode_bc1_block(&blk[8..16], out, false);
    let a0 = blk[0] as u16;
    let a1 = blk[1] as u16;
    let mut apal = [0u8; 8];
    apal[0] = a0 as u8;
    apal[1] = a1 as u8;
    if a0 > a1 {
        for i in 0..6 {
            apal[2 + i] = (((6 - i as u16) * a0 + (1 + i as u16) * a1) / 7) as u8;
        }
    } else {
        for i in 0..4 {
            apal[2 + i] = (((4 - i as u16) * a0 + (1 + i as u16) * a1) / 5) as u8;
        }
        apal[6] = 0;
        apal[7] = 255;
    }
    let mut abits = 0u64;
    for i in 0..6 {
        abits |= (blk[2 + i] as u64) << (8 * i);
    }
    for i in 0..16 {
        out[i][3] = apal[((abits >> (3 * i)) & 7) as usize];
    }
}

/// PS4 micro-tiling (tileMode=13 MICRO_THIN ORDER_THIN) detile for 8x8 tile of `bpp` bytes/element
fn detile_micro_thin(src: &[u8], cols: usize, rows: usize, elem_bytes: usize) -> Vec<u8> {
    let pitch = ((cols + 7) / 8) * 8;
    let tile_bytes = 64 * elem_bytes;
    let mut dst = vec![0u8; cols * rows * elem_bytes];
    for y in 0..rows {
        let ty = y / 8;
        let ly = y % 8;
        for x in 0..cols {
            let tx = x / 8;
            let lx = x % 8;
            let idx = (lx & 1)
                | ((ly & 1) << 1)
                | (((lx >> 1) & 1) << 2)
                | (((ly >> 1) & 1) << 3)
                | (((lx >> 2) & 1) << 4)
                | (((ly >> 2) & 1) << 5);
            let tile_idx = ty * (pitch / 8) + tx;
            let soff = tile_idx * tile_bytes + idx * elem_bytes;
            let doff = (y * cols + x) * elem_bytes;
            if soff + elem_bytes <= src.len() {
                dst[doff..doff + elem_bytes].copy_from_slice(&src[soff..soff + elem_bytes]);
            }
        }
    }
    dst
}

fn fnv1a_u64(data: &[u8]) -> u64 {
    let mut h = 0xCBF2_9CE4_8422_2325u64;
    for chunk in data.chunks_exact(8) {
        let w = u64::from_le_bytes(chunk.try_into().unwrap());
        h = (h ^ w).wrapping_mul(0x0000_0100_0000_01B3);
    }
    h
}

fn decode_ddsx_to_png(ddsx: &[u8], out_png: &Path, detile: bool) -> Result<String> {
    if ddsx.len() < 128 || &ddsx[0..4] != b"DDSX" {
        anyhow::bail!("not DDSX");
    }
    let h = r_u32(ddsx, 12) as usize;
    let w = r_u32(ddsx, 16) as usize;
    let pitch_or_lin = r_u32(ddsx, 20) as usize;
    let mips = r_u32(ddsx, 28);
    let pf_flags = r_u32(ddsx, 80);
    let fourcc = &ddsx[84..88];
    let rgb_bits = r_u32(ddsx, 88);
    let fcc_str = String::from_utf8_lossy(fourcc).to_string();
    let mut pix_off = 128usize;
    let mut dxgi_fmt = 0u32;
    if fourcc == b"DX10" && ddsx.len() >= 148 {
        dxgi_fmt = r_u32(ddsx, 128);
        pix_off = 148;
    }
    let body = &ddsx[pix_off..];
    let raw_hash = fnv1a_u64(&body[..pitch_or_lin.min(body.len())]);

    let is_bc1 = fourcc == b"DXT1" || dxgi_fmt == 71 || dxgi_fmt == 72;
    let is_bc3 = fourcc == b"DXT5" || dxgi_fmt == 77 || dxgi_fmt == 78;
    let is_rgba = (pf_flags & 0x40) != 0 && rgb_bits == 32 || dxgi_fmt == 28 || dxgi_fmt == 87;

    let mut rgba = vec![0u8; w * h * 4];
    if is_bc1 || is_bc3 {
        let bsz = if is_bc3 { 16 } else { 8 };
        let bw = (w + 3) / 4;
        let bh = (h + 3) / 4;
        let lin = if detile {
            detile_micro_thin(body, bw, bh, bsz)
        } else {
            body.to_vec()
        };
        let mut blk_px = [[0u8; 4]; 16];
        for by in 0..bh {
            for bx in 0..bw {
                let bo = (by * bw + bx) * bsz;
                if bo + bsz > lin.len() {
                    continue;
                }
                if is_bc3 {
                    decode_bc3_block(&lin[bo..bo + 16], &mut blk_px);
                } else {
                    decode_bc1_block(&lin[bo..bo + 8], &mut blk_px, true);
                }
                for py in 0..4 {
                    let y = by * 4 + py;
                    if y >= h { continue; }
                    for px in 0..4 {
                        let x = bx * 4 + px;
                        if x >= w { continue; }
                        let o = (y * w + x) * 4;
                        rgba[o..o + 4].copy_from_slice(&blk_px[py * 4 + px]);
                    }
                }
            }
        }
        write_png(out_png, w as u32, h as u32, &rgba)?;
    } else if is_rgba {
        let lin = if detile { detile_micro_thin(body, w, h, 4) } else { body.to_vec() };
        let n = (w * h * 4).min(lin.len());
        rgba[..n].copy_from_slice(&lin[..n]);
        write_png(out_png, w as u32, h as u32, &rgba)?;
    }

    Ok(format!(
        "{}x{} mips={} fcc='{}' dxgi={} bpp={} lin={} body={} hash={:#018x}",
        w, h, mips, fcc_str, dxgi_fmt, rgb_bits, pitch_or_lin, body.len(), raw_hash
    ))
}

pub fn dump_ui_targets(game_dir: &Path, out_dir: &Path) -> Result<()> {
    fs::create_dir_all(out_dir)?;
    let wanted = [
        "flow_tutorial/ps4/",
        "dpad_ps4",
        "gui_font_texture",
        "mad_max.font",
        "hud_general_01_alpha_dif",
        "promt_transfer_icons",
        "texturelist.guistreamertexturelistc",
    ];
    let mut seen = std::collections::HashSet::new();
    for sub in ["patch_orbis", "archives_orbis"] {
        let dir = game_dir.join(sub);
        if !dir.exists() { continue; }
        let mut tabs: Vec<_> = fs::read_dir(&dir)?
            .filter_map(|e| e.ok())
            .map(|e| e.path())
            .filter(|p| p.extension().and_then(|s| s.to_str()) == Some("tab"))
            .collect();
        tabs.sort();
        for tab_path in tabs {
            let arc_path = tab_path.with_extension("arc");
            if !arc_path.exists() { continue; }
            let tab_data = fs::read(&tab_path)?;
            if tab_data.len() < 8 { continue; }
            let num_seek = r_u32(&tab_data, 4) as usize;
            let mut pos = 8usize;
            for _ in 0..num_seek {
                let nblk = r_u32(&tab_data, pos + 4) as usize;
                pos += 8 + nblk * 8;
            }
            let body = &tab_data[pos..];
            let count = body.len() / 16;
            let mut arc_f = File::open(&arc_path)?;
            let arc_len = arc_f.metadata()?.len();
            for idx in 0..count {
                let eoff = idx * 16;
                let offset = r_u32(body, eoff + 4) as u64;
                let csz = r_u32(body, eoff + 8) as u64;
                let usz = r_u32(body, eoff + 12) as u64;
                if csz == 0 || offset + csz > arc_len || usz > 64 * 1024 * 1024 { continue; }
                let peek_len = (csz as usize).min(256);
                let mut peek_raw = vec![0u8; peek_len];
                arc_f.seek(SeekFrom::Start(offset))?;
                arc_f.read_exact(&mut peek_raw)?;
                let is_sarc = if csz == usz {
                    peek_raw.len() >= 8 && &peek_raw[4..8] == b"SARC"
                } else {
                    let mut dec = DeflateDecoder::new(&peek_raw[..]);
                    let mut h = [0u8; 16];
                    let n = dec.read(&mut h).unwrap_or(0);
                    n >= 8 && &h[4..8] == b"SARC"
                };
                if !is_sarc { continue; }
                let mut raw = vec![0u8; csz as usize];
                arc_f.seek(SeekFrom::Start(offset))?;
                arc_f.read_exact(&mut raw)?;
                let full = inflate_entry(&raw, usz as usize);
                if full.len() < 16 { continue; }
                let toc_sz = r_u32(&full, 12) as usize;
                let toc_end = (16 + toc_sz).min(full.len());
                let mut p = 16usize;
                while p + 4 <= toc_end {
                    let nlen = r_u32(&full, p) as usize;
                    p += 4;
                    if nlen == 0 || p + nlen + 8 > toc_end { break; }
                    let name = String::from_utf8_lossy(&full[p..p + nlen]).trim_end_matches('\0').to_string();
                    p += nlen;
                    let sub_off = r_u32(&full, p) as usize;
                    let sub_sz = r_u32(&full, p + 4) as usize;
                    p += 8;
                    let low = name.to_ascii_lowercase();
                    if !wanted.iter().any(|w| low.contains(w)) || seen.contains(&low) { continue; }
                    seen.insert(low.clone());
                    if sub_off + sub_sz > full.len() || sub_sz == 0 { continue; }
                    let slice = &full[sub_off..sub_off + sub_sz];
                    let base = Path::new(&name).file_name().unwrap().to_string_lossy().to_string();
                    fs::write(out_dir.join(&base), slice)?;
                    if slice.len() >= 128 && &slice[0..4] == b"DDSX" {
                        let info_lin = decode_ddsx_to_png(slice, &out_dir.join(format!("{}_lin.png", base)), false)?;
                        let _ = decode_ddsx_to_png(slice, &out_dir.join(format!("{}_detile.png", base)), true);
                        println!("DUMP {:65} {}", name, info_lin);
                    } else if low.ends_with("mad_max.font") && slice.len() > 132 && &slice[4..8] == b"DDSX" {
                        let dds_sz = r_u32(slice, 0) as usize;
                        let dds = &slice[4..(4 + dds_sz).min(slice.len())];
                        // Check format of mad_max.font embedded DDSX (might be R8 / A8 / RGBA8 / DXT5!)
                        let h = r_u32(dds, 12) as usize;
                        let w = r_u32(dds, 16) as usize;
                        let lin = r_u32(dds, 20) as usize;
                        let mips = r_u32(dds, 28);
                        let pf_flags = r_u32(dds, 80);
                        let fcc = String::from_utf8_lossy(&dds[84..88]).to_string();
                        let bpp = r_u32(dds, 88);
                        let rmask = r_u32(dds, 92);
                        let amask = r_u32(dds, 104);
                        println!(
                            "FONT {} dds_sz={} {}x{} mips={} pf={:#x} fcc='{}' bpp={} rmask={:#x} amask={:#x} lin={}",
                            name, dds_sz, w, h, mips, pf_flags, fcc, bpp, rmask, amask, lin
                        );
                        let body = &dds[128..];
                        let raw_hash = fnv1a_u64(&body[..lin.min(body.len())]);
                        println!("FONT body={} hash={:#018x}", body.len(), raw_hash);
                        if bpp == 8 || (w * h == body.len()) {
                            // 8-bit single-channel SDF font! Try both linear and micro-tiled 8bpp!
                            for (tag, det) in [("lin", false), ("detile", true)] {
                                let src = if det { detile_micro_thin(body, w, h, 1) } else { body.to_vec() };
                                let mut rgba = vec![0u8; w * h * 4];
                                for i in 0..(w * h).min(src.len()) {
                                    let v = src[i];
                                    rgba[i * 4] = v;
                                    rgba[i * 4 + 1] = v;
                                    rgba[i * 4 + 2] = v;
                                    rgba[i * 4 + 3] = 255;
                                }
                                let _ = write_png(&out_dir.join(format!("mad_max_font_{}.png", tag)), w as u32, h as u32, &rgba);
                            }
                        } else {
                            let _ = decode_ddsx_to_png(dds, &out_dir.join("mad_max_font_detile.png"), true);
                        }
                    } else {
                        println!("DUMP {:65} sz={} magic={:02x?}", name, sub_sz, &slice[..16.min(slice.len())]);
                    }
                }
            }
        }
    }

    // Fast scan of ALL standalone entries in game0.arc & patch_orbis/game0.arc for:
    //  (a) .font files ("DDSX" at offset 4..32)
    //  (b) standalone UI DDSX textures (e.g. flow_tutorials controller diagrams!)
    //  (c) check if any SARC used zlib instead of raw deflate!
    let mut standalone_fonts = 0usize;
    let mut zlib_sarcs = 0usize;
    for sub in ["patch_orbis", "archives_orbis"] {
        for name in ["game0.tab", "game1.tab", "game2.tab"] {
            let tab_path = game_dir.join(sub).join(name);
            let arc_path = tab_path.with_extension("arc");
            if !tab_path.exists() || !arc_path.exists() { continue; }
            let tab_data = fs::read(&tab_path)?;
            if tab_data.len() < 8 { continue; }
            let num_seek = r_u32(&tab_data, 4) as usize;
            let mut pos = 8usize;
            for _ in 0..num_seek {
                let nblk = r_u32(&tab_data, pos + 4) as usize;
                pos += 8 + nblk * 8;
            }
            let body = &tab_data[pos..];
            let count = body.len() / 16;
            let mut arc_f = File::open(&arc_path)?;
            let arc_len = arc_f.metadata()?.len();
            for idx in 0..count {
                let ehash = r_u32(body, idx * 16);
                let offset = r_u32(body, idx * 16 + 4) as u64;
                let csz = r_u32(body, idx * 16 + 8) as u64;
                let usz = r_u32(body, idx * 16 + 12) as u64;
                if csz == 0 || offset + csz > arc_len || usz > 64 * 1024 * 1024 { continue; }
                let peek_len = (csz as usize).min(256);
                let mut peek = vec![0u8; peek_len];
                arc_f.seek(SeekFrom::Start(offset))?;
                arc_f.read_exact(&mut peek)?;
                let head = if csz == usz {
                    peek.clone()
                } else {
                    let mut h = vec![0u8; 256];
                    let n = DeflateDecoder::new(&peek[..]).read(&mut h).unwrap_or(0);
                    if n >= 8 {
                        h.truncate(n);
                        h
                    } else {
                        let mut h2 = vec![0u8; 256];
                        let n2 = ZlibDecoder::new(&peek[..]).read(&mut h2).unwrap_or(0);
                        h2.truncate(n2);
                        h2
                    }
                };
                if head.len() < 8 { continue; }
                if &head[4..8] == b"SARC" && csz != usz && peek[0] == 0x78 {
                    zlib_sarcs += 1;
                }
                // Check for DDSX at offset > 0 (e.g. offset 4 = .font!)
                if let Some(dpos) = head[1..head.len().min(64)].windows(4).position(|w| w == b"DDSX") {
                    let dds_off = 1 + dpos;
                    standalone_fonts += 1;
                    let mut raw = vec![0u8; csz as usize];
                    arc_f.seek(SeekFrom::Start(offset))?;
                    arc_f.read_exact(&mut raw)?;
                    let full = inflate_entry(&raw, usz as usize);
                    let dds = &full[dds_off..];
                    let h = if dds.len() >= 16 { r_u32(dds, 12) } else { 0 };
                    let w = if dds.len() >= 20 { r_u32(dds, 16) } else { 0 };
                    let fcc = if dds.len() >= 88 { String::from_utf8_lossy(&dds[84..88]).to_string() } else { String::new() };
                    let bpp = if dds.len() >= 92 { r_u32(dds, 88) } else { 0 };
                    let tag = format!("stfont_{}_{}_{:04}_{:08x}", sub, name.trim_end_matches(".tab"), idx, ehash);
                    println!("ST_FONT {} dds_off={} {}x{} fcc='{}' bpp={} usz={}", tag, dds_off, w, h, fcc, bpp, full.len());
                    if dds.len() >= 128 {
                        if bpp == 8 {
                            let body_px = &dds[128..];
                            let src = detile_micro_thin(body_px, w as usize, h as usize, 1);
                            let mut rgba = vec![0u8; (w * h * 4) as usize];
                            for i in 0..(w * h) as usize {
                                let v = *src.get(i).unwrap_or(&0);
                                rgba[i * 4..i * 4 + 4].copy_from_slice(&[v, v, v, 255]);
                            }
                            let _ = write_png(&out_dir.join(format!("{}_detile.png", tag)), w, h, &rgba);
                        } else {
                            let _ = decode_ddsx_to_png(dds, &out_dir.join(format!("{}_detile.png", tag)), true);
                        }
                    }
                }
            }
        }
    }
    println!("Standalone scan done: {} fonts, {} zlib_sarcs", standalone_fonts, zlib_sarcs);
    Ok(())
}

fn joaat(data: &[u8]) -> u32 {
    let mut h = 0u32;
    for &b in data {
        h = h.wrapping_add(b as u32);
        h = h.wrapping_add(h << 10);
        h ^= h >> 6;
    }
    h = h.wrapping_add(h << 3);
    h ^= h >> 11;
    h = h.wrapping_add(h << 15);
    h
}

pub fn find_ctrl_and_icons(game_dir: &Path, out_dir: &Path) -> Result<()> {
    fs::create_dir_all(out_dir)?;
    let paths = [
        "gui/fonts/mad_max.font",
        "gui/fonts/mad_max_russian.font",
        "gui/fonts/mad_max_polish.font",
        "gui/fonts/mad_max_japanese.font",
        "gui/fonts/general_icons.font",
        "textures/a00/gui/streamed/flow_tutorials/a00_gui_streamed_control_img_ps4_ogc_alpha_dif.ddsc",
        "textures/a00/gui/streamed/flow_tutorials/a00_gui_streamed_control_img_ps4_ogc_fe_alpha_dif.ddsc",
        "textures/a00/gui/streamed/flow_tutorials/a00_gui_streamed_control_img_ps4_veh_alpha_dif.ddsc",
        "textures/a00/gui/streamed/flow_tutorials/a00_gui_streamed_control_img_ps4_veh_fe_alpha_dif.ddsc",
        "textures/a00/gui/streamed/flow_tutorials/a00_gui_streamed_flow_tutorials_ctrl_ps4_alpha_dif.ddsc",
        "textures/a00/gui/streamed/flow_tutorials/a00_gui_streamed_flow_tutorials_btn_ps4_alpha_dif.ddsc",
    ];
    let mut want: std::collections::HashMap<u32, &str> = std::collections::HashMap::new();
    for p in &paths {
        let h = joaat(p.as_bytes());
        println!("JOAAT {:08x}  {}", h, p);
        want.insert(h, p);
    }
    // Also add the exact ehash 0x6de8f22d of the 1536x56 PS4 button icon strip!
    want.insert(0x6de8f22d, "ps4_button_icons_1536x56.font");

    // Check ALL .tab files (0..16 + patch) so we know exact locations AND extract if .arc exists!
    for sub in ["patch_orbis", "archives_orbis"] {
        let dir = game_dir.join(sub);
        if !dir.exists() { continue; }
        let mut tabs: Vec<_> = fs::read_dir(&dir)?.filter_map(|e| e.ok()).map(|e| e.path()).filter(|p| p.extension().and_then(|s| s.to_str()) == Some("tab")).collect();
        tabs.sort();
        for tab_path in tabs {
            let tab_data = fs::read(&tab_path)?;
            if tab_data.len() < 8 { continue; }
            let num_seek = r_u32(&tab_data, 4) as usize;
            let mut pos = 8usize;
            for _ in 0..num_seek {
                let nblk = r_u32(&tab_data, pos + 4) as usize;
                pos += 8 + nblk * 8;
            }
            let body = &tab_data[pos..];
            let count = body.len() / 16;
            let arc_path = tab_path.with_extension("arc");
            let mut arc_f = if arc_path.exists() { Some(File::open(&arc_path)?) } else { None };
            for idx in 0..count {
                let ehash = r_u32(body, idx * 16);
                let Some(&name) = want.get(&ehash) else { continue };
                let offset = r_u32(body, idx * 16 + 4) as u64;
                let csz = r_u32(body, idx * 16 + 8) as u64;
                let usz = r_u32(body, idx * 16 + 12) as u64;
                println!("FOUND in {}/{}: #{:04} {:08x} off={:#x} csz={} usz={} -> {}", sub, tab_path.file_name().unwrap().to_string_lossy(), idx, ehash, offset, csz, usz, name);
                if let Some(ref mut f) = arc_f {
                    let mut raw = vec![0u8; csz as usize];
                    f.seek(SeekFrom::Start(offset))?;
                    f.read_exact(&mut raw)?;
                    let full = inflate_entry(&raw, usz as usize);
                    let base = Path::new(name).file_name().unwrap().to_string_lossy().to_string();
                    fs::write(out_dir.join(&base), &full)?;
                    if full.len() >= 128 && &full[0..4] == b"DDSX" {
                        let info = decode_ddsx_to_png(&full, &out_dir.join(format!("{}.png", base)), true)?;
                        // Also print linear-detiled hash!
                        let h = r_u32(&full, 12) as usize;
                        let w = r_u32(&full, 16) as usize;
                        let bw = (w + 3) / 4;
                        let bh = (h + 3) / 4;
                        let lin = detile_micro_thin(&full[128..], bw, bh, 16);
                        println!("  DECODED {} | raw_body={} lin_hash={:#018x}", info, full.len() - 128, fnv1a_u64(&lin));
                    } else if full.len() >= 132 && &full[4..8] == b"DDSX" {
                        let dds_sz = r_u32(&full, 0) as usize;
                        let dds = &full[4..(4 + dds_sz).min(full.len())];
                        let info = decode_ddsx_to_png(dds, &out_dir.join(format!("{}.png", base)), true)?;
                        let h = r_u32(dds, 12) as usize;
                        let w = r_u32(dds, 16) as usize;
                        let bw = (w + 3) / 4;
                        let bh = (h + 3) / 4;
                        let lin = detile_micro_thin(&dds[128..], bw, bh, 16);
                        let raw_h_all = fnv1a_u64(&dds[128..]);
                        println!("  FONT {} | raw_body={} raw_all_hash={:#018x} lin_hash={:#018x}", info, dds.len() - 128, raw_h_all, fnv1a_u64(&lin));
                        // Parse .font footer glyph records!
                        let footer = &full[4 + dds_sz..];
                        println!("  FONT footer len={} first 64B: {:02x?}", footer.len(), &footer[..64.min(footer.len())]);
                    }
                }
            }
        }
    }
    Ok(())
}
