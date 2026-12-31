use anyhow::{Context, Result};
use std::fs;
use std::path::Path;

// ---------------------------------------------------------------------------
// High-quality 2D antialiased SDF / vector canvas for Switch Joy-Con diagram
// ---------------------------------------------------------------------------

struct Canvas {
    w: usize,
    h: usize,
    px: Vec<[f32; 4]>, // linear RGBA 0..1
}

impl Canvas {
    fn new(w: usize, h: usize) -> Self {
        Self {
            w,
            h,
            px: vec![[0.0; 4]; w * h],
        }
    }

    fn blend(&mut self, x: usize, y: usize, col: [f32; 4]) {
        if x >= self.w || y >= self.h || col[3] <= 0.0001 {
            return;
        }
        let d = &mut self.px[y * self.w + x];
        let sa = col[3].clamp(0.0, 1.0);
        let da = d[3];
        let oa = sa + da * (1.0 - sa);
        if oa > 1e-6 {
            for c in 0..3 {
                d[c] = (col[c] * sa + d[c] * da * (1.0 - sa)) / oa;
            }
        }
        d[3] = oa;
    }

    fn fill_sdf<F: Fn(f32, f32) -> f32>(&mut self, sdf: F, col: [f32; 4], aa: f32) {
        for y in 0..self.h {
            let py = y as f32 + 0.5;
            for x in 0..self.w {
                let px = x as f32 + 0.5;
                let d = sdf(px, py);
                if d < aa {
                    let cov = ((aa - d) / (2.0 * aa)).clamp(0.0, 1.0);
                    self.blend(x, y, [col[0], col[1], col[2], col[3] * cov]);
                }
            }
        }
    }

    fn stroke_sdf<F: Fn(f32, f32) -> f32>(&mut self, sdf: F, half_w: f32, col: [f32; 4], aa: f32) {
        for y in 0..self.h {
            let py = y as f32 + 0.5;
            for x in 0..self.w {
                let px = x as f32 + 0.5;
                let d = sdf(px, py).abs() - half_w;
                if d < aa {
                    let cov = ((aa - d) / (2.0 * aa)).clamp(0.0, 1.0);
                    self.blend(x, y, [col[0], col[1], col[2], col[3] * cov]);
                }
            }
        }
    }

    fn draw_segment(&mut self, ax: f32, ay: f32, bx: f32, by: f32, half_w: f32, col: [f32; 4]) {
        self.fill_sdf(|x, y| sd_segment(x, y, ax, ay, bx, by) - half_w, col, 0.9);
    }

    fn draw_circle_fill(&mut self, cx: f32, cy: f32, r: f32, col: [f32; 4]) {
        self.fill_sdf(|x, y| sd_circle(x, y, cx, cy, r), col, 0.9);
    }

    fn draw_circle_stroke(&mut self, cx: f32, cy: f32, r: f32, hw: f32, col: [f32; 4]) {
        self.stroke_sdf(|x, y| sd_circle(x, y, cx, cy, r), hw, col, 0.9);
    }

    fn draw_rrect_fill(&mut self, cx: f32, cy: f32, hx: f32, hy: f32, r: f32, col: [f32; 4]) {
        self.fill_sdf(|x, y| sd_rrect(x, y, cx, cy, hx, hy, r), col, 0.9);
    }

    fn draw_rrect_stroke(&mut self, cx: f32, cy: f32, hx: f32, hy: f32, r: f32, hw: f32, col: [f32; 4]) {
        self.stroke_sdf(|x, y| sd_rrect(x, y, cx, cy, hx, hy, r), hw, col, 0.9);
    }

    /// Crisp vector letter renderer (A, B, X, Y, +, -, L, R) centered at (cx, cy)
    fn draw_glyph(&mut self, ch: char, cx: f32, cy: f32, s: f32, hw: f32, col: [f32; 4]) {
        match ch {
            'A' => {
                self.draw_segment(cx - 0.55 * s, cy + 0.65 * s, cx, cy - 0.65 * s, hw, col);
                self.draw_segment(cx + 0.55 * s, cy + 0.65 * s, cx, cy - 0.65 * s, hw, col);
                self.draw_segment(cx - 0.34 * s, cy + 0.15 * s, cx + 0.34 * s, cy + 0.15 * s, hw, col);
            }
            'B' => {
                let lx = cx - 0.42 * s;
                self.draw_segment(lx, cy - 0.62 * s, lx, cy + 0.62 * s, hw, col);
                self.draw_segment(lx, cy - 0.62 * s, cx + 0.18 * s, cy - 0.62 * s, hw, col);
                self.draw_segment(lx, cy, cx + 0.24 * s, cy, hw, col);
                self.draw_segment(lx, cy + 0.62 * s, cx + 0.22 * s, cy + 0.62 * s, hw, col);
                // Top and bottom arcs approximated cleanly
                self.draw_segment(cx + 0.18 * s, cy - 0.62 * s, cx + 0.44 * s, cy - 0.42 * s, hw, col);
                self.draw_segment(cx + 0.44 * s, cy - 0.42 * s, cx + 0.44 * s, cy - 0.18 * s, hw, col);
                self.draw_segment(cx + 0.44 * s, cy - 0.18 * s, cx + 0.24 * s, cy, hw, col);
                self.draw_segment(cx + 0.24 * s, cy, cx + 0.48 * s, cy + 0.20 * s, hw, col);
                self.draw_segment(cx + 0.48 * s, cy + 0.20 * s, cx + 0.48 * s, cy + 0.44 * s, hw, col);
                self.draw_segment(cx + 0.48 * s, cy + 0.44 * s, cx + 0.22 * s, cy + 0.62 * s, hw, col);
            }
            'X' => {
                self.draw_segment(cx - 0.50 * s, cy - 0.60 * s, cx + 0.50 * s, cy + 0.60 * s, hw, col);
                self.draw_segment(cx + 0.50 * s, cy - 0.60 * s, cx - 0.50 * s, cy + 0.60 * s, hw, col);
            }
            'Y' => {
                self.draw_segment(cx - 0.52 * s, cy - 0.60 * s, cx, cy + 0.02 * s, hw, col);
                self.draw_segment(cx + 0.52 * s, cy - 0.60 * s, cx, cy + 0.02 * s, hw, col);
                self.draw_segment(cx, cy + 0.02 * s, cx, cy + 0.65 * s, hw, col);
            }
            '+' => {
                self.draw_segment(cx - 0.55 * s, cy, cx + 0.55 * s, cy, hw, col);
                self.draw_segment(cx, cy - 0.55 * s, cx, cy + 0.55 * s, hw, col);
            }
            '-' => {
                self.draw_segment(cx - 0.55 * s, cy, cx + 0.55 * s, cy, hw, col);
            }
            '^' => {
                self.draw_segment(cx - 0.45 * s, cy + 0.22 * s, cx, cy - 0.30 * s, hw, col);
                self.draw_segment(cx + 0.45 * s, cy + 0.22 * s, cx, cy - 0.30 * s, hw, col);
            }
            'v' => {
                self.draw_segment(cx - 0.45 * s, cy - 0.22 * s, cx, cy + 0.30 * s, hw, col);
                self.draw_segment(cx + 0.45 * s, cy - 0.22 * s, cx, cy + 0.30 * s, hw, col);
            }
            '<' => {
                self.draw_segment(cx + 0.22 * s, cy - 0.45 * s, cx - 0.30 * s, cy, hw, col);
                self.draw_segment(cx + 0.22 * s, cy + 0.45 * s, cx - 0.30 * s, cy, hw, col);
            }
            '>' => {
                self.draw_segment(cx - 0.22 * s, cy - 0.45 * s, cx + 0.30 * s, cy, hw, col);
                self.draw_segment(cx - 0.22 * s, cy + 0.45 * s, cx + 0.30 * s, cy, hw, col);
            }
            _ => {}
        }
    }

    fn to_rgba8(&self) -> Vec<u8> {
        let mut out = vec![0u8; self.w * self.h * 4];
        for (i, p) in self.px.iter().enumerate() {
            out[i * 4] = (p[0].clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
            out[i * 4 + 1] = (p[1].clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
            out[i * 4 + 2] = (p[2].clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
            out[i * 4 + 3] = (p[3].clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
        }
        out
    }

    fn composite_over(&mut self, top: &Canvas) {
        for y in 0..self.h.min(top.h) {
            for x in 0..self.w.min(top.w) {
                self.blend(x, y, top.px[y * top.w + x]);
            }
        }
    }
}

fn sd_circle(x: f32, y: f32, cx: f32, cy: f32, r: f32) -> f32 {
    ((x - cx).powi(2) + (y - cy).powi(2)).sqrt() - r
}

fn sd_rrect(x: f32, y: f32, cx: f32, cy: f32, hx: f32, hy: f32, r: f32) -> f32 {
    let qx = (x - cx).abs() - (hx - r);
    let qy = (y - cy).abs() - (hy - r);
    let out = (qx.max(0.0).powi(2) + qy.max(0.0).powi(2)).sqrt();
    let ins = qx.max(qy).min(0.0);
    out + ins - r
}

fn sd_rrect_asym(x: f32, y: f32, cx: f32, cy: f32, hx: f32, hy: f32, r_tl: f32, r_tr: f32, r_br: f32, r_bl: f32) -> f32 {
    let rx = x - cx;
    let ry = y - cy;
    let r = if rx < 0.0 {
        if ry < 0.0 { r_tl } else { r_bl }
    } else if ry < 0.0 {
        r_tr
    } else {
        r_br
    };
    let qx = rx.abs() - (hx - r);
    let qy = ry.abs() - (hy - r);
    let out = (qx.max(0.0).powi(2) + qy.max(0.0).powi(2)).sqrt();
    let ins = qx.max(qy).min(0.0);
    out + ins - r
}

fn sd_segment(px: f32, py: f32, ax: f32, ay: f32, bx: f32, by: f32) -> f32 {
    let pax = px - ax;
    let pay = py - ay;
    let bax = bx - ax;
    let bay = by - ay;
    let h = ((pax * bax + pay * bay) / (bax * bax + bay * bay).max(1e-6)).clamp(0.0, 1.0);
    ((pax - bax * h).powi(2) + (pay - bay * h).powi(2)).sqrt()
}

fn sd_capsule(px: f32, py: f32, ax: f32, ay: f32, bx: f32, by: f32, r: f32) -> f32 {
    sd_segment(px, py, ax, ay, bx, by) - r
}

fn smin(a: f32, b: f32, k: f32) -> f32 {
    let h = (0.5 + 0.5 * (b - a) / k).clamp(0.0, 1.0);
    b * (1.0 - h) + a * h - k * h * (1.0 - h)
}

// ---------------------------------------------------------------------------
// Nintendo Switch Joy-Con Grip geometry (360 x 224)
// ---------------------------------------------------------------------------

// Left Joy-Con center: x = 100, y = 114, half-size = (36, 80)
// Right Joy-Con center: x = 260, y = 114, half-size = (36, 80)
// Center Grip bridge: x = 180, y = 112, half-size = (46, 62)
// Ergonomic side grip wings extending slightly outward & down like Switch Joy-Con Grip!

fn sd_joycon_left(x: f32, y: f32) -> f32 {
    sd_rrect_asym(x, y, 102.0, 114.0, 34.0, 78.0, 26.0, 5.0, 5.0, 26.0)
}
fn sd_joycon_right(x: f32, y: f32) -> f32 {
    sd_rrect_asym(x, y, 258.0, 114.0, 34.0, 78.0, 5.0, 26.0, 26.0, 5.0)
}
fn sd_grip_center(x: f32, y: f32) -> f32 {
    sd_rrect(x, y, 180.0, 110.0, 44.0, 62.0, 10.0)
}
fn sd_grip_wing_l(x: f32, y: f32) -> f32 {
    // Angled left ergonomic handle of Joy-Con Grip
    sd_capsule(x, y, 68.0, 92.0, 52.0, 174.0, 22.0)
}
fn sd_grip_wing_r(x: f32, y: f32) -> f32 {
    // Angled right ergonomic handle of Joy-Con Grip
    sd_capsule(x, y, 292.0, 92.0, 308.0, 174.0, 22.0)
}
fn sd_bumper_l(x: f32, y: f32) -> f32 {
    sd_rrect_asym(x, y, 99.0, 36.0, 28.0, 8.0, 12.0, 3.0, 2.0, 2.0)
}
fn sd_bumper_r(x: f32, y: f32) -> f32 {
    sd_rrect_asym(x, y, 261.0, 36.0, 28.0, 8.0, 3.0, 12.0, 2.0, 2.0)
}
fn sd_trigger_zl(x: f32, y: f32) -> f32 {
    sd_rrect(x, y, 99.0, 24.0, 18.0, 7.0, 6.0)
}
fn sd_trigger_zr(x: f32, y: f32) -> f32 {
    sd_rrect(x, y, 261.0, 24.0, 18.0, 7.0, 6.0)
}

fn sd_whole_joycon_grip(x: f32, y: f32) -> f32 {
    let jl = sd_joycon_left(x, y);
    let jr = sd_joycon_right(x, y);
    let gc = sd_grip_center(x, y);
    let wl = sd_grip_wing_l(x, y);
    let wr = sd_grip_wing_r(x, y);
    let bl = sd_bumper_l(x, y);
    let br = sd_bumper_r(x, y);
    let zl = sd_trigger_zl(x, y);
    let zr = sd_trigger_zr(x, y);
    let body = smin(jl.min(jr).min(gc), wl.min(wr), 6.0);
    body.min(bl).min(br).min(zl).min(zr)
}

// Button centers on the 360x224 Joy-Con Grip:
// Left Joy-Con (cx=102):
const L_STICK: (f32, f32, f32) = (101.0, 80.0, 16.0);
const MINUS_BTN: (f32, f32) = (124.0, 52.0);
const DPAD_C: (f32, f32) = (101.0, 134.0);
const DPAD_OFF: f32 = 17.5;
const DPAD_R: f32 = 8.2;
const CAPTURE_BTN: (f32, f32) = (119.0, 170.0);

// Right Joy-Con (cx=258):
const FACE_C: (f32, f32) = (259.0, 82.0);
const FACE_OFF: f32 = 18.0;
const FACE_R: f32 = 8.8;
const PLUS_BTN: (f32, f32) = (236.0, 52.0);
const R_STICK: (f32, f32, f32) = (259.0, 134.0, 16.0);
const HOME_BTN: (f32, f32) = (241.0, 170.0);

fn render_joycon_silhouette() -> Canvas {
    let mut c = Canvas::new(360, 224);
    c.fill_sdf(sd_whole_joycon_grip, [1.0, 1.0, 1.0, 1.0], 1.1);
    c
}

fn render_joycon_lines() -> Canvas {
    let mut c = Canvas::new(360, 224);
    let ink = [0.04, 0.04, 0.04, 1.0];
    let thin = [0.08, 0.08, 0.08, 0.92];

    // Outer silhouette outline (bold Mad Max ink style!)
    c.stroke_sdf(sd_whole_joycon_grip, 1.55, ink, 0.95);

    // Joy-Con inner rail dividers & top trigger/bumper lines (clipped cleanly outside body!)
    c.stroke_sdf(sd_joycon_left, 1.1, ink, 0.85);
    c.stroke_sdf(sd_joycon_right, 1.1, ink, 0.85);
    c.stroke_sdf(|x, y| sd_bumper_l(x, y).max(-sd_joycon_left(x, y)), 1.05, ink, 0.85);
    c.stroke_sdf(|x, y| sd_bumper_r(x, y).max(-sd_joycon_right(x, y)), 1.05, ink, 0.85);
    c.stroke_sdf(|x, y| sd_trigger_zl(x, y).max(-sd_bumper_l(x, y)), 1.0, ink, 0.85);
    c.stroke_sdf(|x, y| sd_trigger_zr(x, y).max(-sd_bumper_r(x, y)), 1.0, ink, 0.85);

    // Center Grip details: subtle top rail, inner recess, and 4 Switch player LEDs
    c.draw_rrect_stroke(180.0, 108.0, 32.0, 44.0, 7.0, 0.9, thin);
    // Minimal Switch Joy-Con Grip emblem in center (two sleek rounded pill halves)
    c.draw_rrect_stroke(171.0, 105.0, 6.5, 13.0, 4.0, 0.95, thin);
    c.draw_rrect_stroke(189.0, 105.0, 6.5, 13.0, 4.0, 0.95, thin);
    c.draw_circle_fill(171.0, 100.0, 2.3, thin);
    c.draw_circle_fill(189.0, 110.0, 2.3, thin);
    // 4 tiny player LEDs on left & right grip rail
    for i in 0..4 {
        let ly = 86.0 + (i as f32) * 10.0;
        c.draw_circle_fill(142.0, ly, 1.6, thin);
        c.draw_circle_fill(218.0, ly, 1.6, thin);
    }

    // Left Analog Stick (double concentric ring + inner cap shading)
    c.draw_circle_stroke(L_STICK.0, L_STICK.1, L_STICK.2, 1.35, ink);
    c.draw_circle_stroke(L_STICK.0, L_STICK.1, L_STICK.2 - 4.2, 1.0, ink);
    c.draw_circle_stroke(L_STICK.0, L_STICK.1, L_STICK.2 + 3.2, 0.75, thin);

    // Minus button (-)
    c.draw_rrect_fill(MINUS_BTN.0, MINUS_BTN.1, 6.0, 1.8, 1.0, ink);

    // Left Joy-Con 4 directional buttons (Up, Down, Left, Right)
    let dpads = [
        (DPAD_C.0, DPAD_C.1 - DPAD_OFF, '^'),
        (DPAD_C.0, DPAD_C.1 + DPAD_OFF, 'v'),
        (DPAD_C.0 - DPAD_OFF, DPAD_C.1, '<'),
        (DPAD_C.0 + DPAD_OFF, DPAD_C.1, '>'),
    ];
    for &(bx, by, g) in &dpads {
        c.draw_circle_stroke(bx, by, DPAD_R, 1.25, ink);
        c.draw_glyph(g, bx, by, 6.0, 0.9, ink);
    }

    // Capture button (rounded square with inner dot)
    c.draw_rrect_stroke(CAPTURE_BTN.0, CAPTURE_BTN.1, 5.5, 5.5, 1.5, 1.1, ink);
    c.draw_circle_fill(CAPTURE_BTN.0, CAPTURE_BTN.1, 2.2, ink);

    // Plus button (+)
    c.draw_glyph('+', PLUS_BTN.0, PLUS_BTN.1, 9.5, 1.4, ink);

    // Right Joy-Con Face Buttons: X (top), A (right), B (bottom), Y (left)
    let faces = [
        (FACE_C.0, FACE_C.1 - FACE_OFF, 'X'),
        (FACE_C.0 + FACE_OFF, FACE_C.1, 'A'),
        (FACE_C.0, FACE_C.1 + FACE_OFF, 'B'),
        (FACE_C.0 - FACE_OFF, FACE_C.1, 'Y'),
    ];
    for &(bx, by, g) in &faces {
        c.draw_circle_stroke(bx, by, FACE_R, 1.25, ink);
        c.draw_glyph(g, bx, by, 6.6, 0.95, ink);
    }

    // Right Analog Stick
    c.draw_circle_stroke(R_STICK.0, R_STICK.1, R_STICK.2, 1.35, ink);
    c.draw_circle_stroke(R_STICK.0, R_STICK.1, R_STICK.2 - 4.2, 1.0, ink);
    c.draw_circle_stroke(R_STICK.0, R_STICK.1, R_STICK.2 + 3.2, 0.75, thin);

    // Home button (circle with tiny house roof)
    c.draw_circle_stroke(HOME_BTN.0, HOME_BTN.1, 6.0, 1.1, ink);
    c.draw_circle_stroke(HOME_BTN.0, HOME_BTN.1, 2.6, 0.9, ink);

    c
}

fn render_joycon_glow() -> Canvas {
    let mut c = Canvas::new(360, 224);
    // Soft outer glow halo around the controller silhouette (matching PS4 glow layer)
    for y in 0..224 {
        let py = y as f32 + 0.5;
        for x in 0..360 {
            let px = x as f32 + 0.5;
            let d = sd_whole_joycon_grip(px, py);
            if d > -2.0 && d < 18.0 {
                let t = if d < 0.0 {
                    1.0
                } else {
                    (1.0 - d / 18.0).powf(2.0)
                };
                c.px[y * 360 + x] = [0.85, 0.85, 0.85, t * 0.55];
            }
        }
    }
    c
}

fn render_highlight(kind: &str) -> Canvas {
    let mut c = Canvas::new(360, 224);
    // Warm Mad Max amber highlight (sampled directly from ps4_cross_alpha_dif: #E1A23B)
    let amber = [0.89, 0.64, 0.24, 1.0];
    match kind {
        // Remember input.c laid(): in Nintendo mode, PS4 Cross = Switch A (right), PS4 Circle = Switch B (bottom)!
        "cross" => c.draw_circle_fill(FACE_C.0 + FACE_OFF, FACE_C.1, FACE_R + 1.5, amber),
        "circle" => c.draw_circle_fill(FACE_C.0, FACE_C.1 + FACE_OFF, FACE_R + 1.5, amber),
        "triangle" => c.draw_circle_fill(FACE_C.0, FACE_C.1 - FACE_OFF, FACE_R + 1.5, amber),
        "square" => c.draw_circle_fill(FACE_C.0 - FACE_OFF, FACE_C.1, FACE_R + 1.5, amber),
        "l1" => c.fill_sdf(sd_bumper_l, amber, 1.0),
        "r1" => c.fill_sdf(sd_bumper_r, amber, 1.0),
        "l2" => c.fill_sdf(sd_trigger_zl, amber, 1.0),
        "r2" => c.fill_sdf(sd_trigger_zr, amber, 1.0),
        "lstick" => c.draw_circle_fill(L_STICK.0, L_STICK.1, L_STICK.2 + 1.5, amber),
        "rstick" => c.draw_circle_fill(R_STICK.0, R_STICK.1, R_STICK.2 + 1.5, amber),
        "dpad_up" => c.draw_circle_fill(DPAD_C.0, DPAD_C.1 - DPAD_OFF, DPAD_R + 1.5, amber),
        "dpad_down" => c.draw_circle_fill(DPAD_C.0, DPAD_C.1 + DPAD_OFF, DPAD_R + 1.5, amber),
        "dpad_left" => c.draw_circle_fill(DPAD_C.0 - DPAD_OFF, DPAD_C.1, DPAD_R + 1.5, amber),
        "dpad_right" => c.draw_circle_fill(DPAD_C.0 + DPAD_OFF, DPAD_C.1, DPAD_R + 1.5, amber),
        "option" => c.draw_circle_fill(PLUS_BTN.0, PLUS_BTN.1, 8.5, amber),
        "touchpad" => c.draw_circle_fill(MINUS_BTN.0, MINUS_BTN.1, 8.5, amber),
        "share" => c.draw_rrect_fill(CAPTURE_BTN.0, CAPTURE_BTN.1, 7.5, 7.5, 2.0, amber),
        "home" => c.draw_circle_fill(HOME_BTN.0, HOME_BTN.1, 8.0, amber),
        _ => {}
    }
    c
}

/// 68x68 Switch Joy-Con 4-button directional pad in Mad Max warm bone-and-ink style
fn render_hud_dpad_nx() -> Canvas {
    let mut c = Canvas::new(68, 68);
    let bone = [0.94, 0.90, 0.80, 1.0];
    let ink = [0.12, 0.11, 0.10, 1.0];
    let shadow = [0.0, 0.0, 0.0, 0.35];
    let cx = 34.0;
    let cy = 34.0;
    let off = 19.5;
    let r = 11.5;
    let btns = [
        (cx, cy - off, '^'),
        (cx, cy + off, 'v'),
        (cx - off, cy, '<'),
        (cx + off, cy, '>'),
    ];
    for &(bx, by, _) in &btns {
        c.draw_circle_fill(bx, by + 1.5, r + 1.8, shadow);
    }
    for &(bx, by, g) in &btns {
        c.draw_circle_fill(bx, by, r, bone);
        c.draw_circle_stroke(bx, by, r, 1.35, ink);
        c.draw_glyph(g, bx, by, 8.0, 1.15, ink);
    }
    c
}

// ---------------------------------------------------------------------------
// Clean BC3 (DXT5) encoder (RGB565 color endpoints + 3-bit alpha endpoints)
// ---------------------------------------------------------------------------

fn pack_rgb565(r: u8, g: u8, b: u8) -> u16 {
    (((r as u16) >> 3) << 11) | (((g as u16) >> 2) << 5) | ((b as u16) >> 3)
}

fn unpack_rgb565(c: u16) -> [i32; 3] {
    [
        (((c >> 11) & 31) * 255 / 31) as i32,
        (((c >> 5) & 63) * 255 / 63) as i32,
        ((c & 31) * 255 / 31) as i32,
    ]
}

fn encode_bc3_block(block_rgba: &[[u8; 4]; 16]) -> [u8; 16] {
    let mut out = [0u8; 16];

    // 1. Alpha block (bytes 0..8)
    let mut amin = 255u8;
    let mut amax = 0u8;
    for p in block_rgba {
        amin = amin.min(p[3]);
        amax = amax.max(p[3]);
    }
    out[0] = amax;
    out[1] = amin;
    if amax > amin {
        let mut pal = [0i32; 8];
        pal[0] = amax as i32;
        pal[1] = amin as i32;
        for i in 0..6 {
            pal[2 + i] = ((6 - i as i32) * amax as i32 + (1 + i as i32) * amin as i32 + 3) / 7;
        }
        let mut abits = 0u64;
        for (idx, p) in block_rgba.iter().enumerate() {
            let a = p[3] as i32;
            let mut best_k = 0u64;
            let mut best_d = i32::MAX;
            for (k, &v) in pal.iter().enumerate() {
                let d = (a - v).abs();
                if d < best_d {
                    best_d = d;
                    best_k = k as u64;
                }
            }
            abits |= best_k << (3 * idx);
        }
        for i in 0..6 {
            out[2 + i] = ((abits >> (8 * i)) & 0xFF) as u8;
        }
    }

    // 2. Color block (bytes 8..16, 4-color mode c0 >= c1)
    // Ignore fully transparent pixels when finding RGB endpoints so fringes stay crisp!
    let mut rmin = 255u8; let mut gmin = 255u8; let mut bmin = 255u8;
    let mut rmax = 0u8;   let mut gmax = 0u8;   let mut bmax = 0u8;
    let mut any_vis = false;
    for p in block_rgba {
        if p[3] > 2 {
            any_vis = true;
            rmin = rmin.min(p[0]); gmin = gmin.min(p[1]); bmin = bmin.min(p[2]);
            rmax = rmax.max(p[0]); gmax = gmax.max(p[1]); bmax = bmax.max(p[2]);
        }
    }
    if !any_vis {
        return out;
    }
    let mut c0 = pack_rgb565(rmax, gmax, bmax);
    let mut c1 = pack_rgb565(rmin, gmin, bmin);
    if c0 < c1 {
        std::mem::swap(&mut c0, &mut c1);
    }
    out[8..10].copy_from_slice(&c0.to_le_bytes());
    out[10..12].copy_from_slice(&c1.to_le_bytes());
    if c0 > c1 {
        let p0 = unpack_rgb565(c0);
        let p1 = unpack_rgb565(c1);
        let pal = [
            p0,
            p1,
            [(2 * p0[0] + p1[0]) / 3, (2 * p0[1] + p1[1]) / 3, (2 * p0[2] + p1[2]) / 3],
            [(p0[0] + 2 * p1[0]) / 3, (p0[1] + 2 * p1[1]) / 3, (p0[2] + 2 * p1[2]) / 3],
        ];
        let mut cbits = 0u32;
        for (idx, p) in block_rgba.iter().enumerate() {
            let mut best_k = 0u32;
            let mut best_d = i32::MAX;
            for (k, c) in pal.iter().enumerate() {
                let dr = p[0] as i32 - c[0];
                let dg = p[1] as i32 - c[1];
                let db = p[2] as i32 - c[2];
                let d = dr * dr + dg * dg + db * db;
                if d < best_d {
                    best_d = d;
                    best_k = k as u32;
                }
            }
            cbits |= best_k << (2 * idx);
        }
        out[12..16].copy_from_slice(&cbits.to_le_bytes());
    }
    out
}

fn encode_bc3(w: usize, h: usize, rgba: &[u8]) -> Vec<u8> {
    let bw = (w + 3) / 4;
    let bh = (h + 3) / 4;
    let mut out = Vec::with_capacity(bw * bh * 16);
    let mut blk = [[0u8; 4]; 16];
    for by in 0..bh {
        for bx in 0..bw {
            for py in 0..4 {
                let y = (by * 4 + py).min(h - 1);
                for px in 0..4 {
                    let x = (bx * 4 + px).min(w - 1);
                    let o = (y * w + x) * 4;
                    blk[py * 4 + px].copy_from_slice(&rgba[o..o + 4]);
                }
            }
            out.extend_from_slice(&encode_bc3_block(&blk));
        }
    }
    out
}

fn fnv1a_u64(data: &[u8]) -> u64 {
    let mut h = 0xCBF2_9CE4_8422_2325u64;
    for chunk in data.chunks_exact(8) {
        let w = u64::from_le_bytes(chunk.try_into().unwrap());
        h = (h ^ w).wrapping_mul(0x0000_0100_0000_01B3);
    }
    h
}

fn detile_micro_thin_bc3(src: &[u8], w: usize, h: usize) -> Vec<u8> {
    let cols = (w + 3) / 4;
    let rows = (h + 3) / 4;
    let pitch = ((cols + 7) / 8) * 8;
    let elem_bytes = 16usize;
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
    ihdr.extend_from_slice(&[8, 6, 0, 0, 0]);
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

/// Binary pack format ("NXJC" v1) loaded at runtime from romfs:/joycon_pack.bin:
/// Header: u32 magic = 0x434A584E ("NXJC"), u32 count
/// Entries[count]:
///   u64 hash (FNV-1a of detiled linear mip-0 BC3 bytes of original PS4 texture)
///   u16 width, u16 height
///   u32 offset, u32 comp_size, u32 raw_size
/// Payload: raw LZ4-block compressed linear BC3 textures
pub fn build_joycon_pack(dump_dir: &Path, out_pack: &Path, preview_dir: &Path) -> Result<()> {
    fs::create_dir_all(preview_dir)?;
    if let Some(p) = out_pack.parent() {
        fs::create_dir_all(p)?;
    }

    // Generate preview composite (dark desert backdrop + glow + silhouette + lines + A-button amber highlight)
    let glow = render_joycon_glow();
    let sil = render_joycon_silhouette();
    let lines = render_joycon_lines();
    let hi_cross = render_highlight("cross");

    let mut preview = Canvas::new(360, 224);
    for p in &mut preview.px {
        *p = [0.16, 0.14, 0.12, 1.0];
    }
    preview.composite_over(&glow);
    preview.composite_over(&sil);
    preview.composite_over(&hi_cross);
    preview.composite_over(&lines);
    write_png(&preview_dir.join("joycon_preview.png"), 360, 224, &preview.to_rgba8())?;

    let dpad_nx = render_hud_dpad_nx();
    write_png(&preview_dir.join("dpad_nx_preview.png"), 68, 68, &dpad_nx.to_rgba8())?;

    // Collect all 21 replacement textures matched by original PS4 texture's linear mip-0 FNV-1a hash
    let layers: Vec<(&str, &str, usize, usize, Canvas)> = vec![
        ("a00_gui_hud_general_dpad_ps4_alpha_dif.ddsc", "hud_dpad", 68, 68, dpad_nx),
        ("a00_gui_streamed_flow_tutorial_ps4_controller_alpha_dif.ddsc", "controller", 360, 224, sil),
        ("a00_gui_streamed_flow_tutorial_ps4_lines_alpha_dif.ddsc", "lines", 360, 224, lines),
        ("a00_gui_streamed_flow_tutorial_ps4_glow_alpha_dif.ddsc", "glow", 360, 224, glow),
        ("a00_gui_streamed_flow_tutorial_ps4_cross_alpha_dif.ddsc", "cross->A", 360, 224, hi_cross),
        ("a00_gui_streamed_flow_tutorial_ps4_circle_alpha_dif.ddsc", "circle->B", 360, 224, render_highlight("circle")),
        ("a00_gui_streamed_flow_tutorial_ps4_triangle_alpha_dif.ddsc", "triangle->X", 360, 224, render_highlight("triangle")),
        ("a00_gui_streamed_flow_tutorial_ps4_square_alpha_dif.ddsc", "square->Y", 360, 224, render_highlight("square")),
        ("a00_gui_streamed_flow_tutorial_ps4_l1_alpha_dif.ddsc", "l1->L", 360, 224, render_highlight("l1")),
        ("a00_gui_streamed_flow_tutorial_ps4_r1_alpha_dif.ddsc", "r1->R", 360, 224, render_highlight("r1")),
        ("a00_gui_streamed_flow_tutorial_ps4_l2_alpha_dif.ddsc", "l2->ZL", 360, 224, render_highlight("l2")),
        ("a00_gui_streamed_flow_tutorial_ps4_r2_alpha_dif.ddsc", "r2->ZR", 360, 224, render_highlight("r2")),
        ("a00_gui_streamed_flow_tutorial_ps4_lstick_alpha_dif.ddsc", "lstick", 360, 224, render_highlight("lstick")),
        ("a00_gui_streamed_flow_tutorial_ps4_rstick_alpha_dif.ddsc", "rstick", 360, 224, render_highlight("rstick")),
        ("a00_gui_streamed_flow_tutorial_ps4_dpad_up_alpha_dif.ddsc", "dpad_up", 360, 224, render_highlight("dpad_up")),
        ("a00_gui_streamed_flow_tutorial_ps4_dpad_down_alpha_dif.ddsc", "dpad_down", 360, 224, render_highlight("dpad_down")),
        ("a00_gui_streamed_flow_tutorial_ps4_dpad_left_alpha_dif.ddsc", "dpad_left", 360, 224, render_highlight("dpad_left")),
        ("a00_gui_streamed_flow_tutorial_ps4_dpad_right_alpha_dif.ddsc", "dpad_right", 360, 224, render_highlight("dpad_right")),
        ("a00_gui_streamed_flow_tutorial_ps4_option_alpha_dif.ddsc", "option->+", 360, 224, render_highlight("option")),
        ("a00_gui_streamed_flow_tutorial_ps4_touchpad_alpha_dif.ddsc", "touchpad->-", 360, 224, render_highlight("touchpad")),
        ("a00_gui_streamed_flow_tutorial_ps4_share_alpha_dif.ddsc", "share->Cap", 360, 224, render_highlight("share")),
        ("a00_gui_streamed_flow_tutorial_ps4_home_alpha_dif.ddsc", "home", 360, 224, render_highlight("home")),
    ];

    struct PackRec {
        hash: u64,
        w: u16,
        h: u16,
        comp: Vec<u8>,
        raw_len: u32,
        label: &'static str,
    }
    let mut recs: Vec<PackRec> = Vec::with_capacity(layers.len());

    for (fname, label, w, h, canvas) in layers {
        let p = dump_dir.join(fname);
        let ddsx = fs::read(&p).with_context(|| format!("missing dumped DDSX {}", p.display()))?;
        let orig_lin = detile_micro_thin_bc3(&ddsx[128..], w, h);
        let orig_hash = fnv1a_u64(&orig_lin);

        let rgba = canvas.to_rgba8();
        let bc3 = encode_bc3(w, h, &rgba);
        assert_eq!(bc3.len(), orig_lin.len());
        let comp = lz4_flex::block::compress(&bc3);
        recs.push(PackRec {
            hash: orig_hash,
            w: w as u16,
            h: h as u16,
            comp,
            raw_len: bc3.len() as u32,
            label,
        });
    }

    let count = recs.len() as u32;
    let header_size = 8 + (recs.len() * 24);
    let mut out = Vec::new();
    out.extend_from_slice(&0x434A_584Eu32.to_le_bytes()); // "NXJC"
    out.extend_from_slice(&count.to_le_bytes());
    let mut cur_off = header_size as u32;
    for r in &recs {
        out.extend_from_slice(&r.hash.to_le_bytes());
        out.extend_from_slice(&r.w.to_le_bytes());
        out.extend_from_slice(&r.h.to_le_bytes());
        out.extend_from_slice(&cur_off.to_le_bytes());
        out.extend_from_slice(&(r.comp.len() as u32).to_le_bytes());
        out.extend_from_slice(&r.raw_len.to_le_bytes());
        cur_off += r.comp.len() as u32;
    }
    for r in &recs {
        out.extend_from_slice(&r.comp);
    }
    fs::write(out_pack, &out)?;

    println!("Wrote {} ({} entries, {} bytes = {:.1} KB):", out_pack.display(), recs.len(), out.len(), out.len() as f64 / 1024.0);
    for r in &recs {
        println!("  {:#018x}ull  {:3}x{:3}  {:5}B -> {:4}B  // {}", r.hash, r.w, r.h, r.raw_len, r.comp.len(), r.label);
    }
    Ok(())
}
