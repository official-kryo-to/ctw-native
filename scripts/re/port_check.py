# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""port_check.py: the mechanical half of AGENTS.md's porting protocol. It cannot tell that a port is right; it does
refuse what cannot be: names the binary does not have, calls and constants nobody accounted for, words that admit a
guess, a change with no test.

  python scripts/re/port_check.py --skeleton SYMBOL...     writes .port-ledger.txt: every call and constant to account for
  python scripts/re/port_check.py                          checks the commits since main against the filled-in ledger

The ledger (.port-ledger.txt, local, not committed) has one line for each thing in the listing:

  symbol _ZN4cGPS7ProcessEv
  call _ZN4cGPS9ShowRouteEb | ported port/game/gpsroute.cpp:310
  call _ZN7cScreen4FlipEv | not ported: the port has no second screen
  const 0x3B33 | port/game/vehicle.cpp:1612
  const 0x8000 | not a value: the target's flag bit, tested in port/game/gpsroute.cpp:88
  call _ZN5cPool4FreeEPv | none: the pool's memory (a std::vector here)

A `ported` line's file and line must exist, and that line must be near code the commits added or changed. A `not ported`
call's Class::Method must appear in a `Not ported` comment the commits added. A constant must appear in the added lines
(in hex or decimal) or say why not. A line still saying TODO fails.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import trace as listing  # noqa: E402

LEDGER = '.port-ledger.txt'
GUESS = re.compile(r'\b(approximat\w*|roughly|close enough|good enough|placeholder|stand-?in|stub(bed)?|todo|fixme|hack|'
                   r'for now|simplif\w*|heuristic|fake\w*|best guess|probably|should be fine|seems to|i think|'
                   r'mimic\w*|emulat\w*|similar to the original|looks like)\b', re.I)
NAME = re.compile(r'\b([cis][A-Z]\w+)::(~?\w+)')
# registers and stack frames are not values; immediates this small are field sizes and loop steps
SMALL = 0x100
LOCAL_ONLY = ('analysis/', 'input/', 'port/data/', 'dist/', 'tools/', 'portlogs/')
BINARY = re.compile(r'\.(so|apk|obb|wad|toc|pak|gxt|bin|asm|i64|idb|bmp|png|jpg|mp3|mp4|exe|dll)$', re.I)


def git(*args, cwd=None):
    return subprocess.check_output(['git', *args], cwd=cwd, text=True, encoding='utf-8', errors='replace')


def demangled_names(lines):
    """Every Class::Method the listing's comments and symbols name."""
    names = set()
    for line in lines:
        for m in re.finditer(r'\b([A-Za-z_]\w*)::(~?\w+)\(', line):
            names.add(m.group(1) + '::' + m.group(2))
    return names


def mangled_name(sym):
    """_ZN4cGPS7ProcessEv -> cGPS::Process (nested names keep their last two parts)."""
    m = re.match(r'_ZN?K?((?:\d+\w+?)+)E?', sym)
    if not m:
        return sym
    parts, s = [], sym[2:]
    s = s.lstrip('NK')
    while s and s[0].isdigit():
        n = re.match(r'\d+', s).group(0)
        parts.append(s[len(n):len(n) + int(n)])
        s = s[len(n) + int(n):]
    return '::'.join(parts[-2:]) if parts else sym


def things(body):
    """The calls and the constants of a function's instructions."""
    calls, consts = [], []
    for ins in body[1:]:
        m = re.match(r'(BL|B)\s+\.?(_Z\w+)', ins)
        if m:
            # (the allocators and weak pointers have no counterpart to account for)
            if m.group(2) not in calls and not re.search(r'cMemoryManager|dlEPv$|cWeakProxy|cWeakPtrBase|cPool8Allocate', m.group(2)):
                calls.append(m.group(2))
            continue
        if re.search(r'\[(SP|X29)\b', ins):       # the stack frame
            continue
        if re.match(r'(ADD|SUB)\s+X\d+, X\d+, #', ins):   # the address of a field
            continue
        if re.match(r'(ADD|SUB)\s+\w+, (SP|X29)\b', ins):
            continue
        if re.search(r'\[X\d+,\s*#', ins):        # a field's offset: the ledger's calls and the port's struct say what
            continue
        text = ins.split(';')[0]
        for h in re.findall(r'#(-?0x[0-9A-Fa-f]+|-?\d+)(?:,LSL#(\d+))?', text):
            v = int(h[0], 0) << int(h[1] or 0)
            if abs(v) >= SMALL and hex(v) not in consts:
                consts.append(hex(v))
    return calls, consts


def skeleton(symbols):
    lines, index = listing.load()
    out, seen_calls, seen_consts = [], set(), set()
    for sym in symbols:
        body = listing.dump(lines, index, sym)
        if body[-1].endswith('NOT FOUND'):
            sys.exit(sym + ' is not in the listing: use the mangled name as it starts a line there')
        calls, consts = things(body)
        out.append('symbol ' + sym)
        for c in calls:
            if c not in seen_calls:
                seen_calls.add(c)
                out.append(f'call {c} | TODO')
        for c in consts:
            if c not in seen_consts:
                seen_consts.add(c)
                out.append(f'const {c} | TODO')
        indirect = sum(1 for i in body if i.startswith('BLR') or re.match(r'BR\s', i))
        if indirect:
            out.append(f'# {sym}: {indirect} virtual or indirect calls: name each target in the commit message (grep SYMBOL_ptr)')
    Path(LEDGER).write_text('\n'.join(out) + '\n', encoding='utf-8')
    print(f'{LEDGER}: {len(seen_calls)} calls, {len(seen_consts)} constants to account for')


def added_lines(base):
    """{path: {line number: text}} for what the commits added."""
    diff = git('diff', '--unified=0', '--no-color', base + '...HEAD')
    out, path, n = {}, None, 0
    for line in diff.splitlines():
        if line.startswith('+++ '):
            path = None if line.endswith('/dev/null') else line[6:]
            if path:
                out.setdefault(path, {})
        elif line.startswith('@@'):
            n = int(re.search(r'\+(\d+)', line).group(1))
        elif line.startswith('+') and path:
            out[path][n] = line[1:]
            n += 1
    return out


def check(base):
    errors, warnings = [], []
    if git('status', '--porcelain', '--untracked-files=no').strip():
        errors.append('uncommitted changes: commit them, this checks the commits')
    changed = git('diff', '--name-only', base + '...HEAD').split()
    if not changed:
        errors.append('no commits since ' + base)
    added = added_lines(base)
    all_text = {p: '\n'.join(t.values()) for p, t in added.items()}
    code = {p: t for p, t in added.items() if p.startswith(('port/', 'ctw-modkit/', 'tests/'))}

    for p in changed:
        if p.startswith(LOCAL_ONLY) or BINARY.search(p):
            errors.append(f'{p}: local data or a binary does not belong in a commit')
    lines_added = sum(len(t) for t in added.values())
    # a foundation task (the brief says so) sets CTW_PORT_MAX_LINES; each of its commits still stays at 900 or less
    limit = int(os.environ.get('CTW_PORT_MAX_LINES', '900'))
    if lines_added > limit:
        errors.append(f'{lines_added} lines added: one routine family at a time, at most {limit} lines')
    # (a merge of main brings main's own lines, which are not this branch's; the total above still counts what it adds)
    for sha in git('rev-list', '--no-merges', base + '..HEAD').split():
        stat = git('show', '--numstat', '--format=', sha)
        commit_added = sum(int(l.split()[0]) for l in stat.splitlines() if l.split() and l.split()[0].isdigit())
        if commit_added > 900:
            errors.append(f'commit {sha[:9]} adds {commit_added} lines: split it, 900 at most per commit')

    listing_lines, index = listing.load()
    names = listing.cached('names') if isinstance(listing_lines, listing.Listing) else demangled_names(listing_lines)
    for p, ls in code.items():
        for n, text in ls.items():
            comment = text.split('//', 1)[1] if '//' in text else ''
            if GUESS.search(comment):
                errors.append(f'{p}:{n}: a guess in a comment ("{GUESS.search(comment).group(0)}"): port it or stop at that '
                              'boundary with Not ported: <what> (<why>)')
            for m in NAME.finditer(comment):
                name = m.group(1) + '::' + m.group(2)
                if name not in names:
                    errors.append(f'{p}:{n}: {name} is not in the binary')
            before = text.split('//')[0]
            if re.match(r'\s*\(void\)\s*\w+\s*;', before) and p.startswith('port/'):
                errors.append(f'{p}:{n}: a result thrown away: a value nothing uses is not ported. Use it, or do not compute it')
            if re.search(r'\bprintf\s*\(', before) and p.startswith('port/'):
                errors.append(f"{p}:{n}: printf in the game: the original's debug Printf is not ported, say so in a comment")
            if re.search(r'\d\.\d+f?\b', text.split('//')[0]) and p.startswith('port/'):
                warnings.append(f'{p}:{n}: a float in new code: the original is fixed point unless its listing says otherwise')

    tests = [p for p in changed if p.startswith('tests/')]
    if not tests:
        errors.append('no change under tests/: every port needs a regression test on synthetic data')
    elif not any(re.search(r'\bcheck\(|\bassert|EXPECT|REQUIRE', all_text.get(p, '')) for p in tests):
        errors.append('the test change asserts nothing')

    if ('scripts/extract_tables.py' in changed) != ('porter/core/src/tables.rs' in changed):
        errors.append('tables change in both scripts/extract_tables.py and porter/core/src/tables.rs, with the same bytes')
    plugin = [Path('port/game/ctw_plugin.h'), Path('ctw-modkit/include/ctw_plugin.h')]
    if plugin[0].read_bytes().replace(b'\r\n', b'\n') != plugin[1].read_bytes().replace(b'\r\n', b'\n'):
        errors.append('the two ctw_plugin.h differ')
    for p, ls in added.items():
        if p.startswith('port/src/') and any(re.search(r'#include\s+"(game|\.\./game)', t) for t in ls.values()):
            errors.append(f'{p}: the engine does not include the game')

    message = git('log', '--format=%B', base + '..HEAD')
    for word in ('Ported:', 'Not ported:', 'Verified:'):
        if word not in message:
            errors.append(f'the commit message needs a "{word}" section')

    ledger = Path(LEDGER)
    symbols = []
    if not ledger.exists():
        errors.append(f'no {LEDGER}: start with --skeleton SYMBOL...')
    else:
        entries = {}
        for raw in ledger.read_text(encoding='utf-8').splitlines():
            line = raw.strip()
            if not line or line.startswith('#'):
                continue
            if line.startswith('symbol '):
                symbols.append(line.split()[1])
                continue
            m = re.match(r'(call|const)\s+(\S+)\s*\|\s*(.*)', line)
            if not m:
                errors.append(f'{LEDGER}: cannot read "{line}"')
                continue
            kind, what, how = m.groups()
            entries[(kind, what)] = how
            if how.upper().startswith('TODO') or not how:
                errors.append(f'{LEDGER}: {what} is not accounted for')
                continue
            if kind == 'call':
                if how.startswith('ported'):
                    m2 = re.match(r'ported\s+(\S+):(\d+)', how)
                    if not m2:
                        errors.append(f'{LEDGER}: {what}: "ported file:line"')
                    elif not Path(m2.group(1)).exists() or int(m2.group(2)) > len(Path(m2.group(1)).read_bytes().splitlines()):
                        errors.append(f'{LEDGER}: {what}: no such place {m2.group(1)}:{m2.group(2)}')
                elif how.lower().startswith(('not ported', 'none:', 'stack', 'runtime')):
                    method = mangled_name(what)
                    # a call inside a routine that is not ported as a whole ("not ported: in X::Y ...") is covered
                    # by X::Y's one comment: no comment per helper
                    inside = re.search(r'\bin (?:the )?([A-Za-z_]\w*::\w+|[A-Za-z_]\w+)', how)
                    names = {method.split('::')[-1]} | ({inside.group(1).split('::')[-1]} if inside else set())
                    if how.lower().startswith('not ported') and not any(
                            any(n in text for n in names) and re.search(r'not ported', text, re.I)
                            for text in code_text(code)):
                        errors.append(f'{LEDGER}: {what}: no added Not ported comment names {" or ".join(sorted(names))}')
                else:
                    errors.append(f'{LEDGER}: {what}: "ported file:line" or "not ported: why"')
            else:
                try:
                    forms = const_forms(int(what, 0))
                except ValueError:
                    errors.append(f'{LEDGER}: bad constant {what}')
                    continue
                if not how.lower().startswith('not a value') and not any(
                        any(f in text.lower() for f in forms) for text in code_text(code)):
                    errors.append(f'{LEDGER}: constant {what} is in no added line: use it, or "not a value: why"')
        lines2, index2 = listing_lines, index
        for sym in symbols:
            body = listing.dump(lines2, index2, sym)
            if body[-1].endswith('NOT FOUND'):
                errors.append(f'{sym} is not in the listing')
                continue
            calls, consts = things(body)
            for c in calls:
                if ('call', c) not in entries:
                    errors.append(f'{LEDGER}: the listing of {sym} calls {c}: account for it')
            for c in consts:
                if ('const', c) not in entries:
                    errors.append(f'{LEDGER}: the listing of {sym} has {c}: account for it')
        if not symbols:
            errors.append(f'{LEDGER} names no symbol')
        for sym in symbols:
            short = mangled_name(sym)
            if not any(short in text for text in code_text(code)):
                warnings.append(f'{short} is named in no added comment (name it only when ported in full)')

    for w in warnings:
        print('warning: ' + w)
    for e in errors:
        print('ERROR: ' + e)
    print(f'port_check: {len(errors)} errors, {len(warnings)} warnings; {lines_added} lines added, {len(symbols)} symbols')
    return 1 if errors else 0


def code_text(code):
    for ls in code.values():
        yield from ls.values()


def const_forms(v):
    return {hex(v).lower(), str(v), hex(abs(v)).lower(), str(abs(v))}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--skeleton', nargs='+', metavar='SYMBOL')
    parser.add_argument('--base', default='main')
    args = parser.parse_args()
    if args.skeleton:
        skeleton(args.skeleton)
    else:
        sys.exit(check(args.base))
