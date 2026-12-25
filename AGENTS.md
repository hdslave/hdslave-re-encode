# Notes for coding agents

**hdslave re:encode** is a CLAP effect for the TORAIZ SP-16, to the sp16plugins standard (SPEC 0.2). Its CLAP id is in
`src/plugins.h`. The SP-16 build is `re-encode.clap`: 32-bit ARM, soft-float calling convention, glibc 2.13 or older.

## Rules

- **Fixed for saved projects** once released: parameter ids, choice orders, ranges, program keys, the order of
  `kInProgram`, and the state after the parameters. Add new ones at the end.
- **Same output for every block size.** What is worked out less than once a frame happens every 16 frames from the last
  reset. `tests/plugin_test.cpp` plays every program in split blocks and in place, and compares them exactly.
- **The audio thread** never allocates, locks or opens files. It owns the thirty programs and the sounding values. Panel
  edits reach it in order through one queue, each with the program it is for, and a preset is an entry of the same queue
  (`act()`). A project is handed over as one `Load`. The main thread copies one moment with `moment()`, which also applies
  what still waits: whatever `syncParams()` does with an entry, `ReEncode::read()` has to do too. Never pass values one by one
  beside these ways: the `handover`, `crossings` and `moments` tests hold what went wrong when they were. After a change
  here run `re-encode-plugin-test <plug-in> --anything 5000` too, a few minutes of random steps.
- **A program changes in the audio thread**, at any frame, from the host, a key or the panel. Its new values are reported to
  the host with `CLAP_EVENT_DONT_RECORD`. A state load must not look like a program change.
- **Cores** are in `src/dsp/cores.cpp`, their names and texts in `src/words.cpp`. All randomness is a function of the place and
  the cycle. A core that is not chosen costs nothing. The order of cores and operators is fixed like a parameter's choices.
- **Text in a program** (the formula) is eight more values per program, after `kParams`. They have no parameter ID, so the
  host does not see them.
- **No globals with state.** A host may run several instances on different threads.
- **No fused multiply-adds** in `src/dsp/`, so that every build gives the same bits.
- **Cost.** A block of 64 frames has 1,451 µs for the whole host. Count instructions with `tools/cost.sh` before and after a
  change to `src/dsp/`. Avoid integer divides, 64-bit conversions and libm calls in loops.
- **Panel.** A terminal: one accent colour, strokes and dots of 2 px or more, since hosts shrink the page to 69 %. A partial
  repaint must give the same picture as a full one. Show nothing that a host shows around the panel anyway.
- **Names.** No trademarks in the plug-in's name, programs, panel or art. The effect it learned from is named in
  `THIRD_PARTY.md` and `docs/design.md` only.
- **Nothing from the SP-16's own firmware** goes into this repository.
- **Commits** use Conventional Commits and the no-reply address. Pushing, releases and names wait for the owner's word.

## Check

```sh
cmake -S . -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

Then `tools/unit-check.sh` in the SP-16 toolchain container and `tools/sanitize.sh` on Linux. See the README.
