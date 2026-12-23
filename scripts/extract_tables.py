# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""Read local lookup data from the supported ARM64 binary; never execute it."""
import io
import struct


class TableError(ValueError):
    pass


class GameBinary:
    def __init__(self, data):
        try:
            from elftools.elf.elffile import ELFFile
            from elftools.common.exceptions import ELFError
            from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
        except ImportError as exc:
            raise TableError("Install requirements-setup.txt before preparing the APK.") from exc
        self.data = data
        try:
            self.elf = ELFFile(io.BytesIO(data))
        except ELFError as exc:
            raise TableError('Invalid ELF game binary.') from exc
        if self.elf['e_machine'] != 'EM_AARCH64' or not self.elf.little_endian:
            raise TableError("Expected a little-endian ARM64 libGame.so.")
        dynsym = self.elf.get_section_by_name('.dynsym')
        if dynsym is None:
            raise TableError("The game binary has no exported symbol table.")
        self.symbols = {s.name: s for s in dynsym.iter_symbols()}
        self.names = {s['st_value']: s.name for s in self.symbols.values() if s['st_value']}
        self.segments = [p for p in self.elf.iter_segments() if p['p_type'] == 'PT_LOAD']
        # Fixed offsets below are verified only for this ARM64 build. A manifest version alone is insufficient.
        note = self.elf.get_section_by_name('.note.gnu.build-id')
        ids = [n['n_desc'] for n in note.iter_notes() if n['n_type'] == 'NT_GNU_BUILD_ID'] if note else []
        if ids != ['a4c441f4943abbcc72e8270ec18248e4358a89e2']:
            raise TableError('Unsupported ARM64 build ID; fixed lookup offsets are not verified for this binary.')
        self.relocations = {}
        self.pointers = {}   # where relocated pointers point: a symbol plus its addend, or a RELATIVE addend
        for section in self.elf.iter_sections():
            if section['sh_type'] not in ('SHT_RELA', 'SHT_REL'):
                continue
            symbols = self.elf.get_section(section['sh_link'])
            rela = section['sh_type'] == 'SHT_RELA'
            for rel in section.iter_relocations():
                addend = rel['r_addend'] if rela else 0
                if rel['r_info_sym'] and symbols:
                    symbol = symbols.get_symbol(rel['r_info_sym'])
                    self.relocations[rel['r_offset']] = symbol.name
                    self.pointers[rel['r_offset']] = symbol['st_value'] + addend
                elif rel['r_info_type'] == 1027:   # R_AARCH64_RELATIVE
                    self.pointers[rel['r_offset']] = addend
        self.decoder = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
        self.decoder.detail = True

    def read(self, address, count):
        for seg in self.segments:
            offset = address - seg['p_vaddr']
            if 0 <= offset and offset + count <= seg['p_filesz']:
                start = seg['p_offset'] + offset
                return self.data[start:start + count]
        raise TableError(f"Address 0x{address:x} is not file-backed.")

    def pointer(self, address):
        """The 64-bit pointer stored at address, after its relocation."""
        if address in self.pointers:
            return self.pointers[address]
        return struct.unpack('<Q', self.read(address, 8))[0]

    def symbol_data(self, name, count):
        symbol = self.symbols.get(name)
        if symbol is None or symbol['st_size'] != count:
            raise TableError(f"Unexpected layout for {name}; only Android 4.4.243 is supported.")
        return self.read(symbol['st_value'], count)

    def call_name(self, address):
        if address in self.names:
            return self.names[address]
        # Resolve an AArch64 PLT stub through its GOT relocation.
        page = None
        for ins in self.decoder.disasm(self.read(address, 16), address):
            if ins.mnemonic == 'adrp':
                page = ins.operands[1].imm
            elif ins.mnemonic == 'ldr' and page is not None:
                return self.relocations.get(page + ins.operands[1].mem.disp, '')
        return ''

    def constant_calls(self, name):
        """Track constant call arguments in straight-line table initializers, including external tail calls."""
        from capstone.arm64 import ARM64_OP_IMM, ARM64_OP_REG
        symbol = self.symbols.get(name)
        if symbol is None:
            raise TableError(f"Missing initializer {name}.")
        regs = {'sp': 0x700000000000, 'x0': 0x600000000000}
        stack = {}

        def regname(ins, reg):
            name = ins.reg_name(reg)
            return 'x' + name[1:] if name.startswith('w') else name

        def value(ins, operand):
            if operand.type == ARM64_OP_IMM:
                return operand.imm
            if operand.type == ARM64_OP_REG:
                name = regname(ins, operand.reg)
                return 0 if name in ('xzr', 'wzr') else regs.get(name)
            return None

        def write(ins, operand, number):
            name = regname(ins, operand.reg)
            if ins.reg_name(operand.reg).startswith('w') and number is not None:
                number &= 0xFFFFFFFF
            regs[name] = number

        code = self.read(symbol['st_value'], symbol['st_size'])
        for ins in self.decoder.disasm(code, symbol['st_value']):
            op = ins.operands
            if ins.mnemonic in ('mov', 'adrp'):
                write(ins, op[0], value(ins, op[1]))
            elif ins.mnemonic in ('add', 'sub'):
                a, b = value(ins, op[1]), value(ins, op[2])
                if b is not None and op[2].shift.value:
                    b <<= op[2].shift.value
                write(ins, op[0], None if a is None or b is None else a + b if ins.mnemonic == 'add' else a - b)
            elif ins.mnemonic in ('str', 'strb', 'stur'):
                base = regs.get(regname(ins, op[1].mem.base))
                if base is not None:
                    stack[base + op[1].mem.disp] = value(ins, op[0])
            elif ins.mnemonic == 'ldr' and ins.reg_name(op[0].reg).startswith('d'):
                base = regs.get(regname(ins, op[1].mem.base))
                number = None if base is None else struct.unpack('<Q', self.read(base + op[1].mem.disp, 8))[0]
                write(ins, op[0], number)
            elif ins.mnemonic == 'bl' or (ins.mnemonic == 'b' and
                                         not symbol['st_value'] <= op[0].imm < symbol['st_value'] + len(code)):
                yield self.call_name(op[0].imm), dict(regs), dict(stack)
                if ins.mnemonic == 'b':
                    return
                for r in range(19):
                    regs.pop(f'x{r}', None)
            elif ins.mnemonic == 'ret':
                return
            else:
                for reg in ins.regs_access()[1]:
                    regs.pop(regname(ins, reg), None)

    def restart(self):
        hospitals, police = [], []
        for name, regs, stack in self.constant_calls('_ZN11CScriptMain19DefineRestartPointsEv'):
            if 'AddHospitalRestartPoint' in name:
                points = hospitals
            elif 'AddPoliceRestartPoint' in name:
                points = police
            else:
                continue
            pointer = regs.get('x1')
            packed, z, heading = stack.get(pointer), stack.get(pointer + 8) if pointer is not None else None, regs.get('x2')
            if packed is None or z is None or heading is None:
                raise TableError('Could not resolve restart coordinates.')
            x, y = struct.unpack('<2i', struct.pack('<Q', packed))
            heading = struct.unpack('<i', struct.pack('<I', heading))[0]
            points.append((x, y, z, heading))
        if len(hospitals) != 5 or len(police) != 12:
            raise TableError('Unexpected hospital or police restart point count.')
        return (b'CTWRESP2' + struct.pack('<II', len(hospitals), len(police)) +
                b''.join(struct.pack('<4i', *p) for p in hospitals + police))

    def population(self):
        profiles = []
        for name, regs, stack in self.constant_calls('_ZN12cZoneManager17DefinePopProfilesEv'):
            if not name.startswith('_ZN17PopulationProfileC'):
                continue
            sp = regs.get('sp')
            values = [regs.get(f'x{i}') for i in range(1, 8)] + [stack.get(sp + i * 8) for i in range(5)]
            if any(v is None or not 0 <= v <= 255 for v in values):
                raise TableError("Could not resolve population profile arguments.")
            profiles.append(values)
        if not profiles:
            raise TableError("No population profiles found.")
        zones = []
        for name, regs, stack in self.constant_calls('_ZN12cZoneManager22SetupDefaultPopulationEv'):
            if not name.startswith('_ZNK8ZoneImpl17SetPopulationZone'):
                continue
            sp, address, profile = regs.get('sp'), regs.get('x1'), regs.get('x3')
            if address is None or profile is None:
                raise TableError("Could not resolve population zone arguments.")
            zone_name = self.read(address, 16).split(b'\0', 1)[0]
            index, remainder = divmod(profile - 0x600000000000, 20)
            values = [regs.get('x2'), index] + [regs.get(f'x{i}') for i in range(4, 8)] + [stack.get(sp), stack.get(sp + 8)]
            if not 1 <= len(zone_name) <= 8 or remainder or not 0 <= index < len(profiles) or any(v is None for v in values):
                raise TableError("Unsupported population zone layout.")
            zones.append(struct.pack('<8s8i', zone_name, *values))
        if not zones:
            raise TableError("No population zones found.")
        return (b'CTWZONE1' + struct.pack('<II', len(zones), len(profiles)) + b''.join(zones) +
                b''.join(struct.pack('<12i', *p) for p in profiles))

    def navigation(self):
        nav, islands = [], []
        for name, regs, _ in self.constant_calls('_ZN12cZoneManager17SetupDefaultZonesEv'):
            is_nav = name.startswith('_ZNK8ZoneImpl10SetNavZone')
            is_island = name.startswith('_ZNK8ZoneImpl13SetIslandZone')
            if not is_nav and not is_island:
                continue
            address = regs.get('x1')
            if address is None:
                raise TableError('Could not resolve navigation zone name.')
            zone_name = self.read(address, 16).split(b'\0', 1)[0]
            if not 1 <= len(zone_name) <= 8:
                raise TableError('Unsupported navigation zone name.')
            if is_nav:
                text, affluence, no_bleed = (regs.get(f'x{i}') for i in range(2, 5))
                if (text is None or not 0 <= text <= 65535 or affluence not in range(4) or no_bleed not in (0, 1)):
                    raise TableError('Unsupported navigation zone arguments.')
                nav.append(struct.pack('<8sHBB', zone_name, text, affluence, no_bleed))
            else:
                island = regs.get('x2')
                if island is None or not 0 <= island <= 255:
                    raise TableError('Unsupported island zone arguments.')
                islands.append(struct.pack('<8sI', zone_name, island))
        if not nav or not islands:
            raise TableError('No navigation or island zones found.')
        return b'CTWNAV1\0' + struct.pack('<II', len(nav), len(islands)) + b''.join(nav + islands)

    def sound(self):
        data = b'CTWSND4\0'
        for name, size in [('gEventInfo', 156 * 16), ('gGears', 20 * 48),
                           ('gCarCollisionEventsLow', 12), ('gCarCollisionEventsMed', 12),
                           ('gCarCollisionEventsHigh', 12)]:
            data += self.symbol_data(name, size)
        # The rev-after-shift table has no exported name in this supported version.
        # then cHorn's five four-step beep patterns and its LoopBeepFadeVal table
        return (data + self.read(0x480920, 16) + self.symbol_data('gPropSfx', 57 * 4) +
                self.symbol_data('gHornPatterns', 80) + self.read(0x48036c, 4) +
                self.read(0x4802e0, 20) + self.read(0x4802f4, 20))   # DoFightGrunt: men's, women's samples

    def render(self):
        angles = b''.join(self.read(a, 16) for a in (0x46a980, 0x469b00, 0x468600, 0x46a450))
        colours = self.symbol_data('TextColours', 92)[:32]
        return b'CTWREND1' + self.read(0x486b04, 36) + self.read(0x486a8c, 24) + angles + colours

    def markers(self):
        # iPosition's 11 marker colours (5-bit r, g, b): sMarker3D::Render and iPosition::ColourSpriteBlips; then
        # ColourSpriteBlips' colour for each blip palette 4..12 (64-bit entries, kept as bytes).
        palettes = bytes(v & 0xFF for v in struct.unpack('<9q', self.read(0x488200, 72)))
        return b'CTWMARK2' + self.read(0x488165, 33) + palettes

    def fonts(self):
        # cFontManager's TextColours: 23 RGBA entries (RenderStrip's 0..7 and the Osaka fonts' 11..20, then the two
        # user colours).
        return b'CTWFONT1' + self.symbol_data('TextColours', 92)

    def saves(self):
        # cSaveGameMgr::ClearCurrentSaveData's two 26-entry tables of 10-bit values, packed three a word into the
        # save game's code section (+0x134 and +0x158).
        return b'CTWSAVE1' + self.read(0x486b7c, 104) + self.read(0x486be4, 104)

    def interiors(self):
        # Script swap initialization, area offsets, and door marker offsets, each a pair of Q12 int32s.
        return b'CTWINT01' + b''.join(self.read(a, 8) for a in (
            0x47f7a8, 0x47df40, 0x47ca20, 0x47a6a0, 0x47e908, 0x47af08, 0x4802d8, 0x478b50, 0x479b00))

    def safehouses(self):
        # Init's three vector/heading loads per entry. Metadata comes from its immediate stores; garage
        # coordinates are either a binary XY pair or an immediate X followed by a binary YZ pair.
        entries = (
            (0x4670b0,0x46a5f0,0x468070,0x4e20,9,0x47c018,None),
            (0x468080,0x469570,0x466bf0,0x3a98,8,0x47f7a0,0x87000),
            (0x467c10,0x4673b0,0x468280,0x2ee0,8,0x47c028,0x19c266),
            (0x466c00,0x4686b0,0x467dd0,10,5,0,None),
            (0x46aad0,0x4670c0,0x466c10,0x2ee0,1,0x47ab20,0x1db000),
            (0x466c20,0x46adb0,0x466940,10,1,0x47b748,None),
            (0x46a0f0,0x468930,0x468090,10,3,0x479e68,None),
            (0x46a380,0x467de0,0x4691e0,10,11,0,None),
            (0x46a8d0,0x469020,0x4675d0,10,6,0x47dd88,None),
            (0x4691f0,0x468b80,0x4670d0,0x2328,4,0,None),
            (0x466e90,0x4686c0,0x4699f0,0x2710,5,0x47ca18,0xfff5b000),
            (0x4697d0,0x466950,0x46a8e0,0x2328,10,0x47d9d0,0xff858000),
            (0x468da0,0x46a100,0x46b010,0x2af8,2,0x47fac0,0xffd2d23e),
            (0x4675e0,0x467a10,0x468940,0x2328,10,0x479628,0xff7f475d),
            (0x466c30,0x46a390,0x469200,0x1f40,7,0x479a18,0xff805800),
            (0x46a3a0,0x469030,0x4670e0,0x1f40,1,0x47a668,0x2f800),
            (0x4675f0,0x469a00,0x46a110,0x1f40,4,0,None),
            (0x4680a0,0x4673c0,0x46a600,0x1f40,2,0,None),
            (0x4686d0,0x46a3b0,0x4686e0,0x1b58,1,0,None),
            (0x469f10,0x4673d0,0x46adc0,0x1f40,4,0,None),
        )
        first = (self.read(0x46a5e0,16) + self.read(0x47e140,8) + bytes(24) +
                 self.read(0x46a0e0,8) + struct.pack('<I',3) + self.read(0x46a0ec,4) +
                 self.read(0x47dd90,8) + struct.pack('<II',1,1))
        out = bytearray(b'CTWSH003' + first)
        for i, (a,b,c,price,kind,garage,x) in enumerate(entries,1):
            coords = bytes(12) if not garage else (self.read(garage,8)+bytes(4) if x is None else
                                                  struct.pack('<I',x)+self.read(garage,8))
            out += self.read(a,16) + self.read(b,16) + self.read(c,16)
            out += struct.pack('<III',price,i,3 if i in (1,4,6,7,8,9) else 1) + coords
            out += struct.pack('<II',kind,int(i in (3,7,13,14,17)))
        return (bytes(out) + self.read(0x4acb50,21*12) + self.read(0x4acc4c,21*4) +
                self.read(0x47ec70,8) + self.read(0x47ca50,8) + self.read(0x47de20,8))

    def garages(self):
        # SpawnProp's dedicated garage box/offset, then GarageManager.Init's 27 Add calls (z is stored as zero).
        rows = ((0x47b910,0),(0x479288,0),(0x47c018,0),(0x479290,0),(0x479e68,0),(0x47b748,0),
                (0x47f408,0),(0x47a658,0),(0x479e70,0),(0x47aef0,0),(0x47e900,0),(0x479620,0),
                (0x47dd88,0),(0x4802c0,0),(0x47e388,3),(0x47c0f0,3),(0x479580,3),(0x47c918,3),
                (0x47ad88,3),(0x47ebb0,3),(0x47c020,2),(0x47a660,2),(0x478b30,2),(0x47a248,2),
                (0x47a250,2),(0x47a258,2),(0x479a10,1))
        return (b'CTWGAR01' + self.read(0x47c708,8) + self.read(0x479ac0,8) +
                b''.join(self.read(address,8)+struct.pack('<II',0,kind) for address,kind in rows))

    def gps(self):
        # cGPS::SetupSpritePalettes' palette map (13 bytes), cGPS::Render's route colours (red, green and blue for
        # palettes 1..12, floats), then CalculateRoute's ResolvePos rectangles: 24-byte entries {x, y, xmin, xmax,
        # ymin, ymax} from 0x4830c8, up to the first whose xmin is -1.
        out = bytearray(b'CTWGPS01' + self.read(0x483518, 13) + self.read(0x483528, 48) + self.read(0x483558, 48) +
                        self.read(0x483588, 48))
        address = 0x4830c8
        while True:
            entry = self.read(address, 24)
            if struct.unpack_from('<i', entry, 8)[0] == -1:
                return bytes(out)
            out += entry
            address += 24
            if len(out) > 165 + 24 * 256:
                raise TableError('The GPS position table has no end.')

    def ped_comments(self):
        # Gender/sample ranges, timing records and initial repeat histories from this verified build.
        return (b'CTWPEDV1' + self.read(0x480370, 2 * 26 * 8) + self.read(0xe00670, 26 * 32) +
                self.read(0xe009b0, 8) + self.read(0xe009c0, 16))

    def gameplay(self):
        # The top-ratio table stores 64-bit integers even though its values fit in Q12 int32.
        top = struct.pack('<6i', *struct.unpack('<6q', self.read(0x487250, 48)))
        return (b'CTWGAME1' + self.read(0x4872c0, 64) + top + self.read(0x481b44, 7) +
                self.read(0x481b4b, 7) + self.read(0x481b52, 52) + self.read(0x481b86, 52) +
                self.read(0x48718e, 10) + self.read(0x469dd0, 16))

    def chainsaw(self):
        # cAudioManager::AddGibSound's four samples (qword_468E00).
        return b'CTWSAW01' + self.read(0x468e00, 16)

    def dumpsters(self):
        # Gui::cDumpsterWeaponStashApp: Init's palette per random-stuff type (dword_485224), LoadDumpsterContents'
        # three trash sprites (dword_48524C), BuildDumpster's ten layouts (qword_485258 the pickup's x, qword_485280
        # and qword_485348 the five items' x and y), then Init's sprite and palette per pickup type (qword_485430,
        # qword_4854C0, 36 each) and the three tables indexed by sprite - 0xF (qword_485550 the outline sprite,
        # dword_4855C4 the random-stuff type, qword_485638 its outline, 29 each). All int32.
        return b'CTWDUMP1' + self.read(0x485224, 492) + self.read(0x485430, 636)

    def vehicles(self):
        # cVehicle::cVehicle's shrapnel colours: 54 vehicle ids (bytes) and their 54 RGB555 colours.
        return b'CTWVEH01' + self.read(0x4870ec, 54) + self.read(0x487122, 108)

    def seats(self):
        # cSeats::mPlansForSeats: the ways into a seat, for each side of the vehicle (the driver's first) and each of the four
        # seats six plans of four operations (int32).
        return b'CTWSEAT1' + self.symbol_data('_ZN6cSeats14mPlansForSeatsE', 0x300)

    def driving(self):
        # gDrivingProps: 103 vehicles, five {acceleration, deceleration} byte pairs each.
        return (b'CTWDRIV4' + self.symbol_data('gDrivingProps', 1030) +
                self.symbol_data('stuckReverse1', 8) + self.symbol_data('stuckReverse2', 8) +
                self.symbol_data('stuckReverseSteer', 80) +
                self.symbol_data('_ZN18cAggressiveDriving8mOffsetsE', 120) +
                self.symbol_data('_ZN18cAggressiveDriving5mNextE', 120) +
                self.read(0x481e00, 64) + self.read(0x487198, 20) +
                # sub_8EC19C's cVehicle collision damage scale; cGotoTargetInVehicleOnNetwork's way points and end mark
                self.read(0x469300, 16) + self.read(0x4676c0, 16) + self.read(0x482134, 88))

    def radio(self):
        # cRadioApp::InitStationIconsAndText and cWavStream's fixed-width filename table, then cWavStream's fade
        # speeds: ProcessAmbience's fade up for each of the 33 streams and its fade out for streams 0x16..0x20.
        icons = self.read(0x484732, 11)
        streams = struct.unpack('<11i', self.read(0x484740, 44))
        labels = struct.unpack('<11i', self.read(0x48476c, 44))
        names = struct.unpack('<11i', self.read(0x484798, 44))
        records = b''.join(struct.pack('<4i', *r) for r in zip(icons, streams, labels, names))
        return (b'CTWRAD3\0' + struct.pack('<II', 11, 33) + self.read(0x484728, 10) + records +
                self.read(0x480b64, 33 * 40) + self.read(0x4809b4, 33 * 4) + self.read(0x480abc, 11 * 4))


    def weather(self):
        # cTimeCycle::msWeatherChanceTable (8 weathers x 8 percentages) and UpdateLightning's five thunder sounds.
        return b'CTWWTHR1' + self.read(0x48702c, 64) + self.read(0x48706c, 20)

    def wanted(self):
        # cWantedRating's level table (8 x {u16 threshold, u8 roadblock %, u8 stinger %}), the 26 crime records,
        # cVehicle::HandlePlayerCrime's 13 crime types, cCopProperties' seven-level tables and the failed-probation
        # frames per lost takedown.
        cop = b''.join(self.symbol_data(name, 28) for name in ('_ZN14cCopProperties19mTakeDownsPerCopCarE',
                                                        '_ZN14cCopProperties35mRatingToSubtractOnReachingMaxLevelE',
                                                        '_ZN14cCopProperties15mTakeDownHealthE',
                                                        '_ZN14cCopProperties24mCopMaximumCarsWhenInCarE',
                                                        '_ZN14cCopProperties25mCopMaximumCarsWhenOnFootE',
                                                        '_ZN14cCopProperties26mCopMultiplierTimes10InCarE',
                                                        '_ZN14cCopProperties27mCopMultiplierTimes10OnFootE',
                                                        '_ZN14cCopProperties19mPercentageRamBlockE',
                                                        '_ZN14cCopProperties24mnChanceOfFlipPercentageE',
                                                        '_ZN14cCopProperties16mTargetSpeedMultE',
                                                        '_ZN14cCopProperties27mProbationaryHidePercentageE',
                                                        '_ZN14cCopProperties41mCarToPlayerOnFootArrivalOffsetMultiplierE'))
        return (b'CTWWANT1' + self.read(0x481568, 32) + self.read(0x48785e, 26 * 2) + self.read(0x4871f4, 13 * 4) +
                cop + self.symbol_data('_ZN14cCopProperties38mFailedProbationFramesPerMinusTakedownE', 4))

    def shards(self):
        # Gui::RenderScreenShards' nine Gui::ShardEffect<n> sets: {int count; pad; records}, each record
        # {start vertices, end vertices, int count; pad} of (x, y, u, v) int16 vertices.
        data = b'CTWSHRD1'
        for n in range(1, 10):
            name = f'_ZN3Gui12ShardEffect{n}E'
            header = self.symbol_data(name, 16)
            count = struct.unpack_from('<i', header)[0]
            if not 0 < count <= 64:
                raise TableError(f'Unexpected layout for {name}.')
            records = self.pointer(self.symbols[name]['st_value'] + 8)
            data += struct.pack('<I', count)
            for k in range(count):
                record = records + 24 * k
                vertices = struct.unpack('<i', self.read(record + 16, 4))[0]
                if not 0 < vertices <= 16:
                    raise TableError(f'Unexpected layout for {name}.')
                data += struct.pack('<I', vertices)
                data += self.read(self.pointer(record), 8 * vertices) + self.read(self.pointer(record + 8), 8 * vertices)
        return data

    def weapons(self):
        # cWeaponInfo::msWeaponInfos (28 records of 60 bytes), cWeaponManager::GetDefaultWeaponAmmo's table and
        # cBulletTraces::AddTrace's three trace lifetimes.
        return b'CTWWPN01' + self.read(0x487918, 28 * 60) + self.read(0x487fc2, 28 * 2) + self.read(0x4878ec, 12)


def extract_tables(binary):
    game = GameBinary(binary)
    return {'population_tables.bin': game.population(), 'navigation_tables.bin': game.navigation(), 'sound_tables.bin': game.sound(),
            'render_tables.bin': game.render(), 'gameplay_tables.bin': game.gameplay(),
            'radio_tables.bin': game.radio(), 'restart_tables.bin': game.restart(),
            'weather_tables.bin': game.weather(), 'weapon_tables.bin': game.weapons(),
            'wanted_tables.bin': game.wanted(), 'shard_tables.bin': game.shards(),
            'driving_props.bin': game.driving(), 'ped_comments.bin': game.ped_comments(),
            'marker_tables.bin': game.markers(), 'font_tables.bin': game.fonts(),
            'save_tables.bin': game.saves(), 'gps_tables.bin': game.gps(), 'interior_tables.bin': game.interiors(),
            'safehouse_tables.bin': game.safehouses(), 'garage_tables.bin': game.garages(),
            'vehicle_tables.bin': game.vehicles(), 'chainsaw_tables.bin': game.chainsaw(),
            'dumpster_tables.bin': game.dumpsters(), 'seat_tables.bin': game.seats()}
