# Repository instructions

Read CONTRIBUTING.md before changing code.

- Keep edits within the requested scope and preserve other contributors' work.
- Keep engine (`port/src`), game (`port/game`), showcase and mod kit separate.
- Verify behavior from evidence and state assumptions.
- Never commit game assets, binaries, decompiler exports or extracted lookup tables.
- Run the relevant build and tests before finishing.
- Keep the two `ctw_plugin.h` copies identical and public APIs append-only.

## Porting protocol

The port is 1:1 with the original `libGame.so`. Nothing is approximated or invented.

- Port from the disassembly in front of you: `python scripts/re/trace.py SYMBOL` (the local listing
  `analysis/.i64_cache/libGame.so.asm`), `python scripts/re/callers.py SYMBOL`. Never from memory, an earlier summary
  or what the routine probably does. Re-read the listing when a session resumes from a summary.
- Account for every call, branch, constant and field in the function: each maps to port code or to an explicit
  `Not ported: <what> (<why>)` comment. Check every callback and vtable target too (grep `SYMBOL_ptr`).
- Read constants and tables from the binary (`scripts/extract_tables.py`'s `GameBinary.read`); the listing hides
  trailing zero bytes. Tables the port needs are extracted at setup, in both `scripts/extract_tables.py` and
  `porter/core/src/tables.rs`, with the same bytes.
- Keep the arithmetic: shift widths, signed against unsigned compares (`B.CS`/`B.HI` are unsigned), truncation, 32-
  against 64-bit, the order of operations and the order of side effects.
- When something the original depends on is missing from the port, port it or stop at that boundary and say so.
  Never fake its result with a stand-in, a constant or a "close enough" behaviour.
- Name `Class::Method` in a comment only for behaviour ported in full.
- Prove it: a regression test that needs no game data (synthetic inputs) and a headless run. The commit message lists
  what was ported and what was not, and why.
- Write patch scripts with a file tool, not a shell heredoc (heredocs mangle `\n`).
- Account for it in a ledger: `python scripts/re/port_check.py --skeleton SYMBOL...` lists every call and constant of the
  routines, fill in where each went, and `python scripts/re/port_check.py` refuses names the binary does not have, calls
  and constants nobody accounted for, words that admit a guess, and a change with no test.

## Working as one of many agents

When a task says it is part of a fleet, AGENTS.md above still holds, and also:

- One family of routines, the one named in the task, at most 900 added lines (a foundation task says so in its brief
  and sets `CTW_PORT_MAX_LINES`; each of its commits still adds 900 at most). Found something else wrong? Say so in the
  report; do not fix it here. Do not touch code the task does not need; no reformatting, no renames.
- If what the task needs from the port is missing and it is more than the task itself, stop: make the part you can, with
  `Not ported: <what> (<why>)` at the boundary, or report that nothing can be done. A commit that adds nothing true is
  worse than no commit; "nothing to do, because ..." with evidence is a good result.
- The port must reach it: a routine nothing calls is not ported. Name the caller. Same for a test: it runs in `ctest`.
- It must change what the game does. A value computed and dropped, a function called for nothing, a removed "not ported"
  note over code with no effect: that is not a port, however exact its arithmetic. The test asserts the effect on game
  state (health, position, a flag something reads), not only the arithmetic of a helper. If the effect needs a part of the
  port that is missing and too big for this task, do not commit a shell: report it, with what is missing.
- Do not write `Not ported` comments to satisfy the ledger. A ledger line for an iterator's internals or a compiler's helper
  says `none: why`. A `Not ported` comment is for behaviour the player or the game would notice: one for a routine left
  out, and its own calls' ledger lines say `not ported: in Class::Method` (that one comment covers them).
- Do not build in your worktree. `python scripts/fleet_verify.py --syntax` to type-check, then commit, then
  `python scripts/fleet_verify.py` (run_in_background: it may queue for a build slot). Only `VERIFIED <sha>` counts.
- `scripts/re/trace.py`, `callers.py` and `binread.py` read the local listing and binary from any worktree. Do not paste
  listings into comments or commits, and never commit what they print as data.
- Do not commit to main, push, or merge. Leave your commits on your worktree's branch; the integrator takes them.
- The steps: `scripts/re/find.py TEXT` finds symbols, `trace.py SYMBOL` prints instructions, `callers.py SYMBOL` the callers,
  `binread.py ADDRESS COUNT [i32|q12..]` constants. Read the callees and the port code before writing. Fill in the ledger.
  Keep the arithmetic exact. Test on synthetic data in `tests/`. `fleet_verify.py --syntax`, commit with sections `Ported:`,
  `Not ported:` and `Verified:` ending `Co-Authored-By: Claude Haiku 5.5 <noreply@anthropic.com>`, then `fleet_verify.py` in
  the background, fixing what it reports, until `VERIFIED <sha>` or you can say exactly why not.
- Report only what happened: the branch and sha, what was ported, what was not and why, what `fleet_verify` printed last.
  If it is not verified, say so. Five lines at most.
