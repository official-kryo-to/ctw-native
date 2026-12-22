// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//! Reads the lookup tables from the supported ARM64 `libGame.so`; never executes it.
//! A port of `scripts/extract_tables.py`: the two must produce the same bytes (see `tests/parity.rs`).

use crate::elf::{Elf, Section, EM_AARCH64, PT_LOAD, SHT_DYNSYM, SHT_REL, SHT_RELA, SHT_SYMTAB};
use capstone::arch::arm64::{ArchMode, Arm64OperandType, Arm64Shift};
use capstone::arch::{ArchOperand, BuildsCapstone};
use capstone::{Capstone, Insn, RegId};
use std::collections::HashMap;

pub const BUILD_ID: &str = "a4c441f4943abbcc72e8270ec18248e4358a89e2";
const SP_BASE: i128 = 0x7000_0000_0000;
const X0_BASE: i128 = 0x6000_0000_0000;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TableError(pub String);

impl std::fmt::Display for TableError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for TableError {}

fn err<T>(message: impl Into<String>) -> Result<T, TableError> {
    Err(TableError(message.into()))
}

/// Register values tracked by the straight-line interpreter; `None` is "known to be unknown".
pub type Regs = HashMap<String, Option<i128>>;
pub type Stack = HashMap<i128, Option<i128>>;

const R_AARCH64_RELATIVE: u32 = 1027;

pub struct GameBinary<'a> {
    elf: Elf<'a>,
    symbols: HashMap<String, (u64, u64)>,
    names: HashMap<u64, String>,
    relocations: HashMap<u64, String>,
    /// Where relocated pointers point: a symbol plus its addend, or a RELATIVE addend.
    pointers: HashMap<u64, u64>,
    cs: Capstone,
}

impl<'a> GameBinary<'a> {
    pub fn new(data: &'a [u8]) -> Result<Self, TableError> {
        Self::open(data, true)
    }

    /// `check_build` off is for tests on synthetic binaries only: the fixed offsets are verified for one build.
    pub fn open(data: &'a [u8], check_build: bool) -> Result<Self, TableError> {
        let invalid = |_| TableError("Invalid ELF game binary.".into());
        let elf = Elf::parse(data).map_err(invalid)?;
        if elf.machine != EM_AARCH64 || !elf.little_endian {
            return err("Expected a little-endian ARM64 libGame.so.");
        }
        let dynsym = match elf.section_by_name(".dynsym") {
            Some(s) => s,
            None => return err("The game binary has no exported symbol table."),
        };
        // Same order as the Python dicts: a name keeps its first position and its last symbol.
        let mut order: Vec<String> = Vec::new();
        let mut symbols: HashMap<String, (u64, u64)> = HashMap::new();
        for s in elf.symbols(dynsym).map_err(invalid)? {
            if symbols.insert(s.name.clone(), (s.value, s.size)).is_none() {
                order.push(s.name);
            }
        }
        let mut names = HashMap::new();
        for name in &order {
            let (value, _) = symbols[name];
            if value != 0 {
                names.insert(value, name.clone());
            }
        }
        if check_build {
            let ids: Vec<String> = match elf.section_by_name(".note.gnu.build-id") {
                Some(note) => elf
                    .notes(note)
                    .map_err(invalid)?
                    .into_iter()
                    .filter(|n| n.n_type == 3)
                    .map(|n| if n.name.as_deref() == Some("GNU") { hex(&n.desc) } else { String::new() })
                    .collect(),
                None => vec![],
            };
            if ids != [BUILD_ID] {
                return err("Unsupported ARM64 build ID; fixed lookup offsets are not verified for this binary.");
            }
        }
        let mut relocations = HashMap::new();
        let mut pointers = HashMap::new();
        for section in elf.sections.iter().filter(|s| s.sh_type == SHT_RELA || s.sh_type == SHT_REL) {
            let table: Option<&Section> =
                elf.sections.get(section.link as usize).filter(|s| s.sh_type == SHT_DYNSYM || s.sh_type == SHT_SYMTAB);
            let table_symbols = match table {
                Some(t) => Some(elf.symbols(t).map_err(invalid)?),
                None => None,
            };
            for (offset, sym, kind, addend) in elf.relocations(section).map_err(invalid)? {
                if sym == 0 {
                    if kind == R_AARCH64_RELATIVE {
                        pointers.insert(offset, addend as u64);
                    }
                    continue;
                }
                if let Some(list) = &table_symbols {
                    let symbol = list.get(sym as usize).ok_or_else(|| TableError("Invalid ELF game binary.".into()))?;
                    relocations.insert(offset, symbol.name.clone());
                    pointers.insert(offset, symbol.value.wrapping_add(addend as u64));
                }
            }
        }
        let cs = Capstone::new()
            .arm64()
            .mode(ArchMode::Arm)
            .detail(true)
            .build()
            .map_err(|e| TableError(format!("Could not start the disassembler: {e}")))?;
        Ok(GameBinary { elf, symbols, names, relocations, pointers, cs })
    }

    pub fn read(&self, address: u64, count: u64) -> Result<&'a [u8], TableError> {
        for seg in self.elf.segments.iter().filter(|s| s.p_type == PT_LOAD) {
            if address >= seg.vaddr {
                let offset = address - seg.vaddr;
                if offset + count <= seg.filesz {
                    let start = (seg.offset + offset) as usize;
                    return self
                        .elf
                        .data
                        .get(start..start + count as usize)
                        .ok_or_else(|| TableError(format!("Address 0x{address:x} is not file-backed.")));
                }
            }
        }
        err(format!("Address 0x{address:x} is not file-backed."))
    }

    /// The 64-bit pointer stored at `address`, after its relocation.
    fn pointer(&self, address: u64) -> Result<u64, TableError> {
        if let Some(&target) = self.pointers.get(&address) {
            return Ok(target);
        }
        let raw = self.read(address, 8)?;
        Ok(u64::from_le_bytes(raw.try_into().unwrap()))
    }

    fn symbol_data(&self, name: &str, count: u64) -> Result<&'a [u8], TableError> {
        match self.symbols.get(name) {
            Some(&(value, size)) if size == count => self.read(value, count),
            _ => err(format!("Unexpected layout for {name}; only Android 4.4.243 is supported.")),
        }
    }

    fn reg_name(&self, reg: RegId) -> Option<String> {
        self.cs.reg_name(reg)
    }

    /// Resolves an AArch64 PLT stub through its GOT relocation.
    fn call_name(&self, address: u64) -> Result<String, TableError> {
        if let Some(name) = self.names.get(&address) {
            return Ok(name.clone());
        }
        let code = self.read(address, 16)?;
        let insns = self.cs.disasm_all(code, address).map_err(|e| TableError(e.to_string()))?;
        let mut page: Option<i128> = None;
        for insn in insns.iter() {
            let ops = operands(&self.cs, insn)?;
            match insn.mnemonic() {
                Some("adrp") => {
                    page = ops.get(1).and_then(imm).map(i128::from);
                }
                Some("ldr") if page.is_some() => {
                    let disp = ops.get(1).and_then(mem).map(|(_, d)| d as i128).unwrap_or(0);
                    let slot = page.unwrap() + disp;
                    return Ok(u64::try_from(slot)
                        .ok()
                        .and_then(|s| self.relocations.get(&s).cloned())
                        .unwrap_or_default());
                }
                _ => {}
            }
        }
        Ok(String::new())
    }

    /// Tracks constant call arguments in a straight-line table initializer, including external tail calls.
    pub fn constant_calls(&self, name: &str) -> Result<Vec<(String, Regs, Stack)>, TableError> {
        let (value, size) = match self.symbols.get(name) {
            Some(&s) => s,
            None => return err(format!("Missing initializer {name}.")),
        };
        let code = self.read(value, size)?;
        self.constant_calls_in(code, value)
    }

    pub fn constant_calls_in(&self, code: &[u8], address: u64) -> Result<Vec<(String, Regs, Stack)>, TableError> {
        let mut regs: Regs = HashMap::from([("sp".to_string(), Some(SP_BASE)), ("x0".to_string(), Some(X0_BASE))]);
        let mut stack: Stack = HashMap::new();
        let mut calls = Vec::new();
        let insns = self.cs.disasm_all(code, address).map_err(|e| TableError(e.to_string()))?;
        for insn in insns.iter() {
            let ops = operands(&self.cs, insn)?;
            let regname = |reg: RegId| -> String {
                let n = self.reg_name(reg).unwrap_or_default();
                match n.strip_prefix('w') {
                    Some(rest) => format!("x{rest}"),
                    None => n,
                }
            };
            let value = |regs: &Regs, op: &Operand| -> Option<i128> {
                match op.kind {
                    Arm64OperandType::Imm(v) => Some(v as i128),
                    Arm64OperandType::Reg(r) => {
                        let n = regname(r);
                        if n == "xzr" || n == "wzr" {
                            Some(0)
                        } else {
                            regs.get(&n).copied().flatten()
                        }
                    }
                    _ => None,
                }
            };
            let write = |regs: &mut Regs, op: &Operand, number: Option<i128>| {
                if let Arm64OperandType::Reg(r) = op.kind {
                    let wide = self.reg_name(r).unwrap_or_default();
                    let number = if wide.starts_with('w') { number.map(|n| n & 0xFFFF_FFFF) } else { number };
                    regs.insert(regname(r), number);
                }
            };
            let op = |i: usize| {
                ops.get(i).ok_or_else(|| TableError(format!("Unexpected operands at 0x{:x}.", insn.address())))
            };
            match insn.mnemonic().unwrap_or("") {
                "mov" | "adrp" => {
                    let v = value(&regs, op(1)?);
                    write(&mut regs, op(0)?, v);
                }
                m @ ("add" | "sub") => {
                    let a = value(&regs, op(1)?);
                    let mut b = value(&regs, op(2)?);
                    let shift = shift_value(&op(2)?.shift);
                    if let (Some(v), true) = (b, shift != 0) {
                        b = Some(v << shift);
                    }
                    let result = match (a, b) {
                        (Some(a), Some(b)) => Some(if m == "add" { a + b } else { a - b }),
                        _ => None,
                    };
                    write(&mut regs, op(0)?, result);
                }
                "str" | "strb" | "stur" => {
                    if let Some((base, disp)) = mem(op(1)?) {
                        if let Some(base) = regs.get(&regname(base)).copied().flatten() {
                            let v = value(&regs, op(0)?);
                            stack.insert(base + disp as i128, v);
                        }
                    }
                }
                "ldr" if matches!(op(0)?.kind, Arm64OperandType::Reg(r) if self.reg_name(r).is_some_and(|n| n.starts_with('d'))) =>
                {
                    let number = match mem(op(1)?) {
                        Some((base, disp)) => match regs.get(&regname(base)).copied().flatten() {
                            Some(base) => {
                                let address = u64::try_from(base + disp as i128)
                                    .map_err(|_| TableError("Invalid constant load address.".into()))?;
                                Some(u64::from_le_bytes(self.read(address, 8)?.try_into().unwrap()) as i128)
                            }
                            None => None,
                        },
                        None => None,
                    };
                    write(&mut regs, op(0)?, number);
                }
                m @ ("bl" | "b")
                    if m == "bl" || {
                        let target = imm(op(0)?).unwrap_or(0) as u64;
                        !(address..address.saturating_add(code.len() as u64)).contains(&target)
                    } =>
                {
                    let target = imm(op(0)?).unwrap_or(0) as u64;
                    calls.push((self.call_name(target)?, regs.clone(), stack.clone()));
                    if m == "b" {
                        return Ok(calls);
                    }
                    for r in 0..19 {
                        regs.remove(&format!("x{r}"));
                    }
                }
                "ret" => return Ok(calls),
                _ => {
                    let detail = self.cs.insn_detail(insn).map_err(|e| TableError(e.to_string()))?;
                    for &reg in detail.regs_write() {
                        regs.remove(&regname(reg));
                    }
                }
            }
        }
        Ok(calls)
    }

    pub fn population(&self) -> Result<Vec<u8>, TableError> {
        let mut profiles: Vec<Vec<i128>> = Vec::new();
        for (name, regs, stack) in self.constant_calls("_ZN12cZoneManager17DefinePopProfilesEv")? {
            if !name.starts_with("_ZN17PopulationProfileC") {
                continue;
            }
            let bad = || TableError("Could not resolve population profile arguments.".into());
            let sp = regs.get("sp").copied().flatten().ok_or_else(bad)?;
            let mut values = Vec::new();
            for i in 1..8 {
                values.push(regs.get(&format!("x{i}")).copied().flatten());
            }
            for i in 0..5 {
                values.push(stack.get(&(sp + i * 8)).copied().flatten());
            }
            let values: Vec<i128> = values.into_iter().collect::<Option<_>>().ok_or_else(bad)?;
            if values.iter().any(|v| !(0..=255).contains(v)) {
                return Err(bad());
            }
            profiles.push(values);
        }
        if profiles.is_empty() {
            return err("No population profiles found.");
        }
        let mut zones: Vec<u8> = Vec::new();
        let mut zone_count = 0u32;
        for (name, regs, stack) in self.constant_calls("_ZN12cZoneManager22SetupDefaultPopulationEv")? {
            if !name.starts_with("_ZNK8ZoneImpl17SetPopulationZone") {
                continue;
            }
            let get = |r: &str| regs.get(r).copied().flatten();
            let (address, profile) = match (get("x1"), get("x3")) {
                (Some(a), Some(p)) => (a, p),
                _ => return err("Could not resolve population zone arguments."),
            };
            let layout = || TableError("Unsupported population zone layout.".into());
            let raw = self.read(u64::try_from(address).map_err(|_| layout())?, 16)?;
            let zone_name = &raw[..raw.iter().position(|&b| b == 0).unwrap_or(raw.len())];
            let (index, remainder) = ((profile - X0_BASE).div_euclid(20), (profile - X0_BASE).rem_euclid(20));
            let sp = get("sp").ok_or_else(layout)?;
            let values: Vec<Option<i128>> = vec![
                get("x2"),
                Some(index),
                get("x4"),
                get("x5"),
                get("x6"),
                get("x7"),
                stack.get(&sp).copied().flatten(),
                stack.get(&(sp + 8)).copied().flatten(),
            ];
            if !(1..=8).contains(&zone_name.len())
                || remainder != 0
                || !(0..profiles.len() as i128).contains(&index)
                || values.iter().any(Option::is_none)
            {
                return Err(layout());
            }
            let mut padded = [0u8; 8];
            padded[..zone_name.len()].copy_from_slice(zone_name);
            zones.extend(padded);
            for v in values.into_iter().flatten() {
                zones.extend(i32_le(v)?);
            }
            zone_count += 1;
        }
        if zone_count == 0 {
            return err("No population zones found.");
        }
        let mut out = b"CTWZONE1".to_vec();
        out.extend(zone_count.to_le_bytes());
        out.extend((profiles.len() as u32).to_le_bytes());
        out.extend(zones);
        for p in profiles {
            for v in p {
                out.extend(i32_le(v)?);
            }
        }
        Ok(out)
    }

    pub fn navigation(&self) -> Result<Vec<u8>, TableError> {
        navigation_table(self.constant_calls("_ZN12cZoneManager17SetupDefaultZonesEv")?, |address| {
            self.read(address, 16).map(<[u8]>::to_vec)
        })
    }

    pub fn sound(&self) -> Result<Vec<u8>, TableError> {
        let mut data = b"CTWSND4\0".to_vec();
        for (name, size) in [
            ("gEventInfo", 156 * 16),
            ("gGears", 20 * 48),
            ("gCarCollisionEventsLow", 12),
            ("gCarCollisionEventsMed", 12),
            ("gCarCollisionEventsHigh", 12),
        ] {
            data.extend(self.symbol_data(name, size)?);
        }
        // The rev-after-shift table has no exported name in this supported version.
        data.extend(self.read(0x480920, 16)?);
        data.extend(self.symbol_data("gPropSfx", 57 * 4)?);
        // then cHorn's five four-step beep patterns and its LoopBeepFadeVal table
        data.extend(self.symbol_data("gHornPatterns", 80)?);
        data.extend(self.read(0x48036c, 4)?);
        // DoFightGrunt's men's and women's samples
        data.extend(self.read(0x4802e0, 20)?);
        data.extend(self.read(0x4802f4, 20)?);
        Ok(data)
    }

    pub fn render(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWREND1".to_vec();
        out.extend(self.read(0x486b04, 36)?);
        out.extend(self.read(0x486a8c, 24)?);
        for a in [0x46a980, 0x469b00, 0x468600, 0x46a450] {
            out.extend(self.read(a, 16)?);
        }
        out.extend(&self.symbol_data("TextColours", 92)?[..32]);
        Ok(out)
    }

    /// iPosition's 11 marker colours (5-bit r, g, b): sMarker3D::Render and iPosition::ColourSpriteBlips; then
    /// ColourSpriteBlips' colour for each blip palette 4..12 (64-bit entries, kept as bytes).
    pub fn markers(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWMARK2".to_vec();
        out.extend(self.read(0x488165, 33)?);
        for chunk in self.read(0x488200, 72)?.chunks(8) {
            out.push(chunk[0]);
        }
        Ok(out)
    }

    /// cFontManager's TextColours: 23 RGBA entries (RenderStrip's 0..7 and the Osaka fonts' 11..20, then the two
    /// user colours).
    pub fn fonts(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWFONT1".to_vec();
        out.extend(self.symbol_data("TextColours", 92)?);
        Ok(out)
    }

    /// cSaveGameMgr::ClearCurrentSaveData's two 26-entry tables of 10-bit values, packed three a word into the save
    /// game's code section (+0x134 and +0x158).
    pub fn saves(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWSAVE1".to_vec();
        out.extend(self.read(0x486b7c, 104)?);
        out.extend(self.read(0x486be4, 104)?);
        Ok(out)
    }

    /// Binary pairs used by script-owned interiors: door positions/travel, area and marker offsets.
    pub fn interiors(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWINT01".to_vec();
        for address in [0x47f7a8, 0x47df40, 0x47ca20, 0x47a6a0, 0x47e908, 0x47af08, 0x4802d8, 0x478b50, 0x479b00] {
            out.extend(self.read(address, 8)?);
        }
        Ok(out)
    }

    pub fn safehouses(&self) -> Result<Vec<u8>, TableError> {
        // Init's three vector/heading loads, immediate price/type stores, and garage coordinate loads.
        type SafehouseEntry = (u64, u64, u64, u32, u32, u64, Option<u32>);
        let entries: [SafehouseEntry; 20] = [
            (0x4670b0, 0x46a5f0, 0x468070, 0x4e20, 9, 0x47c018, None),
            (0x468080, 0x469570, 0x466bf0, 0x3a98, 8, 0x47f7a0, Some(0x87000)),
            (0x467c10, 0x4673b0, 0x468280, 0x2ee0, 8, 0x47c028, Some(0x19c266)),
            (0x466c00, 0x4686b0, 0x467dd0, 10, 5, 0, None),
            (0x46aad0, 0x4670c0, 0x466c10, 0x2ee0, 1, 0x47ab20, Some(0x1db000)),
            (0x466c20, 0x46adb0, 0x466940, 10, 1, 0x47b748, None),
            (0x46a0f0, 0x468930, 0x468090, 10, 3, 0x479e68, None),
            (0x46a380, 0x467de0, 0x4691e0, 10, 11, 0, None),
            (0x46a8d0, 0x469020, 0x4675d0, 10, 6, 0x47dd88, None),
            (0x4691f0, 0x468b80, 0x4670d0, 0x2328, 4, 0, None),
            (0x466e90, 0x4686c0, 0x4699f0, 0x2710, 5, 0x47ca18, Some(0xfff5b000)),
            (0x4697d0, 0x466950, 0x46a8e0, 0x2328, 10, 0x47d9d0, Some(0xff858000)),
            (0x468da0, 0x46a100, 0x46b010, 0x2af8, 2, 0x47fac0, Some(0xffd2d23e)),
            (0x4675e0, 0x467a10, 0x468940, 0x2328, 10, 0x479628, Some(0xff7f475d)),
            (0x466c30, 0x46a390, 0x469200, 0x1f40, 7, 0x479a18, Some(0xff805800)),
            (0x46a3a0, 0x469030, 0x4670e0, 0x1f40, 1, 0x47a668, Some(0x2f800)),
            (0x4675f0, 0x469a00, 0x46a110, 0x1f40, 4, 0, None),
            (0x4680a0, 0x4673c0, 0x46a600, 0x1f40, 2, 0, None),
            (0x4686d0, 0x46a3b0, 0x4686e0, 0x1b58, 1, 0, None),
            (0x469f10, 0x4673d0, 0x46adc0, 0x1f40, 4, 0, None),
        ];
        let mut out = b"CTWSH003".to_vec();
        out.extend(self.read(0x46a5e0, 16)?);
        out.extend(self.read(0x47e140, 8)?);
        out.extend([0; 24]);
        out.extend(self.read(0x46a0e0, 8)?);
        out.extend(3u32.to_le_bytes());
        out.extend(self.read(0x46a0ec, 4)?);
        out.extend(self.read(0x47dd90, 8)?);
        out.extend(1u32.to_le_bytes());
        out.extend(1u32.to_le_bytes());
        for (n, (a, b, c, price, kind, garage, x)) in entries.into_iter().enumerate() {
            let i = n as u32 + 1;
            out.extend(self.read(a, 16)?);
            out.extend(self.read(b, 16)?);
            out.extend(self.read(c, 16)?);
            out.extend(price.to_le_bytes());
            out.extend(i.to_le_bytes());
            out.extend((if [1, 4, 6, 7, 8, 9].contains(&i) { 3u32 } else { 1u32 }).to_le_bytes());
            if garage == 0 {
                out.extend([0; 12]);
            } else if let Some(x) = x {
                out.extend(x.to_le_bytes());
                out.extend(self.read(garage, 8)?);
            } else {
                out.extend(self.read(garage, 8)?);
                out.extend([0; 4]);
            }
            out.extend(kind.to_le_bytes());
            out.extend(u32::from([3, 7, 13, 14, 17].contains(&i)).to_le_bytes());
        }
        out.extend(self.read(0x4acb50, 21 * 12)?);
        out.extend(self.read(0x4acc4c, 21 * 4)?);
        out.extend(self.read(0x47ec70, 8)?);
        out.extend(self.read(0x47ca50, 8)?); // owned-door marker's local heading offset
        out.extend(self.read(0x47de20, 8)?); // forced-entry local placement offset; Z is immediate zero
        Ok(out)
    }

    /// Dedicated garage-door collision and the script manager's 27 typed Add calls.
    pub fn garages(&self) -> Result<Vec<u8>, TableError> {
        let rows: [(u64, u32); 27] = [
            (0x47b910, 0),
            (0x479288, 0),
            (0x47c018, 0),
            (0x479290, 0),
            (0x479e68, 0),
            (0x47b748, 0),
            (0x47f408, 0),
            (0x47a658, 0),
            (0x479e70, 0),
            (0x47aef0, 0),
            (0x47e900, 0),
            (0x479620, 0),
            (0x47dd88, 0),
            (0x4802c0, 0),
            (0x47e388, 3),
            (0x47c0f0, 3),
            (0x479580, 3),
            (0x47c918, 3),
            (0x47ad88, 3),
            (0x47ebb0, 3),
            (0x47c020, 2),
            (0x47a660, 2),
            (0x478b30, 2),
            (0x47a248, 2),
            (0x47a250, 2),
            (0x47a258, 2),
            (0x479a10, 1),
        ];
        let mut out = b"CTWGAR01".to_vec();
        out.extend(self.read(0x47c708, 8)?);
        out.extend(self.read(0x479ac0, 8)?);
        for (address, kind) in rows {
            out.extend(self.read(address, 8)?);
            out.extend(0u32.to_le_bytes());
            out.extend(kind.to_le_bytes());
        }
        Ok(out)
    }

    /// GPS palettes, route colours and the terminated position rectangles.
    pub fn gps(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWGPS01".to_vec();
        out.extend(self.read(0x483518, 13)?);
        out.extend(self.read(0x483528, 48)?);
        out.extend(self.read(0x483558, 48)?);
        out.extend(self.read(0x483588, 48)?);
        let mut address = 0x4830c8;
        loop {
            let entry = self.read(address, 24)?;
            if i32::from_le_bytes(entry[8..12].try_into().unwrap()) == -1 {
                return Ok(out);
            }
            out.extend(entry);
            address += 24;
            if out.len() > 165 + 24 * 256 {
                return Err(TableError("The GPS position table has no end.".into()));
            }
        }
    }

    pub fn ped_comments(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWPEDV1".to_vec();
        out.extend(self.read(0x480370, 2 * 26 * 8)?);
        out.extend(self.read(0xe00670, 26 * 32)?);
        out.extend(self.read(0xe009b0, 8)?);
        out.extend(self.read(0xe009c0, 16)?);
        Ok(out)
    }

    pub fn gameplay(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWGAME1".to_vec();
        out.extend(self.read(0x4872c0, 64)?);
        // The top-ratio table stores 64-bit integers even though its values fit in Q12 int32.
        for chunk in self.read(0x487250, 48)?.as_chunks::<8>().0 {
            out.extend(i32_le(i64::from_le_bytes(*chunk) as i128)?);
        }
        for (a, n) in [(0x481b44, 7), (0x481b4b, 7), (0x481b52, 52), (0x481b86, 52), (0x48718e, 10), (0x469dd0, 16)] {
            out.extend(self.read(a, n)?);
        }
        Ok(out)
    }

    pub fn chainsaw(&self) -> Result<Vec<u8>, TableError> {
        // cAudioManager::AddGibSound's four samples (qword_468E00).
        let mut out = b"CTWSAW01".to_vec();
        out.extend(self.read(0x468e00, 16)?);
        Ok(out)
    }

    pub fn dumpsters(&self) -> Result<Vec<u8>, TableError> {
        // Gui::cDumpsterWeaponStashApp: Init's palette per random-stuff type (dword_485224), LoadDumpsterContents'
        // three trash sprites (dword_48524C), BuildDumpster's ten layouts (qword_485258 the pickup's x, qword_485280
        // and qword_485348 the five items' x and y), then Init's sprite and palette per pickup type (qword_485430,
        // qword_4854C0, 36 each) and the three tables indexed by sprite - 0xF (qword_485550 the outline sprite,
        // dword_4855C4 the random-stuff type, qword_485638 its outline, 29 each). All int32.
        let mut out = b"CTWDUMP1".to_vec();
        out.extend(self.read(0x485224, 492)?);
        out.extend(self.read(0x485430, 636)?);
        Ok(out)
    }

    pub fn vehicles(&self) -> Result<Vec<u8>, TableError> {
        // cVehicle::cVehicle's shrapnel colours: 54 vehicle ids (bytes) and their 54 RGB555 colours.
        let mut out = b"CTWVEH01".to_vec();
        out.extend(self.read(0x4870ec, 54)?);
        out.extend(self.read(0x487122, 108)?);
        Ok(out)
    }

    pub fn seats(&self) -> Result<Vec<u8>, TableError> {
        // cSeats::mPlansForSeats: the ways into a seat, for each side of the vehicle (the driver's first) and each of the four
        // seats six plans of four operations (int32).
        let mut out = b"CTWSEAT1".to_vec();
        out.extend(self.symbol_data("_ZN6cSeats14mPlansForSeatsE", 0x300)?);
        Ok(out)
    }

    pub fn driving(&self) -> Result<Vec<u8>, TableError> {
        // gDrivingProps: 103 vehicles, five acceleration/deceleration byte pairs each.
        let mut out = b"CTWDRIV4".to_vec();
        out.extend(self.symbol_data("gDrivingProps", 1030)?);
        out.extend(self.symbol_data("stuckReverse1", 8)?);
        out.extend(self.symbol_data("stuckReverse2", 8)?);
        out.extend(self.symbol_data("stuckReverseSteer", 80)?);
        out.extend(self.symbol_data("_ZN18cAggressiveDriving8mOffsetsE", 120)?);
        out.extend(self.symbol_data("_ZN18cAggressiveDriving5mNextE", 120)?);
        out.extend(self.read(0x481e00, 64)?);
        out.extend(self.read(0x487198, 20)?);
        // sub_8EC19C's cVehicle collision damage scale; cGotoTargetInVehicleOnNetwork's way points and end mark
        out.extend(self.read(0x469300, 16)?);
        out.extend(self.read(0x4676c0, 16)?);
        out.extend(self.read(0x482134, 88)?);
        Ok(out)
    }

    pub fn radio(&self) -> Result<Vec<u8>, TableError> {
        let icons = self.read(0x484732, 11)?;
        let streams = self.read(0x484740, 44)?.as_chunks::<4>().0;
        let labels = self.read(0x48476c, 44)?.as_chunks::<4>().0;
        let names = self.read(0x484798, 44)?.as_chunks::<4>().0;
        let mut out = b"CTWRAD3\0".to_vec();
        out.extend(11u32.to_le_bytes());
        out.extend(33u32.to_le_bytes());
        out.extend(self.read(0x484728, 10)?);
        for i in 0..11 {
            out.extend((icons[i] as i32).to_le_bytes());
            out.extend(streams[i]);
            out.extend(labels[i]);
            out.extend(names[i]);
        }
        out.extend(self.read(0x480b64, 33 * 40)?);
        // cWavStream::ProcessAmbience's fade speeds: up, for each of the 33 streams; out, for streams 0x16..0x20
        out.extend(self.read(0x4809b4, 33 * 4)?);
        out.extend(self.read(0x480abc, 11 * 4)?);
        Ok(out)
    }

    /// cTimeCycle::msWeatherChanceTable (8 weathers x 8 percentages) and UpdateLightning's five thunder sounds.
    pub fn weather(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWWTHR1".to_vec();
        out.extend(self.read(0x48702c, 64)?);
        out.extend(self.read(0x48706c, 20)?);
        Ok(out)
    }

    /// cWantedRating's level table (8 x {u16 threshold, u8 roadblock %, u8 stinger %}), the 26 crime records,
    /// Gui::RenderScreenShards' nine Gui::ShardEffect<n> sets: {int count; pad; records}, each record
    /// {start vertices, end vertices, int count; pad} of (x, y, u, v) int16 vertices.
    pub fn shards(&self) -> Result<Vec<u8>, TableError> {
        let mut data = b"CTWSHRD1".to_vec();
        for n in 1..=9 {
            let name = format!("_ZN3Gui12ShardEffect{n}E");
            let header = self.symbol_data(&name, 16)?;
            let count = i32::from_le_bytes(header[..4].try_into().unwrap());
            if !(1..=64).contains(&count) {
                return err(format!("Unexpected layout for {name}."));
            }
            let records = self.pointer(self.symbols[&name].0 + 8)?;
            data.extend((count as u32).to_le_bytes());
            for k in 0..count as u64 {
                let record = records + 24 * k;
                let vertices = i32::from_le_bytes(self.read(record + 16, 4)?.try_into().unwrap());
                if !(1..=16).contains(&vertices) {
                    return err(format!("Unexpected layout for {name}."));
                }
                data.extend((vertices as u32).to_le_bytes());
                data.extend(self.read(self.pointer(record)?, 8 * vertices as u64)?);
                data.extend(self.read(self.pointer(record + 8)?, 8 * vertices as u64)?);
            }
        }
        Ok(data)
    }

    /// cVehicle::HandlePlayerCrime's 13 crime types, cCopProperties' seven-level tables and the failed-probation
    /// frames per lost takedown.
    pub fn wanted(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWWANT1".to_vec();
        out.extend(self.read(0x481568, 32)?);
        out.extend(self.read(0x48785e, 26 * 2)?);
        out.extend(self.read(0x4871f4, 13 * 4)?);
        for name in [
            "_ZN14cCopProperties19mTakeDownsPerCopCarE",
            "_ZN14cCopProperties35mRatingToSubtractOnReachingMaxLevelE",
            "_ZN14cCopProperties15mTakeDownHealthE",
            "_ZN14cCopProperties24mCopMaximumCarsWhenInCarE",
            "_ZN14cCopProperties25mCopMaximumCarsWhenOnFootE",
            "_ZN14cCopProperties26mCopMultiplierTimes10InCarE",
            "_ZN14cCopProperties27mCopMultiplierTimes10OnFootE",
            "_ZN14cCopProperties19mPercentageRamBlockE",
            "_ZN14cCopProperties24mnChanceOfFlipPercentageE",
            "_ZN14cCopProperties16mTargetSpeedMultE",
            "_ZN14cCopProperties27mProbationaryHidePercentageE",
            "_ZN14cCopProperties41mCarToPlayerOnFootArrivalOffsetMultiplierE",
        ] {
            out.extend(self.symbol_data(name, 28)?);
        }
        out.extend(self.symbol_data("_ZN14cCopProperties38mFailedProbationFramesPerMinusTakedownE", 4)?);
        Ok(out)
    }

    /// cWeaponInfo::msWeaponInfos (28 records of 60 bytes), cWeaponManager::GetDefaultWeaponAmmo's table and
    /// cBulletTraces::AddTrace's three trace lifetimes.
    pub fn weapons(&self) -> Result<Vec<u8>, TableError> {
        let mut out = b"CTWWPN01".to_vec();
        out.extend(self.read(0x487918, 28 * 60)?);
        out.extend(self.read(0x487fc2, 28 * 2)?);
        out.extend(self.read(0x4878ec, 12)?);
        Ok(out)
    }

    pub fn restart(&self) -> Result<Vec<u8>, TableError> {
        restart_table(self.constant_calls("_ZN11CScriptMain19DefineRestartPointsEv")?)
    }
}

fn restart_table(calls: Vec<(String, Regs, Stack)>) -> Result<Vec<u8>, TableError> {
    let mut hospitals = Vec::new();
    let mut police = Vec::new();
    for (name, regs, stack) in calls {
        let points = if name.contains("AddHospitalRestartPoint") {
            &mut hospitals
        } else if name.contains("AddPoliceRestartPoint") {
            &mut police
        } else {
            continue;
        };
        let bad = || TableError("Could not resolve restart coordinates.".into());
        let pointer = regs.get("x1").copied().flatten().ok_or_else(bad)?;
        let packed = stack.get(&pointer).copied().flatten().ok_or_else(bad)?;
        let packed = u64::try_from(packed).map_err(|_| bad())?.to_le_bytes();
        let z = stack.get(&(pointer + 8)).copied().flatten().ok_or_else(bad)?;
        let heading = regs.get("x2").copied().flatten().ok_or_else(bad)?;
        let heading = u32::try_from(heading).map_err(|_| bad())? as i32;
        let mut point = packed.to_vec();
        point.extend(i32_le(z)?);
        point.extend(heading.to_le_bytes());
        points.push(point);
    }
    if hospitals.len() != 5 || police.len() != 12 {
        return err("Unexpected hospital or police restart point count.");
    }
    let mut out = b"CTWRESP2".to_vec();
    out.extend((hospitals.len() as u32).to_le_bytes());
    out.extend((police.len() as u32).to_le_bytes());
    out.extend(hospitals.into_iter().chain(police).flatten());
    Ok(out)
}

fn navigation_table(
    calls: Vec<(String, Regs, Stack)>,
    read_name: impl Fn(u64) -> Result<Vec<u8>, TableError>,
) -> Result<Vec<u8>, TableError> {
    let mut navigation = Vec::new();
    let mut islands = Vec::new();
    for (name, regs, _) in calls {
        let is_nav = name.starts_with("_ZNK8ZoneImpl10SetNavZone");
        if !is_nav && !name.starts_with("_ZNK8ZoneImpl13SetIslandZone") {
            continue;
        }
        let get = |r: &str| regs.get(r).copied().flatten();
        let address = get("x1")
            .and_then(|v| u64::try_from(v).ok())
            .ok_or_else(|| TableError("Could not resolve navigation zone name.".into()))?;
        let raw = read_name(address)?;
        let zone_name = &raw[..raw.iter().position(|&b| b == 0).unwrap_or(raw.len())];
        if !(1..=8).contains(&zone_name.len()) {
            return err("Unsupported navigation zone name.");
        }
        let mut padded = [0u8; 8];
        padded[..zone_name.len()].copy_from_slice(zone_name);
        if is_nav {
            match (get("x2"), get("x3"), get("x4")) {
                (Some(text), Some(affluence), Some(no_bleed))
                    if (0..=65535).contains(&text) && (0..=3).contains(&affluence) && (0..=1).contains(&no_bleed) =>
                {
                    navigation.extend(padded);
                    navigation.extend((text as u16).to_le_bytes());
                    navigation.extend([affluence as u8, no_bleed as u8]);
                }
                _ => return err("Unsupported navigation zone arguments."),
            }
        } else {
            match get("x2") {
                Some(island) if (0..=255).contains(&island) => {
                    islands.extend(padded);
                    islands.extend((island as u32).to_le_bytes());
                }
                _ => return err("Unsupported island zone arguments."),
            }
        }
    }
    if navigation.is_empty() || islands.is_empty() {
        return err("No navigation or island zones found.");
    }
    let mut out = b"CTWNAV1\0".to_vec();
    out.extend(((navigation.len() / 12) as u32).to_le_bytes());
    out.extend(((islands.len() / 12) as u32).to_le_bytes());
    out.extend(navigation);
    out.extend(islands);
    Ok(out)
}

/// Every table, keyed by the file name it is saved as in the game's data folder.
pub fn extract_tables(binary: &[u8]) -> Result<Vec<(&'static str, Vec<u8>)>, TableError> {
    let game = GameBinary::new(binary)?;
    Ok(vec![
        ("population_tables.bin", game.population()?),
        ("navigation_tables.bin", game.navigation()?),
        ("sound_tables.bin", game.sound()?),
        ("render_tables.bin", game.render()?),
        ("gameplay_tables.bin", game.gameplay()?),
        ("radio_tables.bin", game.radio()?),
        ("restart_tables.bin", game.restart()?),
        ("weather_tables.bin", game.weather()?),
        ("weapon_tables.bin", game.weapons()?),
        ("wanted_tables.bin", game.wanted()?),
        ("shard_tables.bin", game.shards()?),
        ("driving_props.bin", game.driving()?),
        ("ped_comments.bin", game.ped_comments()?),
        ("marker_tables.bin", game.markers()?),
        ("font_tables.bin", game.fonts()?),
        ("save_tables.bin", game.saves()?),
        ("gps_tables.bin", game.gps()?),
        ("interior_tables.bin", game.interiors()?),
        ("safehouse_tables.bin", game.safehouses()?),
        ("garage_tables.bin", game.garages()?),
        ("vehicle_tables.bin", game.vehicles()?),
        ("chainsaw_tables.bin", game.chainsaw()?),
        ("dumpster_tables.bin", game.dumpsters()?),
        ("seat_tables.bin", game.seats()?),
    ])
}

fn i32_le(v: i128) -> Result<[u8; 4], TableError> {
    i32::try_from(v).map(i32::to_le_bytes).map_err(|_| TableError("A table value does not fit in 32 bits.".into()))
}

fn hex(bytes: &[u8]) -> String {
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}

pub struct Operand {
    kind: Arm64OperandType,
    shift: Arm64Shift,
}

fn operands(cs: &Capstone, insn: &Insn) -> Result<Vec<Operand>, TableError> {
    let detail = cs.insn_detail(insn).map_err(|e| TableError(e.to_string()))?;
    Ok(detail
        .arch_detail()
        .operands()
        .into_iter()
        .filter_map(|o| match o {
            ArchOperand::Arm64Operand(op) => Some(Operand { kind: op.op_type, shift: op.shift }),
            _ => None,
        })
        .collect())
}

fn imm(op: &Operand) -> Option<i64> {
    match op.kind {
        Arm64OperandType::Imm(v) => Some(v),
        _ => None,
    }
}

fn mem(op: &Operand) -> Option<(RegId, i32)> {
    match &op.kind {
        Arm64OperandType::Mem(m) => Some((m.base(), m.disp())),
        _ => None,
    }
}

fn shift_value(shift: &Arm64Shift) -> u32 {
    match *shift {
        Arm64Shift::Invalid => 0,
        Arm64Shift::Lsl(v) | Arm64Shift::Msl(v) | Arm64Shift::Lsr(v) | Arm64Shift::Asr(v) | Arm64Shift::Ror(v) => v,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn navigation_calls() -> Vec<(String, Regs, Stack)> {
        vec![
            (
                "_ZNK8ZoneImpl10SetNavZone".into(),
                HashMap::from([
                    ("x1".into(), Some(100)),
                    ("x2".into(), Some(513)),
                    ("x3".into(), Some(3)),
                    ("x4".into(), Some(1)),
                ]),
                Stack::new(),
            ),
            (
                "_ZNK8ZoneImpl13SetIslandZone".into(),
                HashMap::from([("x1".into(), Some(200)), ("x2".into(), Some(2))]),
                Stack::new(),
            ),
        ]
    }

    fn navigation_name(address: u64) -> Result<Vec<u8>, TableError> {
        Ok(if address == 100 { b"EIGHTCHR\0".to_vec() } else { b"TAILEND\0".to_vec() })
    }

    #[test]
    fn navigation_preserves_compact_metadata_and_repeated_names() {
        let mut calls = navigation_calls();
        calls.insert(1, calls[0].clone());
        let table = navigation_table(calls, navigation_name).unwrap();
        let mut expected = b"CTWNAV1\0".to_vec();
        expected.extend(2u32.to_le_bytes());
        expected.extend(1u32.to_le_bytes());
        let mut nav = b"EIGHTCHR".to_vec();
        nav.extend(513u16.to_le_bytes());
        nav.extend([3, 1]);
        expected.extend(nav.repeat(2));
        expected.extend(b"TAILEND\0");
        expected.extend(2u32.to_le_bytes());
        assert_eq!(table, expected);
    }

    #[test]
    fn navigation_rejects_unresolved_and_invalid_definitions() {
        for (register, value) in [
            ("x1", None),
            ("x2", Some(-1)),
            ("x2", Some(65536)),
            ("x3", None),
            ("x3", Some(4)),
            ("x4", None),
            ("x4", Some(2)),
        ] {
            let mut calls = navigation_calls();
            calls[0].1.insert(register.into(), value);
            assert!(navigation_table(calls, navigation_name).is_err());
        }
        for island in [None, Some(-1), Some(256)] {
            let mut calls = navigation_calls();
            calls[1].1.insert("x2".into(), island);
            assert!(navigation_table(calls, navigation_name).is_err());
        }
        for missing in [0, 1] {
            let mut calls = navigation_calls();
            calls.remove(missing);
            assert!(navigation_table(calls, navigation_name).is_err());
        }
        for name in [b"\0".to_vec(), b"LONGERTHAN8\0".to_vec()] {
            assert!(navigation_table(navigation_calls(), |_| Ok(name.clone())).is_err());
        }
    }

    fn hospital_call() -> (String, Regs, Stack) {
        let packed = u64::from_le_bytes([(-4096i32).to_le_bytes(), 8192i32.to_le_bytes()].concat().try_into().unwrap());
        (
            "AddHospitalRestartPoint".into(),
            HashMap::from([("x1".into(), Some(SP_BASE)), ("x2".into(), Some((-90i32 as u32) as i128))]),
            HashMap::from([(SP_BASE, Some(packed as i128)), (SP_BASE + 8, Some(123))]),
        )
    }

    fn restart_calls() -> Vec<(String, Regs, Stack)> {
        let mut calls = vec![hospital_call(); 5];
        for _ in 0..12 {
            let mut police = hospital_call();
            police.0 = "AddPoliceRestartPoint".into();
            calls.push(police);
        }
        calls
    }

    #[test]
    fn restart_preserves_signed_coordinates_and_heading() {
        let mut calls = restart_calls();
        calls.insert(0, ("OtherRestartPoint".into(), Regs::new(), Stack::new()));
        let table = restart_table(calls).unwrap();
        assert_eq!(&table[..8], b"CTWRESP2");
        assert_eq!(&table[8..12], &5u32.to_le_bytes());
        assert_eq!(&table[12..16], &12u32.to_le_bytes());
        let point: Vec<u8> = [-4096i32, 8192, 123, -90].into_iter().flat_map(i32::to_le_bytes).collect();
        assert_eq!(&table[16..], point.repeat(17));
    }

    #[test]
    fn restart_requires_resolved_hospital_and_police_points() {
        assert!(restart_table(vec![hospital_call(); 4]).is_err());
        let mut calls = restart_calls();
        calls[2].1.remove("x1");
        assert!(restart_table(calls).is_err());
        let mut calls = restart_calls();
        calls[2].2.remove(&(SP_BASE + 8));
        assert!(restart_table(calls).is_err());
        let mut calls = restart_calls();
        calls.pop();
        assert!(restart_table(calls).is_err());
        let mut calls = restart_calls();
        calls[7].1.remove("x2");
        assert!(restart_table(calls).is_err());
    }
}
