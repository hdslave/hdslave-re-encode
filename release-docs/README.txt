hdslave re:encode 0.1.0
=======================

A programmable memory effect: it writes the sound into a coarse 12-bit
memory and reads it back in the wrong order. Two instructions of
sixteen bits decide how. Echoes, stutters, reverse, half speed,
chorus, scratching, crushed bits, talking loops and digital ruin.

Installing
  Unzip this file on your computer. On the USB stick you start your
  host app from, open the Plugins folder (make it at the root of the
  stick if there is none) and drag these two into it:

    re-encode.clap
    re-encode   (a folder: this file is in its docs folder)

  If the computer asks, replace the older copies of these two. Eject
  the stick before you pull it out.

  To remove re:encode, delete re-encode.clap and the re-encode folder.

First steps
  Put re:encode in a track's effect slot and play a loop. Turn the
  selector through the thirty programs. A has dub echoes and taps,
  B cuts up the beat and C moves pitch and clock. On CODE, tap bits,
  or tap CORE to choose what the instructions work on. On CLOCK, tap
  FREE and drag on the ruler.

  Try A1 Low Orbit. Slide MIX at the top of any page, then drag
  DUCK on SIGNAL to leave more space around the kick. On B8 Borrowed Time,
  listen for the longer fill every other bar. Tap the words under the
  bits to change a step in SEQ or a mouth sound in VOX.

Playing the rhythm
  Try B0 Side Step with a single hit on the downbeat. Listen for
  two replies and a gap. C9 moves both replies a 32nd note later on
  alternate bars. A2 plays three taps against two.

  On B0, enter AND 0000 XOR 0000 on TTY. On CODE, slide from
  the third bit in the top row to the fifth. The repeat gets shorter.
  Lift to leave a flip in place. Tap it again to clear it.
  After a bar, tap PROTECT. Hold 2/3 on the CLOCK page and slide to
  3/2. Release to rejoin a running song in sync. The same pads are
  under the memory strip on CODE, SIGNAL and BANK.

The cores
  cpu  the address that is read: the classic one
  bit  the 12 bits of each sample
  seq  eight steps: mute, backwards, half, double, rolls, other steps
  tap  32 echoes, a bit each
  rng  ring modulation, FM and tremolo
  pit  pitch, with two grains
  vox  vowels, spoken by the sound, a buzz or a whisper
  usr  a formula that you write

The first instruction of cpu
  AND  Clears bits: parts repeat. 8000 plays the first half twice.
  MUL  Speed and pitch. 0080 half, 0200 double, 8100 backwards.
  OSC  Swings: vibrato, chorus, scratch. High is rate, low is depth.
  RND  Wanders at random. High is rate, low is depth.

The second
  OR   Sets bits: later parts repeat.
  XOR  Flips bits: swaps parts, or plays them backwards (1FFF).
  MSK  Uses the first one only in some eighths of the memory.
  SUB  An echo: high is the left delay, low the right one.

  Delays: from 80 up, 10 (hex) more is twice as long. With the memory
  as long as a bar, F0 is 1/2, E8 3/8, E0 1/4, D8 3/16, D0 1/8 and
  C0 1/16.

The console
  TTY has a line to type on. HELP lists the commands, MAN and a core
  or an operator explains it. Try:

    and 2000            eighths twice
    core tap            another core
    = t*(t>>9&a)        a formula
    mix 40              blend in the effect
    duck 60             lower it on each hit
    show                the whole program

Other controls
  FREQ      The clock. Slow ones sound dark and gritty.
  SYNC, CYCLE  Fit the memory to the song.
  PROTECT   Stops writing: what is in the memory repeats.
  RESET     Back to the start, and the memory is emptied unless it is
            protected. The selector's push does the same. In a song
            that plays with SYNC on, the place stays with the song.
  BOUNCE    Records one cycle of the result into the memory, to cut it
            up again. UNDO goes back.
  INPUT, OUTPUT  Each drives a soft clipper.
  DUCK      Pulls the effect down as a hit arrives. The dry sound and
            feedback stay the same. Also on BANK with SHIFT + encoder 2.
  FILTER    Low-pass to the left, high-pass to the right.
  FEEDBACK  Up to 110 %. Watch your ears. Turned down, or with RESET,
            every loop ends.

Playing it with notes
  KEYS, on the CLOCK page: BITS flips bits, FREQ plays the clock like
  a keyboard, PROGRAM takes a program and RESTART goes back to the
  start of the memory. Note 60 is the root.

Bank files
  .p8bank files in the folder Presets/re-encode at the root of the
  stick appear under FILES on the BANK page. They bring thirty programs
  at once. Banks that need their own firmware are refused.

Good to know
  All thirty programs are saved with the project, and the memory too
  while it is protected. Projects from 0.1.0 open with DUCK at zero.
  Save a copy if you still use 0.1.0. It cannot open the new format.

Status
  Tested on a desktop computer and on an emulated SP-16 processor. Not
  yet run on an SP-16.

Licences are in LICENSES.txt.
