use anyhow::{bail, Result};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::fs;
use std::hash::{Hash, Hasher};
use std::path::Path;

const RZ: u16 = 255;
const PRED: u16 = 256;
const CC: u16 = 264;
const ALL_BARRIERS: u32 = 63;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Kind {
    Alu,
    Slow,
    Tex,
    Load,
    Store,
    Control,
    Nop,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum CtrlKind {
    Bra,
    Ssy,
    Exit,
    Kil,
    Sync,
}

#[derive(Clone, Debug)]
struct Info {
    reads: BTreeSet<u16>,
    writes: BTreeSet<u16>,
    kind: Kind,
    partial: bool,
    guard: u8,
}

const FLOAT_MUL: &[(u16, u16, u32)] = &[
    (0xFFF8, 0x5C68, 44),
    (0xFFF8, 0x4C68, 44),
    (0xFEF8, 0x3868, 44),
    (0xFF00, 0x1E00, 53),
    (0xFF80, 0x5980, 53),
    (0xFF80, 0x4980, 53),
    (0xFF80, 0x5180, 53),
    (0xFE80, 0x3280, 53),
    (0xFC00, 0x0C00, 53),
];

const ISA_TABLE: &[(u16, u16, Kind, &str)] = &[
    (0xFFF0, 0x0100, Kind::Alu, "d"),
    (0xFC00, 0x0400, Kind::Alu, "dakX"),
    (0xFC00, 0x0800, Kind::Alu, "dak"),
    (0xFC00, 0x0C00, Kind::Alu, "daDk"),
    (0xFF00, 0x1E00, Kind::Alu, "dak"),
    (0xFF00, 0x1F00, Kind::Slow, "da"),
    (0xFE00, 0x3000, Kind::Alu, "dapn"),
    (0xFE80, 0x3280, Kind::Alu, "dacn"),
    (0xFEC0, 0x3600, Kind::Alu, "dacn"),
    (0xFEF0, 0x3640, Kind::Alu, "dac"),
    (0xFEF0, 0x3650, Kind::Alu, "dapnx"),
    (0xFEF0, 0x3660, Kind::Alu, "aqx"),
    (0xFEF0, 0x36B0, Kind::Alu, "aq"),
    (0xFEF8, 0x36F0, Kind::Alu, "dacn"),
    (0xFEF8, 0x3800, Kind::Alu, "dan"),
    (0xFEF8, 0x3810, Kind::Alu, "danx"),
    (0xFEF8, 0x3818, Kind::Alu, "dan"),
    (0xFEF8, 0x3820, Kind::Alu, "dapn"),
    (0xFEF8, 0x3828, Kind::Alu, "danx"),
    (0xFEF8, 0x3840, Kind::Alu, "dalnx"),
    (0xFEF8, 0x3848, Kind::Alu, "danx"),
    (0xFEF8, 0x3858, Kind::Alu, "dan"),
    (0xFEF8, 0x3860, Kind::Alu, "dapn"),
    (0xFEF8, 0x3868, Kind::Alu, "dan"),
    (0xFF00, 0x4800, Kind::Alu, "dapn"),
    (0xFF80, 0x4980, Kind::Alu, "dacn"),
    (0xFFF0, 0x4B50, Kind::Alu, "dapnx"),
    (0xFFF0, 0x4B60, Kind::Alu, "aqx"),
    (0xFFF0, 0x4BB0, Kind::Alu, "aq"),
    (0xFFF8, 0x4C10, Kind::Alu, "danx"),
    (0xFFF8, 0x4C20, Kind::Alu, "dapn"),
    (0xFFF8, 0x4C40, Kind::Alu, "dalnx"),
    (0xFFF8, 0x4C58, Kind::Alu, "dan"),
    (0xFFF8, 0x4C60, Kind::Alu, "dapn"),
    (0xFFF8, 0x4C68, Kind::Alu, "dan"),
    (0xFFF8, 0x4C98, Kind::Alu, "d"),
    (0xFE00, 0x4E00, Kind::Alu, "dacn"),
    (0xFFF8, 0x5080, Kind::Slow, "da"),
    (0xFFF8, 0x50F8, Kind::Alu, "dabn"),
    (0xFF80, 0x5180, Kind::Alu, "dacn"),
    (0xFF00, 0x5800, Kind::Alu, "dabpn"),
    (0xFF80, 0x5980, Kind::Alu, "dabcn"),
    (0xFF80, 0x5A00, Kind::Slow, "dabcn"),
    (0xFFC0, 0x5B00, Kind::Alu, "dabcn"),
    (0xFFF0, 0x5B40, Kind::Alu, "dabc"),
    (0xFFF0, 0x5B50, Kind::Alu, "dabpnx"),
    (0xFFF0, 0x5B60, Kind::Alu, "abqx"),
    (0xFFF0, 0x5BB0, Kind::Alu, "abq"),
    (0xFFF8, 0x5C10, Kind::Alu, "dabnx"),
    (0xFFF8, 0x5C18, Kind::Alu, "dabn"),
    (0xFFF8, 0x5C20, Kind::Alu, "dabpn"),
    (0xFFF8, 0x5C28, Kind::Alu, "dabnx"),
    (0xFFF8, 0x5C40, Kind::Alu, "dablnx"),
    (0xFFF8, 0x5C48, Kind::Alu, "dabnx"),
    (0xFFF8, 0x5C58, Kind::Alu, "dabn"),
    (0xFFF8, 0x5C60, Kind::Alu, "dabpn"),
    (0xFFF8, 0x5C68, Kind::Alu, "dabn"),
    (0xFFF8, 0x5C90, Kind::Alu, "db"),
    (0xFFF8, 0x5C98, Kind::Alu, "db"),
    (0xFFF8, 0x5CA8, Kind::Slow, "dbn"),
    (0xFFF8, 0x5CB0, Kind::Slow, "dbn"),
    (0xFFF8, 0x5CB8, Kind::Slow, "dbn"),
    (0xFC38, 0xC038, Kind::Tex, "T"),
    (0xFC38, 0xC838, Kind::Tex, "T"),
    (0xFF38, 0xDE38, Kind::Tex, "T"),
    (0xF600, 0xD000, Kind::Tex, "S"),
    (0xF600, 0xD200, Kind::Tex, "S"),
    (0xFF40, 0xDF00, Kind::Tex, "S"),
    (0xFFF8, 0xDF48, Kind::Tex, "T"),
    (0xFF00, 0xE000, Kind::Slow, "dabc"),
    (0xFFF8, 0xEED0, Kind::Load, "G"),
    (0xFFF8, 0xEF90, Kind::Slow, "L"),
    (0xFFF8, 0xEFD8, Kind::Slow, "A"),
    (0xFFF8, 0xEFF0, Kind::Store, "B"),
    (0xFFF8, 0xEF10, Kind::Slow, "daQl"),
    (0xFFF8, 0xF0C8, Kind::Slow, "d"),
    (0xFFF8, 0x50B0, Kind::Nop, ""),
];

fn ctrl_kind(op: u64) -> Option<CtrlKind> {
    match ((op >> 48) as u16) & 0xFFF8 {
        0xE240 => Some(CtrlKind::Bra),
        0xE290 | 0xE2A0 => Some(CtrlKind::Ssy),
        0xE300 => Some(CtrlKind::Exit),
        0xE330 => Some(CtrlKind::Kil),
        0xE340 | 0xF0F8 => Some(CtrlKind::Sync),
        _ => None,
    }
}

fn add_run(set: &mut BTreeSet<u16>, r: u16, n: u16) {
    if r == RZ {
        return;
    }
    let end = (r + n).min(RZ);
    for x in r..end {
        set.insert(x);
    }
}

fn isa_info(op: u64) -> Option<Info> {
    let top = (op >> 48) as u16;
    let guard = ((op >> 16) & 15) as u8;
    let pred_id = ((op >> 16) & 7) as u16;
    if (top >> 8) == 0xE2 || (top >> 8) == 0xE3 || (top >> 3) == (0xF0F8 >> 3) {
        let mut reads = BTreeSet::new();
        if pred_id != 7 {
            reads.insert(PRED + pred_id);
        }
        return Some(Info {
            reads,
            writes: BTreeSet::new(),
            kind: Kind::Control,
            partial: pred_id != 7,
            guard,
        });
    }
    let mut matched = None;
    for &(mask, value, kind, ops) in ISA_TABLE {
        if (top & mask) == value {
            matched = Some((value, kind, ops));
            break;
        }
    }
    let (value, kind, ops) = matched?;
    let d = (op & 255) as u16;
    let a = ((op >> 8) & 255) as u16;
    let b = ((op >> 20) & 255) as u16;
    let c = ((op >> 39) & 255) as u16;
    let size: u16 = match (op >> 48) & 7 {
        4 => 1,
        5 => 2,
        6 => 4,
        _ => 1,
    };
    let mut reads = BTreeSet::new();
    let mut writes = BTreeSet::new();
    for ch in ops.bytes() {
        match ch {
            b'd' => add_run(&mut writes, d, 1),
            b'D' => add_run(&mut reads, d, 1),
            b'a' => add_run(&mut reads, a, 1),
            b'b' => add_run(&mut reads, b, 1),
            b'c' => add_run(&mut reads, c, 1),
            b'Q' => {
                if (op >> 28) & 1 == 0 {
                    add_run(&mut reads, b, 1);
                }
                if (op >> 29) & 1 == 0 {
                    add_run(&mut reads, c, 1);
                }
            }
            b'p' => {
                reads.insert(PRED + (((op >> 39) & 7) as u16));
            }
            b'q' => {
                reads.insert(PRED + (((op >> 39) & 7) as u16));
                writes.insert(PRED + ((op & 7) as u16));
                writes.insert(PRED + (((op >> 3) & 7) as u16));
            }
            b'l' => {
                writes.insert(PRED + (((op >> 48) & 7) as u16));
            }
            b'n' => {
                if (op >> 47) & 1 != 0 {
                    writes.insert(CC);
                }
            }
            b'k' => {
                if (op >> 52) & 1 != 0 {
                    writes.insert(CC);
                }
            }
            b'x' => {
                if (op >> 43) & 1 != 0 {
                    reads.insert(CC);
                }
            }
            b'X' => {
                if (op >> 57) & 1 != 0 {
                    reads.insert(CC);
                }
            }
            b'T' => {
                let cnt = (((op >> 31) & 15) as u32).count_ones().max(1) as u16;
                add_run(&mut writes, d, cnt);
                add_run(&mut reads, a, 4);
                add_run(&mut reads, b, 4);
            }
            b'S' => {
                let texs = value != 0xDF00;
                let second = ((op >> 28) & 255) as u16;
                let form = (op >> 50) & 7;
                let narrow = texs && ((op >> 53) & 15) < 3;
                add_run(&mut writes, d, if texs && second == RZ && form < 4 { 1 } else { 2 });
                add_run(&mut writes, second, if texs && form < 4 { 1 } else { 2 });
                add_run(&mut reads, a, if narrow { 1 } else { 2 });
                add_run(&mut reads, b, if narrow { 1 } else { 2 });
            }
            b'G' => {
                add_run(&mut writes, d, size);
                add_run(&mut reads, a, if (op >> 45) & 1 != 0 { 2 } else { 1 });
            }
            b'L' => {
                add_run(&mut writes, d, size);
                add_run(&mut reads, a, 1);
            }
            b'A' => {
                add_run(&mut writes, d, (((op >> 47) & 3) + 1) as u16);
                add_run(&mut reads, a, 1);
                add_run(&mut reads, c, 1);
            }
            b'B' => {
                add_run(&mut reads, d, (((op >> 47) & 3) + 1) as u16);
                add_run(&mut reads, a, 1);
                add_run(&mut reads, c, 1);
            }
            _ => {}
        }
    }
    if pred_id != 7 {
        reads.insert(PRED + pred_id);
    }
    reads.remove(&(PRED + 7));
    writes.remove(&(PRED + 7));
    Some(Info {
        reads,
        writes,
        kind,
        partial: pred_id != 7,
        guard,
    })
}

fn overwrites(first: u64, second: u64) -> bool {
    let top = (second >> 48) as u16;
    if matches!(top >> 8, 0xE2 | 0xE3 | 0xF0) || (top >> 4) == 0x50B {
        return false;
    }
    let dst = (second & 255) as u16;
    let span = if (top >> 10) == 0x30 || (top >> 9) == 0x6F { 4 } else { 2 };
    let mut written = BTreeSet::new();
    for r in dst..(dst + span) {
        if r != 255 && r != 256 {
            written.insert(r);
        }
    }
    if (top >> 12) == 0xD {
        let s = ((second >> 28) & 255) as u16;
        for r in s..(s + 2) {
            if r != 255 && r != 256 {
                written.insert(r);
            }
        }
    }
    for sh in [0u32, 8, 20, 39] {
        let r = ((first >> sh) & 255) as u16;
        if r != 255 && written.contains(&r) {
            return true;
        }
    }
    false
}

#[derive(Clone, Copy)]
struct Plan {
    alu: i32,
    slow: i32,
    tex: i32,
    load: i32,
    store: i32,
}

const ORDER_PLAN: Plan = Plan {
    alu: 4,
    slow: 10,
    tex: 100,
    load: 80,
    store: 1,
};

impl Plan {
    fn cost(self, kind: Kind) -> i32 {
        match kind {
            Kind::Alu => self.alu,
            Kind::Slow => self.slow,
            Kind::Tex => self.tex,
            Kind::Load => self.load,
            Kind::Store => self.store,
            _ => 0,
        }
    }
}

fn ins_address(i: usize) -> i64 {
    (i as i64 / 3) * 32 + 8 + (i as i64 % 3) * 8
}

fn jump_target(i: usize, op: u64) -> usize {
    let raw = ((op >> 20) & 0xFFFFFF) as i64;
    let offset = if (raw >> 23) != 0 { raw - (1 << 24) } else { raw };
    let at = ins_address(i) + 8 + offset;
    if at < 0 {
        return usize::MAX;
    }
    ((at / 32) * 3 + ((at % 32) - 8).max(0) / 8) as usize
}

fn ready_after(r: u16) -> i32 {
    if r >= PRED && r < CC { 13 } else { 6 }
}

fn apart(a: &Info, b: &Info) -> bool {
    a.partial && (a.guard ^ 8) == b.guard
}

fn intersects(a: &BTreeSet<u16>, b: &BTreeSet<u16>) -> bool {
    a.iter().any(|x| b.contains(x))
}

fn nobody_info() -> Info {
    Info {
        reads: BTreeSet::new(),
        writes: BTreeSet::new(),
        kind: Kind::Alu,
        partial: false,
        guard: 7,
    }
}

struct BarrierEntry {
    written: BTreeSet<u16>,
    read: BTreeSet<u16>,
    since: i32,
    expected: i32,
}

struct SchedState {
    t: i32,
    ready: HashMap<u16, (i32, Info)>,
    barrier: BTreeMap<u8, BarrierEntry>,
}

impl SchedState {
    fn new() -> Self {
        Self {
            t: 0,
            ready: HashMap::new(),
            barrier: BTreeMap::new(),
        }
    }

    fn needs(&self, ins: &Info) -> (i32, u32) {
        let mut t = self.t;
        let mut wait = 0u32;
        for &r in &ins.reads {
            if let Some((cyc, src)) = self.ready.get(&r) {
                if !apart(ins, src) {
                    t = t.max(*cyc);
                }
            }
        }
        for &r in &ins.writes {
            if let Some((late, _)) = self.ready.get(&r) {
                t = t.max(if ins.kind != Kind::Alu {
                    *late
                } else {
                    *late - ready_after(r) + 1
                });
            }
        }
        for (&b, entry) in &self.barrier {
            let hit_w = intersects(&entry.written, &ins.reads) || intersects(&entry.written, &ins.writes);
            let hit_r = intersects(&entry.read, &ins.writes);
            if hit_w || hit_r {
                wait |= 1u32 << b;
                t = t.max(entry.since + 2);
            }
        }
        (t, wait)
    }

    fn done(&mut self, wait: u32) {
        for b in 0..6u8 {
            if (wait >> b) & 1 != 0 {
                self.barrier.remove(&b);
            }
        }
    }
}

fn dependences(block: &[Info]) -> Vec<BTreeSet<usize>> {
    let mut before = vec![BTreeSet::new(); block.len()];
    let mut writers: HashMap<u16, Vec<usize>> = HashMap::new();
    let mut readers: HashMap<u16, Vec<usize>> = HashMap::new();
    let mut store: Option<usize> = None;

    for (i, ins) in block.iter().enumerate() {
        let add = |j: usize, before: &mut [BTreeSet<usize>]| {
            let guard_reg = PRED + ((ins.guard & 7) as u16);
            let is_apart = apart(ins, &block[j]) && !block[j..i].iter().any(|x| x.writes.contains(&guard_reg));
            if !is_apart {
                before[i].insert(j);
            }
        };
        for &r in &ins.reads {
            if let Some(ws) = writers.get(&r) {
                for &j in ws {
                    add(j, &mut before);
                }
            }
        }
        for &r in &ins.writes {
            if let Some(ws) = writers.get(&r) {
                for &j in ws {
                    before[i].insert(j);
                }
            }
            if let Some(rs) = readers.get(&r) {
                for &j in rs {
                    add(j, &mut before);
                }
            }
        }
        if ins.kind == Kind::Store {
            if let Some(s) = store {
                before[i].insert(s);
            }
            store = Some(i);
        }
        for &r in &ins.writes {
            if ins.partial {
                writers.entry(r).or_default().push(i);
            } else {
                writers.insert(r, vec![i]);
                readers.insert(r, Vec::new());
            }
        }
        for &r in &ins.reads {
            let i_in_writers = writers.get(&r).map_or(false, |v| v.contains(&i));
            if !i_in_writers || ins.partial {
                readers.entry(r).or_default().push(i);
            }
        }
    }
    before
}

fn order_block(block: &[Info], plan: Plan) -> Vec<usize> {
    let n = block.len();
    let before = dependences(block);
    let mut after = vec![Vec::new(); n];
    for (i, deps) in before.iter().enumerate() {
        for &j in deps {
            after[j].push(i);
        }
    }
    let mut length = vec![0i32; n];
    for i in (0..n).rev() {
        let best_after = after[i].iter().map(|&j| length[j]).max().unwrap_or(0);
        length[i] = plan.cost(block[i].kind) + best_after;
    }
    let mut left: Vec<usize> = before.iter().map(|s| s.len()).collect();
    let mut start = vec![0i32; n];
    let mut open: Vec<usize> = (0..n).filter(|&i| left[i] == 0).collect();
    let mut out = Vec::with_capacity(n);
    let mut t = 0i32;
    let mut busy: Vec<i32> = Vec::new();

    while !open.is_empty() {
        busy.retain(|&b| b > t);
        let full = if busy.len() >= 6 {
            *busy.iter().min().unwrap()
        } else {
            0
        };
        let when = |i: usize| -> i32 {
            t.max(start[i])
                .max(if block[i].kind != Kind::Alu { full } else { 0 })
        };
        let first = open.iter().map(|&i| when(i)).min().unwrap();
        let best_idx = *open
            .iter()
            .filter(|&&i| when(i) == first)
            .min_by_key(|&&i| (-length[i], i))
            .unwrap();
        let pos = open.iter().position(|&x| x == best_idx).unwrap();
        open.swap_remove(pos);
        out.push(best_idx);
        if block[best_idx].kind != Kind::Alu {
            if busy.len() >= 6 {
                let min_pos = busy
                    .iter()
                    .enumerate()
                    .min_by_key(|&(_, v)| *v)
                    .unwrap()
                    .0;
                busy.remove(min_pos);
            }
            busy.push(first + ORDER_PLAN.cost(block[best_idx].kind));
        }
        t = first + 1;
        for &j in &after[best_idx] {
            let writes_hit = intersects(&block[best_idx].writes, &block[j].reads)
                || intersects(&block[best_idx].writes, &block[j].writes);
            let step = if writes_hit {
                ORDER_PLAN.cost(block[best_idx].kind)
            } else {
                1
            };
            start[j] = start[j].max(first + step);
            left[j] -= 1;
            if left[j] == 0 {
                open.push(j);
            }
        }
    }
    out
}

fn parse_program(ops: &[u64]) -> Option<Vec<Info>> {
    let last_exit = ops.iter().rposition(|&op| (op >> 52) == 0xE30)?;
    let mut out = Vec::with_capacity(last_exit + 1);
    for &op in &ops[..=last_exit] {
        let ins = isa_info(op)?;
        if ins.kind == Kind::Nop || (ins.kind == Kind::Control && ctrl_kind(op).is_none()) {
            return None;
        }
        out.push(ins);
    }
    Some(out)
}

fn schedule(ops: &[u64], plan: Option<Plan>) -> Option<(Vec<u64>, Vec<u32>)> {
    let code = parse_program(ops)?;
    let n = code.len();
    let kinds: Vec<Option<CtrlKind>> = (0..n)
        .map(|i| {
            if code[i].kind == Kind::Control {
                ctrl_kind(ops[i])
            } else {
                None
            }
        })
        .collect();
    let mut labels = HashSet::new();
    for i in 0..n {
        if matches!(kinds[i], Some(CtrlKind::Bra | CtrlKind::Ssy)) {
            labels.insert(jump_target(i, ops[i]));
        }
    }
    let mut new_ops = ops.to_vec();
    let mut bits = vec![0u32; n];
    let mut state = SchedState::new();
    let mut jumps: HashMap<Option<usize>, Vec<Vec<(u16, i32)>>> = HashMap::new();
    let mut last_t = 0i32;

    let mut issue = |k: usize, ins: &Info, later: &[Info], state: &mut SchedState, bits: &mut [u32]| -> Option<()> {
        let (mut t, mut wait) = state.needs(ins);
        if labels.contains(&k) || k == 0 {
            wait = ALL_BARRIERS;
            for b in state.barrier.values() {
                t = t.max(b.since + 2);
            }
        }
        let mut write: u8 = 7;
        let mut read: u8 = 7;
        if ins.kind == Kind::Control {
            if kinds[k] == Some(CtrlKind::Exit) {
                wait = ALL_BARRIERS;
                for (cyc, _) in state.ready.values() {
                    t = t.max(*cyc);
                }
                for b in state.barrier.values() {
                    t = t.max(b.since + 2);
                }
            }
        } else if ins.kind != Kind::Alu {
            state.done(wait);
            let mut free: Vec<u8> = (0..6u8).filter(|b| !state.barrier.contains_key(b)).collect();
            if free.is_empty() {
                let (&best_b, entry) = state
                    .barrier
                    .iter()
                    .min_by_key(|&(_, e)| e.expected)
                    .unwrap();
                wait |= 1u32 << best_b;
                t = t.max(entry.since + 2);
                free.push(best_b);
            }
            let reads: BTreeSet<u16> = ins.reads.iter().copied().filter(|&r| r < PRED).collect();
            if !ins.writes.is_empty() {
                write = free.remove(0);
            }
            if ins.kind == Kind::Store {
                read = free.remove(0);
            } else if free.len() > 1 {
                for x in later {
                    if intersects(&ins.writes, &x.reads) || intersects(&ins.writes, &x.writes) {
                        break;
                    }
                    if intersects(&x.writes, &reads) {
                        read = free.remove(0);
                        break;
                    }
                }
            }
        }
        state.done(wait);
        if k > 0 {
            let delta = t - last_t;
            if delta < 0 || delta >= 16 {
                return None;
            }
            bits[k - 1] |= delta as u32;
        }
        last_t = t;
        let reads_gpr: BTreeSet<u16> = ins.reads.iter().copied().filter(|&r| r < PRED).collect();
        if write != 7 {
            state.barrier.insert(
                write,
                BarrierEntry {
                    written: ins.writes.clone(),
                    read: if read != 7 { BTreeSet::new() } else { reads_gpr.clone() },
                    since: t,
                    expected: t + ORDER_PLAN.cost(ins.kind),
                },
            );
        }
        if read != 7 {
            state.barrier.insert(
                read,
                BarrierEntry {
                    written: BTreeSet::new(),
                    read: reads_gpr,
                    since: t,
                    expected: t + 10,
                },
            );
        }
        for &r in &ins.writes {
            if ins.kind != Kind::Alu {
                state.ready.remove(&r);
            } else {
                state.ready.insert(r, (t + ready_after(r), ins.clone()));
            }
        }
        bits[k] = ((write as u32) << 5) | ((read as u32) << 8) | (wait << 11);
        state.t = t + if ins.kind == Kind::Control { 13 } else { 1 };
        Some(())
    };

    let mut i = 0usize;
    while i < n {
        if labels.contains(&i) {
            for key in [Some(i), None] {
                if let Some(list) = jumps.get(&key) {
                    for ready_list in list {
                        for &(r, cycles) in ready_list {
                            let target_t = state.t + cycles;
                            let cur = state.ready.get(&r).map_or(0, |x| x.0);
                            if target_t > cur {
                                state.ready.insert(r, (target_t, nobody_info()));
                            }
                        }
                    }
                }
            }
        }
        if let Some(ck) = kinds[i] {
            issue(i, &code[i], &[], &mut state, &mut bits)?;
            if matches!(ck, CtrlKind::Bra | CtrlKind::Sync) {
                let on_way: Vec<(u16, i32)> = state
                    .ready
                    .iter()
                    .filter(|(_, (at, _))| *at > state.t)
                    .map(|(&r, (at, _))| (r, at - state.t))
                    .collect();
                if ck == CtrlKind::Bra && jump_target(i, ops[i]) <= i {
                    for (at, _) in state.ready.values() {
                        state.t = state.t.max(*at);
                    }
                } else {
                    let key = if ck == CtrlKind::Bra {
                        Some(jump_target(i, ops[i]))
                    } else {
                        None
                    };
                    jumps.entry(key).or_default().push(on_way);
                }
            }
            i += 1;
            continue;
        }
        let mut end = i + 1;
        while end < n && kinds[end].is_none() && !labels.contains(&end) {
            end += 1;
        }
        let block = &code[i..end];
        let chosen: Vec<usize> = match plan {
            Some(p) => order_block(block, p),
            None => (0..block.len()).collect(),
        };
        let ordered_block: Vec<Info> = chosen.iter().map(|&j| block[j].clone()).collect();
        for (k, &j) in chosen.iter().enumerate() {
            new_ops[i + k] = ops[i + j];
        }
        for (k, ins) in ordered_block.iter().enumerate() {
            issue(i + k, ins, &ordered_block[k + 1..], &mut state, &mut bits)?;
        }
        i = end;
    }
    bits[n - 1] |= 15;
    Some((new_ops, bits))
}

fn eval_cycles(ops: &[u64], bits: &[u32]) -> i32 {
    let mut t = 0i32;
    let mut done: [i32; 6] = [0; 6];
    for (&op, &s) in ops.iter().zip(bits.iter()) {
        let kind = isa_info(op).unwrap().kind;
        for b in 0..6 {
            if (s >> (11 + b)) & 1 != 0 {
                t = t.max(done[b]);
            }
        }
        let w = ((s >> 5) & 7) as usize;
        if w != 7 {
            done[w] = t + ORDER_PLAN.cost(kind);
        }
        let r = ((s >> 8) & 7) as usize;
        if r != 7 {
            done[r] = t + 10;
        }
        t += (s & 15) as i32;
    }
    t
}

#[derive(Clone, PartialEq, Eq)]
enum SymVal {
    Atom(u64),
    Partial(u64, Box<SymVal>, u8, Box<SymVal>),
}

fn hash_u64<T: Hash>(v: &T) -> u64 {
    let mut h = std::collections::hash_map::DefaultHasher::new();
    v.hash(&mut h);
    h.finish()
}

fn sym_hash(v: &SymVal) -> u64 {
    match v {
        SymVal::Atom(x) => hash_u64(&(0u8, *x)),
        SymVal::Partial(k, prev, g, cond) => hash_u64(&(1u8, *k, sym_hash(prev), *g, sym_hash(cond))),
    }
}

fn verify_schedule(ops: &[u64], new_ops: &[u64], bits: &[u32]) -> std::result::Result<(), &'static str> {
    let code = parse_program(ops).ok_or("bad orig")?;
    let code2 = parse_program(new_ops).ok_or("bad new")?;
    let n = code.len();
    let mut labels = HashSet::new();
    for i in 0..n {
        if matches!(ctrl_kind(ops[i]), Some(CtrlKind::Bra | CtrlKind::Ssy)) {
            labels.insert(jump_target(i, ops[i]));
        }
    }

    let eval_values = |ops_s: &[u64], code_s: &[Info]| -> Vec<(usize, u64, u64)> {
        let mut now: BTreeMap<u16, SymVal> = BTreeMap::new();
        let mut stored: u64 = 0;
        let mut out = Vec::new();
        let get_val = |now: &BTreeMap<u16, SymVal>, r: u16, ins: &Info| -> SymVal {
            let mut v = now.get(&r).cloned().unwrap_or(SymVal::Atom(r as u64));
            let guard_cond = now
                .get(&(PRED + ((ins.guard & 7) as u16)))
                .cloned()
                .unwrap_or(SymVal::Atom((PRED + ((ins.guard & 7) as u16)) as u64));
            while ins.partial {
                if let SymVal::Partial(_, ref prev, g, ref cond) = v {
                    if g == (ins.guard ^ 8) && **cond == guard_cond {
                        v = (**prev).clone();
                        continue;
                    }
                }
                break;
            }
            v
        };
        for (i, (&op, ins)) in ops_s[..n].iter().zip(code_s.iter()).enumerate() {
            if ins.kind == Kind::Control || labels.contains(&i) {
                let mut h = std::collections::hash_map::DefaultHasher::new();
                for (&r, val) in &now {
                    r.hash(&mut h);
                    sym_hash(val).hash(&mut h);
                }
                stored.hash(&mut h);
                out.push((i, h.finish(), if ins.kind == Kind::Control { op } else { 0 }));
                now.clear();
                stored = 0;
            }
            if ins.kind != Kind::Control {
                let mut h = std::collections::hash_map::DefaultHasher::new();
                op.hash(&mut h);
                for &r in &ins.reads {
                    sym_hash(&get_val(&now, r, ins)).hash(&mut h);
                }
                let key = h.finish();
                let cond = now
                    .get(&(PRED + ((ins.guard & 7) as u16)))
                    .cloned()
                    .unwrap_or(SymVal::Atom((PRED + ((ins.guard & 7) as u16)) as u64));
                for &r in &ins.writes {
                    let next_k = hash_u64(&(key, r));
                    let v = if ins.partial {
                        let prev = now.get(&r).cloned().unwrap_or(SymVal::Atom(r as u64));
                        SymVal::Partial(next_k, Box::new(prev), ins.guard, Box::new(cond.clone()))
                    } else {
                        SymVal::Atom(next_k)
                    };
                    now.insert(r, v);
                }
                if ins.kind == Kind::Store {
                    stored = hash_u64(&(key, stored));
                }
            }
        }
        out
    };

    if eval_values(ops, &code) != eval_values(new_ops, &code2) {
        return Err("value mismatch");
    }

    let mut t = 0i32;
    let mut fixed: HashMap<u16, (i32, Info)> = HashMap::new();
    let mut slow: BTreeMap<u8, (BTreeSet<u16>, BTreeSet<u16>, i32)> = BTreeMap::new();

    for (i, (ins, &s)) in code2.iter().zip(bits.iter()).enumerate() {
        let wait = (s >> 11) & ALL_BARRIERS;
        let to_clear: Vec<u8> = slow
            .keys()
            .copied()
            .filter(|&b| (wait >> b) & 1 != 0)
            .collect();
        for b in to_clear {
            let (w_set, r_set, since) = slow.remove(&b).unwrap();
            if !(t >= since + 2 || (w_set.is_empty() && r_set.is_empty())) {
                return Err("waits for inactive barrier");
            }
        }
        if labels.contains(&i) && wait != ALL_BARRIERS {
            return Err("jump target without full wait");
        }
        for (w_set, r_set, _) in slow.values() {
            if intersects(w_set, &ins.reads) || intersects(w_set, &ins.writes) || intersects(r_set, &ins.writes) {
                return Err("missing barrier wait");
            }
        }
        for &r in ins.reads.iter().chain(ins.writes.iter()) {
            if let Some((ft, src)) = fixed.get(&r) {
                if !(ins.partial && src.partial && (ins.guard ^ 8) == src.guard) {
                    let need = if ins.reads.contains(&r) || ins.kind != Kind::Alu {
                        ready_after(r)
                    } else {
                        1
                    };
                    if t < ft + need {
                        return Err("fixed latency hazard");
                    }
                }
            }
        }
        if ins.kind == Kind::Control && (s & 15) < 13 {
            return Err("short stall after control");
        }
        let w = ((s >> 5) & 7) as u8;
        let r_b = ((s >> 8) & 7) as u8;
        let needs_w = matches!(ins.kind, Kind::Slow | Kind::Tex | Kind::Load);
        if needs_w != (w != 7) || (ins.kind == Kind::Store && r_b == 7) {
            return Err("barrier flag mismatch");
        }
        for &r in &ins.writes {
            fixed.remove(&r);
            if w == 7 {
                fixed.insert(r, (t, ins.clone()));
            }
        }
        let guarded: BTreeSet<u16> = ins.reads.iter().copied().filter(|&r| r < PRED).collect();
        if w != 7 {
            if slow.contains_key(&w) {
                return Err("write barrier in use");
            }
            slow.insert(
                w,
                (
                    ins.writes.clone(),
                    if r_b != 7 { BTreeSet::new() } else { guarded.clone() },
                    t,
                ),
            );
        }
        if r_b != 7 {
            if slow.contains_key(&r_b) {
                return Err("read barrier in use");
            }
            slow.insert(r_b, (BTreeSet::new(), guarded, t));
        }
        t += (s & 15) as i32;
    }
    Ok(())
}

fn improve(ops: &[u64], bits: &[u32]) -> Option<(Vec<u64>, Vec<u32>, i32, i32)> {
    let n = parse_program(ops)?.len();
    let orig_cyc = eval_cycles(&ops[..n], &bits[..n]);
    let mut best: Option<(Vec<u64>, Vec<u32>)> = None;
    let mut least = orig_cyc;
    let plans = [
        Some(ORDER_PLAN),
        Some(Plan { tex: 40, load: 40, ..ORDER_PLAN }),
        Some(Plan { alu: 6, tex: 30, load: 30, ..ORDER_PLAN }),
        None,
    ];
    for plan in plans {
        if let Some((cand_ops, cand_bits)) = schedule(ops, plan) {
            let c = eval_cycles(&cand_ops[..n], &cand_bits);
            if c < least && verify_schedule(ops, &cand_ops, &cand_bits).is_ok() {
                best = Some((cand_ops, cand_bits));
                least = c;
            }
        }
    }
    best.map(|(o, b)| (o, b, orig_cyc, least))
}

#[derive(Default)]
pub struct FixStats {
    pub files: usize,
    pub modified: usize,
    pub dfdy_fixed: usize,
    pub fmz_patched: usize,
    pub barrier_raised: usize,
    pub dual_split: usize,
    pub scheduled: usize,
    pub cycles_before: i64,
    pub cycles_after: i64,
}

fn read_u32(d: &[u8], off: usize) -> u32 {
    u32::from_le_bytes(d[off..off + 4].try_into().unwrap())
}
fn read_u64(d: &[u8], off: usize) -> u64 {
    u64::from_le_bytes(d[off..off + 8].try_into().unwrap())
}
fn write_u64(d: &mut [u8], off: usize, v: u64) {
    d[off..off + 8].copy_from_slice(&v.to_le_bytes());
}

pub fn fix_dksh_bytes(data: &[u8], stats: &mut FixStats) -> Result<Vec<u8>> {
    if data.len() < 24 {
        bail!("DKSH too small");
    }
    let magic = read_u32(data, 0);
    let control = read_u32(data, 8) as usize;
    let code = read_u32(data, 12) as usize;
    let programs = read_u32(data, 16) as usize;
    let count = read_u32(data, 20);
    if magic != 0x48534B44 || count != 1 {
        bail!("expected DKSH with 1 program (magic={:#x}, count={})", magic, count);
    }
    let stage = read_u32(data, programs);
    let entry = read_u32(data, programs + 4) as usize;
    let table = read_u32(data, programs + 12) as usize;
    let table_size = read_u32(data, programs + 16) as usize;
    let end = control + if table_size != 0 { table } else { code };
    let mut pc = control + entry + if stage == 5 { 0 } else { 0x50 };
    if end > data.len() {
        bail!("DKSH truncated: end={} > len={}", end, data.len());
    }

    let mut d = data.to_vec();
    let mut ins: Vec<(usize, u32, u32, u64)> = Vec::new();
    while pc + 32 <= end {
        let word = read_u64(&d, pc);
        let ops = [
            read_u64(&d, pc + 8),
            read_u64(&d, pc + 16),
            read_u64(&d, pc + 24),
        ];
        for i in 0..3 {
            let mut op = ops[i];
            let s = ((word >> (21 * i)) & 0x1FFFFF) as u32;
            ins.push((pc, (21 * i) as u32, s, op));

            let at = (((op >> 20) & 0x3FFF) as usize) * 4;
            if (((op >> 48) as u16) & 0xFFF8) == 0x4C68
                && ((op >> 34) & 31) == 1
                && at + 4 <= table_size
                && data[control + table + at..control + table + at + 4] == [0, 0, 0, 0]
            {
                op = (op & !((0xFFFFu64 << 48) | (0x7FFFFu64 << 20)))
                    | ((((op >> 48) & 7) | 0x3868) << 48)
                    | (0x3F800u64 << 20);
                write_u64(&mut d, pc + 8 + 8 * i, op);
                stats.dfdy_fixed += 1;
            }
            for &(mask, value, bit) in FLOAT_MUL {
                if (((op >> 48) as u16) & mask) == value {
                    let patched = (op & !(3u64 << bit)) | (2u64 << bit);
                    if patched != op {
                        write_u64(&mut d, pc + 8 + 8 * i, patched);
                        stats.fmz_patched += 1;
                    }
                    break;
                }
            }
        }
        pc += 32;
    }

    // 1. Barrier active-distance >= 2 fix
    for k in 0..ins.len() {
        let (at, shift, s, _) = ins[k];
        let mut mask = 0u32;
        let wb = (s >> 5) & 7;
        let rb = (s >> 8) & 7;
        if wb != 7 {
            mask |= 1u32 << (11 + wb);
        }
        if rb != 7 {
            mask |= 1u32 << (11 + rb);
        }
        let mut distance = s & 15;
        let limit = (k + 4).min(ins.len());
        for m in (k + 1)..limit {
            if mask == 0 || distance >= 2 {
                break;
            }
            let n = ins[m].2;
            if (n & mask) != 0 {
                let word = read_u64(&d, at);
                write_u64(&mut d, at, (word & !(15u64 << shift)) | (2u64 << shift));
                stats.barrier_raised += 1;
                break;
            }
            distance += n & 15;
        }
    }

    // 2. Dual-issue hazard fix (stall 0 before barrier-touching or conflicting reg)
    for k in 0..ins.len().saturating_sub(1) {
        let (at, shift, s, a) = ins[k];
        let (_, _, n, b) = ins[k + 1];
        let barriers = ((n >> 11) & 63) != 0 || ((n >> 5) & 7) != 7 || ((n >> 8) & 7) != 7;
        if (s & 15) == 0 && a != 0 && b != 0 && (barriers || overwrites(a, b)) {
            let word = read_u64(&d, at);
            write_u64(&mut d, at, (word & !(31u64 << shift)) | (1u64 << shift));
            stats.dual_split += 1;
        }
    }

    // 3. Maxwell SASS instruction rescheduler (with independent equivalence + hazard verifier)
    let mut ops_vec = Vec::with_capacity(ins.len());
    let mut bits_vec = Vec::with_capacity(ins.len());
    for &(at, shift, _, _) in &ins {
        if shift == 0 {
            let w = read_u64(&d, at);
            for i in 0..3 {
                ops_vec.push(read_u64(&d, at + 8 + 8 * i));
                bits_vec.push(((w >> (21 * i)) & 0x1FFFFF) as u32);
            }
        }
    }
    if let Some((new_ops, new_bits, c_before, c_after)) = improve(&ops_vec, &bits_vec) {
        for (idx, &(at, shift, _, _)) in ins.iter().enumerate() {
            if idx < new_bits.len() {
                let word = read_u64(&d, at);
                let new_word = (word & !(0x1FFFFFu64 << shift)) | ((new_bits[idx] as u64) << shift);
                write_u64(&mut d, at, new_word);
                write_u64(&mut d, at + 8 + ((shift / 21) as usize) * 8, new_ops[idx]);
            }
        }
        stats.scheduled += 1;
        stats.cycles_before += c_before as i64;
        stats.cycles_after += c_after as i64;
    }

    Ok(d)
}

pub fn fix_dksh_dir(dir: &Path) -> Result<()> {
    let mut stats = FixStats::default();
    let mut entries: Vec<_> = fs::read_dir(dir)?
        .filter_map(|e| e.ok())
        .map(|e| e.path())
        .filter(|p| p.extension().and_then(|s| s.to_str()) == Some("dksh"))
        .collect();
    entries.sort();

    for path in entries {
        let data = fs::read(&path)?;
        stats.files += 1;
        match fix_dksh_bytes(&data, &mut stats) {
            Ok(out) => {
                if out != data {
                    fs::write(&path, &out)?;
                    stats.modified += 1;
                }
            }
            Err(e) => {
                eprintln!("WARN {}: {}", path.display(), e);
            }
        }
    }

    let pct = if stats.cycles_before > 0 {
        100.0 * (stats.cycles_before - stats.cycles_after) as f64 / stats.cycles_before as f64
    } else {
        0.0
    };
    println!(
        "fix-dksh: {} files ({} modified): dFdy={}, FMZ={}, barrier_raised={}, dual_split={}, scheduled={} ({} -> {} cycles, -{:.1}%)",
        stats.files,
        stats.modified,
        stats.dfdy_fixed,
        stats.fmz_patched,
        stats.barrier_raised,
        stats.dual_split,
        stats.scheduled,
        stats.cycles_before,
        stats.cycles_after,
        pct
    );
    Ok(())
}
