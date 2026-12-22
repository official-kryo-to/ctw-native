# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""fleet_verify.py: build and test a worktree's commits when many agents share one machine. Nobody builds in their own
worktree: a full build takes a gigabyte and every core. The commit goes through a few shared build slots instead.

  python scripts/fleet_verify.py --syntax       type-check the .cpp files changed since main, in seconds, without a slot
  python scripts/fleet_verify.py                port_check, then wait for a slot, build HEAD there, ctest, a headless run
  python scripts/fleet_verify.py --fix          the same without port_check: for a bug fix, which ports no routine to account for

Run the second with the Bash tool's run_in_background: it can wait a long time for a slot. A pass prints VERIFIED <sha>.
"""
import argparse
import json
import os
import shlex
import subprocess
import sys
import time
from pathlib import Path

FLEET = Path(os.environ.get('CTW_FLEET', r'C:/Users/union/Documents/GitHub/ctw-fleet'))
SLOTS = 3
STALE = 45 * 60


# the builds and tests give way to whatever else the machine is doing (children inherit this priority on Windows)
GENTLE = getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0)


def run(cmd, cwd=None, timeout=None):
    return subprocess.run(cmd, creationflags=GENTLE, cwd=cwd, text=True, encoding='utf-8', errors='replace', stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, timeout=timeout)


def root():
    return Path(run(['git', 'rev-parse', '--show-toplevel']).stdout.strip())


def main_repo():
    common = Path(run(['git', 'rev-parse', '--git-common-dir']).stdout.strip())
    return (root() / common).resolve().parent


def syntax():
    here = root()
    changed = [p for p in run(['git', 'diff', '--name-only', 'main...HEAD']).stdout.split() +
               run(['git', 'diff', '--name-only']).stdout.split() + run(['git', 'ls-files', '-o', '--exclude-standard']).stdout.split()
               if p.endswith('.cpp')]
    slot = FLEET / 'slot0'
    db = json.loads((slot / 'port' / 'build' / 'compile_commands.json').read_text(encoding='utf-8'))
    by_file = {}
    for entry in db:
        file = Path(entry['file']).as_posix()
        rel = file.split('/slot0/', 1)[-1]
        by_file[rel] = entry
    sample = next(v for k, v in by_file.items() if k.endswith('game/kena01.cpp'))
    failed = 0
    for rel in sorted(set(changed)):
        entry = by_file.get(rel, sample)
        # (posix=False: the compiler's path has backslashes)
        args = entry.get('arguments') or [a.strip('"') for a in shlex.split(entry['command'], posix=False)]
        if 'ccache' in Path(args[0]).name:
            args = args[1:]
        out, skip = [], False
        for a in args:
            if skip:
                skip = False
                continue
            if a == '-o':
                skip = True
                continue
            if a in ('-c', '-MD', '-MT', '-MF', '-MQ') or a.endswith('.cpp') or a.endswith('.obj'):
                if a in ('-MT', '-MF', '-MQ'):
                    skip = True
                continue
            # the headers of this worktree, not the slot's (the generated ones and _deps stay in the slot's build)
            out.append(a.replace((slot / 'port' / 'game').as_posix(), (here / 'port' / 'game').as_posix())
                        .replace((slot / 'port' / 'src').as_posix(), (here / 'port' / 'src').as_posix())
                        .replace((slot / 'ctw-modkit').as_posix(), (here / 'ctw-modkit').as_posix()))
        result = run(out + ['-fsyntax-only', '-w', str(here / rel)], cwd=str(here))
        print(f'{rel}: {"ok" if result.returncode == 0 else "FAILED"}')
        if result.returncode:
            print(result.stdout[-6000:])
            failed = 1
    return failed


def take_slot():
    """Wait for a slot: mkdir is the lock; one whose holder died goes after STALE seconds."""
    announced = False
    while True:
        for i in range(SLOTS):
            lock = FLEET / f'slot{i}.lock'
            try:
                lock.mkdir()
                (lock / 'holder').write_text(f'{root()} {time.time()}\n', encoding='utf-8')
                return i, lock
            except FileExistsError:
                try:
                    if time.time() - lock.stat().st_mtime > STALE:
                        for f in lock.iterdir():
                            f.unlink()
                        lock.rmdir()
                except OSError:
                    pass
        if not announced:
            print('waiting for a build slot', flush=True)
            announced = True
        time.sleep(30)


def take_screen():
    """One slot at a time opens windows: they take the keyboard focus from each other."""
    lock = FLEET / 'screen.lock'
    while True:
        try:
            lock.mkdir()
            return lock
        except FileExistsError:
            try:
                if time.time() - lock.stat().st_mtime > 10 * 60:
                    lock.rmdir()
            except OSError:
                pass
            time.sleep(2)


def window_tests(listing):
    """The tests of `ctest --show-only=json-v1` that hold the resource sdl_window."""
    return [t['name'] for t in json.loads(listing).get('tests', [])
            if any(p['name'] == 'RESOURCE_LOCK' and 'sdl_window' in p['value'] for p in t.get('properties', []))]


def ctest(build, jobs):
    """Every test: those without a window first, then the others with the screen to themselves. (passed, output)"""
    base = ['ctest', '--output-on-failure', '--timeout', '300']
    listing = run(['ctest', '--show-only=json-v1'], cwd=str(build)).stdout
    names = '^(' + '|'.join(window_tests(listing[listing.index('{'):])) + ')$'
    first = run(base + [f'-j{jobs}', '-E', names], cwd=str(build), timeout=20 * 60)
    lock = take_screen()
    try:
        second = run(base + ['--no-tests=error', '-R', names], cwd=str(build), timeout=20 * 60)
    finally:
        lock.rmdir()
    tail = [line for part in (first, second) for line in part.stdout.splitlines()[-25:]]
    return not first.returncode and not second.returncode, '\n'.join(tail)


def verify(fix=False):
    here = root()
    head = run(['git', 'rev-parse', 'HEAD']).stdout.strip()
    if fix:
        print('--fix: port_check skipped', flush=True)
    else:
        check = run([sys.executable, str(here / 'scripts' / 're' / 'port_check.py')], cwd=str(here))
        print(check.stdout, flush=True)
        if check.returncode:
            print('NOT VERIFIED: port_check failed')
            return 1
    index, lock = take_slot()
    try:
        slot = FLEET / f'slot{index}'
        build = slot / 'port' / 'build'
        checkout = run(['git', 'checkout', '--detach', '--force', head], cwd=str(slot))
        if checkout.returncode:
            print(checkout.stdout)
            print('NOT VERIFIED: the slot could not check out')
            return 1
        print(f'slot {index}: building {head[:9]}', flush=True)
        made = run(['cmake', '--build', str(build), '--', '-j4'], cwd=str(slot), timeout=40 * 60)
        if made.returncode:
            lines = [l for l in made.stdout.splitlines() if 'error' in l.lower() or 'FAILED' in l]
            print('\n'.join(lines[:40]))
            print('NOT VERIFIED: the build failed')
            return 1
        passed, output = ctest(build, 4)
        print(output)
        if not passed:
            print('NOT VERIFIED: tests failed')
            return 1
        env = dict(os.environ, CTW_HEADLESS='1')
        data = main_repo() / 'port' / 'data'
        game = build / 'GTACTW.exe'
        # kena01, and every mission the commits touch
        touched = run(['git', 'diff', '--name-only', 'main...HEAD', '--', 'port/game/missions'], cwd=str(here)).stdout.split()
        for mission in ['kena01'] + sorted({Path(p).stem for p in touched if p.endswith('.cpp') and (here / p).exists()}):
            smoke = subprocess.run(creationflags=GENTLE, args=[str(game), '--data', str(data), '--mission', mission, '--frames', '600',
                                    '--shot', str(FLEET / f'slot{index}.bmp')], cwd=str(build), env=env, text=True,
                                   encoding='utf-8', errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
            if smoke.returncode or f'no mission {mission}' in smoke.stdout:
                print(smoke.stdout[-3000:])
                print(f'NOT VERIFIED: the headless run of {mission} exited {smoke.returncode}')
                return 1
        for f in build.glob('saves/savegame*'):
            f.unlink()
        print(f'VERIFIED {head}')
        return 0
    except subprocess.TimeoutExpired as e:
        print(f'NOT VERIFIED: timed out: {e.cmd}')
        return 1
    finally:
        for f in lock.iterdir():
            f.unlink()
        lock.rmdir()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--syntax', action='store_true')
    parser.add_argument('--fix', action='store_true')
    args = parser.parse_args()
    sys.exit(syntax() if args.syntax else verify(args.fix))
