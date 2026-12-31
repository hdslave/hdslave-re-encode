# hdslave re:encode

re:encode is a rhythmic echo for the TORAIZ SP-16. It keeps the last bars of a sound in its memory, cuts them into eight steps,
and plays the steps again: repeated, swapped, backwards, scratched, at another speed, or not at all. Echoes in note values run
through the cuts, and the bass and the kick stay where they are.

The echoes are as clear as the sound that goes in. Take away bits, lower the sample rate or filter them, and they get as rough
as you like. The old 12-bit memory is one key away.

Behind that is a small programmable machine. Eight more cores use the same memory for bit crushing, tapped delays, rings, pitch,
vowels, and formulas that you write yourself.

It learned from a well-known 12-bit effect plug-in and follows that plug-in's public documentation
([credits](THIRD_PARTY.md)). The code, the panel, the cuts and the thirty programs are new.

[**Download re:encode 0.2.0 for the SP-16**](https://github.com/hdslave/hdslave-re-encode/releases/download/v0.2.0/re-encode-0.2.0-SP-16.zip)
· [Release notes](https://github.com/hdslave/hdslave-re-encode/releases/tag/v0.2.0)
· [SHA-256](https://github.com/hdslave/hdslave-re-encode/releases/download/v0.2.0/SHA256SUMS.txt)

Version 0.2.0 is tested on a computer and on an emulated SP-16 processor. It has not run on an SP-16 yet. Coming from 0.1.0, keep a
copy of your project before you save it: 0.1.0 cannot open what 0.2.0 has saved.

![The play page](docs/panel/play.png)

## First steps

1. Put re:encode in a track's effect slot and play a drum loop. A0 plays loops of three sixteenths in the second half of each bar
   and adds dotted echoes.
2. Turn the selector to go through the thirty programs. **A** is grooves and echoes, **B** is fills and pieces that turn, **C** is
   colour and the other cores.
3. On **play**, tap a length beside **repeat**. Every step that is lit plays that length again and again.
4. Tap a step at the top. It goes from cut to silent, to as recorded, and back to cut.
5. Tap **1:4** beside **when**. The cuts now come as a fill every fourth time round.
6. Tap **dice** for another pattern, and **undo** if the last one was better. Drag **mutate** up, and some steps change from bar to
   bar.
7. Tap **bend** and hold a finger on **1/2** at the top: everything drops to half speed until you let go.
8. Drag **mix** at the top of any page. Tap **hold** to keep what is in the memory and stop recording.

## Play

The eight tiles are the memory, from left to right. Each shows the sound that you will hear in that step. The number says which
step it comes from, `x2` how often it plays, `<` that it goes backwards. The line under the tiles is where the song is.

| Row | What it does to the steps that are cut |
| --- | --- |
| **repeat** | plays the start of a part again: with 1/8 lit, the second eighth is the first one once more. Light two lengths for four times |
| **odd** | turns to **x3**, **x5** and **x7**: loops of three, five or seven of the shortest length that is lit. They run against the beat, through all the cut steps in a row |
| **swap** | lets neighbours of that length trade places |
| **rev** | turns the cut steps round, whichever way they move |
| **move** | forward, back, at half or double speed, down to a stop like a tape, at 3/4 (a fourth down) or 3/2 (a fifth up), or a scratch: to a stop and back |
| **when** | off, always, every second or fourth time round, or at random. The same place in the song gets the same random choice |
| **mutate** | drag it: that many steps do something of their own. They follow a phrase of four rounds, A B A C, so it is a groove and not noise |
| **fall** | to the right each repeat is quieter than the last, to the left each one is louder |

The lengths are notes of the song. They follow **cycle** on the clock page, which says how long the memory is. When the clock runs
free, they are in milliseconds.

**hold** stops recording, and the loop in the memory goes on, also after STOP. **dice** throws a new pattern that always cuts
something. **undo** and **redo** go through every change.

**bend** turns the tiles into eight speeds, from **stop** to **2x**. Hold one and slide to the next. The whole memory follows like a
record under a hand, echoes and all, and is back in time with the song when you let go.

A piece that goes backwards or at double speed has to be over before it can be played that way. In its place you hear the piece
before it.

## Sound

![The sound page](docs/panel/sound.png)

Drag a box sideways.

| Box | What it does |
| --- | --- |
| **echo** | how late the echoes are: 1/32 to 1/1, with dotted notes and triplets, or off. They keep time when the clock does not |
| **feedback** | how long the echoes go on, up to 110 % |
| **tone** | a low-pass to the left, a high-pass to the right |
| **bits** | takes bits away: off is all sixteen, eight is grainy, three is hardly more than the rhythm |
| **rate** | lowers the sample rate: off is that of the host, 8 kHz is dark and rings |
| **duck** | turns the echoes down when a hit comes in, and up again as it fades |
| **drive** | the level into the memory |
| **bass** | what is below this note goes past the memory: the kick and the bass line stay whole while the rest is cut |
| **smooth** | rounds off the edge that a low sample rate gives a sound. At 0 % it is raw |
| **splice** | how softly one piece goes over into the next, from a hard cut to 16 ms |
| **limit** | holds loud sound back before the memory. Off, it is crushed |
| **output** | the level behind it all |

**flip l/r** crosses the echoes from side to side. The other side then has a note value of its own that goes with the first: a
dotted eighth on the left is an eighth on the right. **invert** turns the echo's phase over.

The last four keys say where **tone**, **bits** and **rate** work: nowhere (**bypass**), on what goes in (**on in**), in the echo's
way round (**on echo**), so that each repeat is rougher than the one before, or on all that comes out (**on out**).

**clear** and **12 bit** are the two memories. The clear one has the sample rate of the host, however long it is. The other one has a
fixed number of places, so a longer cycle sounds darker: two bars at 120 BPM have 16 kHz. Change over at any time. The sound
that is in the one is taken along to the other.

**clear**, **echo** and **splice** belong to the cuts. The other cores use the 12-bit memory and make their echoes with
their instructions.

## The panel

- **The bar** below most pages: core, hold, reverse, reset, bounce, undo. On **bank** it edits programs instead.
- **Above the page** are the program, mix, and the memory: its sample rate, or **clear**, and how long it is. Drag **mix**
  sideways on any page.
- **The memory** along the top of **sound**, **clock** and **bank**: bars show how loud each part is, the bright mark is where it
  writes. The mark turns amber while the memory is on hold. Hold a finger on the strip for eight pads that play the clock.
- **code** and **tty** are for those who want to program it: the two instructions bit by bit, and a line to type on.

| Page | Encoders | With SHIFT |
| --- | --- | --- |
| play | echo, feedback, tone, duck, cycle, mutate | fall, mix |
| sound | drive, bits, rate, where they work, bass, smooth | splice, output |
| clock | sync, cycle, freq, reverse, hold, reset | keys, program |
| bank | program, clear or 12 bit, limit, flip, invert, echo | feedback, mix |
| code, tty | core, operator 1, its high and low byte, operator 2, its high byte | its low byte, hold |

The selector's push is **RESET**: the memory starts again from its first place, empty unless it is on hold. While a song plays
with sync on, the song says where in the memory it is. RESET empties it then and does not move it.

![The clock page](docs/panel/clock.png)

### Play the clock

Open **clock**, hold a finger on **2/3** at the top, slide to **3/2** and let go on the next kick. The memory changes speed while the
pad is held, and **stop** runs it down to silence. With sync on and the song running, it returns to its place in the song. The same
eight pads are behind **bend** on **play** and under the memory strip on **sound**, **code** and **bank**. A held pad changes no
setting and sends no automation.

## Under the hood

The 12-bit memory has 65,536 places. The clock counts through them, writes at the count and reads. The **core** says what the two
instructions mean. An operand is four hex digits, sixteen bits. On **code**, tap a bit to turn it over, slide to move it, tap an
instruction's name for the next one, and slide sideways on its digits. Tap **core** for the list of nine.

![The code page](docs/panel/code.png)

### cut: the steps of PLAY

| Part | Values |
| --- | --- |
| First instruction | when: NOP never, ALL always, 1:2 and 1:4 every second or fourth cycle, RND some |
| Its high byte | a bit for each step that is cut |
| Its low byte | what repeats: a bit for each length, half the memory first. 1, 2 or 3 at its end: loops of 3, 5 or 7 of the shortest one |
| Second instruction | how a piece moves: FWD, REV, HLF, DBL, STP |
| Its high byte | what trades places: a bit for each length, half the memory first. 1, 2 or 3 at its end: at 3/4, at 3/2, a scratch |
| Its low byte | a bit for each step that is silent |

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
| `all 2208` or `rnd ff08 rev 0000` | sets the instructions, with the operators of the core that is chosen |
| `core tap` | takes another core. `core cpu` brings back `and`, `xor`, `osc` and the rest |
| `= t*(t>>8&a)` | writes a formula, and takes the usr core |
| `memory clear`, `bits 8`, `rate 9k`, `mutate 30`, `mix 40`, `duck 60`, `fb 60`, `echo 1/8.`, `bass 120`, `freq 6000`, `sync dotted`, `cycle 1/2`, `filter`, `keys bits` | sets a control, or shows it without a value. Four hex digits after `mix` are for the operator of vox |
| `go b3` or `b3` | takes a program |
| `name glass bottom` | names the program |
| `ls`, `ls 2`, `load 2` | lists the bank files, shows the second page of them, loads the second file |
| `show` | shows the whole program |
| `rnd bits copy paste clr undo redo bounce wipe reset` | one word each. `wipe` empties the memory |

A formula has up to 47 characters and works on whole numbers of 32 bits: `t` is the place of the clock (0 to 65535), `n` counts
the cycles, `a` and `b` are the two operands, with `+ - * / % & | ^ ~ << >> < > ( )` in C's order and hex numbers like `0xff`.

![The console](docs/panel/tty.png)

## The other controls

- **Freq** is the clock, 0 to 352.8 kHz. In the clear memory it only says how long the cycle is. The middle is 44.1 kHz, where the memory lasts 1.49 seconds. Below, sound folds
  over, on purpose; **smooth** takes that away. Above, everything gets shorter and cleaner.
- **Sync** fits the memory to the song: straight, dotted or triplet, with **cycle** from 8/1 to 1/8. While the song plays,
  the same place in the bar is always the same place in the memory. If the clock would have to run faster than it can, the
  memory lasts twice as long instead.
- **Reverse** counts backwards, so what has no delay of its own comes a whole cycle late. In **cut** it turns the pieces that
  are cut instead. **Protect**, the **hold** key, stops writing. **Reset** goes back to the first place whenever it changes, and
  empties a memory that is not on hold.
- **Bounce** records what the core makes for one whole cycle and puts it into the memory, on hold and with nothing that cuts it:
  a clear one stays with the cuts, one of 12 bits goes to the cpu core with both instructions at NOP. Then you can cut up the
  result. **Undo** brings the old memory and the instructions back. In
  silence it waits for the first sound. Once it runs, it goes on to its end, also when the sound has died away. A jump of the
  song starts it over, so with sync on the song has to play a whole cycle without one.
- **Input** and **output** go from −54 to +54 dB, finest around the middle, each into a soft clipper.
- **Feedback** below 100 % lets a sound die away. Two things can go on by themselves much earlier: bit, which makes
  loud out of quiet, and instructions of the other cores that play a small part again and again. Turning feedback down, or RESET,
  ends them.
- **Duck** works on the echoes in **cut**, and on everything that comes back in the other cores. The dry sound and what is recorded
  stay the same.
- **Mix** goes from dry to wet. The dry sound takes the same small delay as the wet one, so the two add up without a comb.

## Programs

| | A: grooves and echoes | B: fills, and pieces that turn | C: colour, and the other cores |
| --- | --- | --- | --- |
| 0 | Dotted Groove | Skipping Disc | Buried |
| 1 | Dotted Echo | Last Beat | Split Current |
| 2 | Glass Rolls | Rising Roll | Red Line |
| 3 | Two Five Five | Wrong Order | Wire Dub |
| 4 | Scratch Pass | Backwards Answer | Falling Bits |
| 5 | Three On Four | Half Speed | Charcoal (bit) |
| 6 | Shuffled Deck | Rewind | Cold Iron (rng) |
| 7 | Down A Fourth | Double Take | Sub Choir (pit) |
| 8 | Dub Triplets | Tape Stop | Night Call (vox) |
| 9 | Thin Air | Everything Moves | Pump (usr) |

The twenty-five up to C4 use the cuts and can be changed on **play**. Sixteen of them have the clear memory; B1, B4, B5, B7, B8 and
C0 to C3 have the one of 12 bits. All of them keep their level close to the dry sound, so
going from one to the next does not jump.

All thirty can be edited and are saved with the project, as they stand. Changing to another one keeps what you did
to the last. On **bank**: **copy** and **paste** a program, **rnd** writes two new instructions, **bits** only new operands,
**clr** makes a program do nothing. **Undo** and **redo** go through the changes that the panel and the console made to a
program, a bounce, a wipe and a bank file. Encoders, **hold**, **keys**, **reset** and the choice of a program are not part of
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
| freq | sets the clock's pitch while it is held, with pitch bend. With the memory on hold it plays like a sample |
| program | takes a program: the root is a0 |
| restart | goes back to the start of the memory |

re:encode is an effect, and also loads on a **PLUGIN** track. There the pads and the sequencer play it, and it takes the live
input. The host must support `org.sixteen.audio-input/1` for that.

## Saved with the project

The thirty programs take about 10 KB. While the memory is on hold it is saved too. That adds 197 KB with 12 bits. The clear one takes
353 KB for each bar at 120 BPM, and 2 MB at the most.

A project that was saved with 0.1.0 opens with its own thirty programs and sounds as it did: everything that is new is at zero in
them. To hear the new programs in it, load a preset or start a new instance. Version 0.1.0 cannot read a project that 0.2.0
has saved, so keep a copy if you may need to go back.

## Install

Take [`re-encode-0.2.0-SP-16.zip`](https://github.com/hdslave/hdslave-re-encode/releases/download/v0.2.0/re-encode-0.2.0-SP-16.zip),
unzip it on your computer, and drag `re-encode.clap` and the `re-encode` folder into the `Plugins` folder at the root of the stick.
Replace the older copies if the computer asks.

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
bars at 128 BPM. The first pass fills the memory and the second is recorded.

The tests also hold the thirty programs to what they were in 0.2.0: every value, and in every sixteenth of eight bars how loud
and how bright each side is.

`--shots FOLDER` saves pictures of the panel. `--levels` uses the original diagnostic signal so level checks remain
comparable. `tools/sanitize.sh` runs the tests with the address, undefined-behaviour and thread sanitizers.

## Cost

Instructions for a block of 64 frames at 44.1 kHz, counted on an emulated Cortex-A9 with `tools/cost.sh` (version 0.2.0). These
are averages; the most in one block stands beside them where it is much higher. How long that takes on an SP-16 is not
measured yet.

| What plays | Instructions a block |
| --- | --- |
| The thirty programs | 19,000 to 64,000 |
| The clear memory: one echo (engine) | 18,000 |
| The clear memory with cuts, bits and rate (engine) | 51,000, at most 65,000 |
| The 12-bit memory at the fastest clock with everything on: vox, seq, rng | 99,000 to 106,000 |
| The same: cpu, bit, tap | 112,000 to 119,000 |
| The same: cut | 126,000, at most 175,000 |
| The same: usr (a formula of 47 characters), pit | 141,000 to 146,000 |
| Reverse at the fastest clock (engine: cpu to pit) | 107,000 to 142,000 |
| Recording a bounce at the fastest clock (engine: cpu to pit) | 119,000 to 154,000 |
| The same with cut | 178,000, at most 189,000 |
| A silent track | 2,000 |

FREQ costs the most: a clock of 44.1 kHz takes about 65 % of what the fastest one does, and about 40 % with cut.

[docs/design.md](docs/design.md) explains how it works, what is documented and what is a guess.

## Donate

If re:encode is useful to you, you can support its development at <https://ko-fi.com/hdslave>.

## Licence

hdslave Plug-in License 1.0, see [LICENSE.txt](LICENSE.txt). [THIRD_PARTY.md](THIRD_PARTY.md) names the work by others that
re:encode draws on, and the parts under other licences.
"TORAIZ" and "SP-16" are names of their owners' products. re:encode is an independent project.
