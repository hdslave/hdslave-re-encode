# hdslave re:encode

re:encode is a programmable 12-bit memory effect for the TORAIZ SP-16. It writes the sound into a short, coarse memory and
reads it back in the wrong order. Two instructions of sixteen bits each decide what happens in between: echoes, stutters,
reverse, half speed, chorus, scratching, crushed bits, talking loops and plain digital ruin.

Around the memory sit the parts that give it its tone: input gain into a limiter and a soft clipper, a clock that runs from
standstill to 352.8 kHz with no filter to hide what a slow one does, a filter you can put in three places, and a feedback
loop that goes past 100 %.

It has the controls of a well-known 12-bit effect plug-in and follows that plug-in's public documentation
([credits](THIRD_PARTY.md)). The code, the panel and the thirty programs are new.

[**Download re:encode 0.1.0 for the SP-16**](https://github.com/hdslave/hdslave-re-encode/releases/download/v0.1.0/re-encode-0.1.0-SP-16.zip)
· [Release notes](https://github.com/hdslave/hdslave-re-encode/releases/tag/v0.1.0)
· [SHA-256](https://github.com/hdslave/hdslave-re-encode/releases/download/v0.1.0/SHA256SUMS.txt)

The download is version 0.1.0. The new panel, Duck and revised programs shown here are in development.
Hardware testing is still pending. Keep a copy of your project before saving it with the development build.

![The code page](docs/panel/code.png)

## First steps

1. Put re:encode in a track's effect slot and play a loop. A0 plays a quarter on the left and a dotted eighth on the right.
2. Turn the selector to go through the thirty programs. A has dub echoes and taps, B cuts up the beat and C moves the pitch and clock.
3. Try **A1 Low Orbit**. Drag **mix** in the header to blend in the echoes. On **signal**, raise **duck** to
   hear the kick more clearly between repeats.
4. Try **B8 Borrowed Time** for two bars. Listen for a short roll in each bar and a longer fill every other bar.
   Tap a step caption such as **back** to advance it to the next action.
5. On **code**, tap a bit. Tap an instruction's name for the next operator, and slide sideways on its digits to turn them.
6. Tap **core cpu** and choose another core. The same two instructions then do something else.
7. On **clock**, tap **free** and drag on the ruler. Slow clocks sound dark and gritty and make every delay longer.
8. Tap **protect** to stop writing. What is in the memory repeats, and the instructions now cut up a loop. It goes on after
   STOP too. Tap **protect** again to let it end.

The selector's push is **RESET**: the memory starts again from its first place, empty unless it is protected. While a song plays
with sync on, the song says where in the memory it is. RESET empties it then and does not move it.

## Play the bits and the clock

Start on **B0 Side Step**. The top row repeats an eighth. The lower row swaps neighbouring sixteenths.
Play one hit on the downbeat and listen for two answers and a gap. For a blank starting rhythm, tap both
lit bits once to clear them, or enter `and 0000 xor 0000` on **tty**.

1. On **code**, press the third dot from the left in the top row. Slide to the fourth and fifth dots.
   The repeat goes from eighths to sixteenths to thirty-seconds. Each bit returns to its original state as you pass it.
   Lift to keep it, then tap the same bit again to clear it.
2. Tap the fourth bit in the lower row to trade neighbouring sixteenths. Try sliding it left while the beat plays.
   **Undo** walks back through the positions. A move across the two bytes takes one undo.
3. After a full bar, tap **protect**. Open **clock** and hold **2/3** at the top. Slide to **3/2** and let go
   on the next kick. The memory changes speed while held. When sync and the song are running, the clock returns
   to the current position in the song. In free mode it glides back to the original speed.
4. Turn **protect** off and try the same move. Now the clock changes how the sound goes into the memory too.

The same eight pads are under the memory display on **code**, **signal** and **bank**. Press the display to reveal
them. Changing speed this way leaves the program settings alone. A held pad is temporary and does not send host automation.

## The panel

- **The memory** along the top: bars show how loud each part is. The green mark is where it writes, the white ones are where
  the left (from above) and the right side (from below) read. The write mark turns amber while the memory is protected.
- **Above it** are the program, mix, clock rate and memory duration. Drag **mix** sideways on any page.
  The eight sections under the memory show progress through the cycle.
- **The bar** below the page: core, protect, reverse, reset, bounce, undo. On **bank** it edits programs instead.

| Page | Encoders | With SHIFT |
| --- | --- | --- |
| code | operator 1, its high and low byte, operator 2, its high and low byte | core, protect |
| clock | freq, sync, cycle, reverse, protect, reset | notes, program |
| signal | input, filter, filter place, feedback, output, mix | limiter, flip |
| bank | program, core, operator 1, operator 2, notes, mix | invert, duck |

**tty** keeps the encoders of the page before it.

![The clock page](docs/panel/clock.png)
![The signal page](docs/panel/signal.png)

On **signal**, slide sideways on **input**, **feed**, the filter cutoff, **output**, **mix** or **duck**.
Tap **limit**, **flip** and **invert** to switch them. Tap a **filter** position to move the filter there or take it out.

## The cores

The memory has 65,536 places. The clock counts through them, writes at the count and reads. The core says what the two
instructions mean. An operand is four hex digits, the same sixteen bits that the panel shows.

### cpu: the address that is read

| First | What it does | High byte | Low byte |
| --- | --- | --- | --- |
| AND | clears the set bits of the address, so parts repeat | bits | bits |
| MUL | multiplies: speed and pitch, backwards with the top bit | whole times | 256ths |
| OSC | swings the address: vibrato, chorus, scratch | rate, top bit for left against right | depth |
| RND | wanders at random | rate, top bit for left apart from right | depth |

| Second | What it does | High byte | Low byte |
| --- | --- | --- | --- |
| OR | sets the bits, so later parts repeat | bits | bits |
| XOR | flips the bits: swaps parts, plays parts backwards | bits, the top one for the right side only | bits |
| MSK | uses the first instruction only in some eighths of the memory | one bit for each eighth | delay |
| SUB | reads further back: an echo | delay on the left | delay on the right |

**Bits in bars.** With sync on and the cycle at 1/1, the memory is one bar. The first bit is then half a bar, the second a
quarter, the third an eighth, and so on. `and 8000` plays the first half twice. `xor 4000` swaps every two quarters.
`xor 1fff` plays every eighth backwards.

**Delays and depths** use an exponential scale: from `80` up, 10 (hex) more is twice as long. With the memory as long as one bar:

| Byte | f0 | e8 | e0 | d8 | d0 | c0 |
| --- | --- | --- | --- | --- | --- | --- |
| Delay | 1/2 | 3/8 | 1/4 | 3/16 | 1/8 | 1/16 |

**Speeds** in MUL: `0100` is as it was, `0080` half, `0200` double, `0180` a fifth up, `8100` backwards.

### The other seven

| Core | Works on | First instruction | Second instruction |
| --- | --- | --- | --- |
| **bit** | the 12 bits of each sample | AND clears, MUL multiplies and wraps, ROL clears bits that move with every sixteenth, RND flips at random | OR sets, XOR flips, CRU crushes some eighths, SUB takes away and wraps |
| **seq** | eight steps, a hex digit each | steps 1 to 4: ALL always, 1:2 and 1:4 every second or fourth cycle, RND now and then | steps 5 to 8, the same |
| **tap** | 32 echoes, a bit each | the left side: 16T, 32T and 64T for how far apart, ROM for the reflections of a room | the right side |
| **rng** | the level | a ring modulator: SIN, TRI, SQR, or RND steps | RNG a second ring, FM bends the first, TRM tremolo, SUB a delay |
| **pit** | the pitch, with two grains | BTH both sides, L/R one each, DUO two voices, RND either | GRN how long a grain is, REV grains backwards, JIT scattered, SUB a delay |
| **vox** | the vowels of a mouth, a hex digit for each eighth | whose mouth: MAN, WMN, CHD, GNT | what speaks: BUZ a buzz, MIX both, WHI a whisper, OCT a low buzz |
| **usr** | a formula that you write | what it is: ADR the address, DEL a delay, AMP the level, GEN the sound itself | OR, XOR, MSK and SUB as on cpu |

In **seq** a digit is what an eighth of the cycle does: 0 plays on, 1 is mute, 2 backwards, 3 half speed, 4 double speed, 5
to 7 rolls, and 8 to f play step 1 to 8 instead.

In **vox** a digit is a mouth: 1 ah, 2 ae, 3 uh, 4 aw, 5 eh, 6 er, 7 ih, 8 ee, 9 oo, a uu, b l, c m, d n, e s, f sh. 0 is closed.

A bright **1** sets a bit and a dot clears it. In **seq** and **vox**, tap the caption below a group of four bits
to cycle through the actions or sounds for that step. On other cores the line explains the instruction in notes,
times or semitones.

![The seq core](docs/panel/code-seq.png)

## The console

**tty** is a line to type on, with its own keys. `help` lists the commands, `man` and a core or an operator explains it.

| Type | It does |
| --- | --- |
| `and 2000` or `osc 4080 sub e0e8` | sets the instructions |
| `core tap` | takes another core |
| `= t*(t>>8&a)` | writes a formula, and takes the usr core |
| `mix 40`, `duck 60`, `fb 60`, `freq 6000`, `sync dotted`, `cycle 1/2`, `filter`, `keys bits` | sets a control, or shows it without a value. Four hex digits after `mix` are for the operator of vox |
| `go b3` or `b3` | takes a program |
| `name glass bottom` | names the program |
| `ls`, `ls 2`, `load 2` | lists the bank files, shows the second page of them, loads the second file |
| `show` | shows the whole program |
| `rnd bits copy paste clr undo redo bounce wipe reset` | one word each. `wipe` empties the memory |

A formula has up to 47 characters and works on whole numbers of 32 bits: `t` is the place of the clock (0 to 65535), `n` counts
the cycles, `a` and `b` are the two operands, with `+ - * / % & | ^ ~ << >> < > ( )` in C's order and hex numbers like `0xff`.

![The console](docs/panel/tty.png)

## The other controls

- **Freq** is the clock, 0 to 352.8 kHz. The middle is 44.1 kHz, where the memory lasts 1.49 seconds. Below, sound folds
  over, on purpose. Above, everything gets shorter and cleaner.
- **Sync** fits the memory to the song: straight, dotted or triplet, with **cycle** from 8/1 to 1/8. While the song plays,
  the same place in the bar is always the same place in the memory. If the clock would have to run faster than it can, the
  memory lasts twice as long instead.
- **Reverse** counts backwards. The place of the clock then holds the oldest sound, so what has no delay of its own comes a
  whole cycle late. **Protect** stops writing. **Reset** goes back to the first place whenever it changes,
  and empties a memory that is not protected.
- **Bounce** records what the core makes for one whole cycle and puts it into the memory: protected, on the cpu core, with
  both instructions at NOP. Then you can cut up the result. **Undo** brings the old memory and the instructions back. In
  silence it waits for the first sound. Once it runs, it goes on to its end, also when the sound has died away. A jump of the
  song starts it over, so with sync on the song has to play a whole cycle without one.
- **Input** and **output** go from −54 to +54 dB, finest around the middle, each into a soft clipper.
- **Limiter** holds the level before the clipper. With it off, a loud input is crushed.
- **Filter** is a low-pass to the left and a high-pass to the right. Its place is before the memory, in the feedback only, or
  after the memory.
- **Feedback** goes to 110 %. Below 100 % a sound dies away. Two things can go on by themselves much earlier: bit, which makes
  loud out of quiet, and instructions that play a small part again and again. Turning feedback down, or RESET, ends them.
  **Flip** swaps the sides on each round, **invert** turns the phase over.
- **Duck** turns the effect down when a hit comes in and brings it back up as the hit fades. Both sides move together.
  The dry level, recording and feedback stay the same. At 0 % the effect plays at its usual level.
- **Mix** goes from dry to wet. The dry sound takes the same small delay as the wet one, so the two add up without a comb.

## Programs

| Slot | Listen for | Try |
| --- | --- | --- |
| A2 Three Corners | Three taps on the left against two on the right | Clear a lit bit to drop just one tap. |
| A4 Triplet Well | An echo on each side of the triplet | Hold **3/2** and release on beat one. |
| A9 Fourth Floor | A pause before beat three and a fill in bar four | Switch the bottom row from **1:4** to **1:2**. |
| B0 Side Step | A displaced pair of sixteenths | Hold the fourth bit in the top row, then slide to the fifth. |
| B7 Rubber Band | Cuts that move across the kick on a triplet clock | Catch a loop with **protect** and hold **2/3**. |
| B8 Borrowed Time | A roll each bar and a longer answer every second bar | Tap **back** to put a half-speed cut in the fill. |
| C0 Cinder | A free clock near 6 kHz with slightly loose echoes | Nudge the frequency to move both taps. |
| C7 Sub Choir | Two voices an octave apart arriving at different times on the two sides | Lower **mix** to put the octave under the original. |
| C9 Pendulum | Two replies that slip one thirty-second later every other bar | Flip the fourth bit in the top row to move both replies. |

All thirty factory slots keep their original preset keys. Loading by key recalls the new sound.
Opening a project restores the programs stored in that project.

All thirty programs can be edited and are saved with the project, as they stand. Changing to another one keeps what you did
to the last. On **bank**: **copy** and **paste** a program, **rnd** writes two new instructions, **bits** only new operands,
**clr** makes a program do nothing. **Undo** and **redo** go through the changes that the panel and the console made to a
program, a bounce, a wipe and a bank file. Encoders, **protect**, **keys**, **reset** and the choice of a program are not part of
them.

The programs are also the plug-in's presets. A preset puts one program back in its place as it came and chooses it.
DriftOS loads a preset into a fresh copy of the plug-in, so the other programs start over too. To move between programs you
have edited, use the bank page or the PROGRAM encoder. A MIDI program change from 0 to 29 chooses one too.

**Bank files.** re:encode reads the bank files (`.p8bank`) of the plug-in it learned from. Put your own in
the folder `Presets/re-encode` at the root of the stick, and tap **files** on the bank page or type `ls`. All thirty programs
come in at once, and undo brings yours back. A bank that needs its own firmware is refused: re:encode does not run other code.

![The bank page](docs/panel/bank.png)

## Playing it with notes

**Keys**, on the clock page (NOTES in the host), sets what notes do. Note 60 is the root.

| Keys | A note |
| --- | --- |
| off | does nothing |
| bits | flips a bit: 16 notes from the root for the first instruction, the next 16 for the second |
| freq | sets the clock's pitch while it is held, with pitch bend. With protect on, the memory plays like a sample |
| program | takes a program: the root is a0 |
| restart | goes back to the start of the memory |

re:encode is an effect, and also loads on a **PLUGIN** track. There the pads and the sequencer play it, and it takes the live
input. The host must support `org.sixteen.audio-input/1` for that.

## Saved with the project

The thirty programs take about 8 KB. While protect is on, the memory is saved too, which adds 197 KB.

Projects saved with 0.1.0 keep their programs and open with **duck** at zero. Load a factory preset or start a new
instance to hear the revised settings. Save to a new project if you need to go back. Version 0.1.0 cannot read
the new bank format.

## Install

For the released version, take [`re-encode-0.1.0-SP-16.zip`](https://github.com/hdslave/hdslave-re-encode/releases/download/v0.1.0/re-encode-0.1.0-SP-16.zip), unzip it on your computer, and drag `re-encode.clap` and the `re-encode` folder into the `Plugins` folder
at the root of the stick.

## Build and test

A desktop build with its tests:

```sh
cmake -S . -B build && cmake --build build
ctest --test-dir build --output-on-failure
```

The SP-16 build, in a container with the GCC 13.3 cross compiler for `arm-linux-gnueabi` and a glibc 2.13 sysroot. The
script also checks the file and runs both test programs, and the conformance checker if you name it, on an emulated
Cortex-A9:

```sh
docker run --rm -v "$PWD":/work -w /work sp16-toolchain:v2-gcc13 sh tools/unit-check.sh
```

The release ZIP, `build-unit/re-encode-<version>-SP-16.zip`:

```sh
docker run --rm -v "$PWD":/work -w /work sp16-toolchain:v2-gcc13 cmake --build build-unit --target sp16-zip
```

`re-encode-plugin-test <plug-in> --render FOLDER` writes `Dry.wav` and one WAV per program. Each plays the same four
bars at 128 BPM. The first pass fills the memory and the second is recorded. Try **A1** for the space between hits,
**B8** for the alternating fill, **C7** for a low octave, and **A2** for staggered taps.

`--shots FOLDER` saves pictures of the panel. `--levels` uses the original diagnostic signal so level checks remain
comparable. `tools/sanitize.sh` runs the tests with the address, undefined-behaviour and thread sanitizers.

## Cost

Instructions for a block of 64 frames at 44.1 kHz, counted on an emulated Cortex-A9 with `tools/cost.sh` (version 0.1.0). How
long that takes on an SP-16 is not measured yet.

| What plays | Instructions a block |
| --- | --- |
| The thirty programs | 24,000 to 60,000 |
| The fastest clock with the filter and feedback on: seq, vox | up to 77,000 |
| The same: cpu, bit, tap, rng | up to 92,000 |
| The same: pit, usr (a formula of 47 characters) | up to 119,000 |
| Reverse at the fastest clock (engine: cpu to pit) | 104,000 to 139,000 |
| Recording a bounce (every block, engine: cpu to pit) | 117,000 to 151,000 |
| A silent track | 2,000 |

FREQ costs the most: a clock of 44.1 kHz takes about 60 % of what the fastest one does.

[docs/design.md](docs/design.md) explains how it works, what is documented and what is a guess.

## Donate

If re:encode is useful to you, you can support its development at <https://ko-fi.com/hdslave>.

## Licence

hdslave Plug-in License 1.0, see [LICENSE.txt](LICENSE.txt). [THIRD_PARTY.md](THIRD_PARTY.md) names the work by others that
re:encode draws on, and the parts under other licences.
"TORAIZ" and "SP-16" are names of their owners' products. re:encode is an independent project.
