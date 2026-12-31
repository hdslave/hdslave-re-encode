hdslave re:encode 0.2.0
=======================

A rhythmic echo. It cuts the last bars of a sound into eight steps and
plays them again: repeated, swapped, backwards, scratched, at another
speed, or not at all. Echoes in note values run through the cuts, and
the bass and the kick stay where they are. The echoes are as clear as
the sound that goes in, or as rough as you like: take away bits, lower
the sample rate, filter them, or use the old 12-bit memory. Behind that
is a small programmable machine with eight more cores: crushed bits,
taps, rings, pitch, vowels and formulas of your own.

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
  Put re:encode in a track's effect slot and play a drum loop. Turn the
  selector through the thirty programs. A is grooves and echoes, B is
  fills and pieces that turn, C is colour and the other cores.

  On PLAY, tap a length beside REPEAT: each lit step plays that length
  again and again. Tap a step at the top: cut, silent, as recorded.
  Tap 1:4 beside WHEN, and the cuts come as a fill every fourth time
  round. DICE throws another pattern, UNDO takes it back. Tap BEND and
  hold a finger on 1/2: everything drops to half speed until you let
  go.

PLAY
  The tiles  the eight steps of the memory, with the sound that will
             be heard in each. The number says where it comes from.
  REPEAT     plays the start of a part again. Two lengths make four.
  ODD        x3, x5, x7: loops of that many of the shortest length.
             They run against the beat.
  SWAP       lets neighbours of that length trade places.
  REV        turns the cut steps round.
  MOVE       forward, back, half, double, down to a stop, 3/4 (a fourth
             down), 3/2 (a fifth up), or a scratch.
  WHEN       off, always, every second or fourth time, or at random.
  MUTATE     drag it: that many steps do something of their own, in a
             phrase of four rounds.
  FALL       to the right each repeat is quieter, to the left louder.
  HOLD       stops recording. The loop goes on, also after STOP.
  BEND       turns the tiles into eight speeds, from STOP to 2X. Let
             go, and the memory is back in time with the song.

SOUND (drag a box sideways)
  ECHO       how late the echoes are, in notes. FEEDBACK how long.
  TONE       low-pass to the left, high-pass to the right.
  BITS       takes bits away. OFF is all sixteen.
  RATE       lowers the sample rate. OFF is that of the host.
  DUCK       turns the echoes down when a hit comes in.
  DRIVE, OUTPUT  the level into the memory and behind it all.
  BASS       what is below this note goes past the memory.
  SMOOTH     rounds off the edge of a low sample rate. 0 % is raw.
  SPLICE     how softly one piece goes over into the next.
  CLEAR, 12 BIT  the two memories. The sound goes along when you change.
  FLIP       echoes go from side to side, each side with its own note.
  BYPASS, ON IN, ON ECHO, ON OUT  where TONE, BITS and RATE work.

CLOCK
  Hold a finger on 2/3 at the top and slide to 3/2. The memory changes
  speed and finds its place in the song again when you let go.

For those who want the bits
  CODE shows the two instructions behind PLAY, and TTY has a line to
  type on. Tap CORE for the other cores.

The cores
  cut  the steps of PLAY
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

    all 3309 fwd 0000   the two instructions of A0
    bits 6              six bits are left
    memory clear        the clear memory
    core tap            another core
    = t*(t>>9&a)        a formula
    mix 40              blend in the effect
    echo 1/8.           a dotted eighth
    duck 60             lower the echoes on each hit
    show                the whole program

Other controls
  FREQ      The clock. Slow ones sound dark and gritty.
  SYNC, CYCLE  Fit the memory to the song.
  PROTECT   The same as HOLD.
  RESET     Back to the start, and the memory is emptied unless it is
            protected. The selector's push does the same. In a song
            that plays with SYNC on, the place stays with the song.
  BOUNCE    Records one cycle of the result into the memory, to cut it
            up again. UNDO goes back.
  INPUT     The same as DRIVE.
  FILTER    The same as TONE.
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
  while it is on hold. Projects from 0.1.0 open with their own programs
  and sound as they did. Load a preset to hear the new ones. Version
  0.1.0 cannot open what 0.2.0 has saved, so keep a copy.

Status
  Tested on a desktop computer and on an emulated SP-16 processor. Not
  yet run on an SP-16.

Licences are in LICENSES.txt.
