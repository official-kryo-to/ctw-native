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
