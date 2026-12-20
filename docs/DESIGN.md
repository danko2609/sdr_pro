# SDR Pro design

## Look

The waterfall is the subject, so the interface takes its colours from it: dark ink background, ember spectrum, amber
for the thing you are tuned to, mint for good news (a strong signal, NEW, stereo), rose for trouble. The logo is the
same picture: an amber peak over ember waterfall bars.

The screen is 320x170. Frequencies use DejaVu Sans Mono so digits do not jump; everything else is Montserrat.

## Rules

1. The frequency is always the biggest thing on the listening screen.
2. The bottom bar always shows the keys that work right now.
3. Say what a signal *is* before its numbers, and say what the guess is based on.
4. Colour never carries meaning alone: there is a word or a number next to it.

## How it works

- `engine` owns the receiver in its own thread and does one job at a time: listen, sweep, seek or capture. The screen
  only reads snapshots from it.
- A sweep moves in 2 MHz steps. The tuner leaves spikes at the middle of each step, so these are ignored, and every
  other sweep is shifted by 100 kHz to look there properly.
- `analysis` finds signals by comparing each channel with the noise floor. Weak narrow hits are stored in the history
  only after a second sweep sees them. Eight or more bare lines in one view are treated as local interference.
- `identify` scores a capture against the band plan, width, modulation, symbol rate and tones.
- `bandplan` holds the European bands.
- In a dual watch the second chain keeps its own narrow spectrum, so each frequency has a
  picture of its own. Received together both are live; taking turns, the engine keeps the
  last picture from each side and hands both to the screen.
- The levelling follows the loudest recent moment rather than the average, so bursty
  digital traffic cannot creep the volume up through its own gaps, and the limiter works
  1.3 ms ahead of what is heard so a burst is brought down before it arrives.
- `audio` also levels and limits what leaves for the speaker: a slow stage evens out how loud
  stations are and a fast one catches peaks in about a millisecond, so a data channel buzzing
  at full strength cannot arrive as a bang.
- `audio` hands finished sound to a ring buffer and pours it into the player from its own
  thread, so a hiccup in the radio thread is covered instead of becoming a hole in the sound.
  The radio thread measures how much of real time it is managing to process and drops picture
  work before it falls behind, because sound that arrives slower than it is played drags in
  pitch.
- `sound` listens to the demodulated audio and decides between speech, music, data and a plain tone, from pauses,
  loudness swing, pitch movement and the rhythm of the syllables. Each clue is capped, so one odd measurement
  cannot decide it alone.
- `decode` holds the decoders for openly coded signals, and picks the ones that suit where the receiver is tuned.
  Everything encrypted is labelled, never attacked.
- The sound goes through PipeWire (`pw-cat`), falling back to `aplay`.

Settings, bookmarks, history and recordings live in `$SPKG_DATA_DIR`.
