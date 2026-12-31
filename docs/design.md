# re:encode: design

An effect for the TORAIZ SP-16 with the controls and signal path of Permut8 by Sonic Charge, written from its public
documents, with a core of its own in front that cuts rhythms. `THIRD_PARTY.md` names the documents. This page says what those documents state, what is a guess, and what is different on
purpose. Nothing here was compared with a running copy.

## Signal path

```
input > INPUT level > (+) > [filter IN] > limiter > soft clip > 12 bits > memory and instructions > hold
                       ^                                                                             |
                       |                                                                      [filter OUT]
                       |                                                                             |
                       +---- FEEDBACK amount < INVERT < FLIP L/R < [filter FB] <---------------------+
                                                                                                     |
output < MIX with the delayed input < DUCK < soft clip < OUTPUT level <------------------------------+
```

Four more things are not in the chart. BITS and RATE take from the sound wherever the filter is set to work: a sample-and-hold with
its own rate, then a rounding to that many bits. BASS takes what is below its corner off the input, in front of everything else, and adds it
again at the very end. SMOOTH is a pair of low-passes that follow the clock, one before the memory and one behind it. The core
`cut` makes its echoes in the memory and not in the loop that is drawn here. With its clear memory the sound goes past the soft
clippers too: see below.

The path up to DUCK follows the user guide's chart. The text of the firmware SDK differs in two places: it puts the soft clipper
before the limiter, and the output level before the feedback tap. re:encode follows the chart. With the output level outside
the loop, it can be turned without changing how long an echo lasts.

DUCK is an addition to the original design. The peak of the two input channels over the preceding 16 frames controls
both sides of the return. For a peak of `p`, let `x = min(1, 2.8 p)`. The target gain reduction is `duck × x × (2 − x)`,
which reaches the chosen depth near −9 dBFS. A 1.5 ms attack and 95 ms release smooth the reduction, with gain
interpolated per frame. The detector follows the input before the input trim, so a feedback tail cannot hold itself down.
DUCK sits outside the memory and feedback paths. At zero depth and once any reduction has cleared, the gain stage is skipped.

## What the documents state

- The memory is 65,536 stereo frames of 12 bits. The clock runs from 0 to 352.8 kHz.
- What each instruction does, its order, its operands, and where a top bit means "stereo".
- MUL is a fixed-point number with 8 bits after the point and a sign bit.
- Places have four more bits for reading between two frames.
- The exponential scale of delays, rates and depths, from the SDK's tables.
- Where the filter can go, that the limiter sits inside the feedback loop, and both soft clippers.
- REVERSE turns the write and the read place around, so OR then does what AND does.
- WRITE PROTECT saves the memory with the song. RESET empties it unless it is protected.
- Notes on BITS, FREQ (root 60, with pitch bend) and PROG.
- The original can take other firmwares, which give the operators and operands another meaning, and can bounce its output.
- The text of its bank files: the names of the keys and their values.

## What is a guess

| What | Chosen |
| --- | --- |
| Input and output level | 54 dB times the square of the knob, down to −54 and up to +54 dB |
| Filter | two poles without a peak. Left half low-pass from 24 kHz down to 40 Hz, right half high-pass from 20 Hz up to 12 kHz |
| Free clock | lower half straight from 0 to 44.1 kHz, upper half three octaves up from there |
| Limiter | holds at −6 dB, at once, waits 12 ms and comes back in about 90 ms, the same gain for both sides |
| Soft clip | the cubic curve x − 4/27 x³, flat from 1.5 |
| Feedback | up to 110 % |
| OSC at rate 0 | the fixed delay is the whole depth |
| RND | straight lines from one random place to the next |
| MIX | straight, not equal power |

## The cores

The original comes with a few firmwares and lets people write more. re:encode runs no foreign code. It has nine cores of its
own instead, which share everything but the instructions: the memory, the clock, the converter and the analog parts. The
first in the list, `cpu`, follows the documents above. The other eight are designs of this project and claim no likeness to any
firmware of the original. The newest, `cut`, is what the page PLAY works on and what most programs use. It has a section of its own
below.

- **bit** treats a sample as a sign and eleven bits of size, so that silence stays silent whatever the bits say. What does not
  fit in twelve bits wraps, as an overflow does.
- **seq** and **vox** read each hex digit as a step of an eighth of the cycle.
- **tap** adds up to sixteen echoes a side. The sum is divided by the square root of their number, and the feedback by the
  same, so a wall of echoes is about as loud as one. A room's reflections have times without a common divisor, and every
  second one is turned over. Each side does that for itself.
- **rng** counts its oscillators from the ticks since the start of the song, so a song rings the same way each time it is
  played from there. In a loop of whole cycles the rings go on.
- **pit** plays two overlapping grains with a smooth window. The grains start where the ticks say, at random places only with
  JIT. A pitch goes up to three octaves each way. The two voices of DUO are 3 dB down each, or 6 dB if both have the same
  pitch, and so is what they send into the feedback.
- **vox** runs three formant filters a side at twice the sample rate, with averages from phonetics books. The mouth moves in
  about a fiftieth of a second. BUZ and WHI follow the level of the sound, so they are silent when it is. A mouth is
  louder at its formants than the sound that goes in, up to five times with some pairs of instructions. The feedback is turned
  down by what was measured for each pair, so that it ends below 100 % as with the other cores.
- **usr** compiles its formula to at most 40 steps when it changes, and works them out for 16 ticks at a time. Numbers have 32
  bits and wrap, division by zero gives zero, and a formula that would cost too much is refused while it is typed. GEN follows
  the level of the sound that comes in.

Whatever comes at random is a function of the place and the cycle, so a song sounds the same each time it is played from the
start.

## The cuts

Version 0.1.0 cut rhythms with the address bits of `cpu`: a cleared bit repeats a part, a flipped one swaps two. That jumps from one
place of the memory to another between two samples, which clicks on anything but silence. It turned the kick over with the
rest, its echoes were set in memory places, and what a bit would do to the rhythm was hard to foresee. `cut` keeps the idea and
changes the rest.

**Pieces.** The cycle has eight steps. An operand says which of them are cut, which are silent, which lengths repeat and which
trade places. From the place of the clock and the count of cycles alone, `pieceAt()` works out one piece: where it starts, how long
it is, where in the memory it is read, its speed and its level. So a song that starts in the middle plays what it would have played
there, and the panel draws the same pieces as the engine plays.

**Splices.** The next piece is known before its turn. It is faded in over what lies ahead of it in the memory, so at its first tick
it is there at full level, and the start of a drum stays as sharp as it was. The fade is as long as SPLICE says, and no longer than
a quarter of the shorter piece. Two pieces that go on into each other are not faded. After an edit or a jump of the song there is no
warning, and the piece that played fades out under the new one instead.

**What is not recorded yet.** A piece that is played backwards or at double speed has to be over first. Where the piece of this very
moment is asked for, the one before it plays.

**Holding.** Where recording stops, the newest sound and the oldest meet. PROTECT mends that seam when the memory next plays, with
the older sound turned round over the length of a splice. Until then the memory is saved as it was recorded. When PROTECT is let
go, the new sound fades in over the old.

**Echoes** are written into the memory together with the input, so the cuts work on them too. ECHO is a note value, from a thirty-second
to a whole bar, and holds whatever the clock does; without a song it takes 120 beats a minute. One that is longer than the memory is
halved until it fits. Each round loses what is below 130 Hz, so a bass line does not pile up. The two sides sway by up to sixteen places
against each other, which keeps a long echo from ringing like a comb. With FLIP the sides trade places on each round, and the
other side takes a note value of its own that lies on the same grid: a dotted note goes with the straight one it is made of, a
triplet with half its length. DUCK works on the echoes alone here.

**The bass.** BASS splits the input at 40 to 400 Hz with two filters of 12 dB an octave whose sum is as loud as the sound at every
pitch. The low part goes past the memory. A cut then changes the rhythm of the hats, the snare and the chords over a kick
that stays where it is.

**Smooth.** A clock of 16 kHz folds everything above 8 kHz back into the sound. SMOOTH puts a low-pass just below half the clock's rate on
both sides of the memory. Turned down, its corner goes up by three octaves and then away.

**Loops of an odd length.** A repeat from the bits of an address is always two, four or eight times as long as its part. ODD takes three,
five or seven of the shortest part instead and counts from the start of the row of cut steps, not from each step. So three sixteenths
run through a whole half bar and come out against the beat, and the row still ends where the song expects it.

**More ways to move.** Three quarters of the speed is a fourth down, three halves a fifth up. A piece that is faster than the clock is
over early and starts again from what it has. A scratch runs down to a stop in the middle of its piece and comes back the
way it went.

**MUTATE** gives some of the steps something of their own: a repeat, a swap, a piece backwards, a roll, a gap. Which steps and what they
do comes from a hash of the operands, the step and the part of a phrase of four cycles, A B A C. So it returns every four cycles, a
song that starts in the middle plays the same, and the first step of the phrase never changes. The further up, the more steps, and the
stranger what they do.

At zero all of these do nothing, so a project from 0.1.0 plays to the last bit as it did.

## The clear memory

The memory of 12 bits has a fixed number of places. Two bars at 120 BPM leave 16 kHz of it, which is a sound of its own and not always the
one that is wanted. `cut` can use another memory: 524,288 frames at the sample rate of the host, 16 bits with 6 dB of room above full
scale. No filter, clipper or converter stands in its way. A piece at its own speed gives back exactly what was recorded.

**Places.** The pieces stay as they are, in 65,536ths of the cycle. The memory is a ring that is always written forward. A place of the
cycle is so many frames behind the frame that is written now, worked out from the song's tempo. So the clock may change its speed by a
little without a change of pitch, and an echo keeps its note value to a fraction of a frame.

**Other speeds** and echoes between two frames go through a kernel of 16 taps, a Kaiser window with 64 phases and straight lines between
those. Above the normal speed it has 32 taps and a lower corner, so nothing folds.

**Holding.** When it is held, the last cycle in the ring becomes a loop, and its seam is mended like that of the other memory. When it is let
go, the new sound is written into this loop, from where the cycle is, until the loop has come to its end. Then the ring goes on
straight ahead.

**Bending.** While a pad bends the clock, recording rests and the loop goes round at the pad's speed, so everything that is heard bends
together. STOP runs it down in half a second and fades what is left. In the memory of 12 bits the clock itself does this.

**Changing over.** The other memory is filled from the one that plays, a stretch at a time, while the sound goes on. The core that is
chosen next may need the 12 bits as well, so the same happens on the way from `cut` to another core.

**What takes from it.** With BITS and RATE in the echo's way, each round is held and rounded once more. SMOOTH then follows RATE. Without
them the clear memory needs no smoothing, and SMOOTH does nothing.

## Bounce

BOUNCE takes a second memory from the main thread and writes to it what the core makes, until every place has been written
once. A reset, a jump of the song or another core starts it over. Then the two memories change places, both instructions
become NOP on `cpu`, or on `cut` with the clear memory, and PROTECT goes on, all of it as one moment for whoever saves the project. The old memory goes back to
the main thread, where UNDO keeps it.

## The formula and the text

A formula has up to 47 characters. The audio thread takes values, not text, so the panel sends it as eight whole numbers of
six characters each, and they are part of the program like any knob. The audio thread compiles it without allocating.

## The clock

Each tick takes the input as it is at that moment, on a straight line between two half frames, rounds it to 12 bits, writes
it, reads, and sets the output from then on. What a frame gives out is the mean over it. There is no filter against folding
at the memory: a slow clock is supposed to fold.

With SYNC, the clock's place is worked out from the song's position every 16 frames, so the same place in the bar is the same
place in the memory, after a stop or a jump too. Small differences to the host's clock are caught up without a jump. A clock
that would have to run faster than 352.8 kHz runs at half the speed, or a quarter, and the times on the cards follow.

A jump by whole cycles is none. The count of cycles goes on, so in a loop of one bar the steps of seq that play every second
or fourth cycle still do. RESET, or a note with KEYS at RESTART, cannot move the place while a song plays with SYNC on: the
song puts it back.

SUB takes ticks away from the address in cpu and usr. With REVERSE the writer runs towards that place, so the echo comes almost
a whole cycle late, and the line under the instruction says so. In the other cores SUB is a delay in both directions. The
place of the clock itself holds the oldest sound then, so what is read without any delay is a whole cycle old.

## Playing the clock

The memory strip, on every page that has one, and BEND on PLAY select a temporary speed ratio: a stop, or 1/4 to 2. The audio thread reads one atomic target
every 16 frames, combining it with note transposition and the current free or synced rate. Changes glide with
the clock. A synced song takes the phase back on release, when no pitch transposition is active. Rounding the
landing to 1/256 of a memory tick limits the effect of the host truncating its beat at block boundaries. For
64 frames the wet output blends from its last sample to the new position. The feedback path still uses the
actual memory read. Closing the panel releases the strip.

A swipe over an instruction moves the flipped bit and restores the bit it left. Both bytes of a word are
updated together if necessary. The move stops if another edit changed that word, operator, core or program.

## The analog parts

The two soft clippers run at twice the sample rate, and each value they give is the mean of the curve over the way since the
last one. Both together keep hard drive from folding. A gentle treble lift before each makes up for what the mean takes off.
Half-band filters made of all-pass sections go up and down. They leave the level alone but turn the phase of the treble, so
the dry sound takes the same turn and the same delay. At a clock of 44.1 kHz and more, wet and dry then add up without a
comb.

What comes out of the memory loses its constant part below 6 Hz, before the filter and the feedback. Without that, MUL at a
standstill or a protected memory could push the loop to one side.

## Echoes that end

Rounding to 12 bits would keep the last steps of an echo going round for ever: 80 % of one step rounds to one step again.
While the input is silent, or too quiet for a step of its own, and the feedback below 100 %, what comes back is rounded
towards zero. So it dies away, and with a silent input the plug-in can sleep. RESET ends a loop past 100 % too: it clears the filters and the curves as well as the memory.

The treble lift would keep a ring at half the sample rate alive in the loop, so what comes back passes a gentle low-pass that
takes that one frequency out. With a clock below about 30 kHz the steps of the hold overshoot a little on each round. There
some settings go on by themselves from about 90 % feedback, and a few from 80 %. Instructions that hold places or play a small
part again and again do the same at any clock: some words of MUL and of seq go on from about 65 %, and some formulas may.
In bit, a flipped or added bit makes loud out of quiet, so most of its words go on with any feedback at all.
That is left as it is: it is one of the sounds such an effect is for, and FEEDBACK or RESET ends it. The host is told of no
end in these cases.

An input sample that is not a number, or louder than any sound could be, counts as silence. Otherwise it would stay in the
loop for good.

## Blocks

Knobs glide and slow work happens every 16 frames, counted from the last reset. The output is the same however the host cuts
its blocks. While the song plays, the position the host gives for each block is rounded by the host, which moves the clock by
far less than one place.

## Emptying the memory

RESET marks those of the 128 stretches of the memory that have sound in them as empty. Each is cleared when it is first
needed, two in every 16 frames otherwise. Most programs then clear a few in a block. One that reads all over the memory at a
fast clock may clear all of them in the first.

## Programs

The audio thread owns the thirty programs, because a note or the host can change them at any frame. Changing stores what the
last program had become and takes the next one's values. The host hears of each new value once, marked as not to be recorded.
Loading a project puts the values and the bank back without counting as a change.

A preset is one of the thirty as it came, put back in its own place and chosen. DriftOS loads a preset into a fresh copy of
the plug-in, so there the rest of the bank starts over too, and DriftOS's own undo brings the old copy back.

The panel's edits reach the audio thread through one queue, in the order they were made, and each one carries the program
it was made for. When a key or the host has chosen another program by the time an edit arrives, it goes into its own
program, where UNDO finds it, and the host is not told of a value. A preset takes its turn in the same queue. A loaded
project arrives as one piece, with its values, bank and memory, before anything the host sends after it. A save, UNDO, a
preset and every picture of the panel copy one moment of all of it under a sequence number, and then apply what still
waits in the queue. So the panel never shows one program's name over another's values, even when the audio is late.

A host may still have older values on their way when it loads a project. It therefore hears again of each parameter that an
event has named since the load before. A value that the host sends itself is always newer than a report that waits.

A step lock of the host on one parameter changes the sound for as long as the host says. Because DriftOS sends step locks
as ordinary parameter changes, a lock held across a program change is stored in the program it was on; panel undo takes
back only what its own step changed.

## State

After the values of the parameters: a version byte, thirty programs of a 20-byte name and 28 numbers, and a flag. The numbers
are the 20 controls of a program and the eight that hold its formula. While WRITE
PROTECT is on, the 65,536 frames follow, three bytes each. Version 3 appends ten more numbers for each program after the optional
recording, in program order: Duck, Fall, Splice, Smooth, Keep Bass, Echo Time, Memory, Bits, Rate and Mutate. Version 2, which no
release has written, had Duck alone. The offsets of the formulas and the recording stay fixed within the bank. The flag is 1 for a
recording of 12 bits. It is 2 for a loop of the clear memory: its length in frames and its place in the cycle, four bytes each, and
then two 16-bit samples for each frame. What an older version did not have is off, for the active sound and every stored program. The reader of 0.1.0 rejects version 3.
A truncated bank or unexpected size is refused before the programs are changed.

Each memory has a number and an edition, which is odd while the audio thread may write to it. The packed copy that a save
needs is kept with both, so that saving again costs nothing while the memory is protected, and an old recording is never saved
in place of a newer one.

## Bank files

The console and the bank page read the text files that the original saves its banks in: names, controls and operators of the
thirty programs. Every value is checked against its range. A file with a firmware of its own in it is refused. The levels and
the filter go through the guesses above, so a bank may sound different from the original in those. re:encode does not write
such files and comes with none. They are the player's, so they lie in `Presets/re-encode/`, which no update of the plug-in
touches, and not in the plug-in's own folder.

## The panel

PLAY comes first and has no bits on it. Its four rows set the operands of `cut` in words: which lengths repeat, which trade places,
how a piece moves and in which cycles. The eight tiles above them show, for each step, the sound that will be heard there and
where it comes from, worked out by the engine's own `pieceAt()`. A core other than `cut` has nothing to show there and offers to
change over. SOUND holds the twelve controls that are about tone and echoes. CODE and its console are the way in for those who want
the bits.

A page of text with one accent colour, drawn with Departure Mono at whole multiples of its size. Every page says what is set
as it would be typed on the console, and the console takes every control by the name the page uses. Bits, buttons and tabs act
when the finger comes down. Numbers slide sideways, after 24 px, because a resting finger drifts.
MIX in the header is available on every page. On SEQ and VOX, each caption advances one four-bit digit, keeping the
other half of its byte. The eight sections below the meter mark the eighths of the cycle.

## Different on purpose

- **RESTART** for notes, which starts a protected memory over with each key.
- **Own programs.** The original's own banks are not included.
- **Cores instead of firmwares.** The original's can be written by anybody. Here it is the nine, one of which takes a formula, and one for the cuts.
- **Bounce** goes into the memory, where the instructions can work on it, and not into a file. DriftOS can record a track's
  output as a sample.
